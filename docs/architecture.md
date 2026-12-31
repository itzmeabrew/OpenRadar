# OpenRadar • PlatformIO delivery plan

Target one classic ESP32, one P4 64×32 RGB panel and one local browser interface. The first working release should boot without internet, show readable local information and stay responsive while Wi-Fi reconnects. Remote data is optional. No companion app, vendor account or always-on PC.

This is the delivery plan and historical design record. The current ESP32 implementation and pin assignments are documented in [the device firmware guide](../firmware/src/device/README.md). Physical panel compatibility, startup behavior and the ordered 38-pin ESP32 board's socket fit are still provisional. The current local KiCad board, described in [the wiring guide](../pcb/openRadar/WIRING.md), supersedes earlier schematic assumptions in this plan.

## Starting point

- PlatformIO Core 6.2.0 and native platform 1.2.1 are installed. The Windows host has LLVM and Visual Studio 2022 Community. The native environment builds with the installed GCC toolchain.
- [platformio.ini](../firmware/platformio.ini) defaults to the radar_classic ESP32 environment; the native C++14 environment excludes src/device. [The native executable](../firmware/src/native/main.cpp) checks hardware identification, rotation deadlines, timer rollover, missing time and rendering bounds. Run it to execute its assertions.
- [Canvas and Display](../firmware/include/radar/Display.h) and [Widget](../firmware/include/radar/Widget.h) separate RGB565 drawing, presentation and scheduling. [Hardware.h](../firmware/include/radar/Hardware.h) now defines the planned 64×32 P4 geometry, 256×128 mm active area. Measure frame, holes and connector clearance separately.
- [FigCraft source](../design/OpenRadar.figcraft) defines six design frames. [HTML prototype](../design/OpenRadar.html) uses sample data and browser storage. Use these as references. Firmware must serve real settings and data.
- Excluded from this release: flights, markets, sports, PC and simulator telemetry, BLE provisioning, PCB and enclosure fabrication.

## Delivery sequence

### 1. Establish two builds and a hardware record

1. Keep native as default. Add a fake clock, bounds-checking canvas and simulated sensor/provider fixtures. Move assertions into PlatformIO tests under test/native once the runner is configured. Keep main functions separate.
2. Record board label, flash size, PSRAM presence, USB serial port, exposed GPIOs, module schematic and available power rails. Confirm panel model, driver IC, input connector orientation, row mapping, scan ratio and logic requirements from markings and documentation.
3. The provisional radar_classic Arduino environment targets the selected ESP-WROOM-32 development board; verify flash size and build the environment before upload. Exclude src/native. Pin platform and direct dependencies to versions verified together. Use the HUB75 DMA library, GFX if needed, ArduinoJson and only the sensor drivers fitted. Prefer framework Wi-Fi, time, Preferences and update APIs.
4. Keep pin numbers in a single device profile. Waveshare specifies the P4 64×32 panel as 1/16 scan; budget 13 outputs for six RGB lines, A–D and CLK/LAT/OE. The current schematic and PCB wire GPIO4 through buffer U2 straight to HUB75 connector pin 12 as D. Verify that pin 12 on the physical panel is D before connecting it; a panel that grounds pin 12 would short the buffer output. GPIO4 is not a classic ESP32 strapping pin; check its board routing and reset behavior nonetheless. Reserve two bidirectional I²C lines and one buzzer output. Add optional button inputs. Check input-only, flash, PSRAM, strapping and serial pins. Reject duplicates and invalid output pins before enabling the panel.
5. Keep identification, wiring approval, power validation and measured memory separate. HardwareProfile::identificationComplete() only checks four fields. Unknown measurements must remain unknown.

**Pass** — Host tests execute. Device build prints verified board details over serial with matrix outputs disabled. No guessed pins or panel driver settings.

### 2. Bring up power and display

- Confirm regulated 5 V, polarity, connector current rating, common ground and panel power wiring independent of the ESP32 board. Waveshare specifies 5 V / 4 A for the P4 panel. Use both SN74HCT245N buffers with ESP32 on A, panel on B and DIR high; verify their active-low enables, unused inputs and one nearby 100 nF ceramic per IC. Design and measure panel blanking through reset and power sequencing; the existing pull-up depends on the ESP32 3.3 V rail. Keep the buzzer silent at reset. Verify the 5 V buzzer module trigger voltage, polarity and possible pull-up before connecting GPIO.
- The proposed 12 V × 2 A adapter supplies at most 24 W before conversion. A 5 V × 4 A load alone takes 20 W. Verify actual buck output, continuous thermal rating, panel current and voltage at the connector. Do not assume this supply supports full white plus controller. Start dim with a current-limited supply and raise brightness only inside measured limits.
- Implement a single-buffer DMA adapter first. Log free internal heap, DMA-capable bytes and largest DMA block before allocation, after display startup, after Wi-Fi and during HTTPS. Keep a serial recovery path if allocation fails.
- Run corners with coordinates, border, row walk, RGB/white/black, gradients, moving diagonal and a small font. Check mirrored rows, channel order, ghosting, flicker and Wi-Fi resets. Measure scan refresh separately from animation frame rate.

