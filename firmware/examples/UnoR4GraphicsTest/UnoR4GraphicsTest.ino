// Animated 64 x 32 HUB75 test for UNO R4 Minima, using the same wiring
// as UnoR4MatrixTest. Keep the separate 5 V panel supply and common ground.
// R1/G1/B1: D2/D3/D4, R2/G2/B2: D5/D6/D7, A/B/C/D: D8/D9/D10/D11.
// CLK: D12, LAT: D13, OE: A0. Panel E remains disconnected.
// Timer-driven refresh uses 64 colours and fast UNO R4 port writes.

#include <FspTimer.h>

const int R1 = 2, G1 = 3, BLUE1 = 4;
const int R2 = 5, G2 = 6, BLUE2 = 7;
const int ROW_A = 8, ROW_B = 9, ROW_C = 10, ROW_D = 11;
const int CLK = 12, LAT = 13, OE = A0;

// Each byte stores two bits per channel: red 0-1, green 2-3, blue 4-5.
// Two framebuffers let the timer refresh one while loop() paints the other.
uint8_t buffers[2][32][64];
uint8_t (*pixels)[64] = buffers[1];
volatile uint8_t front = 0;
volatile bool frameReady = false;
FspTimer scanTimer;
bool whiteTest = false;
unsigned long whiteStarted = 0;
const unsigned long WHITE_TEST_MS = 5000;
void scanRow(timer_callback_args_t *);

bool startScanTimer() {
  uint8_t type;
  int8_t channel = FspTimer::get_available_timer(type);
  if (channel < 0) return false;
  return scanTimer.begin(TIMER_MODE_PERIODIC, type, channel, 5000.0f, 0.0f, scanRow) &&
         scanTimer.setup_overflow_irq() && scanTimer.open() && scanTimer.start();
}

void setup() {
  pinMode(OE, OUTPUT);
  digitalWrite(OE, HIGH);
  const int outputs[] = {R1, G1, BLUE1, R2, G2, BLUE2,
                         ROW_A, ROW_B, ROW_C, ROW_D, CLK, LAT};
  for (int pin : outputs) pinMode(pin, OUTPUT);
  digitalWrite(CLK, LOW);
  digitalWrite(LAT, LOW);
  Serial.begin(115200);
  if (!startScanTimer()) Serial.println("Display timer setup failed");
  Serial.println("Send W for a five-second full-white brightness test.");
}

// Pack three brightness levels (0 to 3) into one pixel.
uint8_t rgb(int red, int green, int blue) {
  return red | (green << 2) | (blue << 4);
}

// A small sine lookup table avoids expensive trigonometry for every pixel.
const uint8_t sineWave[64] = {15, 16, 18, 19, 21, 22, 23, 25, 26, 27, 27, 28, 29, 29, 30, 30, 30, 30, 30, 29, 29, 28, 27, 27, 26, 25, 23, 22, 21, 19, 18, 16, 15, 14, 12, 11, 9, 8, 7, 5, 4, 3, 3, 2, 1, 1, 0, 0, 0, 0, 0, 1, 1, 2, 3, 3, 4, 5, 7, 8, 9, 11, 12, 14};

uint8_t waveAt(unsigned long position) {
  return sineWave[position % 64];
}

// Cycle smoothly through red, yellow, green, cyan, blue and violet.
uint8_t rainbow(unsigned long hue) {
  int step = hue % 18;
  int blend = step % 3;
  switch (step / 3) {
    case 0: return rgb(3, blend, 0);
    case 1: return rgb(3-blend, 3, 0);
    case 2: return rgb(0, 3, blend);
    case 3: return rgb(0, 3-blend, 3);
    case 4: return rgb(blend, 0, 3);
    default: return rgb(3, 0, 3-blend);
  }
}

// Draw only pixels that fit on the panel.
void pixel(int x, int y, uint8_t colour) {
  if (x >= 0 && x < 64 && y >= 0 && y < 32)
    pixels[y][x] = colour;
}

