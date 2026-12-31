# OpenRadar carrier wiring

## Current carrier: local KiCad board

`OpenRadar_Preliminary.kicad_sch` and `OpenRadar_Preliminary.kicad_pcb` in this
folder are the current design. This guide was compared with both on 2026-12-31.
The earlier [Cuprio board, revision 206](https://cuprio.dev/app/connect/1550d2ec-e2b2-400b-b631-cfc8e20e1eb7)
is historical; its check results do not apply to these files.

The board is 85 × 60 mm with four M3 mounting holes on 75 × 52 mm centers.

**Do not connect a panel whose HUB75 pin 12 is ground.** J3 pin 12 is wired
straight to the row D buffer output, with no jumper to isolate it. A panel that
grounds pin 12 would short that output and could damage U2.

- Current panel: Abrew verified on 2026-12-31 that pin 12 is row D and not
  ground. Abrew plans to check it again once the ESP32 module arrives.
- Any other panel: with it unpowered and unplugged, check that pin 12 is row D
  and has no continuity to its ground pins.

### Before ordering

The order files are in `fabrication/`: `OpenRadar-v1.6-gerbers.zip` and
`OpenRadar-BOM.csv`. The copper and drill data match the board saved on
2026-12-31. Export them again after any board change.

- Still open: the ESP32 module has not arrived. The sockets fit the Espressif
  DevKitC V4. Measure any other module before ordering the board: its pin rows
  must be 25.4 mm apart, center to center, and its pin labels must match the
  socket table below.
- Decide on the 5 V fuses. The board has none; see the recommendation under Power.
- Rerun KiCad's ERC and DRC after any further change. On 2026-12-31 the DRC had
  no errors or warnings; the ERC had no errors and two warnings on buffer pin
  A7.

## ESP32 sockets

J1 and J2 are 1×19 female sockets on 25.4 mm row centers with 2.54 mm pin pitch.
Seen from the top, J1 (3V3 row) is on the left and J2 (GND row) is on the right.
Pin 1 of both is at the upper board edge. Fit the module on the top side,
components up, with its antenna toward the upper edge and USB toward the lower.

The sockets are made for the Espressif [DevKitC V4](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32/esp32-devkitc/user_guide.html),
which sets their pin order and row spacing. Other 38-pin modules can be narrower.
The [QuartzComponents ESP32S board](https://quartzcomponents.com/collections/all/products/esp32-development-board-wifi-bluetooth)
looks about 23 mm between rows, scaled from shop photos and not certain, so it
may not fit. Measure any module other than the DevKitC V4 before ordering.

| Carrier pin | Function | Carrier pin | Function |
| --- | --- | --- | --- |
| J1.1 | 3V3 | J2.1 | GND |
| J1.5 | GPIO34 INT | J2.2 | GPIO23 R1 |
| J1.7 | GPIO32 B2 | J2.3 | GPIO22 SCL |
| J1.8 | GPIO33 A | J2.6 | GPIO21 SDA |
| J1.9 | GPIO25 B | J2.7 | GND |
| J1.10 | GPIO26 C | J2.8 | GPIO19 G1 |
| J1.11 | GPIO27 CLK | J2.9 | GPIO18 B1 |
| J1.12 | GPIO14 LAT | J2.11 | GPIO17 R2 |
| J1.13 | GPIO12 ENABLE | J2.12 | GPIO16 G2 |
| J1.14 | GND | J2.13 | GPIO4 D |
| J1.15 | GPIO13 OE | J2.15 | GPIO2 BUZZER |
| J1.19 | 5V via JP1 | | |

All other socket positions are unconnected, including GPIO15 (J2.16)
and the six flash pins.

## Connectors

Pin 1 is the first pin listed. There is no J5, J8 or J11.

| Header | Use | Pins in order |
| --- | --- | --- |
| J3 | HUB75 panel data, 2×8 | See the display section |
| J4 | 5 V input, 5.08 mm terminal | 5 V in, GND |
| J6, J7, J10 | Shared I²C bus | 3V3, GND, SDA (GPIO21), SCL (GPIO22) |
| J9 | Buzzer breakout | 5 V, GND, buffered GPIO2 |
| J12 | PCF8574 keypad expander | 3V3, GND, INT (GPIO34), SDA (GPIO21), SCL (GPIO22) |

### Room sensor: AHT20 + BMP280

Connect the module to J7. Check its pin order, and use jumper wires if it differs
from the header. Its pull-ups must go to 3.3 V, not 5 V.
Addresses are `0x38` for the AHT20 and `0x76` or `0x77` for the BMP280.

### PCF8574 keypad expander

J12 is on the left board edge, outside J1. From the top, its pins run 1 to 5
from top to bottom, with function labels on the top side. R5, 10 kΩ, pulls INT
up to 3.3 V; its body is on the underside. GPIO34 is input-only and needs this
external pull-up. Power the expander at 3.3 V. Verify INT is exposed and that
I²C and INT pull-ups do not go to 5 V. Use a PCF8574, not PCF8574A. Strap
A0/A1/A2 low for address `0x20`, reserved for the keypad. The BH1750 (`0x23`),
DS3231 (`0x68`) and room sensor do not conflict, but check the actual bus.
Verify keypad row/column pairs by multimeter, then connect rows to P0/P1
and columns to P2/P3. Module pin order and physical clearance remain untested.

## Display

U1 and U2 are 74HCT245 buffers in DIP-20 packages. On both, pins 1
and 20 go to +5 V, pins 9 and 10 to GND, and pin 11 is open. C1 and C2, 100 nF,
decouple them.

| J3 pin | Signal | J3 pin | Signal |
| --- | --- | --- | --- |
| 1 | R1 | 2 | G1 |
| 3 | B1 | 4 | GND |
| 5 | R2 | 6 | G2 |
| 7 | B2 | 8 | Not connected |
| 9 | Row A | 10 | Row B |
| 11 | Row C | 12 | Row D |
| 13 | CLK through R6 | 14 | LAT |
| 15 | OE | 16 | GND |

- U1 carries B2, rows A to C, CLK, LAT and OE. GPIO12 enables it through R3
  (4.7 kΩ) and Q1, which pull U1 pin 19 low. R1 (10 kΩ) holds pin 19 high and
  R4 (100 kΩ) holds Q1 off until then. R2 (10 kΩ) pulls panel OE high.
- R6 (33 Ω) is in series with CLK, between U1 pin 14 (net `CLK_BUF`) and J3 pin
  13 (net `CLK`), to soften the clock edges. It is on the underside beside U1. A
  0 Ω resistor or a wire link can replace it, but don't leave it out: without
  either, the panel gets no clock.
- U2 carries R1, G1, B1, R2, G2, row D and the buzzer signal. Its pin 19 is
  grounded, so it is always enabled.
- GPIO4 connects through U2 pins 7 and 13 straight to J3 pin 12 (net
  `ROW_D_BUF`). Pin 12 is verified as row D on the current panel.
  See the warning at the top of this guide before using another panel. Verify
  ESP32 startup/reset separately.
- The Waveshare P4 64×32 is specified as 1/16 scan, which needs rows A to D.
  Reference: https://docs.waveshare.com/RGB-Matrix-Px-64x32

## Power

J4 feeds the 5 V rail through Q2 (IRF4905PBF), wired as reverse-polarity
protection. C3 is 470 µF, 16 V, 8 mm diameter; observe its polarity. C4 is
100 nF on 3V3. There is no fuse and no panel power output on this board.

Check Q2 after soldering. Its on-resistance is only guaranteed with a 10 V gate,
and this board gives it 5 V, so it may not switch on fully. With the
board running and Wi-Fi on, so that it draws its normal current, measure the DC
voltage between Q2's middle and right pins (5 V in and 5 V out, seen from the top
with J4 on the left):

- Under 0.2 V: good.
- About 0.6 V or more: Q2 is not switching on and only its body diode conducts.
  The 5 V rail may then be too low for the buffers. Replace Q2 with a P-channel part
  specified for a 4.5 V gate and the same pin order.
- In between: Q2 is only partly on. Treat it as a fail too.

Power the panel directly from a regulated 5 V supply with common ground. Do not
feed it through this board. The input path from J4 through Q2 to C3 is
1.8 mm wide. The 5 V tracks beyond it are narrower: mostly 0.5 mm toward the
buffers and JP1, with 0.2 to 0.3 mm sections, and 0.3 mm to the buzzer. The
track from JP1 to ESP32 VIN is 0.5 mm.

Recommended fusing, not yet decided: split the wiring at the 5 V supply.

- Board lead to J4: slow-blow fuse of about 1 A. This assumes a load of about
  0.6 A, which is an estimate and has not been measured.
- Panel lead: its own fuse of about 5 A, with wire rated for it. The panel is
  listed at 5 V / 4 A.

JP1 links the 5 V rail to ESP32 VIN (J1 pin 19). Remove the link before USB
programming to isolate the ESP32 from the shared 5 V rail. Verify the module's
power path and do not drive unpowered buffers.

## Research and verification checklist

- The SN74HCT245 has a 2 V minimum high-input threshold at 4.5–5.5 V.
  Confirm the ESP32 board's guaranteed output levels and the panel's input
  requirements under the actual load; do not infer them from nominal voltages.
- Verify panel OE polarity and observe the display during reset and power-up.
  Review every combination of panel, buffer and ESP32 power for backfeeding;
  do not assume the buffer has powered-off isolation.
- Verify the input connector and each signal with the panel unpowered. Do not
  use continuity alone to identify a powered logic input. Keep signal return
  paths short and ensure the controller, buffers and panel share ground.
- Waveshare specifies the P4 panel at 5 V / 4 A. Size the supply, connectors,
  wire, fuse and copper for the entire system with margin. Measure voltage at
  the panel and current during realistic loads; a 12 V / 2 A adapter provides
  24 W at its input, less conversion losses.
- The DMA library recommends 1000–2000 µF bulk capacitance at the panel. Check
  capacitor voltage rating, polarity, inrush, supply stability and existing
  capacitance before adding it; it does not replace the 100 nF buffer bypasses.
- First test corners, row walk and individual RGB channels at low brightness.
  If shifted pixels or ghosting occur, investigate clock phase and latch
  blanking after checking wiring and power. Record DMA heap before and after
  allocation, then repeat with Wi-Fi active.

Sources: https://www.ti.com/lit/ds/symlink/sn74hct245.pdf;
https://documentation.espressif.com/esp32_datasheet_en.pdf;
https://github.com/mrcodetastic/ESP32-HUB75-MatrixPanel-DMA

Match every footprint to the purchased component. J9 assumes a 5 V buzzer
breakout with a compatible logic input, not a bare buzzer. Verify its input
current, active level and pin order.

GPIO2 is a boot-strapping pin; check the buzzer load during reset and flashing. GPIO12 also requires the proper low reset state. Review USB and 5 V
power sequencing for backfeeding and unpowered devices.

ERC does not verify real hardware. Power isolation, component ratings, physical
fit and timing with the ESP32 remain unverified. The script comparison found
every net joined by tracks, except GND, which relies on the ground fills. Both
sides of the board have one, joined by 26 vias. Neither fill runs under the
ESP32's antenna.

The board files pass the design checks. Before ordering or powering up, still
check the ESP32 module's pin labels and 25.4 mm row spacing on the real module.
