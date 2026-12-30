#include <Arduino.h>

// UNO R4 Minima, standard 64x32 HUB75, 1/16 scan.
// Horizontal gradient: identical pixel data on every row.
constexpr uint8_t WIDTH = 64;
constexpr uint8_t ROWS = 16;
constexpr uint8_t BITS = 4;
constexpr uint8_t SLOTS = (1u << BITS) - 1;
constexpr uint16_t SLOT_US = 12;
constexpr uint8_t BRIGHTNESS = 180;
constexpr bool ANIMATE = false; // Enable after confirming stable output.
constexpr uint32_t ANIMATION_MS = 50;
constexpr uint8_t RGB_PINS[] = {2,3,4,5,6,7};
constexpr uint8_t ROW_PINS[] = {8,9,10,11};

struct FastPin {
  volatile uint32_t *reg;
  uint32_t mask;
  void begin(uint8_t pin, bool initial = false) {
    digitalWrite(pin, initial ? HIGH : LOW);
    pinMode(pin, OUTPUT);
    digitalWrite(pin, initial ? HIGH : LOW);
    uint32_t p = g_pin_cfg[pin].pin;
    reg = reinterpret_cast<volatile uint32_t *>(
      reinterpret_cast<uintptr_t>(&R_PORT0->PCNTR3) + (p >> 8) * 0x20u);
    mask = 1u << (p & 0xffu);
  }
  inline void high() const { *reg = mask; }
  inline void low() const { *reg = mask << 16; }
  inline void write(bool v) const { *reg = v ? mask : mask << 16; }
};
FastPin rgb[6], addr[4], clk, lat, oe;
uint8_t planes[BITS][WIDTH];
uint8_t phase = 0;
uint32_t lastAnimation = 0;

void generateGradient() {
  for (uint8_t x = 0; x < WIDTH; ++x) {
    uint16_t h = (uint16_t(x) * 1536u / WIDTH + uint16_t(phase) * 6u) % 1536u;
    uint8_t f = h & 255u;
    uint8_t r = 0, g = 0, b = 0;
    switch (h >> 8) {
      case 0: r=255; g=f; break;
      case 1: r=255-f; g=255; break;
      case 2: g=255; b=f; break;
      case 3: g=255-f; b=255; break;
      case 4: r=f; b=255; break;
      default: r=255; b=255-f; break;
    }
    r = (uint16_t(r)*SLOTS+127)/255;
    g = (uint16_t(g)*SLOTS+127)/255;
    b = (uint16_t(b)*SLOTS+127)/255;
    for (uint8_t bit=0; bit<BITS; ++bit) {
      uint8_t m=1u<<bit;
      planes[bit][x] = ((r&m)?0x09:0) | ((g&m)?0x12:0) | ((b&m)?0x24:0);
    }
  }
}

void shiftPlane(uint8_t bit) {
  for (uint8_t x=0; x<WIDTH; ++x) {
    uint8_t v=planes[bit][x];
    for (uint8_t i=0; i<6; ++i) rgb[i].write(v & (1u<<i));
    clk.high();
    __NOP(); __NOP(); __NOP(); __NOP();
    clk.low();
    __NOP(); __NOP(); __NOP(); __NOP();
  }
}

void scanSlot(uint8_t bit) {
  oe.high();
  shiftPlane(bit); // Once for all 16 row addresses, not once per row.
  constexpr uint16_t ON_US = (SLOT_US * BRIGHTNESS + 127u)/255u;
  for (uint8_t row=0; row<ROWS; ++row) {
    for (uint8_t i=0; i<4; ++i) addr[i].write(row & (1u<<i));
    lat.high();
    __NOP(); __NOP(); __NOP(); __NOP();
    lat.low();
    // Allow row decoder and output latch to settle before enabling LEDs.
    delayMicroseconds(1);
    if (ON_US) {
      oe.low();
      delayMicroseconds(ON_US);
      oe.high();
    }
    if (SLOT_US > ON_US) delayMicroseconds(SLOT_US-ON_US);
  }
}

void setup() {
  oe.begin(A0, true);
  for (uint8_t i=0; i<6; ++i) rgb[i].begin(RGB_PINS[i]);
  for (uint8_t i=0; i<4; ++i) addr[i].begin(ROW_PINS[i]);
  clk.begin(12); lat.begin(13);
  generateGradient();
}

void loop() {
  // Distributed equal-duration PWM: for 4 bits, planes occur 8,4,2,1 times.
  // Sequence: 3,2,3,1,3,2,3,0,3,2,3,1,3,2,3.
  for (uint8_t slot=1; slot<=SLOTS; ++slot) {
    uint8_t n=slot, bit=BITS-1;
    while (!(n&1u)) { n >>= 1; --bit; }
    scanSlot(bit);
  }
  if (ANIMATE && millis()-lastAnimation >= ANIMATION_MS) {
    lastAnimation=millis();
    ++phase;
    generateGradient();
  }
}
