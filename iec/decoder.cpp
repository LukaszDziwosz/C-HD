#include "iec/decoder.h"

#include <cstdio>

namespace ultrahd::iec {
void Decoder::begin_bits() {
    state_ = State::bits;
    count_ = 0;
    value_ = 0;
    eoi_ = false;
}

bool Decoder::update(Lines now, Byte& out) {
    const bool clk_released = last_.clk && !now.clk;
    const bool clk_asserted = !last_.clk && now.clk;
    const bool data_released = last_.data && !now.data;
    const bool data_asserted = !last_.data && now.data;
    bool complete = false;

    if (now.reset || (now.atn && !last_.atn)) {
        state_ = State::wait_talker;
    } else {
        switch (state_) {
        case State::wait_talker:
            // Talker releases CLK: ready to send. A listener holding DATA must
            // release it before the first bit.
            if (clk_released) {
                if (now.data) state_ = State::wait_listener;
                else begin_bits();
            }
            break;
        case State::wait_listener:
            if (clk_asserted) state_ = State::wait_talker;  // ATN turnaround
            else if (data_released) begin_bits();
            break;
        case State::bits:
            // A listener pulse on DATA before the first bit acknowledges EOI.
            if (count_ == 0 && !now.clk && data_asserted) eoi_ = true;
            if (clk_released) {
                if (!now.data) value_ |= static_cast<std::uint8_t>(1u << count_);
                if (++count_ == 8) {
                    out = {value_, now.atn, eoi_};
                    complete = true;
                    state_ = State::wait_talker;
                }
            }
            break;
        }
    }
    last_ = now;
    return complete;
}

void describe_command(std::uint8_t command, char* text, std::size_t size) {
    const unsigned low = command & 0x1f, channel = command & 0x0f;
    if (command == 0x3f) std::snprintf(text, size, "UNLISTEN");
    else if (command == 0x5f) std::snprintf(text, size, "UNTALK");
    else if ((command & 0xe0) == 0x20) std::snprintf(text, size, "LISTEN %u", low);
    else if ((command & 0xe0) == 0x40) std::snprintf(text, size, "TALK %u", low);
    else if ((command & 0xf0) == 0x60) std::snprintf(text, size, "CHANNEL %u", channel);
    else if ((command & 0xf0) == 0xe0) std::snprintf(text, size, "CLOSE %u", channel);
    else if ((command & 0xf0) == 0xf0) std::snprintf(text, size, "OPEN %u", channel);
    else std::snprintf(text, size, "?");
}
}
