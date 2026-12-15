#include <cstdio>
#include "boards/pi1541io_rev5.h"
#include "dos/device.h"
#include "iec/decoder.h"
#include "iec_monitor.h"
#include "pico/stdlib.h"
#include "sd_probe.h"

namespace {
using ultrahd::iec::Byte;
using ultrahd::iec::Lines;

char level(bool asserted) { return asserted ? 'L' : 'H'; }

void print_lines(const char* label, Lines l) {
    std::printf("%s ATN %c  CLK %c  DATA %c  RESET %c\n", label, level(l.atn),
                level(l.clk), level(l.data), level(l.reset));
}

void help() {
    std::printf("UltraHD M0 IEC monitor | device %u | read-only, bus drivers off\n",
                static_cast<unsigned>(ultrahd::default_device));
    std::puts("keys: l line levels | r raw edges on/off | s probe microSD | h help");
    std::puts("L = line asserted (pulled low), H = released");
}

// Collects non-ATN bytes into hex dump rows of 16.
struct DataRow {
    unsigned char bytes[16];
    unsigned count = 0;

    void flush(bool eoi = false) {
        if (count == 0) return;
        std::printf("DATA ");
        for (unsigned i = 0; i < 16; ++i)
            i < count ? std::printf("%02X ", bytes[i]) : std::printf("   ");
        std::printf("|");
        for (unsigned i = 0; i < count; ++i)
            std::putchar(bytes[i] >= 0x20 && bytes[i] < 0x7f ? bytes[i] : '.');
        std::printf(eoi ? "| EOI\n" : "|\n");
        count = 0;
    }

    void add(const Byte& byte) {
        bytes[count++] = byte.value;
        if (byte.eoi || count == 16) flush(byte.eoi);
    }
};
}

int main() {
    static_assert(!ultrahd::board::iec_enabled && !ultrahd::board::atn_drive_enabled);
    stdio_init_all();
    iec_monitor::start();

    ultrahd::iec::Decoder decoder;
    DataRow row;
    bool connected = false, raw = false;
    Lines last{};
    std::uint32_t last_time = 0, last_dropped = 0;
    absolute_time_t quiet_since = get_absolute_time();

    for (;;) {
        const bool now_connected = stdio_usb_connected();
        if (now_connected && !connected) {
            help();
            print_lines("now ", iec_monitor::now());
        }
        connected = now_connected;

        iec_monitor::Change change;
        while (iec_monitor::next(change)) {
            const Lines l = change.lines;
            Byte byte;
            const bool complete = decoder.update(l, byte);
            if (connected) {
                if (raw) {
                    char label[24];
                    std::snprintf(label, sizeof label, "%8lu us ",
                                  static_cast<unsigned long>(change.time_us - last_time));
                    print_lines(label, l);
                }
                if (l.reset != last.reset) {
                    row.flush();
                    std::puts(l.reset ? "RESET asserted" : "RESET released");
                }
                if (complete && byte.under_atn) {
                    row.flush();
                    char name[16];
                    ultrahd::iec::describe_command(byte.value, name, sizeof name);
                    std::printf("ATN  %02X  %s\n", byte.value, name);
                } else if (complete) {
                    row.add(byte);
                }
            }
            last = l;
            last_time = change.time_us;
            quiet_since = get_absolute_time();
        }

        if (!connected) {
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
        case 'l': print_lines("now ", iec_monitor::now()); break;
        case 'r':
            raw = !raw;
            std::puts(raw ? "raw edges on" : "raw edges off");
            break;
        case 's': std::puts(probe_sd_idle() ? "SD replied idle" : "No SD idle response"); break;
        case 'h': help(); break;
        default: break;
        }
    }
}
