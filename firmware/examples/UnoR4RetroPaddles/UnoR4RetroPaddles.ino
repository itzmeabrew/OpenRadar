// Self-playing retro paddle game for UNO R4 Minima, using the same wiring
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

// Colours use two bits each for red, green and blue.
const uint8_t WHITE = 63, CYAN = 60, ORANGE = 11, DIM = 5;
const char *digits[] = {"75557","26227","71747","71717","55711",
                        "74717","74757","71111","75757","75717"};

int ballX = 32, ballY = 19, velocityX = 1, velocityY = 1;
int leftY = 17, rightY = 17;
int leftScore = 0, rightScore = 0;
unsigned long serveStarted = 0;
bool serving = true;

void pixel(int x, int y, uint8_t colour) {
  if (x >= 0 && x < 64 && y >= 0 && y < 32) pixels[y][x] = colour;
}

void digit(int value, int x, uint8_t colour) {
  for (int row = 0; row < 5; row++)
    for (int col = 0; col < 3; col++)
      if ((digits[value][row] - '0') & (4 >> col))
        pixel(x + col, 1 + row, colour);
}

// Move one pixel towards the target. Paddles have a limited reaction speed.
int follow(int position, int target) {
  if (position < target) position++;
  else if (position > target) position--;
  return constrain(position, 9, 25);
}

void updateGame(unsigned long now) {
  // Stop briefly after a point so the scoreboard is readable.
  if (serving) {
    if (now - serveStarted < 1300) return;
    serving = false;
  }

  // Occasionally delay a paddle to make the automatic game score points.
  static unsigned long tick = 0;
  tick++;
  if (tick % 5 != 0) leftY = follow(leftY, ballY - 2);
  if (tick % 4 != 0) rightY = follow(rightY, ballY - 2);

  ballX += velocityX;
  ballY += velocityY;
  if (ballY <= 8 || ballY >= 30) {
    ballY = constrain(ballY, 8, 30);
    velocityY = -velocityY;
  }

  if (ballX == 4 && velocityX < 0 &&
      ballY >= leftY && ballY < leftY + 6) velocityX = 1;
  if (ballX == 59 && velocityX > 0 &&
      ballY >= rightY && ballY < rightY + 6) velocityX = -1;

  if (ballX < 0 || ballX > 63) {
    if (ballX < 0) rightScore = (rightScore + 1) % 100;
    else leftScore = (leftScore + 1) % 100;
    velocityX = ballX < 0 ? -1 : 1;
    velocityY = tick % 2 ? 1 : -1;
    ballX = 32;
    ballY = 19;
    serveStarted = now;
    serving = true;
  }
}

void drawFrame() {
  memset(pixels, 0, sizeof(buffers[0]));
  // Two-digit scores and a dashed centre line.
  digit(leftScore / 10, 19, CYAN);
  digit(leftScore % 10, 23, CYAN);
  digit(rightScore / 10, 38, ORANGE);
  digit(rightScore % 10, 42, ORANGE);
  for (int x = 0; x < 64; x++) pixel(x, 7, DIM);
  for (int y = 9; y < 32; y += 4) {
    pixel(31, y, DIM);
    pixel(31, y + 1, DIM);
  }
  for (int i = 0; i < 6; i++) {
    pixel(3, leftY + i, CYAN);
    pixel(60, rightY + i, ORANGE);
  }
  pixel(ballX, ballY, WHITE);
  pixel(ballX + 1, ballY, WHITE);
  pixel(ballX, ballY + 1, WHITE);
  pixel(ballX + 1, ballY + 1, WHITE);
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
  unsigned long now = millis();
  if (!frameReady && now - lastFrame >= 55) {
    lastFrame = now;
    updateGame(now);
    pixels = buffers[1 - front];
    drawFrame();
    __DMB();
    frameReady = true;
  }
}
