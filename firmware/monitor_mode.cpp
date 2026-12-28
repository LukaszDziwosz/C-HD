// Monitor mode: read-only bus monitor, CLK/DATA drive tests and SD checks.
#include "capture.h"
#include "console.h"
#include "dos/device.h"
#include "iec_drive.h"
#include "iec_monitor.h"
#include "pico/stdlib.h"
#include "sd_check.h"

namespace {
using iec_drive::Line;
using chd::iec::Byte;
using chd::iec::Lines;
constexpr std::int64_t hold_us = 1000000;

void help() {
    std::puts("C-HD monitor mode | bus monitor + drive test | ATN never driven");
    std::puts("keys: l line levels | r raw edges on/off | m device mode | h help");
    std::puts("capture: x first edges (dump when full) | X last edges (ring) | dump after"
              " 10 s quiet or on the key");
    std::puts("sd: s list card | v verify /images (CRC-32)");
    std::puts("drive: c pull CLK low | d pull DATA low (1 s, press again to release)"
              " | p pulse timing");
    std::puts("L = line asserted (pulled low), H = released");
}

capture::Capture& cap = capture::shared;

const char* name(Line line) { return line == Line::clk ? "CLK" : "DATA"; }

// Pulls a line low until released by a second key press or after hold_us.
struct Hold {
    Line line;
    absolute_time_t until = nil_time;

    void toggle() {
        const bool on = !iec_drive::asserted(line);
        iec_drive::set(line, on);
        until = on ? make_timeout_time_us(hold_us) : nil_time;
        std::printf("%s %s\n", name(line), on ? "driven low for 1 s" : "released");
    }

    void expire() {
        if (iec_drive::asserted(line) && time_reached(until)) {
            iec_drive::set(line, false);
            until = nil_time;
            std::printf("%s released\n", name(line));
        }
    }
};

void pulse_report(Line line) {
    if (iec_drive::asserted(line)) {
        std::printf("%s pulse skipped: release it first\n", name(line));
        return;
    }
    const iec_drive::Timing t = iec_drive::pulse(line);
    if (t.ok)
        std::printf("%s pulse: low after %lu ns, high again after %lu ns\n", name(line),
                    static_cast<unsigned long>(t.assert_ns),
                    static_cast<unsigned long>(t.release_ns));
    else
        std::printf("%s pulse: no response, or the line was already held low\n", name(line));
}
}

void run_monitor_mode() {
    iec_monitor::start();

    chd::iec::Decoder decoder;
    console::Rows row{"DATA"};
    bool connected = false, raw = false;
    Lines last{};
    std::uint32_t last_cycles = 0, last_dropped = 0;
    absolute_time_t quiet_since = get_absolute_time();
    Hold clk{Line::clk}, data{Line::data};

    for (;;) {
        const bool now_connected = stdio_usb_connected();
        if (now_connected && !connected) {
            help();
            console::print_lines("now ", iec_monitor::now());
        }
        connected = now_connected;

        iec_monitor::Change change;
        while (iec_monitor::next(change)) {
            const Lines l = change.lines;
            if (cap.armed) {
                cap.add(change);
                last = l;
                last_cycles = change.cycles;
                continue;
            }
            Byte byte;
            const bool complete = decoder.update(l, byte);
            if (connected) {
                if (raw) {
                    // Microseconds with two decimals, from cycles.
                    const std::uint32_t per_us = iec_monitor::cycles_per_us();
                    const std::uint32_t c = change.cycles - last_cycles;
                    char label[24];
                    std::snprintf(label, sizeof label, "%8lu.%02lu us ",
                                  static_cast<unsigned long>(c / per_us),
                                  static_cast<unsigned long>(c % per_us * 100 / per_us));
                    console::print_lines(label, l);
                }
                if (l.reset != last.reset) {
                    row.flush();
                    std::puts(l.reset ? "RESET asserted" : "RESET released");
                }
                if (complete && byte.under_atn) {
                    row.flush();
                    console::print_command(byte.value);
                } else if (complete) {
                    row.add(byte.value, byte.eoi);
                }
            }
            last = l;
            last_cycles = change.cycles;
            quiet_since = get_absolute_time();
        }

        if (cap.armed && cap.done() && connected) cap.dump();
        clk.expire();
        data.expire();
        if (!connected) {
            iec_drive::set(Line::clk, false);
            iec_drive::set(Line::data, false);
            sleep_ms(10);
            continue;
        }
        if (absolute_time_diff_us(quiet_since, get_absolute_time()) > 50000) row.flush();
        if (const std::uint32_t d = iec_monitor::dropped(); d != last_dropped) {
            std::printf("warning: %lu line changes lost\n",
                        static_cast<unsigned long>(d - last_dropped));
            last_dropped = d;
        }
        switch (getchar_timeout_us(1000)) {
        case 'l': console::print_lines("now ", iec_monitor::now()); break;
        case 'x':
            if (cap.armed) cap.dump();
            else cap.arm(iec_monitor::now(), last_cycles, false);
            break;
        case 'X':
            if (cap.armed) cap.dump();
            else cap.arm(iec_monitor::now(), last_cycles, true);
            break;
        case 'r':
            raw = !raw;
            std::puts(raw ? "raw edges on" : "raw edges off");
            break;
        case 's': sd_check::list(); break;
        case 'v': sd_check::verify(); break;
        case 'h': help(); break;
        case 'c': clk.toggle(); break;
        case 'd': data.toggle(); break;
        case 'p':
            pulse_report(Line::clk);
            pulse_report(Line::data);
            break;
        case 'm': console::switch_mode(false);
        default: break;
        }
    }
}
