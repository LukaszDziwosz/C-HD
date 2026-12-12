#include <cstdio>
#include "boards/pi1541io_rev5.h"
#include "dos/device.h"
#include "pico/stdlib.h"
#include "sd_probe.h"

int main() {
    static_assert(!ultrahd::board::iec_enabled && !ultrahd::board::atn_drive_enabled);
    stdio_init_all();
    for (;;) {
        if (stdio_usb_connected()) {
            std::printf("UltraHD M0 | device %u | IEC disabled | press s to probe microSD\n",
                        static_cast<unsigned>(ultrahd::default_device));
            while (stdio_usb_connected()) {
                if (getchar_timeout_us(100000) == 's')
                    std::puts(probe_sd_idle() ? "SD replied idle" : "No SD idle response");
            }
        }
        sleep_ms(100);
    }
}
