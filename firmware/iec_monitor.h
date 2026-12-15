#pragma once

#include <cstdint>
#include "iec/decoder.h"

namespace iec_monitor {
struct Change {
    std::uint32_t time_us;
    ultrahd::iec::Lines lines;
};

// Configures the sense pins as inputs and starts sampling on core 1.
void start();
bool next(Change& change);
ultrahd::iec::Lines now();
std::uint32_t dropped();
}
