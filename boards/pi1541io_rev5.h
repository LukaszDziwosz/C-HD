#pragma once

namespace ultrahd::board {
// Planning profile. No HAT GPIO may be configured until circuit sign-off.
// USB-only startup leaves the header pads in their hardware reset state.
constexpr bool iec_enabled = false;
constexpr bool atn_drive_enabled = false;
}
