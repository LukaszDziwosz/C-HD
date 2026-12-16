#pragma once

#include <cstdio>
#include "iec/decoder.h"

// Shared USB console helpers and mode switching.
namespace console {
inline char level(bool asserted) { return asserted ? 'L' : 'H'; }

inline void print_lines(const char* label, chd::iec::Lines l) {
    std::printf("%s ATN %c  CLK %c  DATA %c  RESET %c\n", label, level(l.atn), level(l.clk),
                level(l.data), level(l.reset));
}

// Prints a byte under ATN with its meaning, e.g. "ATN  2C  LISTEN 12".
void print_command(std::uint8_t byte);

// Hex dump rows of 16 bytes with a label such as "DATA" or "SEND". After
// `limit` rows only the byte count is kept, and summary() prints it, with the
// throughput when the bytes carry timestamps.
struct Rows {
    const char* label;
    unsigned limit = ~0u;
    unsigned char bytes[16];
    unsigned count = 0, rows = 0, total = 0;
    std::uint32_t first_us = 0, last_us = 0;

    void add(unsigned char byte, bool eoi = false, std::uint32_t at_us = 0);
    void flush(bool eoi = false);
    void summary();  // ends the current transfer
};

// Restarts the board in the other mode. Never returns.
[[noreturn]] void switch_mode(bool monitor);
bool monitor_requested();  // the mode chosen for this boot
}

void run_monitor_mode();
void run_device_mode();
