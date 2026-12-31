# OpenRadar

**A Wi-Fi RGB LED matrix dashboard for the classic ESP32.** OpenRadar is a desk display for time, room conditions, weather, earthquakes, alerts and small pixel-art screens. It drives a 64×32 HUB75 panel and is set up from a browser. It needs no phone app or cloud account.

OpenRadar is an independent open source project inspired by the Radar desk display. The code, artwork and hardware are original work, apart from third-party libraries. Radar's public website was reviewed for feature ideas.

> **Status: early development, not a finished device.** The ESP32 firmware builds and the portable code passes its native tests. The carrier board has not been ordered, and the ESP32 firmware and the board have not been tested on hardware. Panel output is off by default until you have checked your wiring.

## What exists today

| Part | State |
| --- | --- |
| [ESP32 firmware](firmware/src/device/README.md) | Builds with PlatformIO. Not tested on hardware |
| [Native simulator and tests](firmware/src/native/main.cpp) | Run on a PC without hardware |
| [UNO R4 demo](firmware/examples/UnoR4OpenRadarDemo/UnoR4OpenRadarDemo.ino) | Offline demo with 20 screens of sample data |
| [Carrier board](pcb/openRadar/WIRING.md) | KiCad design with order files. Not ordered or tested |
| [Case](case/README.md) | Provisional files. No printed fit recorded |

### ESP32 firmware

- Setup access point and a password-protected settings page served by the device
- Four clock styles, calendar, room sensor, focus timer and graphics screens, on by default
- Weather from Open-Meteo and earthquakes from USGS, once you turn on location and add each service's root certificate
- Alerts from an HTTPS feed that you provide, and a custom text message
- Optional real-time clock, light sensor, temperature, humidity and pressure sensors, keypad and buzzer
- Automatic day and night brightness

The [screen catalog](firmware/src/services/ScreenCatalog.cpp) defines 27 screens. The market, portfolio, gold and currency, crypto, cricket, football, F1, creator, music, flight, price alert and next race screens have **no live data source in the ESP32 firmware yet** and are off. The event countdown, routine and world clock screens are also off, and the settings page has no way to turn them on.

### UNO R4 demo

The demo shows 20 screens, including clocks, markets, sports, music, flight tracking, a focus timer and a routine. All of its data is sample data, and it does not use a network. Other sketches in `firmware/examples/` test the panel or show games, clocks and artwork.

## Architecture

### System architecture

This diagram shows the ESP32 design with its carrier board. Dashed lines are optional parts and services.

```mermaid
flowchart TD
    online["Online services: Open-Meteo, USGS, your alert feed, time servers"]
    user["Browser settings page"]
    serial["USB serial: log and commands"]
    modules["I2C modules: AHT20 and BMP280, BH1750, DS3231, PCF8574 keypad"]
    supply["5 V supply"]
    subgraph carrier["Carrier board"]
        protect["Reverse-polarity protection, Q2"]
        esp["ESP32 module"]
        buffers["Two 74HCT245 buffers"]
    end
    panel["64x32 HUB75 panel"]
    buzzer["Buzzer"]

    online -.->|"HTTPS and NTP"| esp
    user <-->|"HTTP on local Wi-Fi"| esp
    serial <--> esp
    modules -.->|"I2C, plus keypad interrupt"| esp
    supply -->|"board power"| protect
    supply -->|"panel power"| panel
    protect -->|"5 V through JP1"| esp
    protect -->|"5 V"| buffers
    esp -->|"3.3 V signals"| buffers
    buffers -->|"5 V signals"| panel
    buffers -.->|"5 V signal"| buzzer
```

- **Power:** the panel takes its power straight from the supply. The carrier board powers only the ESP32, the buffers and the small modules. Remove the JP1 link before connecting USB.
- **Panel signals:** the ESP32 works at 3.3 V. The two buffers raise its signals to 5 V for the panel. One buffer stays off until the firmware has set up the display, which keeps the panel blank at startup.
- **Local parts:** the room sensor, light sensor, clock and keypad share one I²C bus. Each one is optional.
- **Network:** the clock, calendar, sensor, focus timer and graphics screens do not need the internet. Without a network, the time comes from the DS3231 or from the settings page.

