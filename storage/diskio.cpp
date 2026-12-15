// FatFs media access for the onboard microSD card (drive 0, read-only).
extern "C" {
#include "ff.h"
#include "diskio.h"
}
#include "storage/sd_spi.h"

extern "C" {
DSTATUS disk_status(BYTE drive) {
    return drive == 0 && sd::card() != sd::Card::none ? 0 : STA_NOINIT;
}

DSTATUS disk_initialize(BYTE drive) {
    if (drive != 0) return STA_NOINIT;
    return sd::init() != sd::Card::none ? 0 : STA_NOINIT;
}

DRESULT disk_read(BYTE drive, BYTE* buffer, LBA_t sector, UINT count) {
    if (drive != 0 || sd::card() == sd::Card::none) return RES_NOTRDY;
    return sd::read(static_cast<std::uint32_t>(sector), buffer, count) ? RES_OK : RES_ERROR;
}

DRESULT disk_ioctl(BYTE drive, BYTE command, void*) {
    if (drive != 0) return RES_PARERR;
    return command == CTRL_SYNC ? RES_OK : RES_PARERR;
}
}
