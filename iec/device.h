#pragma once

#include <cstddef>
#include <cstdint>
#include "dos/dos.h"

// Firmware builds define CHD_IN_RAM: the engine then lives in the SDK's
// .time_critical section, copied to SRAM at boot, so flash cache misses cannot
// stretch protocol timing. Host builds leave it in normal code.
#ifdef CHD_IN_RAM
#define CHD_RAM __attribute__((section(".time_critical.chd")))
#else
#define CHD_RAM
#endif

namespace chd::iec {
// Bus access. Line reads and writes use "asserted" (pulled low) logic.
class Port {
public:
    virtual ~Port() = default;
    virtual bool atn() = 0;
    virtual bool clk() = 0;
    virtual bool data() = 0;
    virtual bool reset() = 0;
    virtual void set_clk(bool asserted) = 0;
    virtual void set_data(bool asserted) = 0;
    virtual std::uint32_t micros() = 0;
    virtual void delay(unsigned us) = 0;
};

// Optional reporting of what the device saw and did.
class Events {
public:
    virtual ~Events() = default;
    virtual void command(std::uint8_t /*byte*/) {}      // every byte under ATN
    virtual void received(std::uint8_t /*byte*/) {}     // data bytes we listened to
    virtual void sent(std::uint8_t /*byte*/, bool /*eoi*/) {}
    virtual void opened(unsigned /*channel*/, const std::uint8_t* /*name*/, std::size_t /*n*/) {}
    virtual void problem(const char* /*what*/) {}
    virtual void reset() {}
    // The computer's ATN timing changed between JiffyDOS and a standard KERNAL.
    virtual void host(bool /*jiffy*/) {}
};

// Talker timings in microseconds. The C64 KERNAL (ACPTR) waits for each CLK
// edge in a ~15-cycle polling loop, and a VIC bad line can stall it for ~43
// cycles, so each CLK phase must last ~60 us or the computer misses a bit.
// Between bytes the listener holds DATA until ready, so that gap is a margin.
struct Timing {
    const char* name;
    unsigned bit_setup;      // CLK held, DATA set to the bit
    unsigned bit_valid;      // CLK released, the computer samples DATA
    unsigned between_bytes;  // after the frame acknowledgement
};
constexpr Timing timings[] = {
    {"safe (M1)", 70, 70, 100},    // ~1.2 ms/byte, near a 1541
    {"tight", 62, 62, 30},         // just above the bad-line floor
    {"aggressive", 50, 50, 20},    // below it: expect VERIFY errors, screen on
};
constexpr unsigned timing_count = sizeof timings / sizeof timings[0];
constexpr unsigned default_timing = 1;
// Experimental fast TALK can stall during @$ (references/jd_hang6.txt).
constexpr bool default_jiffy = false;

// Standard (non-fast) IEC device. Call poll() continuously.
class Device {
public:
    Device(Port& port, dos::Dos& dos, Events& events, std::uint8_t address)
        : port_(port), dos_(dos), events_(events), address_(address) {}

    void poll();
    void release();  // let go of both lines and forget the current exchange
    // Between transfers only (no ATN, not talking): poll() reads it per byte.
    void set_timing(const Timing& t) { timing_ = t; }
    const Timing& timing() const { return timing_; }
    // JiffyDOS answers on or off (default): off serves JiffyDOS computers with
    // standard IEC. Between transfers only.
    void set_jiffy(bool on) { jiffy_enabled_ = on; }
    bool jiffy() const { return jiffy_enabled_; }
    // Diagnostics: the step poll() is in, and the last line wait
    // (bit 0 DATA else CLK, bit 1 waiting for asserted, bit 2 under ATN).
    std::uint8_t stage() const { return stage_; }
    std::uint8_t waiting() const { return waiting_; }

private:
    enum class Wait { ok, timeout, atn, reset };
    Wait wait_clk(bool asserted, bool under_atn, unsigned timeout_us);
    Wait wait_data(bool asserted, bool under_atn, unsigned timeout_us);
    Wait receive(std::uint8_t& out, bool& eoi, bool under_atn);
    Wait send(std::uint8_t byte, bool eoi);
    // JiffyDOS (see references/jiffydos_protocol.md, measured on the bus).
    Wait jiffy_window(std::uint8_t seven_bits);
    Wait jiffy_receive(std::uint8_t& out, bool& eoi);
    Wait jiffy_send(std::uint8_t byte, bool eoi);
    void jiffy_load();
    void at(std::uint32_t when);
    void put(bool clk_one, bool data_one);
    void attention();
    void command(std::uint8_t byte);
    void unlisten();
    void listen();
    void talk();
    bool next(std::uint8_t& byte, bool& last) { return next(channel_, byte, last); }
    bool next(unsigned channel, std::uint8_t& byte, bool& last);

    Port& port_;
    dos::Dos& dos_;
    Events& events_;
    std::uint8_t address_;
    Timing timing_ = timings[default_timing];
    bool jiffy_enabled_ = default_jiffy;
    bool jiffy_ = false;     // this ATN sequence addressed us with JiffyDOS detection
    int host_jiffy_ = -1;    // last host kind reported: -1 none yet, 0 standard, 1 JiffyDOS
    std::uint8_t block_[254];  // LOAD mode: one block read ahead, sent from RAM
    volatile std::uint8_t stage_ = 0, waiting_ = 0;
    bool listening_ = false, talking_ = false, selected_ = false, opening_ = false;
    unsigned channel_ = 0;
    std::uint8_t buffer_[64];
    std::size_t length_ = 0;
    // A byte taken from the DOS whose send ATN cut short, per channel. It goes
    // out first on the next TALK (JiffyDOS reads in short TALK bursts).
    struct Held {
        bool valid = false, last = false;
        std::uint8_t byte = 0;
    } held_[16];
};
}