### Code architecture

Most of the code is portable C++14 and does not depend on the ESP32. The ESP32 firmware and the PC simulator share it, and each supplies its own display.

```mermaid
flowchart TD
    subgraph device["ESP32 only: src/device"]
        network["Network task, core 0: Wi-Fi, settings page, feeds"]
        storage["Saved settings in flash"]
        shared["Shared values, protected by a lock"]
        loop["Main loop, core 1: sensors, clock, keypad, serial, buzzer"]
        matrix["MatrixDisplay"]
        driver["HUB75 DMA library"]
    end
    subgraph portable["Shared by both builds: include/radar, src/services, src/widgets"]
        catalog["Screen catalog"]
        view["ScreenViewData: cached values"]
        scheduler["Scheduler"]
        widgets["Screen widgets"]
        graphics["Graphics and fonts"]
        display["Display interface"]
        color["Color correction"]
    end
    subgraph native["PC only: src/native"]
        tests["Native tests"]
        simulator["Simulator display"]
    end

    network -->|"save"| storage
    storage -->|"load at startup"| loop
    network <--> shared
    shared <--> loop
    loop -->|"update"| view
    loop -->|"tick"| scheduler
    tests -->|"sample values"| view
    tests -->|"tick"| scheduler
    catalog -->|"screens and defaults"| scheduler
    scheduler -->|"draw active screen"| widgets
    view --> widgets
    widgets --> graphics
    graphics --> display
    display -->|"ESP32 build"| matrix
    display -->|"PC build"| simulator
    matrix --> color
    simulator --> color
    matrix --> driver
```

The ESP32 splits its work between two cores:

- **Core 0, network task:** runs Wi-Fi and the settings page. It fetches weather and earthquakes every 15 minutes, and alerts every 5 minutes.
- **Core 1, main loop:** reads the sensors, keypad and serial commands, keeps time, controls the buzzer and draws the screens.

Widgets draw only from cached values and never use the network, so a slow request does not hold up drawing. When you save settings, the network task stores them, the main loop blanks the panel, and the ESP32 restarts.

| Folder or file | What it does |
| --- | --- |
| [platformio.ini](firmware/platformio.ini) | Defines the two builds: `radar_classic` for the ESP32 and `native` for a PC |
| [src/device/main.cpp](firmware/src/device/main.cpp) | ESP32 startup, both tasks, sensors, settings page, feeds and panel output |
| [src/device/Pins.h](firmware/src/device/Pins.h) | ESP32 pin assignments |
| [include/radar/](firmware/include/radar/Display.h) | Interfaces and shared types, such as `Display`, `Widget` and `Settings` |
| [ScreenCatalog.cpp](firmware/src/services/ScreenCatalog.cpp) | The 27 screens, with their names, defaults and data needs |
| [ScreenWidgets.cpp](firmware/src/services/ScreenWidgets.cpp) | Draws each catalog screen and builds the screen schedule |
| [Scheduler.cpp](firmware/src/services/Scheduler.cpp) | Rotates the enabled screens and decides when to redraw |
| [Graphics.cpp](firmware/src/services/Graphics.cpp), [Color.cpp](firmware/src/services/Color.cpp) | Shapes, text and color correction |
| [src/widgets/](firmware/src/widgets/BasicWidgets.cpp) | Basic clock, calendar and notice widgets |
| [src/native/](firmware/src/native/main.cpp) | PC simulator and native tests |
| [examples/](firmware/examples/UnoR4OpenRadarDemo/UnoR4OpenRadarDemo.ino) | Arduino UNO R4 sketches |

The UNO R4 demo is a separate program with its own panel driver, fonts and screens. It does not use the shared code.

### Add a screen

