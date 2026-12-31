# ESP32 Classic device firmware

The Arduino device build uses the existing scheduler, clock, calendar and bitmap
renderer, with the ESP32 HUB75 DMA library. PlatformIO targets `esp32dev`, Arduino
2.0.17, and espressif32 6.9.0, with pinned direct libraries. Confirm actual flash
size and board identity before uploading.

## Hardware reference

The current carrier is the local KiCad board,
`OpenRadar_Preliminary.kicad_pcb`. Its connections match the pin map in
[Pins.h](Pins.h). The earlier Cuprio board is historical. The schematic has U1's active-low enable controlled through Q1 by GPIO12. U2 is
permanently enabled. J3 pin 15 (panel OE) has a 5 V pull-up and J3 pin 12 connects
straight to buffered GPIO4 (row D). I²C headers J6, J7 and J10 and
keypad header J12 share one 3.3 V bus.
The carrier uses two 19-pin sockets with provisional 25.4 mm row spacing.
The 38-pin mapping preserves all firmware GPIO assignments. Confirm the actual
delivered board's pin labels and measurements before fabrication or power.
See [carrier wiring](../../../pcb/openRadar/WIRING.md).
This verifies the saved board assignment, not the assembled hardware.

The firmware assumes a 64 × 32 conventional two-row, 1/16 scan HUB75 panel and
generic shift registers. Row E is absent. Panel output starts disabled by default.
GPIO12 is set low and GPIO13 high before serial, peripherals and display setup.
The DMA library can drive GPIO13 during initialization while U1 remains disabled;
panel-side OE must remain high via the hardware pull-up. Both DMA buffers are
cleared and brightness initially set to zero before GPIO12 goes high. A failed
initialization leaves GPIO12 low. This cannot guarantee the electrical state
before the ESP32 runs setup or during loss of power. GPIO12 (MTDI) is a boot
strap that selects flash-supply voltage on classic ESP32. Verify it is low at
reset (for the usual 3.3 V flash); never add a pull-up to GPIO12. GPIO2, the
buzzer output, also has a boot-strapping constraint. GPIO15 is unconnected.

## Build and setup

From the firmware directory:

```sh
pio run -e radar_classic
pio run -e native
pio run -e native -t exec
```

After the checks below, flash with `pio run -e radar_classic -t upload` and open
the 115200 baud serial monitor. Connect to WPA2 AP `OpenRadar` using the
device-generated password shown on serial. Open `http://192.168.4.1/` and log in
as `admin` using the same password. The AP remains available if station Wi-Fi is
lost. The local dashboard uses HTTP Digest authentication and a per-boot token
for configuration writes. Use a trusted local network: HTTP does not encrypt
form contents, and NVS is not encrypted in this build.

- Set Wi-Fi SSID/password, UTC offset (minutes), local message, brightness and
  night hours. Saving settings restarts the device. Blank password retains the
  existing password; clearing SSID clears it. A clean flash generates a new
  device password. No credentials or API keys are included in the repository.
- Set the UTC epoch using the separate clock form when offline. The DS3231 is
  read at boot unless its oscillator has stopped, and updated on the first
  SNTP synchronization or manual clock adjustment. It stores UTC.
- AHT20 (address 0x38, temperature and humidity) and BMP280 (0x77 or 0x76,
  pressure) share the I²C bus and are read every five seconds. Each is optional
  and shows as missing when unplugged. Optional BH1750 at address
  0x23 provides light readings; without it, day/night brightness limits apply.
  Brightness settings range from 1–128 (day) and 0–day (night), with a default
  64/8 and an overnight schedule of 22:00–06:00. Before valid time, use night
  brightness. Only enable the physical panel after the checks below.
- The web service and HTTPS requests run on a separate FreeRTOS task. DMA and
  the scheduler continue while the network waits. Network reads update cached
  results. Missing readings display missing data. Weather and quake caches
  expire after 45 minutes, alerts after 15 minutes or their own expiry time.
- Optional feed settings require the location flag, latitude/longitude and
  matching root CA PEM certificates entered through the authenticated form.
  Current temperature uses Open-Meteo. Observed earthquake events use USGS
  within 250 km, magnitude ≥4, last 24 hours; they are reports, not forecasts.
  Both poll every 15 minutes.
- For regional official weather or disaster alerts, configure a trusted HTTPS
  endpoint and its root CA. The endpoint must normalize the relevant official
  feed to the following JSON. It polls every five minutes. The idle response
  is `{"active":false}`. An active alert has a stable identifier (up to 47
  characters), title (up to 79 characters), and UTC expiry in seconds:

```json
{"active":true,"id":"provider-event-id","title":"FLOOD WARNING","expires":1800000000}
```

This normalized endpoint is optional and can be hosted on the user's LAN.
Firmware does not bundle a regional alert service or credentials. Select and
verify the actual official regional source separately. Buzzer is disabled by
default until the module's input polarity is checked; when enabled it produces
one active-high 250 ms pulse for a new unexpired alert during daytime. The
latest sounded ID is held in RAM and may sound again after reboot.