// Six visual tests, each shown for ten seconds.
void drawFrame(unsigned long now) {
  // All three RGB channels at their highest PWM level on every pixel.
  if (whiteTest) {
    memset(pixels, 63, sizeof(buffers[0]));
    return;
  }
  unsigned long frame = now / 40;
  int scene = (now / 10000) % 6;
  int sweepX = (int)waveAt(frame) - 15;
  int sweepY = (int)waveAt(frame + 16) - 15;
  for (int y = 0; y < 32; y++) {
    for (int x = 0; x < 64; x++) {
      uint8_t colour = 0;
      int dx = x - 32, dy = y - 16;
      int distance = max(abs(dx), abs(dy));
      if (scene == 0) {
        // Neon plasma: two moving waves combine into flowing colour bands.
        int mix = waveAt(x*2 + frame) + waveAt(y*3 + frame*2) +
                  waveAt(x+y+frame*3);
        colour = rainbow(mix / 3);
      } else if (scene == 1) {
        // Infinite tunnel: concentric diamonds move toward the screen edges.
        int radius = abs(dx) + abs(dy);
        int band = (radius + 80 - (frame % 80)) % 10;
        int light = band < 2 ? 3 : (band < 4 ? 1 : 0);
        colour = rgb(light, light / 3, min(light*2, 3));
      } else if (scene == 2) {
        // Radar screen with dim rings, a green sweep, and crosshairs.
        int r2 = dx*dx + dy*dy;
        if (r2 < 225) {
          if (abs(r2 - 25) < 5 || abs(r2 - 100) < 10 ||
              abs(r2 - 196) < 15 || dx == 0 || dy == 0)
            colour = rgb(0, 1, 0);
          int dot = dx*sweepX + dy*sweepY;
          int cross = dx*sweepY - dy*sweepX;
          if (dot >= 0 && cross >= 0 && cross < 85)
            colour = rgb(0, cross < 28 ? 3 : 2, 1);
        }
      } else if (scene == 3) {
        // Aurora curtains with layered green, cyan and violet light.
        int height = 5 + waveAt(x*2 + frame)/3;
        int d = abs(y-height);
        if (d < 5) colour = rgb(0, 3-d/2, 2);
        int second = 14 + waveAt(x*3 + frame*2)/3;
        int d2 = abs(y-second);
        if (d2 < 4) colour = rgb(2, 1, 3-d2/2);
        if ((x*11 + y*17) % 83 == 0 && colour == 0)
          colour = rgb(1,1,1);
      } else if (scene == 4) {
        // Digital rain: staggered columns with bright heads and fading tails.
        if (x % 3 == 0) {
          int head = (frame + x*13) % 42;
          int trail = (head - y + 42) % 42;
          if (trail < 2) colour = rgb(2,3,2);
          else if (trail < 5) colour = rgb(0,2,0);
          else if (trail < 9) colour = rgb(0,1,0);
        }
      } else {
        // Coloured ring pulses and a small star field.
        if ((x*13 + y*19 + frame/3) % 71 == 0) colour = rgb(1,1,2);
        if ((distance + frame/2) % 10 < 2)
          colour = rainbow(distance/2 + frame/4);
      }
      pixels[y][x] = colour;
    }
  }

  if (scene == 2) {
    // Small target blips glow where the sweep passes.
    pixel(27, 9, rgb(1,3,1));
    pixel(40, 18, rgb(1,3,1));
    pixel(34, 25, rgb(1,3,1));
    pixel(28, 9, rgb(0,2,0));
    pixel(41, 18, rgb(0,2,0));
  }
}

// UNO R4 Minima port 1 contains all six RGB signals and the clock.
// PCNTR3 sets pins with its lower 16 bits and clears pins with its upper 16 bits.
const uint32_t RGB_MASK = (1u << 5) | (1u << 4) | (1u << 3) |
                          (1u << 2) | (1u << 6) | (1u << 7);
const uint32_t CLOCK_MASK = 1u << 10;

// Map the two RGB pixels to hardware pins and clock them simultaneously.
void shiftPixels(uint8_t upper, uint8_t lower, int plane) {
  upper >>= plane;
  lower >>= plane;
  uint32_t data = ((upper & 1u) << 5) |
                  ((upper & 4u) << 2) |
                  ((upper & 16u) >> 1) |
                  ((lower & 1u) << 2) |
                  ((lower & 4u) << 4) |
                  ((lower & 16u) << 3);
  // Update the RGB pins without changing other outputs on the port.
  R_PORT1->PCNTR3 = data | ((RGB_MASK & ~data) << 16);
  __NOP(); __NOP(); __NOP(); __NOP();
  R_PORT1->PCNTR3 = CLOCK_MASK;
  __NOP(); __NOP(); __NOP(); __NOP();
  R_PORT1->PCNTR3 = CLOCK_MASK << 16;
}

// The timer interrupt refreshes one row at a fixed interval, even while loop draws.
void scanRow(timer_callback_args_t *) {
  static uint8_t row = 0;
  static uint8_t slot = 0;
  int plane = slot == 0 ? 0 : 1; // High bit gets two slots.
  digitalWrite(OE, HIGH);
  if (row == 0 && slot == 0 && frameReady) {
    front = 1 - front;
    frameReady = false;
  }
  for (int x = 0; x < 64; x++) {
    uint8_t upper = buffers[front][row][x];
    uint8_t lower = buffers[front][row + 16][x];
    shiftPixels(upper, lower, plane);
  }
  digitalWrite(ROW_A, row & 1 ? HIGH : LOW);
  digitalWrite(ROW_B, row & 2 ? HIGH : LOW);
  digitalWrite(ROW_C, row & 4 ? HIGH : LOW);
  digitalWrite(ROW_D, row & 8 ? HIGH : LOW);
  digitalWrite(LAT, HIGH);
  digitalWrite(LAT, LOW);
  digitalWrite(OE, LOW);
  // Keep the row visible until the next timer interrupt.
  if (++slot == 3) {
    slot = 0;
    row = (row + 1) % 16;
  }
}

void loop() {
  static unsigned long lastFrame = 0;
  static bool firstFrame = true;
  unsigned long now = millis();
  if (Serial.available()) {
    char command = Serial.read();
    if ((command == 'W' || command == 'w') && !whiteTest) {
      whiteStarted = now;
      whiteTest = true;
      Serial.println("Full white for 5 seconds");
    }
  }
  if (whiteTest && now - whiteStarted >= WHITE_TEST_MS) {
    whiteTest = false;
    Serial.println("Brightness test finished");
  }
  // Never overwrite the pending frame before the timer has displayed it.
  if (!frameReady && (firstFrame || now - lastFrame >= 40)) {
    pixels = buffers[1 - front];
    drawFrame(now);
    // Publish the completed image for swapping at the next frame boundary.
    __DMB();
    frameReady = true;
    firstFrame = false;
    lastFrame = now;
  }
}