1. In [Settings.h](firmware/include/radar/Settings.h), add an ID at the end of `ScreenId` and increase `kScreenCount`.
2. In [ScreenCatalog.cpp](firmware/src/services/ScreenCatalog.cpp), add one row to `fields` and one to `catalog`, in the same order.
3. In [ScreenWidgets.cpp](firmware/src/services/ScreenWidgets.cpp), add the drawing code to `CatalogWidget::render` and the new ID to the list in `createCatalogWidget`. If the screen needs new data, add it to `ScreenViewData` in [ScreenWidgets.h](firmware/include/radar/ScreenWidgets.h).
4. In [main.cpp](firmware/src/device/main.cpp), add the screen to `catalogWidgets` and `widgetsById`, and fill in any new data in the main loop.
5. In the [native tests](firmware/src/native/main.cpp), add the name to the expected list and test the screen with and without data. Then run the native tests and the ESP32 build.

The settings page cannot turn individual screens on or off yet. Set a new screen's default in the catalog.

For startup, tasks, timing, security, known gaps and planned features, see the [architecture guide](docs/architecture.md).

## Repository layout

```text
OpenRadar/
├── case/         Provisional case models, meshes and a FreeCAD macro
├── design/       Screen artwork, FigCraft sources and a browser prototype
├── docs/         Architecture, ESP32 plan and display research
├── firmware/     PlatformIO project and Arduino UNO R4 examples
└── pcb/          KiCad carrier board, wiring guide, parts list and order files
```

## Parts

### Main parts