## Hardware bring-up checklist

1. Verify module pins, JP1 power selection, 5 V panel supply/polarity,
   current rating, common ground and bulk/decoupling capacitors. Use a
   current-limited supply and measure 5 V at the panel; do not feed panel
   current through the ESP32 module or USB pin.
2. Verify HUB75 input connector orientation and pin numbering. Confirm the
   physical panel's driver IC, 1/16 scan, and function of pin 12. Do not connect
   a panel whose pin 12 is ground: it would short the row D buffer output.
3. With the panel disconnected, observe GPIO12, GPIO13, buffer disable and
   panel OE at cold boot, software reset and EN reset. Confirm GPIO12 is low
   when sampled by boot logic; buffer U1 is disabled until initialized and
   panel OE is high while U1 is disabled. Verify no ESP32 backfeed.
4. With output enabled and lowest day brightness, test row addressing and RGB
   colors, then record current draw, refresh artifacts, and free DMA/heap.
   Confirm blanking on cold boot, failed initialization and reset. Raise the
   brightness limit only after the electrical and thermal checks.
5. Confirm J6/J7/J10 sensor order: 3V3, GND, SDA, SCL. Use compatible 3.3 V
   pull-ups and modules; do not connect I²C pull-ups to 5 V. Fit the
   AHT20/BMP280 module to J7 after checking its pin order. Verify RTC battery
   and module pull-ups.
6. Confirm J9: 5 V, GND, buffered buzzer signal. Test an active-high buzzer
   before enabling it, including no unwanted boot chirps. Verify the
   GPIO2 strap state with the buzzer fitted.
7. Test DS3231 lost-power and missing-sensor behavior, BH1750 removal, Wi-Fi
   loss/reconnect, certificate rejection, expired alert handling, web form
   values and storage after power-cycle. Test DMA memory and refresh during
   repeated TLS fetches and web access.

## Verification status

ESP32 build passed with PlatformIO espressif32 6.9.0 and the pinned direct libraries. Static RAM: 71,356 of 327,680 bytes (21.8%). Application flash: 1,073,745 of 1,310,720 bytes (81.9%). Dynamic DMA, Wi-Fi and TLS allocations require a hardware measurement. The native simulator and additional night schedule/freshness assertions passed using Clang C++14 with the Visual Studio x64 environment. No hardware was flashed. Physical panel compatibility, startup/reset electrical
behavior, memory margin under simultaneous TLS and DMA, live provider payloads,
web interaction and buzzer remain unverified. This is a supplementary
information display, not an official emergency warning device.

Sources: [Espressif ESP32 datasheet](https://documentation.espressif.com/esp32_datasheet_en.pdf),
[Waveshare RGB panel documentation](https://docs.waveshare.com/RGB-Matrix-Px-64x32),
[HUB75 DMA library](https://github.com/mrcodetastic/ESP32-HUB75-MatrixPanel-DMA),
[Open-Meteo API](https://open-meteo.com/en/docs),
[USGS earthquake API](https://earthquake.usgs.gov/fdsnws/event/1/).
# Four-button keypad

The optional 2 × 2 passive keypad uses a separate PCF8574 I²C expander.
Power the expander at 3.3 V, and connect it to the five-pin header J12. Use address 0x20 by tying A0, A1 and A2 to GND.
Verify the module is a PCF8574 rather than PCF8574A, and confirm its I²C
pull-ups connect to 3.3 V. An LCD backpack may have board-specific wiring.
Do not share the expander or address with an LCD or another device.

Identify keypad rows and columns with a multimeter before connecting it.
Connect the two rows to P0 and P1, and the two columns to P2 and P3.
The row/column intersections map as follows:

| Intersection | Action |
| --- | --- |
| P0 / P2 | Next enabled screen |
| P0 / P3 | Previous enabled screen |
| P1 / P2 | Cycle brightness: 100%, 50%, 25%, 10% |
| P1 / P3 | Toggle alert buzzer mute |

Brightness scales the automatic or night-mode setting. Brightness and mute
reset on restart and do not change saved web settings. Mute stops an active
beep but does not prevent alerts appearing on screen. A disabled buzzer
remains disabled. Simultaneous button presses are ignored.

The firmware probes and writes address 0x20 while running. Ensure that
address is reserved for this keypad expander before powering the board.
The keypad, wiring, response and address conflicts have not been hardware tested.

For interrupt-driven input, connect the PCF8574 INT output to ESP32 GPIO34
with a 10 kΩ pull-up from INT to 3.3 V. GPIO34 has no internal pull-up.
Confirm the expander module exposes INT and that no pull-up connects INT to
5 V. On the carrier, R5 supplies the 10 kΩ pull-up and J12 carries, in
order, 3.3 V, GND, INT (GPIO34), SDA and SCL. The function labels are on the top
side. Verify the physical ESP32 board GPIO34 position
and socket fit before connecting it. The firmware scans while debouncing a press and performs
a recovery scan every five seconds, including when the expander is absent.
