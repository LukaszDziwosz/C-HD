// Runs the IEC device engine against a simulated C64 on another thread. The
// C64 side follows the KERNAL's serial routines with real microsecond timing.
// Manual tool, not part of ctest: macOS sometimes pauses a spinning thread for
// longer than the protocol's 200 us EOI window, so a run can fail spuriously
// (seen 2026-12-15 as "bit stalled"). Most runs pass; repeat a failing run.
#include "iec/device.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace chd;

namespace {
using Clock = std::chrono::steady_clock;
const Clock::time_point epoch = Clock::now();
std::uint32_t now_us() {
    return static_cast<std::uint32_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - epoch).count());
}
void spin(unsigned us) {
    const std::uint32_t start = now_us();
    while (now_us() - start < us) {}
}

struct Bus {
    std::atomic<bool> atn{false}, c64_clk{false}, c64_data{false};
    std::atomic<bool> dev_clk{false}, dev_data{false};
    bool clk() const { return c64_clk || dev_clk; }
    bool data() const { return c64_data || dev_data; }
};

struct SimPort : iec::Port {
    Bus& bus;
    explicit SimPort(Bus& b) : bus(b) {}
    bool atn() override { return bus.atn; }
    bool clk() override { return bus.clk(); }
    bool data() override { return bus.data(); }
    bool reset() override { return false; }
    void set_clk(bool a) override { bus.dev_clk = a; }
    void set_data(bool a) override { bus.dev_data = a; }
    std::uint32_t micros() override { return now_us(); }
    void delay(unsigned us) override { spin(us); }
};

// The computer's side of the bus.
struct C64 {
    Bus& bus;
    std::string error;
    bool probe_jiffy = false;

    bool wait(std::atomic<bool>&, bool) = delete;
    template <typename F>
    bool until(F condition, unsigned timeout_us) {
        const std::uint32_t start = now_us();
        while (!condition())
            if (now_us() - start > timeout_us) return false;
        return true;
    }

    // Talker: one byte. Listener holds DATA on entry.
    bool send(std::uint8_t byte, bool eoi) {
        // KERNAL ISOUR: with nobody holding DATA, no device is listening.
        if (!bus.data()) return fail("DEVICE NOT PRESENT");
        bus.c64_clk = false;  // ready to send
        if (!until([&] { return !bus.data(); }, 50000)) return fail("listener never ready");
        if (eoi) {
            if (!until([&] { return bus.data(); }, 1000)) return fail("no EOI acknowledge");
            if (!until([&] { return !bus.data(); }, 1000)) return fail("EOI pulse stuck");
        }
        bus.c64_clk = true;
        for (unsigned bit = 0; bit < 8; ++bit) {
            if (probe_jiffy && bus.atn && bit == 7) {
                // A JiffyDOS host gives the drive time to answer before bit 7.
                // With standard IEC selected the drive must stay silent.
                const auto start = now_us();
                while (now_us() - start < 460)
                    if (bus.dev_data) return fail("unexpected JiffyDOS response");
            }
            bus.c64_data = !((byte >> bit) & 1);
            spin(40);
            bus.c64_clk = false;
            spin(40);
            bus.c64_clk = true;
            bus.c64_data = false;
        }
        if (!until([&] { return bus.data(); }, 1000)) return fail("no frame acknowledge");
        spin(100);
        return true;
    }

    bool attention(std::initializer_list<std::uint8_t> bytes) {
        // KERNAL order: ATN first, CLK a few microseconds later, then 1 ms
        // before checking that a device holds DATA.
        bus.c64_data = false;
        bus.atn = true;
        spin(10);
        bus.c64_clk = true;
        spin(1000);
        if (!bus.data()) return fail("DEVICE NOT PRESENT");
        for (std::uint8_t b : bytes)
            if (!send(b, false)) return false;
        return true;
    }

    void end_attention() {
        spin(20);
        bus.atn = false;
        spin(20);
    }

