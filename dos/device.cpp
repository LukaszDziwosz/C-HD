#include "dos/device.h"

namespace ultrahd {
Address decode_address(std::uint8_t command, std::uint8_t device) {
    // Primary address 31 is reserved for UNLISTEN and UNTALK.
    if (device < 31 && command == 0x20 + device) return Address::listen;
    if (device < 31 && command == 0x40 + device) return Address::talk;
    return Address::other;
}
}
