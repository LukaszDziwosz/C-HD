#include "sd_check.h"

#include <cstdio>
extern "C" {
#include "ff.h"
}
#include "pico/stdlib.h"
#include "storage/sd_spi.h"

namespace {
FATFS volume;

bool mount() {
    f_unmount("");
    const FRESULT r = f_mount(&volume, "", 1);
    const sd::Card card = sd::card();
    if (card == sd::Card::none) {
        std::puts("SD: no card answered");
        return false;
    }
    std::printf("SD: %s, %llu MB", sd::name(card),
                static_cast<unsigned long long>(sd::capacity_bytes() >> 20));
    if (r != FR_OK) {
        std::printf(", mount failed (FatFs error %d)\n", static_cast<int>(r));
        return false;
    }
    const char* type = volume.fs_type == FS_EXFAT ? "exFAT"
                       : volume.fs_type == FS_FAT32 ? "FAT32"
                       : volume.fs_type == FS_FAT16 ? "FAT16" : "FAT12";
    std::printf(", %s\n", type);
    return true;
}

void list_directory(const char* path) {
    DIR dir;
    if (f_opendir(&dir, path) != FR_OK) {
        std::printf("%s: not found\n", path);
        return;
    }
    std::printf("%s\n", path);
    FILINFO info;
    unsigned count = 0;
    while (f_readdir(&dir, &info) == FR_OK && info.fname[0]) {
        if (info.fattrib & (AM_HID | AM_SYS) || info.fname[0] == '.') continue;  // ._ macOS files
        if (info.fattrib & AM_DIR) std::printf("  %-40s <dir>\n", info.fname);
        else std::printf("  %-40s %10llu\n", info.fname,
                         static_cast<unsigned long long>(info.fsize));
        ++count;
    }
    f_closedir(&dir);
    if (count == 0) std::puts("  (empty)");
}

std::uint32_t crc_table[256];

void build_table() {
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
        crc_table[i] = c;
    }
}
}

namespace sd_check {
void list() {
    if (!mount()) return;
    list_directory("/");
    list_directory("/images");
}

void verify() {
    if (!mount()) return;
    if (!crc_table[1]) build_table();
    DIR dir;
    if (f_opendir(&dir, "/images") != FR_OK) {
        std::puts("/images: not found");
        return;
    }
    static std::uint8_t buffer[4096];
    FILINFO info;
    while (f_readdir(&dir, &info) == FR_OK && info.fname[0]) {
        if (info.fattrib & (AM_DIR | AM_HID | AM_SYS) || info.fname[0] == '.') continue;
        char path[300];
        std::snprintf(path, sizeof path, "/images/%s", info.fname);
        FIL file;
        if (f_open(&file, path, FA_READ) != FR_OK) {
            std::printf("  %-40s open failed\n", info.fname);
            continue;
        }
        const absolute_time_t start = get_absolute_time();
        std::uint32_t crc = ~0u;
        std::uint64_t total = 0;
        UINT got = 0;
        FRESULT r;
        while ((r = f_read(&file, buffer, sizeof buffer, &got)) == FR_OK && got) {
            for (UINT i = 0; i < got; ++i) crc = crc_table[(crc ^ buffer[i]) & 0xff] ^ (crc >> 8);
            total += got;
        }
        f_close(&file);
        const std::int64_t us = absolute_time_diff_us(start, get_absolute_time());
        if (r != FR_OK) {
            std::printf("  %-40s read failed after %llu bytes\n", info.fname,
                        static_cast<unsigned long long>(total));
            continue;
        }
        std::printf("  %-40s %08lx  %llu KB/s\n", info.fname, static_cast<unsigned long>(~crc),
                    static_cast<unsigned long long>(us > 0 ? total * 1000 / us : 0));
    }
    f_closedir(&dir);
}
}
