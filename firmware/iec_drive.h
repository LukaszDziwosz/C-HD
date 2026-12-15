#pragma once

#include <cstdint>

namespace iec_drive {
enum class Line { clk, data };

// Configures the CLK and DATA driver pins as outputs, released.
void init();
void set(Line line, bool asserted);
bool asserted(Line line);

struct Timing {
    bool ok;                  // false: the line was already low or never changed
    std::uint32_t assert_ns;  // driver pin high until the sense pin reads low
    std::uint32_t release_ns; // driver pin low until the sense pin reads high
};
// Pulses one line for 20 us and times the round trip through the HAT.
Timing pulse(Line line);
}
