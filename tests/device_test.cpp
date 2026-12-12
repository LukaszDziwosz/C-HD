#include "dos/device.h"

int main() {
    using namespace ultrahd;
    for (unsigned byte = 0; byte < 256; ++byte) {
        Address expected = Address::other;
        if (byte == 0x2c) expected = Address::listen;
        if (byte == 0x4c) expected = Address::talk;
        if (decode_address(byte) != expected) return 1;
    }
    return decode_address(0x3f, 31) != Address::other ||
           decode_address(0x5f, 31) != Address::other ||
           decode_address(0x28, 8) != Address::listen;
}
