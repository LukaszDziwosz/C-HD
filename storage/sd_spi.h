#pragma once

#include <cstdint>

// microSD card in SPI mode on the Waveshare onboard slot (J1).
namespace sd {
enum class Card { none, sd_v1, sd_v2_byte, sdhc };

Card init();  // Card::none if no card answers
Card card();
std::uint64_t capacity_bytes();  // 0 if unknown
bool read(std::uint32_t sector, std::uint8_t* buffer, unsigned count);
const char* name(Card card);
}
