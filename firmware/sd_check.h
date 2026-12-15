#pragma once

// USB console checks for the microSD card. Both mount the card first.
namespace sd_check {
void list();    // card type and size, files in / and /images
void verify();  // CRC-32 of every file in /images (compare with macOS crc32)
}
