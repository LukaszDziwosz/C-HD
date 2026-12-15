#include "iec_drive.h"

#include <initializer_list>
#include "boards/pi1541io_rev5.h"
#include "hardware/clocks.h"
#include "hardware/structs/systick.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"

namespace {
using namespace ultrahd::board;

unsigned out_pin(iec_drive::Line line) {
    return line == iec_drive::Line::clk ? clk_out : data_out;
}
unsigned in_pin(iec_drive::Line line) {
    return line == iec_drive::Line::clk ? clk_in : data_in;
}

// SysTick counts down at the system clock. 24 bits cover about 100 ms.
// The timing code runs from RAM so flash cache misses don't add to the result.
inline std::uint32_t ticks() { return systick_hw->cvr; }
inline std::uint32_t elapsed(std::uint32_t from) { return (from - ticks()) & 0xffffff; }

// Waits until the sense pin reads `high`. False on timeout.
bool __no_inline_not_in_flash_func(wait_for)(unsigned pin, bool high, std::uint32_t limit,
                                                std::uint32_t& took) {
    const std::uint32_t start = ticks();
    while (gpio_get(pin) != high)
        if (elapsed(start) > limit) return false;
    took = elapsed(start);
    return true;
}

// Asserts, holds for hold_ticks, releases. Times both edges at the sense pin.
bool __no_inline_not_in_flash_func(timed_pulse)(unsigned out, unsigned in, std::uint32_t limit,
                                                    std::uint32_t hold_ticks, std::uint32_t& fall,
                                                    std::uint32_t& rise) {
    gpio_put(out, true);
    const bool fell = wait_for(in, false, limit, fall);
    const std::uint32_t start = ticks();
    while (elapsed(start) < hold_ticks) {}
    gpio_put(out, false);
    const bool rose = wait_for(in, true, limit, rise);
    return fell && rose;
}
}

namespace iec_drive {
void init() {
    for (unsigned pin : {clk_out, data_out}) {
        gpio_init(pin);
        gpio_put(pin, false);  // low input to the LS06: line released
        gpio_set_dir(pin, GPIO_OUT);
    }
}

void set(Line line, bool on) { gpio_put(out_pin(line), on); }

bool asserted(Line line) { return gpio_get_out_level(out_pin(line)); }

Timing pulse(Line line) {
    const unsigned out = out_pin(line), in = in_pin(line);
    if (asserted(line) || !gpio_get(in)) return {false, 0, 0};

    systick_hw->rvr = 0xffffff;
    systick_hw->cvr = 0;
    systick_hw->csr = 0x5;  // enable, processor clock
    const std::uint32_t hz = clock_get_hz(clk_sys);

    std::uint32_t fall = 0, rise = 0;
    const std::uint32_t irq = save_and_disable_interrupts();
    const bool ok = timed_pulse(out, in, hz / 1000, hz / 50000, fall, rise);  // 1 ms, 20 us
    restore_interrupts(irq);

    auto ns = [hz](std::uint32_t t) {
        return static_cast<std::uint32_t>(static_cast<std::uint64_t>(t) * 1000000000u / hz);
    };
    return {ok, ns(fall), ns(rise)};
}
}