**Pass** — All 2,048 positions map correctly. Record tested brightness ceiling, current, supply sag, refresh, colour depth and memory. Run 30 minutes at intended brightness without resets or overheating. Delay double buffering until measurements support it.

### 3. Deliver the offline dashboard

- Start with startup, clock/date, room climate, unavailable sensor and diagnostics. Add the remaining screens from the table below using the same bitmap fonts and icons. Store static art in flash. Render one active widget per frame.
- Establish time from valid RTC if fitted, then NTP when connected. Store UTC and convert for the configured local zone. Use a supported time-zone mapping. Show an unset clock after cold boot without valid time. Never display a fabricated date.
- Probe optional DS3231, BH1750, AHT20 (temperature and humidity) and BMP280 (pressure) devices on the shared I²C bus. Report missing pressure independently. Mount away from panel heat. Keep reads outside drawing.
- Sample room conditions every 5 s. Keep 36 five-minute pressure averages for a three-hour graph. Label partial history. Sample light every second, smooth readings and ramp brightness to prevent flicker. Without BH1750 use manual limits and schedule.
- Provisional day/night limits 145/255 and 15/255, 22:00–06:00 local, always clamped to the verified ceiling. These are editable starting points. Before time sync use a conservative fixed brightness. Test midnight crossing, sensor loss and manual override.

**Pass** — Disconnect router, unplug each optional sensor separately and restart without RTC. Available widgets continue. Missing values are explicit. No startup chirps or display stalls.

### 4. Make the web interface the source of configuration

Host a lightweight local site from compressed flash assets. Bundle the small UI with the app initially so an OTA update keeps them synchronized. Add LittleFS only if asset size or user artwork warrants a separate partition. Use NVS for versioned settings, save on explicit commit and retain a last known good configuration.

| Web view | Controls and feedback |
| --- | --- |
| Screens | Enable, reorder, preview, duration 5–60 s, play/pause and next. Keep at least one normal screen enabled. |
| Display | Day/night limits, schedule, automatic brightness, actual brightness and light sensor availability. |
| Alerts | Location filter, severity, threshold duration, cooldown, quiet hours, mute, acknowledge and clearly marked test. |
| Location & text | City, confirmed coordinates and district, time zone, units, message length and scroll preview. |
| Device | Wi-Fi setup, IP, sensor health, data age, memory, reset reason, firmware version, upload and recovery instructions. |
| Events | Read-only examples plus current event, source, timestamp, expiry and acknowledgement state. |

First boot opens a protected setup access point with a unique credential. Close it after successful provisioning. Show local IP with optional openradar.local discovery. Provide physical or serial recovery for bad credentials. Require admin authentication on settings and update routes, protect state changes against cross-site requests, keep secrets out of responses and logs. Never expose the device directly to the internet.

Proposed local API:

| Method | Route | Purpose |
| --- | --- | --- |
| GET | /api/status | Health, current screen, time validity, freshness, memory and brightness |
| GET | /api/config | Editable settings and revision, excluding secrets |
| PUT | /api/config | Validate complete revision, persist atomically, return applied limits or field errors |
| POST | /api/wifi | Stage credentials, test connection and recover on failure |
| POST | /api/display | Preview a widget, resume rotation or advance |
| POST | /api/alerts/test | Explicit short test with auto-stop |
| POST | /api/alerts/ack | Silence one event by identifier |
| POST | /api/update | Authenticated, size-limited firmware upload after OTA validation |

**Pass** — A browser on the LAN can set up Wi-Fi, change rotation and brightness, reboot and read back saved settings. Invalid inputs, stale revisions and unauthorized writes leave configuration intact.

### 5. Add network data one provider at a time

Use one outbound request at a time. Verify TLS certificates with valid time, set connection and read deadlines, cap response sizes and stream only required fields. Use bounded retries with backoff and jitter. Honor provider limits. All intervals below are initial targets subject to source terms.

