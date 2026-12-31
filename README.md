# OpenRadar

**A Wi-Fi enabled RGB LED matrix dashboard for ESP32.** OpenRadar is planned as a local-first desktop display for time, room conditions, weather, air quality, astronomy, and public alerts. A browser on the same network will configure the device; no phone app or mandatory cloud account is planned.

> **Current status:** early development. The portable C++ display and widget logic has a native simulator. ESP32 firmware implements HUB75 DMA, local setup, clock and calendar, AHT20 and BMP280 room sensors, optional BH1750, weather and alert data, messages, graphics and buzzer control. The panel is disabled by default pending physical verification. See [device firmware and bring-up](firmware/src/device/README.md). Do not treat this project as a finished device or an alerting safety system.

## At a glance

| Item | Current plan | Status |
| --- | --- | --- |
| Controller | Classic ESP32 development board | Board model and pinout still need confirmation |
| Display | RGB HUB75, 64×32, P4 | Panel driver, scan mode, logic threshold, and current need confirmation |
| Firmware | C++ through PlatformIO; native C++14 and Arduino device build | Device target is provisional until the board is verified |
| Dashboard | Local browser interface served by device | Design prototype only; no device web server |
| Power | Separate regulated 5 V supply for panel | Final current budget and wiring need measurement |
| Alert input | Weather/disaster feeds and optional room sensors | Providers and coverage still need validation |

Hardware details are provisional until verified against the exact board and panel. No ESP32 GPIO assignments are approved.

## Architecture

```mermaid
flowchart LR
    Browser[Local browser] <-->|planned settings and status API| Web[ESP32 web server]
    Web --> Config[Configuration and storage]
    Net[Wi-Fi and API worker] --> Snapshot[Validated data snapshot]
    Sensors[Optional sensors] --> Snapshot
    Config --> Scheduler[Widget scheduler]
    Snapshot --> Scheduler
    Scheduler --> Render[Graphics and widget renderer]
    Render --> Driver[Display abstraction]
    Driver --> Panel[HUB75 RGB matrix]
    Snapshot --> Alerts[Alert policy]
    Alerts --> Buzzer[Optional buzzer]
```

Network and sensor reads should run separately from rendering. Widgets consume bounded snapshots; they do not make network calls. The display task owns drawing and panel presentation. Missing or stale data should be labeled clearly.

## Repository map

```text
OpenRadar/
├── design/       UI source, browser prototype, and screen references
├── docs/         Detailed architecture and staged development plan
└── firmware/     PlatformIO project
    ├── include/radar/  Portable display, graphics, widget, and scheduler APIs
    ├── src/native/     Host simulator and native checks
    ├── src/services/   Portable graphics and scheduling code
    ├── src/widgets/    Initial clock, calendar, and status widgets
    └── src/device/     Preliminary ESP32 startup and diagnostics
```

## Build the native simulator

### Requirements

- Git
- Visual Studio Code with PlatformIO IDE, or PlatformIO Core
- A C++ compiler supported by PlatformIO's native platform

On Windows, install a GCC toolchain such as MSYS2 MinGW-w64 and put its `bin` directory on your user `PATH`. Confirm `g++ --version` works in a new terminal. PlatformIO uses its own packages and does not automatically reuse Arduino IDE board packages or libraries.

### Build and run

Open `firmware/` in VS Code, or open a terminal there:

```powershell
pio run -e native
pio run -e native -t exec
```

If `pio` is not on `PATH`, use PlatformIO's installed executable:

```powershell
& "$env:USERPROFILE\.platformio\penv\Scripts\platformio.exe" run -e native
& "$env:USERPROFILE\.platformio\penv\Scripts\platformio.exe" run -e native -t exec
```

The simulator checks portable rendering and scheduling behavior. It does not drive a physical panel or verify ESP32 hardware.

## Planned display content

- Clock, date, calendar, weather, and forecast
- Indoor temperature, humidity, and optional pressure
- Air quality, sunrise/sunset, and moon phase
- Pixel art, custom messages, and system status
- Regional disaster notices after source coverage and freshness are verified

Markets, sports, aircraft tracking, PC telemetry, and flight-simulator telemetry are out of scope for the current plan.

## Hardware bring-up plan

```mermaid
flowchart TD
    A[Identify ESP32 board and panel] --> B[Verify panel connector, driver, scan, and logic]
    B --> C[Measure 5 V supply and panel current]
    C --> D[Confirm buffers and common ground]
    D --> E[Add one verified GPIO profile]
    E --> F[Display-only test at low brightness]
    F --> G[Add sensors, network, browser UI, then alerts]
```

Before connecting hardware, verify the board's exact ESP32 model and exposed pins. Confirm panel markings, HUB75 connector orientation, driver IC, row scan configuration, input logic requirements, and worst-case current. Use a separate panel supply sized from measured requirements, join grounds, and do not feed panel current through the ESP32 board. Validate buffer direction and enable wiring before powering the panel. Start with low brightness and a current-limited supply.

Do not copy pin mappings from examples: board labels and available GPIOs differ. Do not connect a buzzer signal until its input voltage and trigger behavior are known. See [hardware and power notes](docs/architecture.md#2-bring-up-power-and-display).

## Contributions and development

Contributions are welcome. For hardware changes, include exact board and panel model, wiring diagram, measured supply voltage/current, and test conditions. Keep unverified settings marked as provisional. Avoid committing credentials, local build output, or generated IDE files.

Suggested first contributions:

1. Record verified ESP32 and panel specifications.
2. Add native tests for rendering, timer rollover, and widget scheduling.
3. Implement device startup and serial diagnostics with matrix outputs disabled.
4. Bring up the panel only after the wiring profile is reviewed against measured hardware.

See [docs/architecture.md](docs/architecture.md) for implementation phases, acceptance criteria, and API plans. See [design/OpenRadar.html](design/OpenRadar.html) for the sample-data UI prototype.

## Safety and reliability

OpenRadar is an experimental hobby project. Public alert feeds can be delayed, incomplete, unavailable, or outside their intended area. The display and buzzer must not replace official warning channels or life-safety equipment. Clearly show data source, age, and unavailable status. Keep the buzzer disabled until event validation, expiry, and quiet-hour behavior have been tested.

## License

See [LICENSE](LICENSE). Design assets and third-party dependencies may have separate terms; check their source licenses before reuse.
