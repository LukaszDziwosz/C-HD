#pragma once

namespace ultrahd::board {
// Bench sign-off 2026-12-15: HAT idle levels and the C64 bus check passed.
// The read-only monitor decoded a C128 + 1541 directory load through these
// four inputs, which confirms their routes and polarity.
// Only the sense inputs below are configured. The driver inputs (GP2, GP17,
// GP18) stay in their hardware reset state until drive polarity is captured.
constexpr bool iec_enabled = false;
constexpr bool atn_drive_enabled = false;

// Sense lines through the level shifter (J5-J8 on the 7406 side).
// A low pin means the bus line is asserted.
constexpr unsigned atn_in = 24;    // header 18, DIN 3
constexpr unsigned data_in = 25;   // header 22, DIN 5
constexpr unsigned clk_in = 26;    // header 37, DIN 4
constexpr unsigned reset_in = 20;  // header 38, DIN 6
}
