
#include <Arduino.h>

// UNO R4 Minima
// 64x32 HUB75 RGB LED matrix
// Standard 1/16 scan

constexpr uint8_t WIDTH = 64;
constexpr uint8_t ROWS = 16;
constexpr uint8_t BITS = 5;
constexpr uint8_t SLOTS = (1u << BITS) - 1;

constexpr uint16_t SLOT_US = 6;

constexpr uint8_t BRIGHTNESS = 180;
constexpr uint8_t LEFT_BRIGHTNESS = 255;
constexpr uint8_t RIGHT_BRIGHTNESS = 13;

// Animation configuration
constexpr bool ANIMATE = false;
constexpr uint32_t ANIMATION_MS = 50;

// Pin configuration
constexpr uint8_t RGB_PINS[] = {2, 3, 4, 5, 6, 7};
constexpr uint8_t ROW_PINS[] = {8, 9, 10, 11};

// Fast GPIO using RA4M1 port registers
struct FastPin {
  volatile uint32_t *reg;
  uint32_t mask;

  void begin(uint8_t pin, bool initial = false) {
    digitalWrite(pin, initial ? HIGH : LOW);
    pinMode(pin, OUTPUT);
    digitalWrite(pin, initial ? HIGH : LOW);

    uint32_t p = g_pin_cfg[pin].pin;

    reg = reinterpret_cast<volatile uint32_t *>(
      reinterpret_cast<uintptr_t>(&R_PORT0->PCNTR3)
      + (p >> 8) * 0x20u
    );

    mask = 1u << (p & 0xffu);
  }

  inline void high() const {
    *reg = mask;
  }

  inline void low() const {
    *reg = mask << 16;
  }

  inline void write(bool v) const {
    *reg = v ? mask : mask << 16;
  }
};

FastPin rgb[6];
FastPin addr[4];
FastPin clk, lat, oe;

// PWM bit-plane buffer
uint8_t planes[BITS][WIDTH];

uint8_t phase = 0;
uint32_t lastAnimation = 0;

// Generate rainbow and brightness gradient
void generateGradient() {
  for (uint8_t x = 0; x < WIDTH; ++x) {

    // Horizontal rainbow hue
    uint16_t h = (
      uint16_t(x) * 1536u / WIDTH +
      uint16_t(phase) * 6u
    ) % 1536u;

    uint8_t f = h & 255u;

    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;

    // HSV to RGB conversion
    switch (h >> 8) {
      case 0:
        r = 255;
        g = f;
        break;

      case 1:
        r = 255 - f;
        g = 255;
        break;

      case 2:
        g = 255;
        b = f;
        break;

      case 3:
        g = 255 - f;
        b = 255;
        break;

      case 4:
        r = f;
        b = 255;
        break;

      default:
        r = 255;
        b = 255 - f;
        break;
    }

    // Linear brightness gradient
    // Maximum on left, minimum on right
    uint16_t brightness = (
      uint16_t(LEFT_BRIGHTNESS) * (WIDTH - 1 - x) +
      uint16_t(RIGHT_BRIGHTNESS) * x
    ) / (WIDTH - 1);

    // Apply brightness and convert to 4-bit PWM
    r = (uint32_t(r) * brightness * SLOTS + 32512u)
        / 65025u;

    g = (uint32_t(g) * brightness * SLOTS + 32512u)
        / 65025u;

    b = (uint32_t(b) * brightness * SLOTS + 32512u)
        / 65025u;

    // Generate PWM bit planes
    // Same colour for upper and lower panel halves
    for (uint8_t bit = 0; bit < BITS; ++bit) {
      uint8_t m = 1u << bit;

      planes[bit][x] =
        ((r & m) ? 0x09 : 0) |
        ((g & m) ? 0x12 : 0) |
        ((b & m) ? 0x24 : 0);
    }
  }
}

// Shift one PWM bit plane into the panel
void shiftPlane(uint8_t bit) {
  for (uint8_t x = 0; x < WIDTH; ++x) {
    uint8_t v = planes[bit][x];

    for (uint8_t i = 0; i < 6; ++i) {
      rgb[i].write(v & (1u << i));
    }

    clk.high();

    __NOP();
    __NOP();
    __NOP();
    __NOP();

    clk.low();

    __NOP();
    __NOP();
    __NOP();
    __NOP();
  }
}

// Scan all 16 row addresses
void scanSlot(uint8_t bit) {

  // Disable LED output while shifting
  oe.high();

  // Shift once because every row is identical
  shiftPlane(bit);

  constexpr uint16_t ON_US =
    (SLOT_US * BRIGHTNESS + 127u) / 255u;

  for (uint8_t row = 0; row < ROWS; ++row) {

    // Select row address
    for (uint8_t i = 0; i < 4; ++i) {
      addr[i].write(row & (1u << i));
    }

    // Latch pixel data
    lat.high();

    __NOP();
    __NOP();
    __NOP();
    __NOP();

    lat.low();

    // Allow row decoder to settle
    delayMicroseconds(1);

    // Enable LEDs
    if (ON_US) {
      oe.low();
      delayMicroseconds(ON_US);
      oe.high();
    }

    // Maintain constant slot duration
    if (SLOT_US > ON_US) {
      delayMicroseconds(SLOT_US - ON_US);
    }
  }
}

void setup() {

  // Keep display disabled during initialization
  oe.begin(A0, true);

  for (uint8_t i = 0; i < 6; ++i) {
    rgb[i].begin(RGB_PINS[i]);
  }

  for (uint8_t i = 0; i < 4; ++i) {
    addr[i].begin(ROW_PINS[i]);
  }

  clk.begin(12);
  lat.begin(13);

  generateGradient();
}

void loop() {

  // Distributed PWM sequence:
  // 3,2,3,1,3,2,3,0,3,2,3,1,3,2,3

  for (uint8_t slot = 1; slot <= SLOTS; ++slot) {

    uint8_t n = slot;
    uint8_t bit = BITS - 1;

    while (!(n & 1u)) {
      n >>= 1;
      --bit;
    }

    scanSlot(bit);
  }

  // Optional rainbow animation
  if (ANIMATE &&
      millis() - lastAnimation >= ANIMATION_MS) {

    lastAnimation = millis();

    ++phase;

    generateGradient();
  }
}
