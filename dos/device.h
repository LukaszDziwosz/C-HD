#pragma once

#include <cstdint>

namespace ultrahd {
constexpr std::uint8_t default_device = 12;
enum class Address { listen, talk, other };
Address decode_address(std::uint8_t command, std::uint8_t device = default_device);
}
