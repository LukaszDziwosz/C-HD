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

// JiffyDOS, measured on a PAL C64 with a JiffyDOS 1581 (2026-12-16); all
// times from the edge that starts the byte. See references/jiffydos_protocol.md.
constexpr unsigned jiffy_hold = 200;       // ATN bit 7 set-up longer than this: JiffyDOS host
constexpr unsigned jiffy_answer = 250;     // our DATA pulse: start, from CLK held for bit 7
constexpr unsigned jiffy_answer_len = 86;  //   and length
// Computer to drive: CLK released starts the byte. Sample mid-slot (slots
// begin at +11, +24, +36, +48; at +61 CLK carries EOI).
constexpr unsigned jr_sample[4] = {17, 30, 42, 55};
constexpr unsigned jr_eoi = 66;
constexpr unsigned jr_busy = 72;
// The reference 1581 holds DATA for ~129 us between filename bytes.
// The C128 can miss a pulse as short as our event queue latency (~5 us).
constexpr unsigned jr_ack_hold = 129;
// Drive to computer: slot starts. Normal talk is timed from the computer
// releasing DATA, LOAD mode from the leading edge of its DATA pulse.
constexpr unsigned jt_slot[4] = {10, 20, 31, 42};
constexpr unsigned jt_status = 53;
constexpr unsigned jt_eoi_retake = 71;     // after an EOI status: take CLK again
constexpr unsigned jt_eoi_release = 200;   //   and let it go
constexpr unsigned jl_release = 73;        // LOAD: byte done, both lines released
constexpr unsigned jl_eof_clk_delay = 127; // LOAD EOF: CLK L pulse delay after CLK release
constexpr unsigned jl_eof_clk_len = 110;   //   and pulse width (1581: +127 us, 110 us wide)
}

void CHD_RAM Device::at(std::uint32_t when) {
    while (static_cast<std::int32_t>(port_.micros() - when) < 0) {}
}

// Drive to computer bit pair: a released line is a 1.
void CHD_RAM Device::put(bool clk_one, bool data_one) {
    port_.set_clk(!clk_one);
    port_.set_data(!data_one);
}

void CHD_RAM Device::release() {
    port_.set_clk(false);
    port_.set_data(false);
}

Device::Wait CHD_RAM Device::wait_clk(bool asserted, bool under_atn, unsigned timeout_us) {
    waiting_ = static_cast<std::uint8_t>((asserted ? 2 : 0) | (under_atn ? 4 : 0));
    const std::uint32_t start = port_.micros();
    while (port_.clk() != asserted) {
        if (port_.reset()) return Wait::reset;
        if (port_.atn() != under_atn) return Wait::atn;
        if (timeout_us && port_.micros() - start > timeout_us) return Wait::timeout;
    }
    return Wait::ok;
}

