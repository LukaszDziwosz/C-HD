#pragma once

#include <cstddef>
#include <cstdint>
#include "dos/dos.h"

// Firmware builds define ULTRAHD_IN_RAM: the engine then lives in the SDK's
// .time_critical section, copied to SRAM at boot, so flash cache misses cannot
// stretch protocol timing. Host builds leave it in normal code.
#ifdef ULTRAHD_IN_RAM
#define ULTRAHD_RAM __attribute__((section(".time_critical.ultrahd")))
#else
#define ULTRAHD_RAM
#endif

namespace ultrahd::iec {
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
};

// Standard (non-fast) IEC device. Call poll() continuously.
class Device {
public:
    Device(Port& port, dos::Dos& dos, Events& events, std::uint8_t address)
        : port_(port), dos_(dos), events_(events), address_(address) {}

    void poll();
    void release();  // let go of both lines and forget the current exchange

private:
    enum class Wait { ok, timeout, atn, reset };
    Wait wait_clk(bool asserted, bool under_atn, unsigned timeout_us);
    Wait wait_data(bool asserted, bool under_atn, unsigned timeout_us);
    Wait receive(std::uint8_t& out, bool& eoi, bool under_atn);
    Wait send(std::uint8_t byte, bool eoi);
    void attention();
    void command(std::uint8_t byte);
    void unlisten();
    void listen();
    void talk();
    bool next(std::uint8_t& byte, bool& last);

    Port& port_;
    dos::Dos& dos_;
    Events& events_;
    std::uint8_t address_;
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
