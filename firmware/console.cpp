#include "console.h"

#include "hardware/watchdog.h"
#include "pico/stdlib.h"

namespace console {
namespace {
// Survives a watchdog reboot, not a power cycle: power-up starts in device mode.
constexpr std::uint32_t monitor_magic = 0x4d4f4e31;  // "MON1"
}

void print_command(std::uint8_t byte) {
    char name[16];
    ultrahd::iec::describe_command(byte, name, sizeof name);
    std::printf("ATN  %02X  %s\n", byte, name);
}

void Rows::add(unsigned char byte, bool eoi) {
    ++total;
    if (rows >= limit) return;
    bytes[count++] = byte;
    if (eoi || count == 16) flush(eoi);
}

void Rows::flush(bool eoi) {
    if (count == 0) return;
    std::printf("%s ", label);
    for (unsigned i = 0; i < 16; ++i)
        i < count ? std::printf("%02X ", bytes[i]) : std::printf("   ");
    std::printf("|");
    for (unsigned i = 0; i < count; ++i)
        std::putchar(bytes[i] >= 0x20 && bytes[i] < 0x7f ? bytes[i] : '.');
    std::printf(eoi ? "| EOI\n" : "|\n");
    count = 0;
    ++rows;
}

void Rows::summary() {
    flush();
    if (rows >= limit) std::printf("%s ... %u bytes in total\n", label, total);
    rows = total = 0;
}

void switch_mode(bool monitor) {
    std::printf("restarting in %s mode\n", monitor ? "monitor" : "device");
    sleep_ms(100);
    watchdog_hw->scratch[0] = monitor ? monitor_magic : 0;
    watchdog_reboot(0, 0, 0);
    for (;;) {}
}

bool monitor_requested() { return watchdog_hw->scratch[0] == monitor_magic; }
}
