#include "sd_probe.h"
#include "pico/stdlib.h"
#include <cstdint>

namespace {
// Waveshare RP2350-PiZero schematic, J1 (onboard card).
constexpr unsigned clock_pin = 30, mosi = 31, miso = 40, select_pin = 43;

void output(unsigned pin, bool level) {
    gpio_init(pin);
    gpio_put(pin, level);
    gpio_set_dir(pin, GPIO_OUT);
}

uint8_t transfer(uint8_t value) {
    uint8_t received = 0;
    for (unsigned mask = 0x80; mask; mask >>= 1) {
        gpio_put(mosi, value & mask);
        busy_wait_us_32(3);
        gpio_put(clock_pin, true);
        received = (received << 1) | gpio_get(miso);
        busy_wait_us_32(3);
        gpio_put(clock_pin, false);
    }
    return received;
}
}

bool probe_sd_idle() {
    output(select_pin, true);
    output(clock_pin, false);
    output(mosi, true);
    gpio_init(miso);
    sleep_ms(2);
    for (int i = 0; i < 10; ++i) transfer(0xff);
    gpio_put(select_pin, false);
    constexpr uint8_t go_idle[] = {0x40, 0, 0, 0, 0, 0x95};
    for (auto byte : go_idle) transfer(byte);
    uint8_t response = 0xff;
    for (int i = 0; i < 10 && response == 0xff; ++i) response = transfer(0xff);
    gpio_put(select_pin, true);
    transfer(0xff);
    return response == 0x01;
}
