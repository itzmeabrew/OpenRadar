#pragma once

namespace pins
{
    // OpenRadar Cuprio revision 206, 38-pin carrier. Verify physical module and panel before enabling output.
    // These constants name the ESP32 pins wired to each HUB75 color signal.
    constexpr int R1 = 23, G1 = 19, BLUE1 = 18;
    constexpr int R2 = 17, G2 = 16, BLUE2 = 32;
    // A through D select one of the panel's multiplexed row groups.
    constexpr int A = 33, B = 25, C = 26, D = 4;
    // CLK shifts pixel data, LAT latches a row, OE blanks the panel, ENABLE controls the buffer.
    constexpr int CLK = 27, LAT = 14, OE = 13, ENABLE = 12;
    // Shared I2C bus, room sensor data, and buzzer output pins.
    constexpr int SDA = 21, SCL = 22, DHT = 15, BUZZER = 2;
    // PCF8574 address with A0, A1 and A2 tied to GND.
    constexpr int KEYPAD_ADDRESS = 0x20;
    // Input-only GPIO34 needs an external pull-up to 3.3 V.
    // J1 pin 5 routes this signal to J12 pin 3 with R5 (10 kΩ to 3.3 V).
    constexpr int KEYPAD_INTERRUPT = 34;
}
