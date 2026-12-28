#include "capture.h"

#include <cstdio>
#include "boards/pi1541io_rev5.h"
#include "console.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "pico/stdio.h"

namespace capture {
namespace {
using chd::iec::Lines;
using namespace chd::board;

constexpr std::uint32_t mask = 1u << atn_in | 1u << data_in | 1u << clk_in | 1u << reset_in;

// Cortex-M33 DWT cycle counter: each core has its own.
volatile std::uint32_t& demcr = *reinterpret_cast<volatile std::uint32_t*>(0xe000edfc);
volatile std::uint32_t& dwt_ctrl = *reinterpret_cast<volatile std::uint32_t*>(0xe0001000);
volatile std::uint32_t& dwt_cyccnt = *reinterpret_cast<volatile std::uint32_t*>(0xe0001004);

std::uint32_t pack(Lines l) {
    return (l.atn ? 8u : 0u) | (l.clk ? 4u : 0u) | (l.data ? 2u : 0u) | (l.reset ? 1u : 0u);
}
Lines unpack(std::uint32_t e) { return {(e & 8) != 0, (e & 4) != 0, (e & 2) != 0, (e & 1) != 0}; }

// Same layout as pack(), straight from the pin register: low = asserted.
inline std::uint32_t __not_in_flash_func(pack_pins)(std::uint32_t pins) {
    return (pins & 1u << atn_in ? 0u : 8u) | (pins & 1u << clk_in ? 0u : 4u) |
           (pins & 1u << data_in ? 0u : 2u) | (pins & 1u << reset_in ? 0u : 1u);
}

// Facts about the recording, for the dump header.
bool own_counter = false;   // recorded by record(): its own cycle counter, no sampler
bool counter_works = false;
}

Capture shared;

void Capture::arm(Lines now, std::uint32_t cycles, bool keep_last) {
    tail = keep_last;
    wrapped = false;
    first = 0;
    count = 0;
    entries[count++] = pack(now);  // the state at arming, delta 0
    last_cycles = cycles;
    last_edge = nil_time;
    lost_at_start = iec_monitor::dropped();
    own_counter = false;
    armed = true;
    std::puts(tail ? "capture armed (last edges): run the transfer now"
                   : "capture armed: run the transfer now");
}

void Capture::add(const iec_monitor::Change& c) {
    if (count == capacity && !tail) return;
    // The first edge starts the clock: the time since arming is not known
    // here (the cycle counter belongs to core 1).
    std::uint32_t delta = count == 1 ? 0 : c.cycles - last_cycles;
    if (delta > max_delta) delta = max_delta;
    last_cycles = c.cycles;
    const std::uint32_t e = delta << 4 | pack(c.lines);
    if (count < capacity) {
        entries[count++] = e;
    } else {  // tail: overwrite the oldest
        entries[first] = e;
        first = (first + 1) % capacity;
        wrapped = true;
    }
    last_edge = get_absolute_time();
}

bool Capture::done() const {
    return (count == capacity && !tail) ||
           (!is_nil_time(last_edge) &&
            absolute_time_diff_us(last_edge, get_absolute_time()) > quiet_end_us);
}

void __not_in_flash_func(Capture::record)(bool keep_last, std::uint32_t idle_us,
                                            std::uint32_t quiet_us) {
    demcr |= 1u << 24;  // TRCENA: enable DWT
    dwt_ctrl |= 1u;     // CYCCNTENA
    const std::uint32_t a = dwt_cyccnt;
    busy_wait_at_least_cycles(100);
    counter_works = dwt_cyccnt != a;
    const std::uint32_t per_us = clock_get_hz(clk_sys) / 1000000;

    std::uint32_t pins = gpio_get_all() & mask;
    std::uint32_t now = counter_works ? dwt_cyccnt : time_us_32() * per_us;
    arm(Lines{}, now, keep_last);
    entries[0] = pack_pins(pins);
    own_counter = true;
    lost_at_start = 0;
    std::printf("recording on core 0, console paused until %lu s without an edge\n",
                static_cast<unsigned long>(quiet_us / 1000000));
    stdio_flush();
    sleep_ms(50);  // let USB send it: interrupts go off next

    const std::uint32_t irq = save_and_disable_interrupts();
    const std::uint32_t armed_us = time_us_32();
    std::uint32_t edge_us = armed_us;
    bool any = false;
    for (;;) {
        const std::uint32_t p = gpio_get_all() & mask;
        if (p != pins) {
            now = counter_works ? dwt_cyccnt : time_us_32() * per_us;
            pins = p;
            std::uint32_t delta = now - last_cycles;  // the first edge too: we own the clock
            if (delta > max_delta) delta = max_delta;
            last_cycles = now;
            const std::uint32_t e = delta << 4 | pack_pins(p);
            if (count < capacity) {
                entries[count++] = e;
                if (count == capacity && !tail) break;
            } else {
                entries[first] = e;
                first = (first + 1) % capacity;
                wrapped = true;
            }
            edge_us = time_us_32();
            any = true;
        } else if (any ? time_us_32() - edge_us > quiet_us
                       : time_us_32() - armed_us > idle_us) {
            break;
        }
    }
    restore_interrupts(irq);
}

// One line per edge: time since the previous edge, then the levels.
// Bytes the standard decoder recognises follow as "=" lines.
void Capture::dump() {
    armed = false;
    const std::uint32_t per_us = iec_monitor::cycles_per_us();
    const std::uint32_t lost = own_counter ? 0 : iec_monitor::dropped() - lost_at_start;
    const bool cycles = own_counter ? counter_works : iec_monitor::cycle_counter();
    std::printf("capture begin: %lu edges, %lu MHz %s, %lu lost%s\n",
                static_cast<unsigned long>(count), static_cast<unsigned long>(per_us),
                cycles ? "cycle counter" : "1 us timer", static_cast<unsigned long>(lost),
                wrapped ? ", last edges only (first delta unknown)"
                : count == capacity ? ", buffer full" : "");
    std::puts("    delta_ns  ATN CLK DATA RST   (L = asserted)");
    chd::iec::Decoder decoder;
    std::uint64_t total_ns = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t e = entries[(first + i) % capacity];
        const Lines l = unpack(e);
        const std::uint64_t ns =
            i == 0 ? 0 : static_cast<std::uint64_t>(e >> 4) * 1000 / per_us;
        total_ns += ns;
        std::printf("%12llu  %c   %c   %c    %c\n", static_cast<unsigned long long>(ns),
                    console::level(l.atn), console::level(l.clk), console::level(l.data),
                    console::level(l.reset));
        chd::iec::Byte byte;
        if (decoder.update(l, byte)) {
            if (byte.under_atn) {
                char name[16];
                chd::iec::describe_command(byte.value, name, sizeof name);
                std::printf("= ATN %02X %s\n", byte.value, name);
            } else {
                std::printf("= DATA %02X%s\n", byte.value, byte.eoi ? " EOI" : "");
            }
        }
    }
    std::printf("capture end: %llu us\n", static_cast<unsigned long long>(total_ns / 1000));
}
}
