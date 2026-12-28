# Third-party materials

The firmware builds against Raspberry Pi Pico SDK 2.3.0 and its pinned TinyUSB submodule. The build obtains picotool 2.3.0 through the SDK. Their source trees carry component-specific licence notices. [Pico SDK](https://github.com/raspberrypi/pico-sdk/tree/2.3.0) · [picotool](https://github.com/raspberrypi/picotool/tree/2.3.0)

FatFs R0.16 by ChaN is vendored in `third_party/fatfs` (ff.c, ff.h, ffconf.h, diskio.h, ffunicode.c) under its 1-clause BSD-style licence, kept in `third_party/fatfs/LICENSE.txt`. Downloaded 2026-12-15 from elm-chan.org, `ff16.zip` SHA-256 99f7dc1f7e095356e4a9e3dbe29959090d8b948afe2bbc5441e52fdf4b85449e. Only `ffconf.h` is changed: read-only, long file names, exFAT, code page 437, no RTC. [FatFs](https://elm-chan.org/fsw/ff/)

The hardware notes reference hackup's Pi1541io Rev. 5 design (CC BY-SA 4.0) and the supplied Waveshare RP2350-PiZero schematic and header diagram. [Pi1541io design and licence](https://github.com/hackup/Pi1541io/tree/8b1f812) · [Waveshare board documentation](https://www.waveshare.com/wiki/RP2350-PiZero)

C-HD itself is licensed under the MIT License; see [LICENSE](LICENSE).
