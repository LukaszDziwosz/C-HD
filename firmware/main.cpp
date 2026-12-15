#include "boards/pi1541io_rev5.h"
#include "console.h"
#include "iec_drive.h"
#include "pico/stdlib.h"

int main() {
    static_assert(!ultrahd::board::atn_drive_enabled);
    iec_drive::init();  // first, so the LS06 inputs never float high
    stdio_init_all();
    if (console::monitor_requested()) run_monitor_mode();
    else run_device_mode();
}
