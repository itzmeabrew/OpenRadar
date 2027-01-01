# OpenRadar architecture

This guide explains how the ESP32 firmware works and why it is built this way. Start with the [Architecture section of the README](../README.md#architecture) for the diagrams, key files and steps for adding a screen.

Everything before [Planned, not built](#planned-not-built) describes the current code. The firmware builds, but it has not been tested on hardware. For setup and hardware checks, see the [device firmware guide](../firmware/src/device/README.md). For the board, see the [wiring guide](../pcb/openRadar/WIRING.md).

## Goals

- Start and show local screens without the internet.
- Stay responsive while Wi-Fi reconnects or a data service is slow.
- Show missing or old data as missing or old. Never invent a value.
- Need no phone app, cloud account or always-on PC.
- Keep the panel dark until the display is ready.

## Builds

[platformio.ini](../firmware/platformio.ini) defines two builds:

| Build | Purpose | Leaves out |
| --- | --- | --- |
| `radar_classic` (default) | Arduino firmware for a classic ESP32 (`esp32dev`) | `src/native` |
| `native` | Simulator and tests on a PC | `src/device` |

Both use C++14. The platform and direct libraries are pinned to fixed versions so that builds are repeatable.

The native tests are assertions in [src/native/main.cpp](../firmware/src/native/main.cpp). They cover the screen catalog, scheduling, timer rollover, missing data, color correction and drawing limits. Run them by starting the program, as the README shows. With an output prefix, the program also writes five BMP previews:

```powershell
# From the firmware folder, after building the native target
mkdir build\previews
.\.pio\build\native\program.exe build/previews/
```

## Startup

`setup()` in [main.cpp](../firmware/src/device/main.cpp) runs in this order:

1. Set the panel and buzzer pins to safe levels, before any library starts.
2. Start serial and print the chip, flash and memory details.
3. Load the saved settings, or use defaults.
4. Turn on the feed, alert and message screens that have been configured, then build the screen schedule.
5. Create the admin password on first start, and print it on serial.
6. Start the panel, but only if the `panel` setting is on.
7. Look for the clock and light sensor, and set the time from the clock if it is valid.
8. Start the network task.

The panel has its own safety gate, `DisplayStartupGate` in [Display.h](../firmware/include/radar/Display.h). The firmware enables the signal buffer only after the driver has started and both frame buffers are clear. If the driver fails, the panel stays dark.

## Tasks and shared data

| Task | Core | Owns |
| --- | --- | --- |
| Arduino main loop | 1 | Panel, I²C bus, sensors, keypad, serial commands, time and buzzer |
| Network task | 0 | Wi-Fi, settings page and online feeds |

Two tasks are enough because only network calls can block for long. The main loop reads the sensors in short steps, so they do not need a task of their own.

The tasks share one small `Shared` structure, protected by one lock. Each side holds the lock only to copy values. It is never held during a network request, sensor read or drawing. The main loop takes a copy on each pass and draws from that copy.

### Saving settings

Saving always restarts the device. This avoids changing Wi-Fi, feeds and panel settings while they are in use. The network task waits for the main loop to blank the panel before it restarts:

```mermaid
sequenceDiagram
    participant B as Browser
    participant N as Network task
    participant F as Flash storage
    participant L as Main loop
    B->>N: POST /settings
    N->>N: Check login, token and values
    N->>F: Save settings
    N-->>B: Saved. Device restarting.
    N->>L: Ask for restart
    L->>L: Silence buzzer and blank panel
    L-->>N: Panel is blank
    N->>N: Restart ESP32
```

If the main loop does not answer within two seconds, the restart is cancelled.

## Drawing

1. The scheduler picks the active screen and calls its `render()` function.
2. The widget draws from cached values and returns the time until its next redraw.
3. `present()` corrects the colors and sends the frame to the panel driver.

**Canvas.** There is one 64×32 canvas with 24-bit color, which uses 6 KiB. Screens share it, so adding a screen does not add another canvas. Older drawing calls that use 16-bit color still work.

**Color correction.** [Color.cpp](../firmware/src/services/Color.cpp) adjusts colors for the panel, with settings for gamma, red, green and blue gain, and dithering. The ESP32 build uses 8 bits per color, with dithering on by default. The panel library's own correction is turned off so that colors are not corrected twice.

**Frame buffers.** The panel driver uses two buffers. A new frame is drawn out of sight and then swapped in, which avoids showing a half-drawn frame. This costs extra memory, which still needs measuring on hardware with Wi-Fi and HTTPS running.

## Screens and rotation

The [screen catalog](../firmware/src/services/ScreenCatalog.cpp) lists 27 screens. Each has a stable name that does not depend on its position.

| Screens | State in the ESP32 firmware |
| --- | --- |
| `clock_sunrise`, `clock_day`, `clock_sunset`, `clock_night`, `calendar`, `sensor`, `focus`, `graphics` | On by default |
| `weather`, `quake` | On when location is turned on |
| `disaster_alert` | On when an alert feed address is set |
| `message` | On when a message is set |
| `event`, `routine`, `world_clock` | Drawing code exists, but there is no setting to turn them on |
| `market`, `portfolio`, `gold_fx`, `crypto`, `cricket`, `football`, `f1`, `creator`, `music`, `flight`, `price_alert`, `next_race` | Off. They have no data source and show "PROVIDER NOT SET" |

Most screens show for 10 seconds. Weather, earthquakes and graphics show for 5. The scheduler skips screens that are off and shows a blank panel if none are on. Its timing still works when the ESP32's millisecond counter wraps around.

## Time

The system clock runs in UTC. It is set from the DS3231 at startup, from internet time servers, or by hand on the settings page. The DS3231 is updated after the first internet sync and after a manual change.

Local time uses the UTC offset from the settings. Daylight saving is not automatic. The `timezone dst us` serial command applies the US dates until the next restart. Until the time is valid, date screens say so instead of showing a made-up date.

## Sensors, keypad and brightness

- **Room sensor:** the AHT20 and BMP280 are read every 5 seconds. A reading that fails shows as missing. Either sensor can be plugged in later.
- **AHT20 driver:** the firmware talks to it directly, because the Adafruit library can wait forever if the sensor is unplugged during a reading.
- **Light sensor:** the BH1750 is read every second. It is only looked for at startup.
- **Keypad:** the interrupt only sets a flag. The main loop then reads and debounces the keys. A check every 5 seconds catches missed presses and reconnection.
- **Brightness:** the defaults are 64 by day and 8 at night, out of 255. Night runs from 22:00 to 06:00. By day, the light sensor moves the level between the two. With no light sensor, the day level is used. With no valid time, the night level is used. The keypad can lower the result to 50, 25 or 10 percent.

## Online data

| Feed | Source | Refresh | Too old after |
| --- | --- | --- | --- |
| Current temperature | Open-Meteo | 15 minutes | 45 minutes |
| Earthquakes within 250 km, magnitude 4 or more, last 24 hours | USGS | 15 minutes | 45 minutes |
| Alerts | An HTTPS address you provide | 5 minutes | 15 minutes, or the alert's own expiry |

- Requests run one at a time over HTTPS, with 5-second connection and response limits.
- Each feed needs its root certificate and a valid device time. Certificate checks are never skipped.
- Only the needed fields are kept from each reply.
- A failed request keeps the last good value until it is too old.
- An alert must have an ID, a title and a future expiry time. See the [alert format](../firmware/src/device/README.md#build-and-setup).

Earthquake reports describe past events. They are not predictions.

**Buzzer:** it is off by default. When on, it sounds once for 250 ms for each new alert, by day only. The keypad can mute it. The last alert ID is kept in memory only, so an alert can sound again after a restart.

## Settings page and security

| Method | Route | Purpose |
| --- | --- | --- |
| GET | `/` | Status and settings forms |
| POST | `/settings` | Check and save all settings, then restart |
| POST | `/clock` | Set the time by hand |

- The `OpenRadar` setup network stays on all the time, including after the device joins your Wi-Fi. This gives you a way back in if the Wi-Fi details are wrong.
- One random password protects both the setup network and the `admin` login. It is created on the device and printed on serial at every start.
- Every route needs the login. Changes also need a token that is new on each start, which blocks requests forged by other websites.
- All values are checked before anything is saved. The saved Wi-Fi password is never sent back to the browser.
- The page uses HTTP, and saved settings are not encrypted. Use a trusted network, and never expose the device to the internet.

## Power and panel

The panel and carrier board take power separately from the 5 V supply, so panel current never passes through the ESP32 or the board. Waveshare lists its P4 64×32 panel at 5 V and 4 A, or 20 W. A 12 V, 2 A adapter provides at most 24 W before conversion losses, so do not assume it can run a full-white panel and the controller.

A panel needs 13 signals: six for color, four for rows, and clock, latch and output enable. Pin numbers are kept in one file, [Pins.h](../firmware/src/device/Pins.h).

On the first power-up, use a current-limited supply and low brightness. Test the corners, a border, each row, red, green, blue, white and black, gradients and a small font. Look for swapped colors, mirrored rows, ghosting and flicker. Record the current, supply voltage, refresh rate and free memory. Raise brightness only within the measured limits.

## Known gaps

- A failed feed is not retried early. Weather and earthquakes wait another 15 minutes, and alerts another 5. This can include the first request, if the time is not yet valid.
- The settings page can pause during a feed request, because both run in the network task.
- An active alert does not interrupt the screen rotation.
- Focus timer, event and routine changes are lost on restart.
- Memory use with the panel, Wi-Fi and HTTPS running together has not been measured.

## Planned, not built

These are ideas, not promises. Nothing in this section is in the firmware. The [ESP32 plan](esp32-implementation-plan.md) covers new settings storage, a setup console, network and cache services, and data providers in more detail.

### Web interface

A fuller site stored in flash, with the last good settings kept as a backup. The [browser prototype](../design/OpenRadar.html) shows the idea with sample data.

| View | Planned controls |
| --- | --- |
| Screens | Turn on, reorder, preview and set the duration of each screen |
| Display | Brightness limits, schedule and light sensor status |
| Alerts | Severity, quiet hours, mute, acknowledge and a clearly marked test |
| Location and text | City, coordinates, time zone, units and message preview |
| Device | Wi-Fi setup, sensor health, data age, memory and updates |
| Events | Current event, source, time and expiry |

| Method | Planned route | Purpose |
| --- | --- | --- |
| GET | `/api/status` | Health, current screen, data age, memory and brightness |
| GET, PUT | `/api/config` | Read and save settings, without secrets in the reply |
| POST | `/api/wifi` | Test new Wi-Fi details and recover on failure |
| POST | `/api/display` | Preview a screen, or move to the next one |
| POST | `/api/alerts/test`, `/api/alerts/ack` | Test the alert, or silence one event |
| POST | `/api/update` | Upload new firmware |

Other setup ideas are an `openradar.local` address, and closing the setup network after setup. Closing it would need a physical or serial way to recover from wrong Wi-Fi details.

### More data and screens

Add one provider at a time. Save a cleaned sample reply for each, and test missing fields, bad data, timeouts and rate limits.

| Data | Candidate | Planned approach |
| --- | --- | --- |
| Forecast | Open-Meteo forecast | Three daily summaries with local dates |
| Air quality | Open-Meteo air quality | Hourly. Mark stale after 3 hours. Label the actual index, such as US AQI. Never relabel as India AQI. |
| Sunrise and sunset | Open-Meteo daily fields | Refresh daily and when the location changes |
| Moon phase | Calculated on the device | Recalculate daily and check against known dates |
| India disaster warnings | NDMA SACHET RSS, subject to feed validation | Check coverage, polling rules, times, severity, cancellations and expiry first |

Planned screens for this data include forecast, air quality, sunrise and sunset, and moon phase. Other planned screens are a three-hour pressure graph, system status and firmware update progress. Automatic time zones and daylight saving are also planned.

### Alerts and room warnings

- Let an active severe warning interrupt the rotation, then return to the previous screen.
- Filter alerts by area and severity, and handle updates and cancellations.
- Remember acknowledged alerts after a restart.
- Warn about room conditions, for example above 32 °C or 85% humidity for 60 seconds. Clear the warning only after the reading drops by 1 °C or 3 percentage points, so that it does not flicker on and off.
- Never treat a local pressure change as a disaster warning.

### Updates and release testing

- Add firmware updates over Wi-Fi only after checking flash space, signed images and recovery from a failed update. Aim for at least 15% free space in each firmware slot. Until then, update over USB.
- Move the native tests into a PlatformIO test folder.
- Run a 24-hour test with screen rotation, HTTPS, browser use, reconnects and sample alerts. Look for restarts, falling memory and missed alerts.

### Screen checks

Use this list when testing screens on a real panel:

- Draw the longest text, negative numbers, three-digit percentages and missing data without cutting off or overlapping text.
- Check leap days and year changes on date screens.
- Name the data source and unit where they are not obvious.
- Show when data is old or offline, and keep the other screens running.
- Check contrast and readability from desk distance, by day and at night.

## References

- [PlatformIO Espressif32](https://docs.platformio.org/en/latest/platforms/espressif32.html) and [native platform](https://docs.platformio.org/en/latest/platforms/native.html)
- [HUB75 DMA library](https://github.com/mrcodetastic/ESP32-HUB75-MatrixPanel-DMA) and [ESP32 GPIO restrictions](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/gpio.html)
- [Waveshare RGB-Matrix-Px-64x32](https://docs.waveshare.com/RGB-Matrix-Px-64x32) and [SN74HCT245 datasheet](https://www.ti.com/lit/ds/symlink/sn74hct245.pdf)
- [ESP32 datasheet, boot configurations](https://documentation.espressif.com/esp32_datasheet_en.pdf)
- [ESP32 OTA requirements](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/ota.html)
- [Open-Meteo weather](https://open-meteo.com/en/docs), [air quality indices](https://open-meteo.com/en/docs/air-quality-api), [NDMA SACHET](https://sachet.ndma.gov.in/About) and [USGS earthquake API](https://earthquake.usgs.gov/fdsnws/event/1/)