    // After TALK + secondary: hand the bus to the device. The KERNAL waits for
    // the device to take CLK with no time limit, so not taking it hangs the
    // computer; 50 ms here stands in for "forever".
    bool turnaround() {
        bus.c64_data = true;
        bus.c64_clk = false;
        bus.atn = false;
        return until([&] { return bus.clk(); }, 50000) ||
               fail("device did not take CLK: the C64 would hang");
    }

    // Listener: one byte. As in the KERNAL, a talker that stays silent through
    // the EOI acknowledge is a read timeout (ST bit 1), which LOAD reports as
    // FILE NOT FOUND.
    bool read_timeout = false;
    bool receive(std::uint8_t& out, bool& eoi) {
        eoi = false;
        read_timeout = false;
        if (!until([&] { return !bus.clk(); }, 50000)) return fail("talker never ready");
        bus.c64_data = false;
        if (!until([&] { return bus.clk(); }, 200)) {
            eoi = true;
            bus.c64_data = true;
            spin(60);
            bus.c64_data = false;
            if (!until([&] { return bus.clk(); }, 256)) {
                read_timeout = true;
                return false;
            }
        }
        std::uint8_t value = 0;
        for (unsigned bit = 0; bit < 8; ++bit) {
            if (!until([&] { return !bus.clk(); }, 5000)) return fail("bit stalled");
            if (!bus.data()) value |= static_cast<std::uint8_t>(1u << bit);
            if (!until([&] { return bus.clk(); }, 5000)) return fail("bit stalled");
        }
        bus.c64_data = true;
        out = value;
        return true;
    }

    // OPEN channel,12,channel,"name" then CLOSE-free use as LOAD does.
    bool open(std::uint8_t channel, const char* name) {
        if (!attention({0x2c, static_cast<std::uint8_t>(0xf0 | channel)})) return false;
        end_attention();
        const std::size_t n = std::strlen(name);
        for (std::size_t i = 0; i < n; ++i)
            if (!send(static_cast<std::uint8_t>(name[i]), i + 1 == n)) return false;
        if (!attention({0x3f})) return false;
        end_attention();
        release();
        return true;
    }

    bool talk(std::uint8_t channel, std::vector<std::uint8_t>& out, bool expect_data = true) {
        out.clear();
        if (!attention({0x4c, static_cast<std::uint8_t>(0x60 | channel)})) return false;
        if (!turnaround()) {
            release();
            return false;
        }
        for (;;) {
            std::uint8_t b;
            bool eoi;
            if (!receive(b, eoi)) {
                // A missing file: the device took CLK, then sent nothing.
                if (!(read_timeout && out.empty() && !expect_data))
                    return fail("read timeout");
                break;
            }
            out.push_back(b);
            if (eoi) break;
        }
        if (!attention({0x5f})) return false;
        end_attention();
        release();
        return true;
    }

    void release() {
        bus.c64_clk = false;
        bus.c64_data = false;
    }

    bool fail(const char* what) {
        if (error.empty()) {
            error = what;
            error += " [ATN " + std::string(bus.atn ? "L" : "H") + " CLK c64 " +
                     (bus.c64_clk ? "L" : "H") + " dev " + (bus.dev_clk ? "L" : "H") +
                     " DATA c64 " + (bus.c64_data ? "L" : "H") + " dev " +
                     (bus.dev_data ? "L" : "H") + "]";
        }
        return false;
    }
};

struct Memory : fs::Source {
    std::vector<std::uint8_t> bytes;
    bool read(std::uint64_t offset, std::uint8_t* out, std::size_t size) override {
        if (offset + size > bytes.size()) return false;
        std::memcpy(out, bytes.data() + offset, size);
        return true;
    }
};

int failures = 0;
void check(bool ok, const char* what, const C64& c64) {
    if (!ok) {
        std::printf("FAIL: %s%s%s\n", what, c64.error.empty() ? "" : ": ", c64.error.c_str());
        ++failures;
    }
}
}

