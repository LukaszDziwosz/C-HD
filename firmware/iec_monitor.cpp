#include "iec_monitor.h"

#include <atomic>
#include <initializer_list>
#include "boards/pi1541io_rev5.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"

namespace {
using namespace ultrahd::board;

constexpr std::uint32_t mask =
    1u << atn_in | 1u << data_in | 1u << clk_in | 1u << reset_in;
constexpr std::uint32_t capacity = 8192;  // power of two

struct Sample {
    std::uint32_t time_us, pins;
};
Sample ring[capacity];
std::atomic<std::uint32_t> head{0}, tail{0}, lost{0};

ultrahd::iec::Lines decode(std::uint32_t pins) {
    return {!(pins & 1u << atn_in), !(pins & 1u << clk_in),
            !(pins & 1u << data_in), !(pins & 1u << reset_in)};
}

// Runs from RAM on core 1 and records every change of the four pins.
void __not_in_flash_func(sample)() {
    std::uint32_t last = ~0u;
    for (;;) {
        const std::uint32_t pins = gpio_get_all() & mask;
        if (pins == last) continue;
        last = pins;
        const std::uint32_t h = head.load(std::memory_order_relaxed);
        if (h - tail.load(std::memory_order_acquire) == capacity) {
            lost.store(lost.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
            continue;
        }
        ring[h % capacity] = {time_us_32(), pins};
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
    change = {s.time_us, decode(s.pins)};
    return true;
}

ultrahd::iec::Lines now() { return decode(gpio_get_all() & mask); }

std::uint32_t dropped() { return lost.load(std::memory_order_relaxed); }
}