Device::Wait CHD_RAM Device::wait_data(bool asserted, bool under_atn, unsigned timeout_us) {
    waiting_ = static_cast<std::uint8_t>(1 | (asserted ? 2 : 0) | (under_atn ? 4 : 0));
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
        // Standard mode must also skip detection and its mid-byte event callback.
        if (jiffy_enabled_ && under_atn && bit == 7 &&
            (w = jiffy_window(value)) != Wait::ok) return w;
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

// Under ATN, CLK is held for bit 7's set-up. A standard KERNAL releases it
// after ~100 us; a JiffyDOS computer waits ~500 us for an answer. If the first
// seven bits are our own LISTEN or TALK, answer with a DATA pulse: the rest of
// the exchange then uses JiffyDOS. On return CLK may still be held.
Device::Wait CHD_RAM Device::jiffy_window(std::uint8_t seven_bits) {
    const std::uint32_t start = port_.micros();
    const Wait w = wait_clk(false, true, jiffy_hold);
    const bool jiffy_host = w == Wait::timeout;
    if (w != Wait::ok && !jiffy_host) return w;
    if (host_jiffy_ != static_cast<int>(jiffy_host)) {
        host_jiffy_ = jiffy_host;
        events_.host(jiffy_host);
    }
    if (!jiffy_host) return Wait::ok;
    const bool ours = seven_bits == (0x20 | address_) || seven_bits == (0x40 | address_);
    if (ours) {
        at(start + jiffy_answer);
        port_.set_data(true);
        port_.delay(jiffy_answer_len);
        port_.set_data(false);
        jiffy_ = true;
    }
    return Wait::ok;
}

// Computer to drive, one byte. On entry we hold DATA (busy); on success we
// hold it again. Bit pairs on CLK and DATA, asserted = 1.
Device::Wait CHD_RAM Device::jiffy_receive(std::uint8_t& out, bool& eoi) {
    if (port_.atn()) return Wait::atn;
    port_.set_data(false);  // ready for a byte
    if (port_.atn()) {      // ATN came first: keep its acknowledgement
        port_.set_data(true);
        return Wait::atn;
    }
    const Wait w = wait_clk(false, false, 0);  // the computer starts the byte
    if (w != Wait::ok) return w;
    const std::uint32_t t = port_.micros();
    bool c[4], d[4];
    for (unsigned i = 0; i < 4; ++i) {
        at(t + jr_sample[i]);
        c[i] = port_.clk();
        d[i] = port_.data();
    }
    at(t + jr_eoi);
    eoi = !port_.clk();
    at(t + jr_busy);
    port_.set_data(true);  // busy
    // Keep the acknowledgement visible even when the next byte can be
    // accepted immediately. The final byte stays acknowledged in listen().
    if (!eoi) port_.delay(jr_ack_hold);
    out = static_cast<std::uint8_t>(c[0] << 4 | d[0] << 5 | c[1] << 6 | d[1] << 7 |
                                    c[2] << 3 | d[2] << 1 | c[3] << 2 | d[3]);
    return Wait::ok;
}

// Drive to computer, one byte (normal talk). On entry we hold CLK and the
// computer holds DATA. Returns with CLK held, or everything released after
// the last byte.
Device::Wait CHD_RAM Device::jiffy_send(std::uint8_t byte, bool eoi) {
    port_.set_data(false);
    port_.set_clk(false);  // ready to send
    Wait w = wait_data(false, false, 0);  // the computer is ready: the byte starts
    if (w != Wait::ok) return w;
    const std::uint32_t t = port_.micros();
    for (unsigned i = 0; i < 4; ++i) {
        at(t + jt_slot[i]);
        put(byte >> (2 * i) & 1, byte >> (2 * i + 1) & 1);
    }
    at(t + jt_status);
    if (!eoi) {
        port_.set_clk(true);  // status: more to come
        port_.set_data(false);
        return wait_data(true, false, frame_ack);  // the computer acknowledges
    }
    port_.set_clk(false);  // status: last byte
    port_.set_data(true);
    at(t + jt_eoi_retake);
    port_.set_clk(true);
    port_.set_data(false);
    at(t + jt_eoi_release);
    port_.set_clk(false);
    return Wait::ok;
}

// LOAD mode: TALK on channel 1 streams the rest of the file open on channel 0.
// The computer paces each byte with a DATA pulse and expects the bits ~10 us
// later, so each block is read into RAM first, while the computer waits.
void CHD_RAM Device::jiffy_load() {
    for (;;) {
        unsigned n = 0;
        bool last = false;
        while (n < sizeof block_ && !last) {
            std::uint8_t b;
            if (!next(0, b, last)) {
                last = true;
                break;
            }
            block_[n++] = b;
        }
        if (n == 0) {  // nothing left: end of file straight away
            release();
            return;
        }
        // Ready, as the 1581 does it: DATA, CLK released 3 us later, DATA 65 us after.
        if (wait_data(false, false, 0) != Wait::ok) return;
        port_.set_data(true);
        port_.delay(3);
        port_.set_clk(false);
        port_.delay(65);
        port_.set_data(false);
        for (unsigned i = 0; i < n; ++i) {
            if (wait_data(true, false, 0) != Wait::ok) return;  // the computer's pulse
            const std::uint32_t t = port_.micros();
            const std::uint8_t byte = block_[i];
            for (unsigned k = 0; k < 4; ++k) {
                at(t + jt_slot[k]);
                put(byte >> (2 * k) & 1, byte >> (2 * k + 1) & 1);
            }
            if (i + 1 < n) {
                at(t + jl_release);
                release();
                port_.delay(2);  // let DATA rise before looking for the next pulse
                continue;
            }
            at(t + jt_status);  // block end or end of file: CLK held, DATA released
            port_.set_clk(true);
            port_.set_data(false);
        }
        // The computer answers the status with a DATA pulse.
        if (wait_data(true, false, frame_ack) != Wait::ok) return;
        if (wait_data(false, false, frame_ack) != Wait::ok) return;
        // Report only now: the console path runs from flash, too slow mid-byte.
        for (unsigned i = 0; i < n; ++i) events_.sent(block_[i], last && i + 1 == n);
        if (last) {
            port_.delay(50);
            port_.set_clk(false);  // end of file: CLK released with DATA released
            port_.delay(jl_eof_clk_delay);
            port_.set_clk(true);   // EOF confirmation pulse; without it the host times out (~1.5 ms) -> ?LOAD ERROR
            port_.delay(jl_eof_clk_len);
            port_.set_clk(false);
            return;
        }
    }
}

void CHD_RAM Device::poll() {
    stage_ = 1;
    if (port_.reset()) {
        stage_ = 2;
        release();
        listening_ = talking_ = selected_ = opening_ = jiffy_ = false;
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
    stage_ = 3;
    attention();
    stage_ = 4;
    if (port_.atn() || port_.reset()) return;  // another command already started
    if (listening_) listen();
    else if (talking_) talk();
    else release();
    stage_ = 5;
}

void CHD_RAM Device::attention() {
    // Every device answers ATN, whatever its address.
    jiffy_ = false;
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
            stage_ = 6;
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
        stage_ = jiffy_ ? 8 : 7;
        const Wait w = jiffy_ ? jiffy_receive(byte, eoi) : receive(byte, eoi, false);
        if (w == Wait::atn) return;
        if (w != Wait::ok) {
            if (w == Wait::timeout) events_.problem("timeout while listening");
            release();
            listening_ = false;
            return;
        }
        events_.received(byte);
        if ((opening_ || channel_ == 15) && length_ < sizeof buffer_) buffer_[length_++] = byte;
        if (jiffy_ && eoi) {
            // Last byte. The computer then pulls CLK and lets it go again
            // before ATN, which looks like the start of another JiffyDOS byte
            // (2026-12-16: "$" arrived as "$", 00, AF). Stay busy until ATN.
            stage_ = 9;
            const std::uint32_t start = port_.micros();
            while (!port_.atn() && !port_.reset()) {
                if (port_.micros() - start < bit_timeout) continue;
                // A misread EOI can leave the host waiting for DATA high.
                // Discard the incomplete command before a later UNLISTEN.
                release();
                listening_ = selected_ = opening_ = false;
                length_ = 0;
                events_.problem("JiffyDOS: no ATN after EOI, discarded transfer");
                break;
            }
            return;
        }
    }
}

void CHD_RAM Device::talk() {
    // Turnaround: the computer releases CLK and holds DATA; we take CLK.
    stage_ = 10;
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
    stage_ = 11;
    if (jiffy_ && channel_ == 1 && !dos_.is_open(1) && dos_.is_file(0)) {
        stage_ = 12;
        jiffy_load();
        if (!port_.atn()) release();
        talking_ = false;
        return;
    }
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
        stage_ = jiffy_ ? 14 : 13;
        w = jiffy_ ? jiffy_send(byte, last) : send(byte, last);
        if (w != Wait::ok) {
            if (w == Wait::timeout) events_.problem("listener did not acknowledge");
            // Not acknowledged, so not delivered: keep it for the next TALK
            // (2026-12-16: JiffyDOS @$ lost the third listing byte).
            held_[channel_] = {true, last, byte};
            if (w != Wait::atn) release();
            return;
        }
        stage_ = 15;
        events_.sent(byte, last);
        if (last) break;
        if (!next(byte, last)) break;
    }
    release();
    talking_ = false;
}

bool CHD_RAM Device::next(unsigned channel, std::uint8_t& byte, bool& last) {
    Held& h = held_[channel];
    if (h.valid) {
        h.valid = false;
        byte = h.byte;
        last = h.last;
        return true;
    }
    return dos_.read(channel, byte, last);
}
}