int main() {
    // A D64 with one PRG of 300 bytes over two sectors.
    const fs::Geometry g{fs::Format::d64, 35};
    Memory disk;
    disk.bytes.assign(174848, 0);
    auto sector = [&](unsigned t, unsigned s) { return disk.bytes.data() + g.offset(t, s); };
    std::uint8_t* bam = sector(18, 0);
    bam[0] = 18;
    bam[1] = 1;
    std::memset(bam + 0x90, 0xa0, 16);
    std::memcpy(bam + 0x90, "SIMDISK", 7);
    std::memcpy(bam + 0xa2, "01\xa0" "2A", 5);
    std::uint8_t* dir = sector(18, 1);
    dir[1] = 0xff;
    dir[2] = 0x82;
    dir[3] = 17;
    dir[4] = 0;
    std::memset(dir + 5, 0xa0, 16);
    std::memcpy(dir + 5, "GAME", 4);
    dir[30] = 2;
    std::uint8_t* a = sector(17, 0);
    a[0] = 17;
    a[1] = 10;
    for (int i = 2; i < 256; ++i) a[i] = static_cast<std::uint8_t>(i);
    std::uint8_t* b = sector(17, 10);
    b[1] = 47;  // 46 bytes: 254 + 46 = 300
    for (int i = 2; i <= 47; ++i) b[i] = 0x55;

    fs::Image image(disk, g);
    dos::Dos dos;
    dos.attach(&image);
    Bus bus;
    SimPort port(bus);
    struct Reporter : iec::Events {
        bool detected = false;
        void host(bool) override { detected = true; }
    } quiet;
    iec::Device device(port, dos, quiet, 12);
    std::atomic<bool> stop{false};
    std::thread drive([&] {
        while (!stop) device.poll();
    });

    C64 c64{bus, {}};
    std::vector<std::uint8_t> got;

    check(c64.talk(15, got) &&
              std::string(got.begin(), got.end()) == "73,C-HD DOS V0.1,00,00\r",
          "status after power-up", c64);

    c64.probe_jiffy = true;
    check(c64.open(0, "$"), "OPEN \"$\"", c64);
    check(c64.talk(0, got) && got.size() > 40 && got[0] == 0x01 && got[1] == 0x04 &&
              got[got.size() - 1] == 0 && got[got.size() - 2] == 0,
          "directory transfer", c64);
    const std::string listing(got.begin(), got.end());
    check(listing.find("\"GAME\"") != std::string::npos, "directory lists GAME", c64);

    check(c64.open(0, "GAME"), "OPEN \"GAME\"", c64);
    check(c64.talk(0, got) && got.size() == 300 && got[0] == 2 && got[299] == 0x55,
          "file transfer, 300 bytes", c64);

    check(c64.open(0, "NOPE"), "OPEN \"NOPE\"", c64);
    check(c64.talk(0, got, false) && got.empty(), "missing file: device takes CLK, then sends nothing", c64);
    check(c64.talk(15, got) &&
              std::string(got.begin(), got.end()) == "62,FILE NOT FOUND,00,00\r",
          "status 62", c64);

    // Another device's turn: we answer ATN and take LISTEN 8, then step back
    // as the 1541 does, so with device 8 absent the secondary finds nobody.
    check(!c64.attention({0x28, 0x60}) && c64.error.rfind("DEVICE NOT PRESENT", 0) == 0,
          "LISTEN 8 alone on the bus: DEVICE NOT PRESENT", c64);
    c64.error.clear();
    check(!bus.dev_data && !bus.dev_clk, "device 12 releases the bus for device 8", c64);
    c64.end_attention();
    c64.release();
    // The same for TALK to an absent device (MCOPY's RAMDOS check, TALK 4).
    check(!c64.attention({0x44, 0x6f}) && c64.error.rfind("DEVICE NOT PRESENT", 0) == 0,
          "TALK 4: DEVICE NOT PRESENT, not a hang", c64);
    c64.error.clear();
    c64.end_attention();
    c64.release();
    check(c64.attention({0x3f}), "UNLISTEN", c64);
    c64.end_attention();
    c64.release();

    stop = true;
    bus.atn = false;
    drive.join();
    check(!quiet.detected, "standard mode bypasses JiffyDOS detection", c64);
    if (failures == 0) std::puts("iec device tests passed");
    return failures ? 1 : 0;
}
