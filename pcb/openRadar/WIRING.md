# OpenRadar carrier wiring

## Current Cuprio carrier — revision 206

The [Cuprio board](https://cuprio.dev/app/connect/1550d2ec-e2b2-400b-b631-cfc8e20e1eb7)
is the current carrier design. The local preliminary KiCad files and historical
notes below are a separate older design and must not be used for manufacturing.

J1 and J2 are now 1×19 female sockets on 25.4 mm row centers with 2.54 mm
pin pitch. The pin mapping follows the [DevKitC V4 reference](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32/esp32-devkitc/user_guide.html)
and the [QuartzComponents DVB-QC0404 product photograph](https://quartzcomponents.com/collections/all/products/esp32-development-board-wifi-bluetooth).
With the USB connector at the upper carrier edge, J1 is on the right and
J2 is on the left, and pin 1 of each is nearest the antenna. Row spacing
is inferred from the photo. The seller provides no dimensioned drawing and
describes Micro USB, so verify the actual delivered board before order or power.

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
| J1.19 | 5V via JP1 | J2.16 | GPIO15 DHT |

All other socket positions are unconnected, including the six flash pins.

### Optional separate PCF8574 keypad expander

Use any free four-pin I²C header J6/J7/J10/J11 (pin 1 3V3, pin 2 GND,
pin 3 SDA/GPIO21, pin 4 SCL/GPIO22). Connect expander INT to J12 pin 3.
J12 is on the left board edge, outside J2's footprint. Looking from the top
with ESP32 USB toward the upper edge, its pins run top-to-bottom 3, 2, 1.
The top has pin numbers and the underside has function labels.

| J12 pin | Signal |
| --- | --- |
| 1 | 3.3 V |
| 2 | GND |
| 3 | INT / GPIO34 (J1.5 on the 38-pin map) |

R5, 10 kΩ, connects INT to 3.3 V. Its body is mounted on the underside.
GPIO34 is input-only and needs an external pull-up. Power the expander at
3.3 V. Verify INT is exposed and that I²C and INT pull-ups do not go to 5 V.
Use a PCF8574, not PCF8574A. Strap A0/A1/A2 low for address `0x20`, reserved
for the keypad. Firmware's configured BH1750 (`0x23`) and DS3231 (`0x68`)
do not conflict, but check the actual bus for additional devices before use.
Verify keypad row/column pairs by multimeter, then connect rows to P0/P1
and columns to P2/P3. Module pin order and physical clearance remain untested.

### Display and validation

GPIO4 connects through U2 A6/B6 (pins 7/13), JP2 pins 1/2 and HUB75 J3 pin 12
when the JP2 shunt is fitted. J3 pin 8 is isolated. The user reports a successful
UNO R4 row-D test. Verify the physical panel and ESP32 startup/reset separately.
GPIO12 drives Q1 to enable U1 after initialization; R2 pulls panel OE high
while U1 is disabled. U2 remains permanently enabled. Power the panel directly
from a regulated 5 V supply with common ground.

Cuprio revision 206 is fully routed (87/87 connections) with zero errors or
warnings in its checks. JLCPCB and PCBWay checks have no findings. Native KiCad ERC/DRC and exported
netlist review require the matching Cuprio files; the old local project cannot
validate this carrier. Sign-off and manufacturing remain on hold pending the
38-pin board dimensions, actual pin labels and physical checks.

## Historical preliminary KiCad notes

This schematic uses the selected 30-pin ESP32 development-board pinout, with
USB at the bottom of the board diagram. J8 and J9 are 15-pin female sockets.
Confirm the actual board pinout and distance between header rows before layout.

| Function | ESP32 GPIO |
| --- | --- |
| Matrix R1, G1, B1 | 23, 19, 18 |
| Matrix R2, G2, B2 | 17, 16, 32 |
| Matrix row A, B, C | 33, 25, 26 |
| Matrix clock, latch, output enable | 27, 14, 13 |
| Matrix row D | 4, proposed; verify board routing and reset behavior |
| Buzzer breakout signal | 2 through a 5 V buffer |
| Buffer enable | Hardwired low on both ICs. GPIO12 is unused. |
| DHT data | 15, 3.3 V logic |
| I²C SDA, SCL | 21, 22, 3.3 V logic |

## Current schematic and pending PCB revision

The rebuilt schematic connects all confirmed HUB75 signals. J3 pin 12 is
intentionally isolated pending physical verification; buffered GPIO4 row D
is available on U2 pin 13 (`PANEL_D_VERIFY`). J3 pin 8 (E) is also isolated.
The Waveshare P4 64×32 is specified as 1/16 scan, which requires row addresses
A through D. Confirm the physical connector orientation and pin labels before
connecting D and powering the panel. GPIO4 is not a classic ESP32 strapping pin.
The existing PCB still needs to be synchronized with the rebuilt schematic.

Use both SN74HCT245N devices for the 13 display signals: six RGB data lines,
four row addresses, clock, latch and panel output enable. Connect ESP32 signals
to the A sides, panel signals to the B sides, and set DIR high. Each buffer needs
its own 100 nF decoupling capacitor close to its supply pins. On both ICs,
connect pins 1 and 20 to +5 V and pins 9 (A7), 10 and 19 (active-low enable)
to ground. Leave pin 11 (B7 output) open. Both buffers are always enabled.
Drive GPIO13 high as early as possible to blank the panel during setup.
The panel may flash before firmware takes control.

JP1 remains in the schematic and PCB plan as an optional removable
ESP VIN power link. For the initial build, omit the physical jumper and use a
removable wire link between its two connection points. Remove that link before
USB programming to isolate the ESP32 from the shared 5 V rail. Verify the
module's power path and do not drive unpowered buffers.

Reference: https://docs.waveshare.com/RGB-Matrix-Px-64x32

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

F1 is a placeholder: choose its rating and footprint after measuring panel
current. Choose a suitable 5 V supply, connectors, wires and PCB copper. J5
supplies panel power. Observe C3 polarity and place C1 and C2 close to the ICs.

Schematic footprints are provisional. They include 2.54 mm signal headers,
an IDC 2×8 header, a 12.5 mm radial bulk capacitor, 5 mm pitch terminal blocks,
and a 5×20 mm fuse holder. Match every footprint to the purchased component;
the selected terminals and fuse holder have not been checked for panel current.

J7 assumes a 5 V buzzer breakout with a compatible logic input, not a bare
buzzer. Verify its input current, active level and pin order. Verify sensor pin
orders and 3.3 V logic compatibility. GPIO2 and GPIO15 are boot-strapping pins;
check attached loads during reset and flashing. GPIO12 also requires the proper
low reset state. Review USB and 5 V power sequencing for backfeeding and
unpowered devices.

ERC does not verify real hardware. Power isolation, component ratings,
physical fit, timing and panel compatibility remain unverified. The PCB has a
preliminary placement and one partially routed signal. Most connections remain
unrouted; this project is not ready for fabrication or power-up.