| Data | Candidate | Initial policy |
| --- | --- | --- |
| Time | NTP with optional RTC | Sync on connect, then periodically. Keep last successful sync timestamp. |
| Current weather and forecast | Open-Meteo forecast | Every 15 min. Mark stale after 45 min. Cache three daily summaries. |
| Air quality | Open-Meteo air quality | Hourly. Mark stale after 3 h. Label actual index, such as US AQI. Never relabel as India AQI. |
| Sunrise and sunset | Forecast daily fields | Refresh daily and on location change. Show local times. |
| Moon phase | Local approximate calculation | Recompute daily from valid date. Check known new/full moon fixtures. |
| India disaster warnings | NDMA SACHET RSS, subject to feed validation | Verify regional coverage, permitted polling, identifiers, timestamps, severity, cancellations and expiry before activation. |
| Optional quake reports | USGS event feed | Filter by distance, age and magnitude. Label as observed events, never predictive warnings. |

First prove one real response and capture a sanitized fixture for each provider. Test invalid units, malformed payloads, missing fields, timeouts, rate limits and certificate failures. Drop cached location-specific data after location changes. Use timestamps and explicit stale indicators. Hide expired warnings and avoid implying that an unreachable feed means all clear.

**Pass** — Network failures do not block rendering or reset the controller. Local screens stay usable without any remote service. If a feed lacks reliable metadata, keep its buzzer disabled.

### 6. Add event handling and buzzer

- Priority: maintenance during installation, active severe local warning, persistent room threshold violation, temporary system notice, normal rotation. Keep warning intake running where possible. Defer starting updates while a severe warning is active. Resume previous rotation after event clearance.
- Validate source, local area, current time, severity and expiry. Deduplicate by source and stable event ID, handle updates and cancellations, and retain recent acknowledged IDs across reboots. Trigger a new notification only for a new event or meaningful escalation.
- Start room thresholds as editable examples, 32 °C and 85% RH. Require sustained readings for 60 s. Clear only after readings fall below the threshold by 1 °C or 3 percentage points. Ignore failed or stale sensor readings.
- Use nonblocking short pulses for an active buzzer or PWM for a verified passive module. Default to muted during night mode. Limit each sound burst, allow acknowledgement and enforce cooldown. Keep visual warnings visible until cleared or expired. Tests must never appear as real alerts.
- Treat public alerts as supplementary notifications. Local pressure changes do not establish disaster risk.

**Pass** — Replay duplicate, expired, cancelled, wrong-district, escalated and out-of-order events. Check quiet hours, power cycling, missing time and feed outages. No repeated buzzer loop.

### 7. OTA and release qualification

1. Measure binary and flash capacity before choosing partitions. Reserve NVS, OTA metadata, two adequately sized app slots and optional filesystem. Aim for at least 15% spare per app slot. If it does not fit, retain USB updates until resolved.
2. Start with USB flashing. For web OTA validate board target, image authenticity, version and size. Stream to inactive slot. Show progress, run a boot self-check and confirm the new image only on success. Verify bootloader rollback support before relying on it. Document USB recovery.
3. Test truncated uploads, wrong target, invalid signature, bad Wi-Fi, successful upgrade and retained settings. Verify recovery on a spare test board before interrupting a real update.
4. Run a 24-hour soak with rotation, HTTPS, repeated browser access, reconnects and simulated alerts. Log minimum free heap, largest DMA block, task stack margins, frame times, supply voltage and reset count. Require no unexplained resets, persistent heap decline, watchdog events or missed test alerts.

**Pass** — Save build versions, board revision, partition table, measured results, firmware image and recovery steps. Release only tested capabilities.

## Firmware boundaries

| Area | Responsibility |
| --- | --- |
| firmware/include/radar | Portable display, widget, configuration and snapshot types |
| firmware/src/native | Host entry point, fixture clock and simulated canvas |
| firmware/src/device | Arduino setup, verified board profile, DMA, GPIO, network, NVS and OTA adapters |
| firmware/src/services | Portable scheduler, brightness, settings validation, data normalization and alert policy |
| firmware/src/widgets | Long-lived widgets, bitmap fonts, icons and bounded drawing helpers |
| firmware/test/native | Planned host tests for rendering, scheduling, parsers and policies |
| design | Editable design references. Exclude from firmware build. |

**Execution model.** Only the display task owns Canvas and calls present(). Widget::render reads a stable snapshot and returns the next redraw delay in milliseconds. Use wrap-safe monotonic time for scheduling. Keep wall time for dates and expiry. Sleep until the next deadline or event. Start at 20 FPS for animation and 1 Hz or slower for static content. Aim for 30 FPS only after profiling.

A network worker owns outbound HTTPS and publishes small validated results. A sensor worker owns the I²C bus. A control loop applies settings, timers and buzzer state. Pass fixed-size snapshots through bounded queues, coalesce old telemetry and preserve critical event transitions. Keep handlers short. Never hold a lock across sensor reads, network calls or rendering. Add core affinity only if measured contention warrants it.

