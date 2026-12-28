# C-HD Roadmap

Living roadmap for C-HD (ROM-free CMD HD-compatible IEC storage on Waveshare RP2350-PiZero + Pi1541io Rev. 5 HAT). Updated **2026-12-28**.

Target hosts: **Commodore 64** (JiffyDOS is the primary fast protocol) and **Commodore 128** (JiffyDOS + C128 native Burst Mode).

---

## Current Status (Completed)

- **M0 — Hardware Bring-up & Diagnostics**
  - Verified RP2350-PiZero ↔ Pi1541io Rev. 5 pinout and polarity (`ATN`, `CLK`, `DATA`, `RESET`) in `boards/pi1541io_rev5.h`.
  - Native USB console, 1200-baud UF2 flashing (`tools/flash.sh`), microSD SPI + FatFs read-only mount.
  - 150 MHz cycle-counter IEC bus capture (`x`/`X`) and live protocol decoder.
- **M1 — Standard IEC & Read-Only Images**
  - `.time_critical` RAM-resident IEC engine answering as device 12 with multi-device coexistence (`LISTEN`/`TALK` dropout for other addresses).
  - Read-only D64, D71, D81, and DNP directory (`$`) and file `LOAD` (PRG/SEQ/USR), plus `M-R` memory probe stub.
- **M5a — JiffyDOS Read Path (pulled ahead of M2)**
  - Clean-room JiffyDOS ATN detection, `LISTEN` (commands/filenames), `TALK`, and fast `LOAD` (`$61`) including the EOF `CLK` confirmation pulse.
  - Verified on real C128: `LOAD"MCOPY",12` (18,787 bytes) loads cleanly at ~10 KB/s (~1.9 s transfer).

---

## Upcoming Milestones

### Phase 1 — JiffyDOS Hardening (C64 & C128)
*Goal: make JiffyDOS rock-solid and enabled by default, especially for the C64 side.*

- Verify `@$` directory listing (resolve any remaining stall from `jd_hang6`), `FILE NOT FOUND` path, and repeated `LOAD`s.
- Test on real C64 (PAL, and NTSC if available) as well as C128 in both C128 and C64 modes, with screen on (VIC bad lines) and off.
- Add host unit tests in `tests/iec_device_test.cpp` covering JiffyDOS `LISTEN`, `TALK`, and `LOAD` (including EOF `CLK` pulse).
- Flip `default_jiffy = true` once C64 + C128 smoke tests pass.

### Phase 2 — M2: Writable Basic DOS
*Goal: full read/write file operations on floppy/DNP images.*

- Bounded sector cache (32–64 KiB) and FatFs write/flush path in `storage/` with clean commit boundaries.
- File writes: `SAVE` (PRG/SEQ/USR), `@:` replace, `S:` scratch, `R:` rename, `C:` copy, `V:` validate, `N:` format.
- JiffyDOS `SAVE` (fast `LISTEN` data stream).
- Multi-channel concurrent open/read/write, wildcard semantics, file locks, and accurate CBM/CMD error codes.

### Phase 3 — M3: CMD Native Partitions (DNP)
*Goal: full CMD native filesystem support.*

- Native BAM allocation, free-block accounting, and validate (ported from C-Dir `DiskKit` onto the block cache).
- Subdirectories: `CD` (`CD/`, `CD←`), `MD`, `RD`, path-prefixed opens (`//dir:file`), and subdirectory listings.
- Acceptance: images written by C-HD validate cleanly in C-Dir and VICE `c1541`.

### Phase 4 — M4: CMD HD Storage (DHD, Partitions, REL, Block I/O)
*Goal: genuine CMD HD multi-partition workflow without HDOS or proprietary ROMs.*

- DHD whole-disk images: read-only existing DHD → validated writes → ROM-free DHD creation (plus host CLI tool in `tools/`).
- Partition commands: `$=P` partition directory, `CP` (change partition), `G-P` (get partition info).
- Enable CMD HD `M-R` identification signature (`$FEA0` = `'C'`, `$FEA4` = `"HD"`) once `G-P` and `$=P` are live.
- REL files: record length, `P` positioning, side sectors / super side sectors, sparse growth, and cross-partition copy.
- Direct buffer/block commands: `U1`/`U2`, `B-P`, `B-R`, `B-W`, `B-A`, `B-F`, `B-E`, `#` channels.

### Phase 5 — M5b: C128 Burst Mode (Fast Serial)
*Goal: native C128 fast serial (~250 kHz clocked `SRQ`/`DATA`) for stock C128, C128OS, and CP/M 3.0.*

- **Hardware prerequisite (SRQ):** On the current Pi1541io Rev. 5 HAT, `SRQ` (`DIN 1` → `GP21` IN / `GP19` BD) is unpopulated (`J16` open; `Q5`, `R11`, `R13`, `R14` not fitted — see [hardware.md](hardware.md)). Populate SRQ on the HAT (or wire an open-collector SRQ sense/drive stage / move to a custom carrier PCB) and bench-verify idle release and both directions before enabling.
- **PIO Fast Serial engine:** Implement synchronous `SRQ`-clocked byte send/receive (~4 µs/bit) in RP2350 PIO state machines so CPU jitter cannot corrupt bits.
- **Burst protocol (`U0` commands):**
  - `U0` `$1F` fast load (already observed on the bus from C128 before JiffyDOS fallback).
  - Burst sector read/write/inquire/query/status (`U0` `$00`–`$1E`), `CLK` handshake turnaround, and burst-capable flag in `U0`.
  - Clean coexistence with JiffyDOS and stock KERNAL across C128 native (1 MHz & 2 MHz) and C64 modes.

### Phase 6 — M6: Front Panel, Persistence & Compatibility
*Goal: standalone appliance usability and real-world software verification.*

- Persistent settings in flash (device number, active image/partition, JiffyDOS/Burst options).
- HAT UI: OLED status & image/partition browser, `SW1`–`SW5` buttons, activity LED (`D2`), write-protect toggle, safe eject.
- CMD RTC commands (`T-R`/`T-W`) with optional battery-backed RTC.
- Published compatibility matrix tested on real hardware: CMD Utilities (`MCOPY`, `HD-TOOLS`), GEOS/Wheels, C64 OS, C128OS, CP/M 3.0.

### Phase 7 — M7: Optional Extensions
- Host-side DHD/DNP inspection, creation, and validation utility.
- Optional custom C-HD carrier PCB (native SRQ, RTC, clean power, no 74LS06 socket hazards).
- Optional DVI status/browser screen via the RP2350-PiZero HDMI port.
