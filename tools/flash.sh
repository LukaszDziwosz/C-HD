#!/bin/sh
# Flashes C-HD over USB with the HAT fitted: no BOOT button needed.
# Opening the board's USB serial port at 1200 baud reboots it into the RP2350
# bootloader (Pico SDK reset hook, on by default), then the UF2 is copied to
# the boot volume. Close tio first: only one program can hold the port.
#
#   tools/flash.sh              flashes build/pico/chd.uf2
#   tools/flash.sh other.uf2    flashes another image
set -e
uf2="${1:-$(dirname "$0")/../build/pico/chd.uf2}"
volume=/Volumes/RP2350

[ -f "$uf2" ] || { echo "no $uf2: build the firmware first"; exit 1; }

if [ ! -d "$volume" ]; then
    port=$(ls /dev/cu.usbmodem* 2>/dev/null | head -n 1)
    [ -n "$port" ] || { echo "no /dev/cu.usbmodem* port: is the board connected?"; exit 1; }
    echo "rebooting $port into the bootloader"
    stty -f "$port" 1200 2>/dev/null || true
    i=0
    while [ ! -d "$volume" ]; do
        sleep 0.2
        i=$((i + 1))
        if [ "$i" -ge 50 ]; then
            echo "no $volume after 10 s. Is tio still open? If the board is dead on USB,"
            echo "hold BOOT while connecting it, then run this again."
            exit 1
        fi
    done
    sleep 0.5  # let Finder finish mounting it
fi

cp "$uf2" "$volume/"
echo "flashed $uf2: the board restarts by itself"
