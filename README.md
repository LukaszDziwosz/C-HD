<p align="center">
  <img src="art/C-HD%20IEC%20Mass%20Storage%20Logo.png" alt="C-HD IEC Mass Storage" width="480">
</p>

# C-HD

**A ROM-free, open-source CMD HD-compatible IEC hard drive for the Commodore 64 and 128**, built on a Waveshare RP2350-PiZero and an off-the-shelf Pi1541 HAT.

C-HD is a **pure native ARM C++17 behavioural emulation** of a CMD hard drive — no 6502/VIA/SCSI chip emulation, no Linux, and **no copyrighted ROMs** required to build, boot, or run.

---

## Why C-HD?

- **100% ROM-free & clean-room:** Boots straight from native RP2350 firmware. No CMD HDOS, Commodore KERNAL, or JiffyDOS drive ROM binaries are ever used or needed.
- **Built for both C64 and C128:** Fast **JiffyDOS** support for the C64 and C128, with **C128 native Burst Mode** (`SRQ`/`DATA` via RP2350 PIO) on the roadmap.
- **Off-the-shelf hardware:** Reuses a Waveshare RP2350-PiZero (onboard microSD, dual Cortex-M33, PIO) paired with an existing Pi1541io Rev. 5 HAT.
- **Built-in 150 MHz IEC logic analyser:** Capture and decode IEC/JiffyDOS bus traffic right from the board over USB serial — no external analyser needed to debug protocol timing.
- **Portable core with host unit tests:** The IEC engine, DOS layer, and filesystem code build and test natively on macOS and Linux without Pico hardware.

---

## What Works Today

- **Device 12 on real hardware** (tested on C128 alongside other IEC drives): status channel, `M-R` probe stub, multi-device coexistence, and reset recovery.
- **Read-only disk images from microSD (`/images`):** D64, D71, D81, and DNP directory (`$`) and file `LOAD` (PRG/SEQ/USR).
- **JiffyDOS fast `LOAD`:** Verified on real hardware — `LOAD"MCOPY",12` (18.8 KB) transfers cleanly at **~10 KB/s** (~1.9 s).
- **Monitor & bus capture mode:** Live IEC byte decoder, 150 MHz edge-timing ring buffer (`x` / `X`), line-level inspection, and HAT driver pulse self-test (`p`).
- **One-command USB flashing:** Reboots into the RP2350 bootloader over 1200-baud USB serial with the HAT fitted (`tools/flash.sh`).

See [docs/roadmap.md](docs/roadmap.md) for the full milestone plan (JiffyDOS hardening & C64 testing, writable DOS, DNP subdirectories, DHD partitions & REL files, C128 Burst Mode, and HAT OLED/button UI).

---

## Hardware

- **MCU board:** Waveshare RP2350-PiZero (RP2350B, 150 MHz, 520 KB SRAM, onboard microSD).
- **IEC interface:** Pi1541 IO Adapter Rev. 5 HAT (`GD74LS06` open-collector driver + 4-channel level shifter).
- **Pinout & electrical notes:** [docs/hardware.md](docs/hardware.md) · `boards/pi1541io_rev5.h`.

> **Hardware warning:** Do not pull the HAT to reach the BOOT button — putting a 74LS06 back one row off in its socket destroys it. Use `tools/flash.sh` over USB instead.

---

## Project Rules & Community Guidelines

C-HD is a community effort — **forks and pull requests are welcome!** To keep the project legally clean, reliable, and genuinely useful on real Commodore hardware, every contribution must follow these rules:

1. **No copyrighted ROMs — ever.**
   Do not commit, link, embed, or depend on copyrighted ROMs, HDOS binaries, JiffyDOS drive ROMs, or disk images containing proprietary software. Protocols and behaviours must be implemented clean-room from bus measurements, hardware specs, and public documentation.
