#pragma once

#include <cstddef>
#include <cstdint>

namespace ultrahd::iec {
// Bus line states. true means asserted: the line is pulled low.
struct Lines {
    bool atn = false, clk = false, data = false, reset = false;
};

struct Byte {
    std::uint8_t value = 0;
    bool under_atn = false;
    bool eoi = false;
};

// Passive decoder for the standard serial protocol. Feed every line change in
// order. It follows the talker/listener handshake and samples DATA as each bit
// is released on CLK. Fast loaders are not decoded.
class Decoder {
public:
    bool update(Lines now, Byte& out);

private:
    void begin_bits();
    enum class State { wait_talker, wait_listener, bits } state_ = State::wait_talker;
    Lines last_{};
    unsigned count_ = 0;
    std::uint8_t value_ = 0;
    bool eoi_ = false;
};

// Writes a name such as "LISTEN 8" for a byte sent under ATN.
void describe_command(std::uint8_t command, char* text, std::size_t size);
}
