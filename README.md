# UltraHD

UltraHD is a ROM-free IEC hard drive project for the Commodore 64 and 128. The prototype pairs a Waveshare RP2350-PiZero with a Pi1541 HAT. The current build provides an IEC bus monitor over USB serial, a CLK and DATA drive test, and read-only microSD access through FatFs. IEC transport, CMD command handling and image storage are planned.

## Build and test on the host

Use CMake 3.20 or newer, Ninja and a native C++17 compiler. The test exercises primary IEC address decoding for the default device number 12.

```sh
cmake -S . -B build/host -G Ninja
cmake --build build/host
ctest --test-dir build/host --output-on-failure
```

## Build the RP2350 firmware

Install Arm GNU Toolchain with newlib. Set PICO_SDK_PATH to a Pico SDK 2.3.0 checkout with submodules initialized. The SDK can fetch picotool 2.3.0 at configure time. [Pico SDK release](https://github.com/raspberrypi/pico-sdk/releases/tag/2.3.0)

```sh
cmake -S . -B build/pico -G Ninja -DULTRAHD_FIRMWARE=ON
cmake --build build/pico
```

The output is `build/pico/ultrahd.uf2`. For standalone bring-up, disconnect the HAT and IEC cable, hold BOOT while connecting the board's native USB port, and copy the UF2 to the boot volume. Open the USB serial port. Press `l` for line levels, `r` to toggle raw edge timing, `s` to mount the microSD card and list `/` and `/images`, `v` to print a CRC-32 of each file in `/images`, and `h` for help. For the drive test, `c` and `d` pull CLK or DATA low for one second, and `p` times a short pulse through the HAT. ATN is never driven. Bytes decoded from the bus print as they occur. Card access is read-only.

The first hardware milestone covers verified IEC release, microSD file readback, panel I/O and PIO loopback. Device 12 status and directory service follow in M1. The repository excludes local reference material and generated builds. [Header map and bring-up notes](docs/hardware.md)
