#pragma once

#include <cstdint>
#include "iec/decoder.h"

namespace iec_monitor {
struct Change {
    std::uint32_t cycles;  // CPU cycle count when the change was seen (wraps)
    chd::iec::Lines lines;
};

// Configures the sense pins as inputs and starts sampling on core 1.
void start();
bool next(Change& change);
chd::iec::Lines now();
std::uint32_t dropped();
std::uint32_t cycles_per_us();
bool cycle_counter();  // false: timestamps fall back to 1 us steps
}
