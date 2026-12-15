#pragma once

namespace ultrahd::board {
// Bench sign-off 2026-12-15: HAT idle levels and the C64 bus check passed.
// The read-only monitor decoded a C128 + 1541 directory load through these
// four inputs, which confirms their routes and polarity.
// Drive test passed 2026-12-15: CLK and DATA outputs are configured at start-up
// and held released. ATN's driver input (GP2) stays in its hardware reset
// state: a drive never pulls ATN.
constexpr bool iec_enabled = true;
constexpr bool atn_drive_enabled = false;

// Sense lines through the level shifter (J5-J8 on the 7406 side).
// A low pin means the bus line is asserted.
constexpr unsigned atn_in = 24;    // header 18, DIN 3
constexpr unsigned data_in = 25;   // header 22, DIN 5
constexpr unsigned clk_in = 26;    // header 37, DIN 4
constexpr unsigned reset_in = 20;  // header 38, DIN 6

// Driver inputs on the GD74LS06 (inverting, open collector).
// A high pin pulls the bus line low; a low pin releases it.
constexpr unsigned clk_out = 17;   // header 11, DIN 4
constexpr unsigned data_out = 18;  // header 12, DIN 5
}