2. **Pure behavioural emulation in native firmware.**
   C-HD implements CMD HD / Commodore DOS behaviour directly in native C/C++ (and RP2350 PIO where needed). We do not emulate 6502/VIA/SCSI hardware or execute uploaded drive ROMs.
3. **AI-assisted contributions must be human-verified on real hardware.**
   Using AI tools to help write code, analyse bus traces, or draft docs is welcome. However, **every single change must be reviewed by a human, verified, and tested on a real Commodore machine.** Unverified AI-generated pull requests and automated commits authored directly by AI agents will be refused.
4. **Pull request checklist:**
   - Host build and unit tests pass (`ctest --test-dir build/host --output-on-failure`).
   - RP2350 firmware builds cleanly (`build/pico/chd.uf2`).
   - Tested on real hardware (state which machine: C64 / C128, PAL / NTSC, stock KERNAL / JiffyDOS).
   - For IEC timing or protocol changes, include a brief before/after bus trace or test result.

---

## Build and Test on the Host

Requires CMake 3.20+, Ninja, and a native C++17 compiler.

```sh
cmake -S . -B build/host -G Ninja
cmake --build build/host
ctest --test-dir build/host --output-on-failure
```

## Build the RP2350 Firmware

Install the Arm GNU Toolchain with newlib and set `PICO_SDK_PATH` to a [Pico SDK 2.3.0](https://github.com/raspberrypi/pico-sdk/releases/tag/2.3.0) checkout with submodules initialised.

```sh
cmake -S . -B build/pico -G Ninja -DCHD_FIRMWARE=ON
cmake --build build/pico
```

Output: `build/pico/chd.uf2`.

## Flash and Console

The very first flash requires holding BOOT while plugging in the board's native USB port and copying `build/pico/chd.uf2` to the `RP2350` volume. Every later flash works over USB with the HAT fitted (close `tio` first):

```sh
tools/flash.sh
```

Open the USB serial console with automatic logging to `references/` (git-ignored):

```sh
tools/console.sh            # log: references/console.txt
tools/console.sh jd_test    # log: references/jd_test.txt
```

Quit `tio` with `ctrl-t q`.

### Device mode keys (default after power-up)

C-HD answers as device 12.

| Key | Action |
| --- | --- |
| `i` | next disk image from `/images` |
| `j` | JiffyDOS on/off (off: standard IEC only) |
| `t` | cycle talker timing presets |
| `l` | line levels and what core 1 is doing (polling, waiting in which engine step, or stalled) |
| `x` / `X` | record the bus while C-HD runs: first edges / last edges (dumps after 60 s of quiet) |
| `m` | restart in monitor mode |
| `h` | help |

### Monitor mode keys

Monitor mode is read-only: C-HD does not drive the bus.

| Key | Action |
| --- | --- |
| `l` | line levels |
| `r` | raw edge timing on/off |
| `x` / `X` | capture first edges / last edges (dumps after 10 s of quiet or on the same key) |
| `s` | mount microSD card and list `/` and `/images` |
| `v` | CRC-32 of each file in `/images` |
| `c` / `d` | pull CLK / DATA low for 1 s (press again to release) |
| `p` | time a short pulse through the HAT on CLK and DATA (~80 ns assert / ~93 ns release when healthy) |
| `m` | restart in device mode |
| `h` | help |

ATN is never driven. Card access is currently read-only.

---

## Documentation

- [Roadmap](docs/roadmap.md) — completed milestones and upcoming phases (JiffyDOS hardening, writable DOS, DNP/DHD/REL, C128 Burst Mode)
- [Hardware & Bring-up Notes](docs/hardware.md) — RP2350-PiZero ↔ Pi1541io Rev. 5 header mapping and electrical verification
- [Third-Party Materials](THIRD_PARTY.md) — Pico SDK, FatFs, and Pi1541io attributions

## License

C-HD is released under the [MIT License](LICENSE). See [THIRD_PARTY.md](THIRD_PARTY.md) for third-party component licenses.
