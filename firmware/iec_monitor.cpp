#include "iec_monitor.h"

#include <atomic>
#include <initializer_list>
#include "boards/pi1541io_rev5.h"
#include "hardware/clocks.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"

namespace {
using namespace chd::board;

constexpr std::uint32_t mask =
    1u << atn_in | 1u << data_in | 1u << clk_in | 1u << reset_in;
constexpr std::uint32_t capacity = 8192;  // power of two

struct Sample {
    std::uint32_t cycles, pins;
};
Sample ring[capacity];
std::atomic<std::uint32_t> head{0}, tail{0}, lost{0};
std::atomic<bool> counter_ok{false};

// Cortex-M33 DWT cycle counter, per core: enabled and read on core 1.
volatile std::uint32_t& demcr = *reinterpret_cast<volatile std::uint32_t*>(0xe000edfc);
volatile std::uint32_t& dwt_ctrl = *reinterpret_cast<volatile std::uint32_t*>(0xe0001000);
volatile std::uint32_t& dwt_cyccnt = *reinterpret_cast<volatile std::uint32_t*>(0xe0001004);

chd::iec::Lines decode(std::uint32_t pins) {
    return {!(pins & 1u << atn_in), !(pins & 1u << clk_in),
            !(pins & 1u << data_in), !(pins & 1u << reset_in)};
}

// Runs from RAM on core 1 and records every change of the four pins with the
// CPU cycle count: ~7 ns resolution at 150 MHz, a few cycles of loop jitter.
void __not_in_flash_func(sample)() {
    demcr |= 1u << 24;   // TRCENA: enable DWT
    dwt_cyccnt = 0;
    dwt_ctrl |= 1u;      // CYCCNTENA
    const std::uint32_t a = dwt_cyccnt;
    busy_wait_at_least_cycles(100);
    // Without a working counter, fall back to the 1 MHz timer scaled to cycles.
    const bool use_dwt = dwt_cyccnt != a;
    counter_ok = use_dwt;
    const std::uint32_t per_us = clock_get_hz(clk_sys) / 1000000;

    std::uint32_t last = ~0u;
    for (;;) {
        const std::uint32_t pins = gpio_get_all() & mask;
        if (pins == last) continue;
        const std::uint32_t now = use_dwt ? dwt_cyccnt : time_us_32() * per_us;
        last = pins;
        const std::uint32_t h = head.load(std::memory_order_relaxed);
        if (h - tail.load(std::memory_order_acquire) == capacity) {
            lost.store(lost.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
            continue;
        }
        ring[h % capacity] = {now, pins};
        head.store(h + 1, std::memory_order_release);
    }
}
}

namespace iec_monitor {
void start() {
    for (unsigned pin : {atn_in, data_in, clk_in, reset_in}) {
        gpio_init(pin);  // input, output driver off
        gpio_disable_pulls(pin);  // the level shifter pulls up to 3V3
    }
    multicore_launch_core1(sample);
}

bool next(Change& change) {
    const std::uint32_t t = tail.load(std::memory_order_relaxed);
    if (t == head.load(std::memory_order_acquire)) return false;
    const Sample s = ring[t % capacity];
    tail.store(t + 1, std::memory_order_release);
    change = {s.cycles, decode(s.pins)};
    return true;
}

chd::iec::Lines now() { return decode(gpio_get_all() & mask); }

std::uint32_t dropped() { return lost.load(std::memory_order_relaxed); }

std::uint32_t cycles_per_us() { return clock_get_hz(clk_sys) / 1000000; }

bool cycle_counter() { return counter_ok.load(); }
}
