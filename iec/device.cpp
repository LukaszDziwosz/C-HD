#include "iec/device.h"

namespace chd::iec {
namespace {
// Microseconds. Per-bit talker timings are in timing_ (see Timing).
constexpr unsigned eoi_timeout = 200;   // listener: talker silent this long means EOI
constexpr unsigned eoi_ack = 60;        // listener: DATA pulse acknowledging EOI
constexpr unsigned bit_timeout = 10000; // listener: abandon a stalled byte
constexpr unsigned frame_ack = 1000;    // talker: listener must acknowledge each byte
constexpr unsigned turnaround = 80;     // talker: after taking CLK
constexpr unsigned drop_out_ack = 40;   // LISTEN/TALK for another device: ack held
}

void CHD_RAM Device::release() {
    port_.set_clk(false);
    port_.set_data(false);
}

Device::Wait CHD_RAM Device::wait_clk(bool asserted, bool under_atn, unsigned timeout_us) {
    const std::uint32_t start = port_.micros();
    while (port_.clk() != asserted) {
        if (port_.reset()) return Wait::reset;
        if (port_.atn() != under_atn) return Wait::atn;
        if (timeout_us && port_.micros() - start > timeout_us) return Wait::timeout;
    }
    return Wait::ok;
}

Device::Wait CHD_RAM Device::wait_data(bool asserted, bool under_atn, unsigned timeout_us) {
    const std::uint32_t start = port_.micros();
    while (port_.data() != asserted) {
        if (port_.reset()) return Wait::reset;
        if (port_.atn() != under_atn) return Wait::atn;
        if (timeout_us && port_.micros() - start > timeout_us) return Wait::timeout;
    }
    return Wait::ok;
}

// Listener side of one byte. On entry we hold DATA (busy); on success we hold
// it again as the frame acknowledgement.
Device::Wait CHD_RAM Device::receive(std::uint8_t& out, bool& eoi, bool under_atn) {
    eoi = false;
    Wait w = wait_clk(false, under_atn, 0);  // talker ready to send
    if (w != Wait::ok) return w;
    port_.set_data(false);  // ready for data
    // The talker starts only when every listener has let go of DATA. Another
    // drive may still hold it, so start the EOI window from the released line,
    // not from our own release. (2026-12-16: JiffyDOS @$ with a 1541 on the
    // bus decoded TALK 12 as ATN 98 after a false EOI.) If the talker has
    // already taken CLK, the byte has begun and the wait is over.
    while (port_.data() && !port_.clk()) {
        if (port_.reset()) return Wait::reset;
        if (port_.atn() != under_atn) return Wait::atn;
    }
    w = wait_clk(true, under_atn, eoi_timeout);
    if (w == Wait::timeout) {
        eoi = true;
        port_.set_data(true);
        port_.delay(eoi_ack);
        port_.set_data(false);
        w = wait_clk(true, under_atn, bit_timeout);
    }
    if (w != Wait::ok) return w;
    std::uint8_t value = 0;
    for (unsigned bit = 0; bit < 8; ++bit) {
        if ((w = wait_clk(false, under_atn, bit_timeout)) != Wait::ok) return w;
        if (!port_.data()) value |= static_cast<std::uint8_t>(1u << bit);
        if ((w = wait_clk(true, under_atn, bit_timeout)) != Wait::ok) return w;
    }
    port_.set_data(true);  // frame acknowledged
    out = value;
    return Wait::ok;
}

// Talker side of one byte. On entry we hold CLK.
Device::Wait CHD_RAM Device::send(std::uint8_t byte, bool eoi) {
    port_.delay(timing_.between_bytes);
    port_.set_clk(false);  // ready to send
    Wait w = wait_data(false, false, 0);  // listener ready for data
    if (w != Wait::ok) return w;
    if (eoi) {
        // Stay silent; the listener acknowledges EOI with a DATA pulse.
        if ((w = wait_data(true, false, frame_ack)) != Wait::ok) return w;
        if ((w = wait_data(false, false, frame_ack)) != Wait::ok) return w;
    }
    port_.set_clk(true);
    for (unsigned bit = 0; bit < 8; ++bit) {
        port_.set_data(!((byte >> bit) & 1));
        port_.delay(timing_.bit_setup);
        port_.set_clk(false);  // bit valid
        port_.delay(timing_.bit_valid);
        port_.set_clk(true);
    }
    port_.set_data(false);
    return wait_data(true, false, frame_ack);  // frame acknowledged
}

void CHD_RAM Device::poll() {
    if (port_.reset()) {
        release();
        listening_ = talking_ = selected_ = opening_ = false;
        length_ = 0;
        for (Held& h : held_) h.valid = false;
        dos_.reset();
        events_.reset();
        while (port_.reset()) {}
        release();  // the ATN interrupt may have pulled DATA during reset
        return;
    }
    if (!port_.atn()) {
        // Idle: nothing may be held. The ATN interrupt pulls DATA on any ATN
        // edge, including glitches at power-up and while the card mounts.
        release();
        return;
    }
    attention();
    if (port_.atn() || port_.reset()) return;  // another command already started
    if (listening_) listen();
    else if (talking_) talk();
    else release();
}

void CHD_RAM Device::attention() {
    // Every device answers ATN, whatever its address.
    port_.set_data(true);
    port_.set_clk(false);
    // The KERNAL pulls ATN a few microseconds before CLK, then holds CLK for
    // about 1 ms. Wait to see CLK held, or the first byte would start from a
    // not-yet-pulled CLK and lose sync (bug seen 2026-12-15). After each byte
    // the talker holds CLK anyway.
    const Wait held = wait_clk(true, true, frame_ack);
    if (held == Wait::reset) return;
    while (port_.atn()) {
        std::uint8_t byte;
        bool eoi;
        const Wait w = receive(byte, eoi, true);
        if (w == Wait::atn) break;  // ATN released: the command is complete
        if (w != Wait::ok) {
            if (w == Wait::timeout) events_.problem("timeout under ATN");
            release();
            while (port_.atn() && !port_.reset()) {}
            return;
        }
        events_.command(byte);
        command(byte);
        const std::uint8_t kind = byte & 0xe0;
        const std::uint8_t device = byte & 0x1f;
        if ((kind == 0x20 || kind == 0x40) && device != 31 && device != address_) {
            // LISTEN or TALK for another device: let go and ignore the rest of
            // this ATN sequence, as the 1541 does. Otherwise every device
            // number looks present (DATA held), and a TALK to an absent one
            // waits forever at the turnaround. (2026-12-16: MCOPY's RAMDOS
            // check, TALK 4 + CHANNEL 15, hung the C128.) Keep the frame
            // acknowledgement up about as long as the 1541 takes to decode the
            // byte: long enough for the C64 to see it, short of its "device
            // present?" check before the next byte (~65 us later).
            port_.delay(drop_out_ack);
            release();
            while (port_.atn() && !port_.reset()) {}
            return;
        }
    }
}

void CHD_RAM Device::command(std::uint8_t byte) {
    const std::uint8_t kind = byte & 0xe0;
    const bool ours = (byte & 0x1f) == address_;
    if (byte == 0x3f) {  // UNLISTEN
        if (listening_) unlisten();
        listening_ = selected_ = false;
    } else if (byte == 0x5f) {  // UNTALK
        talking_ = selected_ = false;
    } else if (kind == 0x20) {  // LISTEN
        selected_ = ours;
        if (ours) listening_ = true, talking_ = false;
    } else if (kind == 0x40) {  // TALK
        selected_ = ours;
        talking_ = ours;  // a new talker silences us
        if (ours) listening_ = false;
    } else if (selected_) {  // secondary address for us
        channel_ = byte & 0x0f;
        const std::uint8_t secondary = byte & 0xf0;
        if (secondary == 0xe0 || secondary == 0xf0) held_[channel_].valid = false;
        if (secondary == 0xe0) {
            dos_.close(channel_);
        } else if (secondary == 0xf0) {
            opening_ = true;
            length_ = 0;
        } else {
            opening_ = false;
            length_ = 0;
        }
    }
}

void CHD_RAM Device::unlisten() {
    if (opening_) {
        events_.opened(channel_, buffer_, length_);
        dos_.open(channel_, buffer_, length_);
    } else if (channel_ == 15 && length_) {
        held_[15].valid = false;  // a command sets a new status
        dos_.command(buffer_, length_);
    }
    opening_ = false;
    length_ = 0;
}

void CHD_RAM Device::listen() {
    // We still hold DATA from the ATN sequence: receive until the next ATN.
    for (;;) {
        std::uint8_t byte;
        bool eoi;
        const Wait w = receive(byte, eoi, false);
        if (w == Wait::atn) return;
        if (w != Wait::ok) {
            if (w == Wait::timeout) events_.problem("timeout while listening");
            release();
            listening_ = false;
            return;
        }
        events_.received(byte);
        if ((opening_ || channel_ == 15) && length_ < sizeof buffer_) buffer_[length_++] = byte;
    }
}

void CHD_RAM Device::talk() {
    // Turnaround: the computer releases CLK and holds DATA; we take CLK.
    Wait w = wait_clk(false, false, frame_ack);
    if (w != Wait::ok) {
        if (w == Wait::timeout) events_.problem("no turnaround");
        release();
        talking_ = false;
        return;
    }
    // Always take CLK, even with nothing to send: the KERNAL waits for it
    // with no time limit (a missing file froze the C128, 2026-12-16).
    port_.set_data(false);
    port_.set_clk(true);
    port_.delay(turnaround);
    std::uint8_t byte;
    bool last;
    if (!next(byte, last)) {
        // Nothing to send: let go without a byte. The computer's read times
        // out, which LOAD reports as FILE NOT FOUND.
        release();
        talking_ = false;
        return;
    }
    for (;;) {
        w = send(byte, last);
        if (w != Wait::ok) {
            if (w == Wait::timeout) events_.problem("listener did not acknowledge");
            // Not acknowledged, so not delivered: keep it for the next TALK
            // (2026-12-16: JiffyDOS @$ lost the third listing byte).
            held_[channel_] = {true, last, byte};
            if (w != Wait::atn) release();
            return;
        }
        events_.sent(byte, last);
        if (last) break;
        if (!next(byte, last)) break;
    }
    release();
    talking_ = false;
}

bool CHD_RAM Device::next(std::uint8_t& byte, bool& last) {
    Held& h = held_[channel_];
    if (h.valid) {
        h.valid = false;
        byte = h.byte;
        last = h.last;
        return true;
    }
    return dos_.read(channel_, byte, last);
}
}
