# OpenRadar

Wi-Fi enabled RGB LED matrix desktop dashboard for ESP32. Firmware and design are under active development.

## Project layout

- `firmware/` PlatformIO C++ firmware and native simulator
- `design/` UI source, prototype, and screenshots
- `docs/` architecture and development plan

## Build native simulator

From `firmware/`:

```powershell
pio run -e native
pio run -e native -t exec
```

The simulator validates display and widget logic. ESP32 device firmware and GPIO assignments remain pending hardware verification.
