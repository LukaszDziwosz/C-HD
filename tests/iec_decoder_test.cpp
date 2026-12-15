#include "iec/decoder.h"

#include <cstring>
#include <vector>

using namespace ultrahd::iec;

namespace {
struct Bus {
    Lines lines;
    Decoder decoder;
    std::vector<Byte> bytes;

    void set(bool atn, bool clk, bool data) {
        lines.atn = atn;
        lines.clk = clk;
        lines.data = data;
        Byte byte;
        if (decoder.update(lines, byte)) bytes.push_back(byte);
    }

    // One byte with the handshake: talker on CLK, listener on DATA.
    void send(std::uint8_t value, bool atn, bool eoi = false) {
        set(atn, true, true);
        set(atn, false, true);   // talker ready
        set(atn, false, false);  // listener ready
        if (eoi) {
            set(atn, false, true);
            set(atn, false, false);
        }
        for (unsigned bit = 0; bit < 8; ++bit) {
            const bool zero = !((value >> bit) & 1);
            set(atn, true, false);
            set(atn, true, zero);
            set(atn, false, zero);  // bit valid
            set(atn, true, zero);
            set(atn, true, false);
        }
        set(atn, true, true);  // listener acknowledges
    }
};

bool same(const Byte& byte, std::uint8_t value, bool atn, bool eoi) {
    return byte.value == value && byte.under_atn == atn && byte.eoi == eoi;
}

bool names() {
    const struct { std::uint8_t command; const char* name; } cases[] = {
        {0x28, "LISTEN 8"}, {0x4c, "TALK 12"}, {0x3f, "UNLISTEN"}, {0x5f, "UNTALK"},
        {0x60, "CHANNEL 0"}, {0xe2, "CLOSE 2"}, {0xf0, "OPEN 0"}, {0x00, "?"}};
    for (const auto& c : cases) {
        char text[16];
        describe_command(c.command, text, sizeof text);
        if (std::strcmp(text, c.name) != 0) return false;
    }
    return true;
}
}

int main() {
    // LOAD"$",8 opening sequence, then a TALK turnaround and two data bytes.
    Bus bus;
    bus.set(true, true, false);  // C64 asserts ATN and CLK
    bus.set(true, true, true);   // device answers on DATA
    bus.send(0x28, true);
    bus.send(0xf0, true);
    bus.set(false, true, true);  // ATN released
    bus.send('$', false, true);
    bus.set(true, true, true);
    bus.send(0x48, true);
    bus.send(0x60, true);
    bus.set(false, true, true);   // ATN released
    bus.set(false, false, true);  // C64 releases CLK, holds DATA
    bus.set(false, true, true);   // drive takes CLK
    bus.send(0x01, false);
    bus.send(0x08, false, true);

    const bool ok = bus.bytes.size() == 7 &&
                    same(bus.bytes[0], 0x28, true, false) &&
                    same(bus.bytes[1], 0xf0, true, false) &&
                    same(bus.bytes[2], '$', false, true) &&
                    same(bus.bytes[3], 0x48, true, false) &&
                    same(bus.bytes[4], 0x60, true, false) &&
                    same(bus.bytes[5], 0x01, false, false) &&
                    same(bus.bytes[6], 0x08, false, true);
    return ok && names() ? 0 : 1;
}
