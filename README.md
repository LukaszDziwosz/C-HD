# C-HD

C-HD is a ROM-free IEC hard drive project for the Commodore 64 and 128. The prototype pairs a Waveshare RP2350-PiZero with a Pi1541 HAT. The current build provides an IEC bus monitor over USB serial, a CLK and DATA drive test, and read-only microSD access through FatFs. IEC transport, CMD command handling and image storage are planned.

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
cmake -S . -B build/pico -G Ninja -DCHD_FIRMWARE=ON
cmake --build build/pico
```

The output is `build/pico/chd.uf2`.

## Flash and console

The first flash needs the BOOT button: hold BOOT while connecting the board's native USB port, then copy the UF2 to the `RP2350` volume. Every later flash works over USB with the HAT fitted. Close tio, then run:

```sh
tools/flash.sh
```

The script opens the board's serial port at 1200 baud, which reboots it into the bootloader (a Pico SDK reset hook), waits for the `RP2350` volume and copies `build/pico/chd.uf2`. The board restarts by itself. This works as long as the firmware's USB console runs, even with the IEC side stuck. Only a board that's dead on USB needs the BOOT button again.

Don't pull the HAT to reach BOOT: a 74LS06 put back one row off in its socket dies (2026-12-16).

Open the console with logging:

```sh
tools/console.sh            # log: references/console.txt
tools/console.sh jd_test    # log: references/jd_test.txt
```

Quit tio with ctrl-t q. `references/` is not in git, so logs stay local. The port number (`/dev/cu.usbmodem…`) changes with the USB socket; both scripts find it.

### Device mode keys (default after power-up)

C-HD answers as device 12.

| Key | Action |
| --- | --- |
| `i` | next disk image from `/images` |
| `j` | JiffyDOS on/off (off: standard IEC only) |
| `t` | cycle talker timing presets |
| `l` | line levels, and what core 1 is doing (polling, waiting in which engine step, or crashed) |
| `x` / `X` | record the bus while C-HD runs: first edges / last edges. The console pauses and the trace prints after 60 s of quiet |
| `m` | restart in monitor mode |
| `h` | help |

### Monitor mode keys

Monitor mode is read-only: C-HD doesn't answer on the bus.

| Key | Action |
| --- | --- |
| `l` | line levels |
| `r` | raw edge timing on/off |
| `x` / `X` | capture first edges / last edges. Dumps after 10 s of quiet or on the same key |
| `s` | mount the microSD card and list `/` and `/images` |
| `v` | CRC-32 of each file in `/images` |
| `c` / `d` | pull CLK / DATA low for one second (press again to release) |
| `p` | time a short pulse through the HAT on CLK and DATA: about 80 ns to assert and 93 ns to release when healthy; `no response` means a dead driver or GPIO |
| `m` | restart in device mode |
| `h` | help |

ATN is never driven. Bytes decoded from the bus print as they occur. Card access is read-only.

The first hardware milestone covers verified IEC release, microSD file readback, panel I/O and PIO loopback. Device 12 status and directory service follow in M1. The repository excludes local reference material and generated builds. [Header map and bring-up notes](docs/hardware.md) · [Roadmap](docs/roadmap.md)
