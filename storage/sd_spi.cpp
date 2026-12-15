#include "storage/sd_spi.h"

#include <initializer_list>
#include "hardware/spi.h"
#include "pico/stdlib.h"

namespace {
// Waveshare RP2350-PiZero schematic, J1. These pins are SPI1's SCK, TX and RX.
constexpr unsigned clock_pin = 30, mosi = 31, miso = 40, select_pin = 43;
spi_inst_t* const port = spi1;
constexpr unsigned slow_hz = 400000, fast_hz = 12500000;

sd::Card kind = sd::Card::none;
std::uint64_t capacity = 0;

std::uint8_t xfer(std::uint8_t out) {
    std::uint8_t in;
    spi_write_read_blocking(port, &out, &in, 1);
    return in;
}

void deselect() {
    gpio_put(select_pin, true);
    xfer(0xff);  // release DO
}

// Waits for the card to stop signalling busy (DO held low).
bool ready(unsigned timeout_ms) {
    const absolute_time_t until = make_timeout_time_ms(timeout_ms);
    while (xfer(0xff) != 0xff)
        if (time_reached(until)) return false;
    return true;
}

bool select() {
    gpio_put(select_pin, false);
    xfer(0xff);
    if (ready(500)) return true;
    deselect();
    return false;
}

// Sends a command and returns R1. The card stays selected.
std::uint8_t command(std::uint8_t index, std::uint32_t arg) {
    if (index & 0x80) {  // ACMD: prefix with CMD55
        index &= 0x7f;
        const std::uint8_t r = command(55, 0);
        if (r > 1) return r;
    }
    deselect();
    if (!select()) return 0xff;
    const std::uint8_t crc = index == 0 ? 0x95 : index == 8 ? 0x87 : 0x01;
    const std::uint8_t frame[] = {static_cast<std::uint8_t>(0x40 | index),
                                  static_cast<std::uint8_t>(arg >> 24),
                                  static_cast<std::uint8_t>(arg >> 16),
                                  static_cast<std::uint8_t>(arg >> 8),
                                  static_cast<std::uint8_t>(arg), crc};
    spi_write_blocking(port, frame, sizeof frame);
    if (index == 12) xfer(0xff);  // stuff byte
    std::uint8_t r = 0xff;
    for (int i = 0; i < 10 && (r & 0x80); ++i) r = xfer(0xff);
    return r;
}

bool receive(std::uint8_t* buffer, unsigned length) {
    const absolute_time_t until = make_timeout_time_ms(200);
    std::uint8_t token;
    while ((token = xfer(0xff)) == 0xff)
        if (time_reached(until)) return false;
    if (token != 0xfe) return false;
    spi_read_blocking(port, 0xff, buffer, length);
    xfer(0xff);  // CRC, unchecked
    xfer(0xff);
    return true;
}

std::uint64_t read_capacity() {
    std::uint8_t csd[16];
    const bool ok = command(9, 0) == 0 && receive(csd, sizeof csd);
    deselect();
    if (!ok) return 0;
    if ((csd[0] >> 6) == 1) {  // CSD version 2
        const std::uint32_t c_size = (csd[7] & 0x3f) << 16 | csd[8] << 8 | csd[9];
        return (static_cast<std::uint64_t>(c_size) + 1) * 512 * 1024;
    }
    const unsigned read_bl_len = csd[5] & 0x0f;
    const unsigned c_size = (csd[6] & 0x03) << 10 | csd[7] << 2 | csd[8] >> 6;
    const unsigned mult = (csd[9] & 0x03) << 1 | csd[10] >> 7;
    return static_cast<std::uint64_t>(c_size + 1) << (mult + 2 + read_bl_len);
}
}

namespace sd {
Card init() {
    kind = Card::none;
    capacity = 0;
    spi_init(port, slow_hz);
    for (unsigned pin : {clock_pin, mosi, miso}) gpio_set_function(pin, GPIO_FUNC_SPI);
    gpio_pull_up(miso);
    gpio_init(select_pin);
    gpio_put(select_pin, true);
    gpio_set_dir(select_pin, GPIO_OUT);
    sleep_ms(2);
    for (int i = 0; i < 10; ++i) xfer(0xff);  // 80 clocks with CS high

    Card found = Card::none;
    std::uint8_t r = 0xff;
    for (int i = 0; i < 10 && r != 1; ++i) r = command(0, 0);
    if (r == 1) {
        const absolute_time_t until = make_timeout_time_ms(1000);
        if (command(8, 0x1aa) == 1) {
            std::uint8_t r7[4];
            for (auto& b : r7) b = xfer(0xff);
            if (r7[2] == 0x01 && r7[3] == 0xaa) {
                while (command(0x80 | 41, 1u << 30) != 0)
                    if (time_reached(until)) break;
                if (!time_reached(until) && command(58, 0) == 0) {
                    std::uint8_t ocr[4];
                    for (auto& b : ocr) b = xfer(0xff);
                    found = (ocr[0] & 0x40) ? Card::sdhc : Card::sd_v2_byte;
                }
            }
        } else {
            while (command(0x80 | 41, 0) > 1)
                if (time_reached(until)) break;
            if (!time_reached(until)) found = Card::sd_v1;
        }
        if (found != Card::none && found != Card::sdhc && command(16, 512) != 0)
            found = Card::none;
    }
    deselect();
    if (found == Card::none) return found;

    spi_set_baudrate(port, fast_hz);
    kind = found;
    capacity = read_capacity();
    return kind;
}

Card card() { return kind; }

std::uint64_t capacity_bytes() { return capacity; }

bool read(std::uint32_t sector, std::uint8_t* buffer, unsigned count) {
    if (kind == Card::none) return false;
    for (unsigned i = 0; i < count; ++i, buffer += 512) {
        const std::uint32_t lba = sector + i;
        const std::uint32_t address = kind == Card::sdhc ? lba : lba * 512;
        const bool ok = command(17, address) == 0 && receive(buffer, 512);
        deselect();
        if (!ok) return false;
    }
    return true;
}

const char* name(Card card) {
    switch (card) {
    case Card::sd_v1: return "SD v1";
    case Card::sd_v2_byte: return "SD v2";
    case Card::sdhc: return "SDHC/SDXC";
    default: return "none";
    }
}
}
