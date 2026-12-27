// OpenRadar font bitmap viewer for UNO R4 Minima, using the same wiring
// as UnoR4MatrixTest. Keep the separate 5 V panel supply and common ground.
// R1/G1/B1: D2/D3/D4, R2/G2/B2: D5/D6/D7, A/B/C/D: D8/D9/D10/D11.
// CLK: D12, LAT: D13, OE: A0. Panel E remains disconnected.
// Uses the OpenRadar glyph shapes and the tested timer-driven scanner.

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
}

// Font masks copied from firmware/src/services/Graphics.cpp.
// Recopy them if the OpenRadar font changes.
const char characters[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ :.-/%!";
const char* const masks[] = {
    "75557", "26227", "71747", "71717", "55711", "74717", "74757",
    "71111", "75757", "75717",
    "25755", "65656", "34443", "65556", "74647", "74644", "34553",
    "55755", "72227", "11152", "55655", "44447", "07555", "65555",
    "25552", "65644", "25573", "65655", "34216", "72222", "55557",
    "55552", "55775", "55255", "55222", "71247",
    "00000", "02020", "00002", "00700", "11244", "51245", "22202"
};

void drawGlyph(char ch, int x, int y, int scale, uint8_t colour) {
  const unsigned specialM[] = {17, 27, 21, 17, 17};
  const char *found = strchr(characters, ch);
  if (!found) return;
  for (int row = 0; row < 5; row++) {
    unsigned bits = ch == 'M' ? specialM[row] : masks[found - characters][row] - '0';
    int width = ch == 'M' ? 5 : 3;
    for (int col = 0; col < width; col++)
      if (bits & (1 << (width - col - 1)))
        for (int dy = 0; dy < scale; dy++)
          for (int dx = 0; dx < scale; dx++) {
            int px = x + col * scale + dx, py = y + row * scale + dy;
            if (px >= 0 && px < 64 && py >= 0 && py < 32)
              pixels[py][px] = colour;
          }
  }
}

void drawText(const char *text, int x, int y, int scale, uint8_t colour) {
  while (*text) {
    char ch = *text++;
    drawGlyph(ch, x, y, scale, colour);
    x += (ch == 'M' ? 6 : 4) * scale;
  }
}

// Each page remains visible for eight seconds. Space is represented by the
// empty gap between 9 and colon on page one.
void drawFrame(unsigned long now) {
  memset(pixels, 0, sizeof(buffers[0]));
  int page = (now / 8000) % 4;
  if (page == 0) {
    drawText("01234567", 0, 1, 2, 63);
    drawText("89 :.-/%!", 0, 19, 2, 63);
  } else if (page == 1) {
    drawText("ABCDEFGH", 0, 1, 2, 63);
    drawText("IJKLMNO", 0, 19, 2, 63);
  } else if (page == 2) {
    drawText("PQRSTUVW", 0, 1, 2, 63);
    drawText("XYZ", 0, 19, 2, 63);
  } else {
    drawText("12:34", 10, 1, 3, 63);
    drawText("OPENRADAR", 14, 22, 1, 47);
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
  // Never overwrite the pending frame before the timer has displayed it.
  if (!frameReady && (firstFrame || now - lastFrame >= 250)) {
    pixels = buffers[1 - front];
    drawFrame(now);
    // Publish the completed image for swapping at the next frame boundary.
    __DMB();
    frameReady = true;
    firstFrame = false;
    lastFrame = now;
  }
}
