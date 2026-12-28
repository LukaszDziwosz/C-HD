# Prototype hardware

The supplied Waveshare schematic identifies J5 as the 40-pin header and J1 as the onboard microSD socket. Use physical header positions when moving between boards. For example, position 32 is Raspberry Pi BCM12, wiringPi 26, and RP2350 GP9. The supplied Pi 3 diagram uses wiringPi numbering in its outer columns.

## J5 viewed by physical pin number

| Odd pin | Waveshare net | Even pin | Waveshare net |
|---:|---|---:|---|
| 1 | 3V3 | 2 | VBUS |
| 3 | GP2 | 4 | VBUS |
| 5 | GP3 | 6 | GND |
| 7 | GP14 | 8 | GP4 |
| 9 | GND | 10 | GP5 |
| 11 | GP17 | 12 | GP18 |
| 13 | GP27 | 14 | GND |
| 15 | GP22 | 16 | GP23 |
| 17 | 3V3 | 18 | GP24 |
| 19 | GP11 | 20 | GND |
| 21 | GP12 | 22 | GP25 |
| 23 | GP10 | 24 | GP8 |
| 25 | GND | 26 | GP7 |
| 27 | GP0 | 28 | GP1 |
| 29 | GP15 | 30 | GND |
| 31 | GP6 | 32 | GP9 |
| 33 | GP13 | 34 | GND |
| 35 | GP19 | 36 | GP16 |
| 37 | GP26 | 38 | GP20 |
| 39 | GND | 40 | GP21 |

## Pi1541io Rev. 5 candidate routes

Photos of the installed HAT (2026-12-15, `references/pi_hat_front.jpg` and `pi_hat_back.jpg`) show the following. Continuity checks are still needed to confirm each item.

| Item | Observed |
|---|---|
| Board | Pi1541 IO Adapter Rev. 5, batch mark Y127_250202 |
| Driver U2 | GoldStar GD74LS06, date code 9145. Open-collector inverting driver: a high input pulls the bus low, a low input releases it |
| Level shifter | 4-channel module fitted (LV1–LV4 / HV1–HV4) |
| J5–J8 | Bridged to the 7406 side: separate sense and drive pins for RESET, DATA, CLK and ATN |
| J9 | Bridged to the upper pad |
| SRQ | J16 open. Q5, R11, R13 and R14 not fitted, so SRQ is not connected |
| OLED | 128×64 I2C module (pins GND, VCC, SCL, SDA). VCC jumper on 3V3, pin-order jumpers on GND-Vcc. Bus 0/1 selection unclear from the photo: measure it |
| Other | Buzzer, Reset button, SW1–SW5, yellow ACT LED, red power LED, two IEC DIN sockets |

A TTL input left floating reads as high. The RP2350's reset-state pull-down may not hold the GD74LS06 inputs low, which would assert DATA and CLK at power-up. Measure the driver inputs and the bus idle level before connecting a Commodore. [SN74LS06 datasheet](https://www.ti.com/lit/ds/symlink/sn74ls06.pdf)

The upstream schematic title block and PCB silkscreen identify Rev. 5. The table traces connector P1 on that design. Every row awaits confirmation against the installed HAT, including its revision, bridges and component population. The firmware leaves every HAT assignment disabled. [Rev. 5 PCB](https://github.com/hackup/Pi1541io/blob/8b1f812/Pi1541io.kicad_pcb) · [Rev. 5 schematic](https://github.com/hackup/Pi1541io/blob/8b1f812/Pi1541io.sch)

| Function | P1 physical pin → RP2350 | Circuit to check |
|---|---|---|
| ATN, DIN 3 | 18 → GP24 (IN), 3 → GP2 (BD) | J8 selects sense route. Pin 3 also serves OLED SDA. Controller drive disabled. |
| DATA, DIN 5 | 22 → GP25 (IN), 12 → GP18 (BD) | J6 selects level-shifted sense route. U2 input 1 controls the optional inverting driver. |
| CLK, DIN 4 | 37 → GP26 (IN), 11 → GP17 (BD) | J7 selects sense route. U2 input 3 controls the optional inverting driver. |
| SRQ, DIN 1 | 40 → GP21 (IN), 35 → GP19 (BD) | Check J9, J16 and whether Q5 and U2 are populated. |
| RESET, DIN 6 | 38 → GP20 | Confirmed 2026-12-15: the HAT Reset button shows on GP20 (J5 on the 7406 side). Treat RESET as an input. |
| Ground, DIN 2 | P1 ground pins | Confirm continuity with power removed. |
| SW1 through SW5 | 13 → GP27, 15 → GP22, 16 → GP23, 7 → GP14, 29 → GP15 | Each switch connects its signal to GND. SW6 acts directly on RESET. |
| Activity LED D2 | 36 → GP16 | R2 feeds D2. D1 indicates power. |
| Optional OLED | 27/28 → GP0/GP1 or 3/5 → GP2/GP3 | Inspect J10–J15 for bus selection, connector order and supply voltage. |
| Optional sound | 33 → GP13 | Check SW7 and LS1 population. |

BD denotes the upstream shared/driver net. With the optional 7406 fitted, high at its input asserts low on the bus. A shared level-shifted configuration requires a different GPIO release strategy. Leaving MCU pads at reset is the software default. Actual IEC idle voltage and release through the populated circuit require measurement.

## Bench sign-off

Record the silkscreen revision, both sides of the assembly, bridge positions and populated driver parts. With power removed, trace each DIN signal to its sense and drive circuitry. Establish a single power source and check VBUS, 3V3, pull-ups and possible backfeed. With the Commodore disconnected, measure release during startup, reset and loss of RP2350 power. Capture assert/release polarity with a logic analyser before enabling any IEC driver. Verify both SRQ directions before burst work.

## Onboard storage

The schematic maps J1 CLK, CMD, D0 and D3 to GP30, GP31, GP40 and GP43 respectively. D1 and D2 use GP41 and GP42. The USB diagnostic uses slow SPI on those four J1 signals. A successful CMD0 response establishes card communication. FAT32 mount, file write, close and readback on disposable media remain M0 acceptance checks.