| Part | Notes |
| --- | --- |
| Classic ESP32 development board, 38 pins | The board has two 19-pin sockets that follow the ESP32-DevKitC V4 pin order |
| 64×32 RGB HUB75 panel, P4, 1/16 scan | Pin 12 must be row D. **Do not connect a panel whose pin 12 is ground** |
| Regulated 5 V supply | Power the panel directly from it, not through the carrier board. See [Power](pcb/openRadar/WIRING.md#power) |
| AHT20 + BMP280 module | Optional: temperature, humidity and pressure |
| DS3231 module | Optional: keeps the time without a network |
| BH1750 module | Optional: light level for automatic brightness |
| PCF8574 expander with a 2×2 passive keypad | Optional: next, previous, brightness and mute |
| 5 V buzzer breakout | Optional: alert beep |

### Carrier board parts

The full list, with part numbers, is in [OpenRadar-BOM.csv](pcb/openRadar/fabrication/OpenRadar-BOM.csv).

| Reference | Part | Quantity |
| --- | --- | --- |
| C1, C2, C4 | 100 nF capacitor | 3 |
| C3 | 470 µF, 16 V capacitor | 1 |
| J1, J2 | 1×19 socket for the ESP32 | 2 |
| J3 | 2×8 HUB75 header | 1 |
| J4 | 2-pin 5 V terminal block | 1 |
| J6, J7, J10 | 1×4 I²C socket | 3 |
| J9 | 1×3 buzzer socket | 1 |
| J12 | 1×5 keypad socket | 1 |
| JP1 | 1×2 header, ESP32 power link | 1 |
| Q1 | 2N3904BU transistor | 1 |
| Q2 | IRF4905PBF, reverse-polarity protection | 1 |
| R1, R2, R5 | 10 kΩ resistor | 3 |
| R3 | 4.7 kΩ resistor | 1 |
| R4 | 100 kΩ resistor | 1 |
| R6 | 33 Ω resistor, panel clock line | 1 |
| U1, U2 | 74HCT245 buffer, DIP-20 | 2 |

## Wiring

Read the [wiring guide](pcb/openRadar/WIRING.md) before connecting anything. It covers the ESP32 sockets, connectors, panel signals and power. The firmware's ESP32 pins are in [Pins.h](firmware/src/device/Pins.h) and match the carrier board design.

The UNO R4 sketches use different wiring:

| Panel signal | UNO R4 pin |
| --- | --- |
| R1, G1, B1 | D2, D3, D4 |
| R2, G2, B2 | D5, D6, D7 |
| A, B, C, D | D8, D9, D10, D11 |
| CLK, LAT, OE | D12, D13, A0 |

Power the panel from its own 5 V supply and join the grounds.

## Try it without hardware

You need Git, [PlatformIO](https://platformio.org/) and a C++ compiler. On Windows, install a GCC toolchain such as MSYS2 MinGW-w64, add its `bin` folder to `PATH`, and check that `g++ --version` works.

From the `firmware/` folder:

```sh
pio run -e native
pio run -e native -t exec
```

A successful run prints `OpenRadar native checks passed (64x32).` These tests cover drawing, screens and scheduling. They do not test a panel or an ESP32.

If Windows cannot find `pio`, use its full path in PowerShell:

```powershell
& "$env:USERPROFILE\.platformio\penv\Scripts\platformio.exe" run -e native
```

## Build and set up the ESP32

1. From the `firmware/` folder, build the firmware:

   ```sh
   pio run -e radar_classic
   ```

2. Complete the [hardware bring-up checklist](firmware/src/device/README.md#hardware-bring-up-checklist). Check that your module's flash size suits the `esp32dev` board setting.
3. Remove the JP1 link before connecting USB, then flash the module and open the serial monitor:

   ```sh
   pio run -e radar_classic -t upload
   pio device monitor -b 115200
   ```

4. Find the generated password in the serial output. If you missed it, reset the module.
5. Join the `OpenRadar` Wi-Fi network with that password and open `http://192.168.4.1/`. Log in as `admin` with the same password.
6. Enter your Wi-Fi details and UTC offset, then save. The device restarts.
7. Turn on `panel` only after you have checked the panel connector, pin 12 and scan type.

Weather, earthquake and alert feeds need extra settings. See the [device firmware guide](firmware/src/device/README.md#build-and-setup).

**Security:** the settings page uses HTTP, which does not encrypt what you type. Saved settings, including your Wi-Fi password, are not encrypted on the device. Use a network you trust.

## Run the UNO R4 demo

1. In the Arduino IDE, install the **Arduino UNO R4 Boards** package.
2. Open `firmware/examples/UnoR4OpenRadarDemo/UnoR4OpenRadarDemo.ino`.
3. Select **Arduino UNO R4 Minima** and its port, then upload.
4. Open the serial monitor at 115200 baud with the line ending set to **Newline**.

| Command | Action |
| --- | --- |
| `n`, `p` | Next or previous screen |
| `pause`, `resume` | Stop or restart screen rotation |
| `alert`, `clear` | Show or clear the sample flood alert |
| `brightness 0-255` | Set brightness. It starts at 200 |
| `gamma 0.5-3.0` | Adjust mid-tones |
| `rgb R G B` | Set each color gain from 0 to 200 percent |
| `dither on`, `dither off` | Turn dithering on or off |

For ranges, send one value, such as `brightness 60`.

## Print the case

The case files are provisional, so treat any print as a fit test. Measure your panel, mounting holes, modules and connectors first. Dimensions are in millimetres. No printer settings or materials are recorded yet.

See the [case guide](case/README.md) for the included files, the missing models and the open questions.

## Known limits

- The carrier board has not been ordered or tested. On 31 December 2026 the v1.5 design passed KiCad's design rule check with no errors or warnings. The electrical rules check gave no errors and two warnings, both on buffer pin A7. Run both again after any change.
- The ESP32 sockets are 25.4 mm apart to fit a DevKitC V4, which has not been checked with a real module. Measure any other module before ordering, because some are narrower.
- The board has no 5 V fuse. The wiring guide recommends fuses, but the choice is not final.
- The [v1.5 Gerber order files](pcb/openRadar/fabrication/OpenRadar-v1.5-gerbers.zip) match the saved board. Export them again after any board change, and read [Before ordering](pcb/openRadar/WIRING.md#before-ordering) first.
- The firmware expects a 64×32 panel with 1/16 scan. Other panels are not supported.
- Focus timer, event and routine changes made over serial are not saved after a restart.
- Daylight saving needs a manual change to the UTC offset.

**OpenRadar is not a safety device.** Alert feeds can be late, incomplete or unavailable. Do not rely on the display or buzzer instead of official warnings.

## Contributing

Issues and pull requests are welcome. Useful first contributions:

- Test the firmware or board on real hardware and record the results
- Add native tests for drawing, scheduling or missing data
- Add a data source for one of the screens that has none

For hardware changes, include the exact board and panel, a wiring diagram, measured voltage and current, and your test conditions. Run the native tests and the ESP32 build before you open a pull request. Do not commit passwords, API keys, personal locations or build output.

For background, read the [architecture guide](docs/architecture.md). The [ESP32 plan](docs/esp32-implementation-plan.md) covers work that is mostly not built yet.

## Legal

This section is general information, not legal advice.

### License

Copyright (c) 2026 Abrew Abraham Alex. The project's own code, documentation, carrier board, case and artwork are under the [MIT License](LICENSE). Third-party material is not covered and keeps its own terms.

### Names and trademarks

OpenRadar is a separate, independent project. It is not a Radar Store product, and it is not affiliated with or endorsed by Radar Store or any other company, team, league, exchange or service named here. Names and trademarks belong to their owners and are used only to identify them.

The sample screens and design files show some real names as example text, including NIFTY 50, TCS, Bitcoin, sports teams, racing drivers, a song, an artist and an airline flight. The values are made up. The names do not suggest any connection or approval.

### Third-party software and parts

This repository holds source and design files, not built firmware. PlatformIO or the Arduino IDE downloads the software below when you build.

| Component | Used for | Licence |
| --- | --- | --- |
| [ESP32-HUB75-MatrixPanel-DMA](https://github.com/mrcodetastic/ESP32-HUB75-MatrixPanel-DMA) 3.0.12 | ESP32 panel driver | MIT |
| [RTClib](https://github.com/adafruit/RTClib) 2.1.4 | Clock module | MIT |
| [Adafruit BMP280 Library](https://github.com/adafruit/Adafruit_BMP280_Library) 2.6.8 | Pressure sensor | BSD |
| [Adafruit BusIO](https://github.com/adafruit/Adafruit_BusIO) | Used by the Adafruit libraries | MIT |
| [Adafruit Unified Sensor](https://github.com/adafruit/Adafruit_Sensor) | Used by the BMP280 library | Apache 2.0 |
| [ArduinoJson](https://github.com/bblanchon/ArduinoJson) 7.4.3 | Reading online data | MIT |
| [Arduino core for ESP32](https://github.com/espressif/arduino-esp32) | ESP32 framework | LGPL 2.1 or later, with parts under other licences such as Apache 2.0 |
| [Arduino core for UNO R4](https://github.com/arduino/ArduinoCore-renesas) | UNO R4 examples | MIT, with parts under the LGPL |
| [KiCad libraries](https://www.kicad.org/libraries/license/) | Standard symbols and footprints in the board files | CC BY-SA 4.0, with an exception for designs that use them |

If you share a built firmware image, you must follow the licences of everything inside it. The LGPL has its own conditions, including access to the library source and a way for people to use a changed version of the library.

### Online data

You are responsible for following each service's terms. Use your own accounts and API keys where a service needs them.

- **Weather:** [Weather data by Open-Meteo.com](https://open-meteo.com/), under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). OpenRadar rounds the temperature to one decimal place. The free service is for [non-commercial use](https://open-meteo.com/en/terms) and has request limits.
- **Earthquakes:** data courtesy of the [U.S. Geological Survey](https://earthquake.usgs.gov/).
- **Alerts:** the feed you choose has its own terms.
- **Time:** the firmware uses the [NTP Pool](https://www.ntppool.org/tos.html) and NIST time servers.

### Safety and warranty

- **As is:** everything here is provided without warranty, as the [MIT License](LICENSE) states. You build and use it at your own risk.
- **Not certified:** the design has not been tested or certified for electrical, fire or radio safety. If you sell or give away devices, you are responsible for the rules where you live.
- **Power:** the 5 V supply can deliver enough current to overheat wires and start a fire. Use a suitable certified supply, correct wire sizes and fuses. Check polarity before you connect power, and do not leave a new build running unattended.
- **Alerts:** do not rely on OpenRadar for safety. Weather, earthquake and disaster information can be late, wrong or missing. Follow official warnings.
- **Market data:** market screens are for information only and are not financial advice.