**Memory strategy.** A 64×32 RGB565 scratch canvas costs 4,096 bytes. DMA bitplanes, descriptors, TLS buffers and task stacks cost extra. Avoid full canvases per widget. Measure each feature separately and together. If memory runs short, reduce colour depth, disable double buffering, shrink responses and eliminate overlapping requests before considering another board.

## Screen acceptance checklist

| # | Screen | Required behavior |
| --- | --- | --- |
| 1 | Clock & date | Large digits, local day/date and seconds bar. Indicate unsynced time. |
| 2 | Calendar | Day tile, weekday, month and year. Test leap day and year rollover. |
| 3 | Weather | Icon, temperature, location and rain probability for a labeled period. |
| 4 | Forecast | Three days with local dates, icons and temperatures. |
| 5 | Room climate | Indoor °C and RH. Omit invalid channels. |
| 6 | Pressure | hPa and three-hour trend, with gaps for missing samples. |
| 7 | Air quality | Named index, value, category and colour scale. |
| 8 | Sunrise & sunset | Local rise/set times, including unavailable events. |
| 9 | Moon phase | Phase icon, short name and approximate illumination. |
| 10 | Pixel scene | Original landscape with slow water or star animation. |
| 11 | Message | Center short text, scroll long text, validate supported glyphs. |
| 12 | System status | Wi-Fi signal, uptime and visible fault indication. |
| 13 | Disaster alert | Hazard, affected area and expiry. Put full details in browser. |
| 14 | Sensor warning | Name, measured value, unit and acknowledgement state. |
| 15 | Offline | Last update age or no data. Return to local rotation. |
| 16 | Startup | Brief identity, then setup or first valid widget. |
| 17 | Firmware update | Actual progress, keep-power-on notice and error state. |
| 18 | Sensor unavailable | Identify failed sensor and continue remaining widgets. |

Compare all 18 layouts with [rotation](../design/Rotation.png) and [events](../design/Events.png). Render worst-case strings, negative values, three-digit percentages and missing data on a 64×32 fake canvas. Confirm no out-of-bounds writes. Check contrast and readability on the actual panel at desk distance, day and night.

## Build and test workflow

From the firmware/ directory in PowerShell, once the required compiler is available:

```powershell
$radarPio = "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe"
& $radarPio --version
& $radarPio run -e native
& .\.pio\build\native\program.exe
```

After implementing the test suite and verified device environment:

```powershell
& $radarPio test -e native
& $radarPio run -e radar_classic
& $radarPio run -e radar_classic -t size
& $radarPio device list
```

Only after confirming target port, safe wiring and backup/recovery:

```powershell
& $radarPio run -e radar_classic -t upload --upload-port COMx
& $radarPio device monitor --port COMx --baud 115200
```

Replace COMx with the verified board port. Set serial speed to match firmware. No upload is part of planning.

## First implementation checkpoint

The native 64×32 simulator, bitmap font, clock, calendar, missing-sensor view, unset-time view and scheduler are implemented. The PlatformIO native build and its executable checks passed. The ESP32 target and initial device widgets, local settings, sensor and network services now build successfully. Hardware and live provider checks remain pending. See [device firmware verification](../firmware/src/device/README.md).

To reproduce the verified Windows build, open the x64 Native Tools Command Prompt for VS 2022, ensure LLVM is on PATH, and run from the firmware/ directory:

```bat
set "PATH=C:\Program Files\LLVM\bin;%PATH%"
"%USERPROFILE%\.platformio\penv\Scripts\pio.exe" run -e native
mkdir build\previews
.pio\build\native\program.exe build/previews/
```

The simulator writes four enlarged BMP previews. Clock and calendar use explicit sample data. No real sensor data is simulated as current measurements. The first hardware build should prove the power and display path before enabling networking.

## Reference documentation

- [PlatformIO Espressif32](https://docs.platformio.org/en/latest/platforms/espressif32.html) and [native platform](https://docs.platformio.org/en/latest/platforms/native.html)
- [HUB75 DMA library](https://github.com/mrcodetastic/ESP32-HUB75-MatrixPanel-DMA) and [ESP32 GPIO restrictions](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/gpio.html)
- [Waveshare RGB-Matrix-Px-64x32](https://docs.waveshare.com/RGB-Matrix-Px-64x32) and [SN74HCT245 datasheet](https://www.ti.com/lit/ds/symlink/sn74hct245.pdf)
- [ESP32 datasheet, boot configurations](https://documentation.espressif.com/esp32_datasheet_en.pdf)
- [ESP32 OTA requirements](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/ota.html)
- [Open-Meteo weather](https://open-meteo.com/en/docs), [air quality indices](https://open-meteo.com/en/docs/air-quality-api), [NDMA SACHET](https://sachet.ndma.gov.in/About) and [USGS feeds](https://earthquake.usgs.gov/earthquakes/feed/v1.0/geojson.php)

