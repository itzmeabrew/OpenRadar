#include <FspTimer.h>
#include <math.h>
// Offline OpenRadar screen demo for Arduino UNO R4 Minima.
// HUB75 wiring matches UnoR4MatrixTest; power the panel separately and join grounds.


#include "ScenePalette.h"
#include "F1Palette.h"
#include "FlightImage.h"

// HUB75 signal pins used by the existing UNO R4 prototype.
const int R1 = 2, G1 = 3, BLUE1 = 4;
const int R2 = 5, G2 = 6, BLUE2 = 7;
const int ROW_A = 8, ROW_B = 9, ROW_C = 10, ROW_D = 11;
const int CLK = 12, LAT = 13, OE = A0;
// At brightness 255, the target base dwell is 48 cycles (1 us at 48 MHz).
// The highest bit uses two nominal 32 us slots to keep each pulse short.
const uint16_t BASE_CYCLES = 48;
volatile uint8_t brightness = 200;  // Global panel duty, from 0 to 255.
const uint8_t RGB_PLANES = 7;
const uint8_t SCAN_SLOTS = 8; // Plane 6 is repeated twice for its full weight.
const float SCAN_FREQUENCY_HZ = 12800.0f; // 128 slots per frame, nominal 100 Hz.

// Drawing is independent of scanning. One RGB888/RGB777 drawing buffer and two
// packed RGB bit-plane buffers avoid reading pixels mid-render or mid-frame.
// Three bytes are enough for either a source RGB888 pixel or an output RGB777
// pixel. Packing avoids consuming the Arduino core's reserved heap and stack.
struct Pixel {
  uint8_t bytes[3];
  Pixel &operator=(uint32_t color) {
    bytes[0] = uint8_t(color);
    bytes[1] = uint8_t(color >> 8);
    bytes[2] = uint8_t(color >> 16);
    return *this;
  }
  operator uint32_t() const {
    return uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16);
  }
};
static_assert(sizeof(Pixel) == 3, "Pixel must occupy three bytes");
Pixel drawBuffer[32][64];
Pixel (*pixels)[64] = drawBuffer;
// Each group of four pixels needs 24 bits (six RGB signals per pixel).
const uint8_t ROW_BYTES = 48;
uint8_t scanPlanes[2][RGB_PLANES][16][ROW_BYTES];
volatile uint8_t front = 0;
volatile bool frameReady = false;
FspTimer scanTimer;
void scanRow(timer_callback_args_t *);
bool startScanTimer() {
  uint8_t type;
  int8_t channel = FspTimer::get_available_timer(type);
  if (channel < 0) return false;
  return scanTimer.begin(TIMER_MODE_PERIODIC, type, channel, SCAN_FREQUENCY_HZ, 0.0f, scanRow) &&
         scanTimer.setup_overflow_irq() && scanTimer.open() && scanTimer.start();
}

// The RA4M1 Cortex-M4 DWT counter gives sub-microsecond PWM timing. Check it
// actually advances before the ISR uses it, so a missing counter cannot hang.
// This check does not measure physical pulse timing.
bool startCycleCounter() {
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  delayMicroseconds(1);
  return DWT->CYCCNT != 0;
}

const uint8_t SCREEN_COUNT = 20;
const uint8_t FLIGHT_SCREEN = 15;
const uint8_t F1_SCREEN = 10;
const uint32_t SCREEN_HOLD_MS = 10000UL;

uint8_t currentScreen = 0;
bool rotationPaused = false;
bool redrawRequested = true;
// Keep every scan slot enabled to avoid low-frequency brightness flicker.
uint32_t screenChangedAt = 0;
uint32_t lastFlightRender = 0;
uint32_t flightLoopTime = 0;
uint32_t flightPreviousTime = 0;
uint32_t f1AnimationStartedAt = 0;
uint32_t clockStartedAt[4] = { 0, 0, 0, 0 };
uint32_t clockLastMinute[4] = { 0, 0, 0, 0 };
bool clockStarted[4] = { false, false, false, false };
uint32_t focusStartedAt = 0;
uint32_t focusLastSecond = 0;
bool focusStarted = false;
uint32_t countdownStartedAt = 0;
uint32_t countdownLastMinute = 0;
bool countdownStarted = false;
uint32_t worldClockStartedAt = 0;
uint32_t worldClockLastMinute = 0;
bool worldClockStarted = false;
uint32_t musicStartedAt = 0;
uint32_t musicLastSecond = 0;
bool musicStarted = false;
uint32_t progressStartedAt[2] = { 0, 0 };
uint32_t progressLastStep[2] = { 0, 0 };
bool progressStarted[2] = { false, false };
uint32_t nextRaceStartedAt = 0;
uint32_t nextRaceLastMinute = 0;
bool nextRaceStarted = false;
// Flight text and map are decoded one at a time to save UNO R4 SRAM.
uint8_t flightImagePixels[30 * 37];

// A tiny 3 x 5 font keeps updated dates readable on the 64 x 32 panel.
const uint8_t FONT_3X5[36][5] = {
  {2, 5, 7, 5, 5}, // A
  {6, 5, 6, 5, 6}, // B
  {7, 4, 4, 4, 7}, // C
  {6, 5, 5, 5, 6}, // D
  {7, 4, 6, 4, 7}, // E
  {7, 4, 6, 4, 4}, // F
  {7, 4, 5, 5, 7}, // G
  {5, 5, 7, 5, 5}, // H
  {7, 2, 2, 2, 7}, // I
  {3, 1, 1, 5, 2}, // J
  {5, 5, 6, 5, 5}, // K
  {4, 4, 4, 4, 7}, // L
  {5, 7, 5, 5, 5}, // M
  {5, 6, 5, 3, 5}, // N
  {2, 5, 5, 5, 2}, // O
  {6, 5, 6, 4, 4}, // P
  {7, 5, 5, 7, 1}, // Q
  {6, 5, 6, 5, 5}, // R
  {7, 4, 7, 1, 7}, // S
  {7, 2, 2, 2, 2}, // T
  {5, 5, 5, 5, 7}, // U
  {5, 5, 5, 5, 2}, // V
  {5, 5, 7, 5, 5}, // W
  {5, 5, 2, 5, 5}, // X
  {5, 5, 2, 2, 2}, // Y
  {7, 1, 2, 4, 7}, // Z
  {7, 5, 5, 5, 7}, // 0
  {2, 6, 2, 2, 7}, // 1
  {7, 1, 7, 4, 7}, // 2
  {7, 1, 7, 1, 7}, // 3
  {5, 5, 7, 1, 1}, // 4
  {7, 4, 7, 1, 7}, // 5
  {7, 4, 7, 5, 7}, // 6
  {7, 1, 2, 2, 2}, // 7
  {7, 5, 7, 5, 7}, // 8
  {7, 5, 7, 1, 7}, // 9
};
// Distinct compact letter shapes requested for labels: lowercase m, uppercase
// N and W. Wider letters keep their shapes clear on the small panel font.
const uint8_t FONT_M_5X5[5] = { 27, 27, 21, 21, 21 };
const uint8_t FONT_N_4X5[5] = { 9, 13, 11, 9, 9 };
const uint8_t FONT_W_5X5[5] = { 17, 17, 21, 21, 10 };

const uint16_t CLOCK_START_MINUTE[4] = { 435, 720, 1122, 1350 };
const char *WEEKDAYS[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
const char *MONTHS[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                           "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };



// IEC 61966-2-1 inverse sRGB transfer function. Gamma 1.0 is the standard
// curve; the additional exponent adjusts the linear intensity for the panel.
float gammaAdjustment = 1.0f;
uint16_t srgbToPwm[256];
uint8_t redGain = 100, greenGain = 100, blueGain = 100;
// A stationary 4x4 Bayer threshold pattern. No frame counter or temporal dithering.
const uint8_t BAYER4[16] = {0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
bool ditheringEnabled = true;

void updateGammaTable(float adjustment) {
  gammaAdjustment = adjustment;
  for (int i = 0; i < 256; i++) {
    const float encoded = i / 255.0f;
    const float linear = encoded <= 0.04045f ? encoded / 12.92f
                     : powf((encoded + 0.055f) / 1.055f, 2.4f);
    srgbToPwm[i] = uint16_t(roundf(127.0f * 256.0f * powf(linear, adjustment)));
  }
}

// The lookup table retains eight fractional bits. Independent gains are linear
// light percentages, then the fixed spatial threshold selects a 7-bit level.
uint8_t quantizeChannel(uint8_t source, uint8_t gain, uint8_t threshold) {
  // The default calibration is the common path. Skip multiply/divide there.
  // Non-default gains still use the same rounded linear-light scaling.
  const uint32_t intensity = gain == 100 ? srgbToPwm[source]
      : (uint32_t(srgbToPwm[source]) * gain + 50u) / 100u;
  const uint32_t level = (intensity >> 8) + ((intensity & 255u) >= threshold);
  return uint8_t(level > 127u ? 127u : level);
}

// Color processing is completed before packing the inactive scan buffer.
void applyColorCorrection() {
  for (int y = 0; y < 32; y++) {
    for (int x = 0; x < 64; x++) {
      const uint32_t color = pixels[y][x];
      // Midpoint thresholds (8,24,...,248) avoid bias in the spatial average.
      const uint8_t threshold = ditheringEnabled ? 8 + 16 * BAYER4[((y & 3) << 2) | (x & 3)] : 128;
      // Use the same threshold for all channels so neutral gray stays neutral.
      const uint32_t r = quantizeChannel(color & 255, redGain, threshold);
      const uint32_t g = quantizeChannel((color >> 8) & 255, greenGain, threshold);
      const uint32_t b = quantizeChannel((color >> 16) & 255, blueGain, threshold);
      pixels[y][x] = r | (g << 7) | (b << 14);
    }
  }
}

uint32_t expandColor(uint8_t color) {
  // Legacy runtime and flight colors store only two bits per source channel.
  const uint32_t r = (color & 3) * 85u;
  const uint32_t g = ((color >> 2) & 3) * 85u;
  const uint32_t b = ((color >> 4) & 3) * 85u;
  return r | (g << 8) | (b << 16);
}

// Decode the original RGB888 sRGB artwork into the drawing buffer.
void drawPaletteFrame(const uint32_t *runs, const uint16_t *offsets, uint8_t frame) {
  uint16_t x = 0, y = 0;
  for (uint16_t i = offsets[frame]; i < offsets[frame + 1]; i++) {
    const uint32_t run = runs[i];
    const uint32_t colour = run & 0xFFFFFF;
    uint16_t remaining = run >> 24;
    // Fill each run in row-sized chunks; avoid division/modulo per pixel.
    while (remaining) {
      const uint8_t rowRoom = uint8_t(64 - x);
      const uint8_t chunk = uint8_t(remaining < rowRoom ? remaining : rowRoom);
      for (uint8_t col = 0; col < chunk; col++) pixels[y][x + col] = colour;
      remaining -= chunk;
      x += chunk;
      if (x == 64) { x = 0; y++; }
    }
  }
}

// Expand one stored flight image into a small scratch buffer.
void decodeFlightFrame(const uint8_t *runs, const uint16_t *offsets,
                       uint16_t frame, uint8_t *destination) {
  uint16_t output = 0;
  for (uint16_t i = offsets[frame]; i < offsets[frame + 1]; i += 2) {
    memset(destination + output, runs[i + 1], runs[i]);
    output += runs[i];
  }
}

// Runtime text retains the familiar compact color constants, expanded to 24-bit source sRGB.
void drawPixel(int x, int y, uint8_t colour) {
  if (x >= 0 && x < 64 && y >= 0 && y < 32) pixels[y][x] = expandColor(colour);
}

void fillArea(int x, int y, int width, int height, uint8_t colour) {
  // Clip once, then write a contiguous span without per-pixel bounds checks.
  const int left = max(0, x), top = max(0, y);
  const int right = min(64, x + width), bottom = min(32, y + height);
  if (left >= right || top >= bottom) return;
  const uint32_t source = expandColor(colour);
  for (int row = top; row < bottom; row++)
    for (int col = left; col < right; col++) pixels[row][col] = source;
}

int fontIndex(char value) {
  if (value >= 'A' && value <= 'Z') return value - 'A';
  if (value >= '0' && value <= '9') return 26 + value - '0';
  return -1;
}

int smallGlyphWidth(char glyph) {
  if (glyph == 'M' || glyph == 'm' || glyph == 'W' || glyph == 'w') return 5;
  if (glyph == 'N' || glyph == 'n') return 4;
  return 3;
}

int smallTextWidth(const char *text) {
  int width = 0;
  for (int i = 0; text[i]; i++) width += smallGlyphWidth(text[i]) + (i ? 1 : 0);
  return width;
}

void drawSmallText(const char *text, int x, int y, uint8_t colour) {
  for (int i = 0; text[i] != '\0'; x += smallGlyphWidth(text[i]) + 1, i++) {
    if (text[i] == ':') {
      drawPixel(x + 1, y + 1, colour);
      drawPixel(x + 1, y + 3, colour);
      continue;
    }
    const uint8_t *rows = nullptr;
    const int width = smallGlyphWidth(text[i]);
    if (text[i] == 'W' || text[i] == 'w') rows = FONT_W_5X5;
    else if (text[i] == 'M' || text[i] == 'm') rows = FONT_M_5X5;
    else if (text[i] == 'N' || text[i] == 'n') rows = FONT_N_4X5;
    else {
      const int glyph = fontIndex(text[i]);
      if (glyph >= 0) rows = FONT_3X5[glyph];
    }
    if (!rows) continue;
    for (int row = 0; row < 5; row++) {
      for (int col = 0; col < width; col++) {
        if (rows[row] & (1 << (width - col - 1))) {
          drawPixel(x + col, y + row, colour);
        }
      }
    }
  }
}

// All prominent numbers use a 6 x 12 cell, two-pixel strokes and a one-pixel gap.
// Small units and secondary information keep the compact 3 x 5 font.
const uint32_t VALUE_WHITE = 0xFFFBF8; // sRGB (248, 251, 255)
const uint32_t VALUE_AMBER = 0x92A0FF; // sRGB (255, 160, 146)
const uint32_t VALUE_GOLD = 0xACE0FF; // sRGB (255, 224, 172)
const uint32_t VALUE_GREEN = 0xD7FB79; // sRGB (121, 251, 215)

void fillValueArea(int x, int y, int width, int height, uint32_t colour) {
  const int left = max(0, x), top = max(0, y);
  const int right = min(64, x + width), bottom = min(32, y + height);
  if (left >= right || top >= bottom) return;
  for (int row = top; row < bottom; row++)
    for (int col = left; col < right; col++) pixels[row][col] = colour;
}

void drawValueSegments(int x, int y, uint8_t on, uint32_t colour) {
  const bool top = on & 0x01;
  const bool bottom = on & 0x08;
  // Beveled outer corners keep the two-pixel strokes and 6x12 cell size.
  if (top) {
    fillValueArea(x + 1, y, 4, 1, colour);
    fillValueArea(x, y + 1, 6, 1, colour);
  }
  if (bottom) {
    fillValueArea(x, y + 10, 6, 1, colour);
    fillValueArea(x + 1, y + 11, 4, 1, colour);
  }
  const int upperY = y + (top ? 1 : 0);
  const int upperHeight = top ? 5 : 6;
  const int lowerHeight = bottom ? 5 : 6;
  if (on & 0x02) fillValueArea(x + 4, upperY, 2, upperHeight, colour);
  if (on & 0x04) fillValueArea(x + 4, y + 6, 2, lowerHeight, colour);
  if (on & 0x10) fillValueArea(x, y + 6, 2, lowerHeight, colour);
  if (on & 0x20) fillValueArea(x, upperY, 2, upperHeight, colour);
  if (on & 0x40) fillValueArea(x, y + 5, 6, 2, colour);
}

void drawSevenSegmentDigit(int x, int y, uint8_t digit, uint32_t colour = VALUE_WHITE) {
  const uint8_t segments[10] = { 0x3f, 0x06, 0x5b, 0x4f, 0x66,
                                 0x6d, 0x7d, 0x07, 0x7f, 0x6f };
  if (digit == 1) {
    // A centered stem, cap and base give 1 the same visible height and width.
    fillValueArea(x + 2, y, 2, 12, colour);
    fillValueArea(x + 1, y + 1, 3, 2, colour);
    fillValueArea(x, y + 10, 6, 1, colour);
    fillValueArea(x + 1, y + 11, 4, 1, colour);
    return;
  }
  drawValueSegments(x, y, segments[digit % 10], colour);
}

int valueGlyphWidth(char glyph) {
  if (glyph == ':' || glyph == '.' || glyph == ',') return 2;
  if (glyph == 'K') return 3;
  return 6;
}

int valueTextWidth(const char *text) {
  int width = 0;
  for (int i = 0; text[i]; i++) width += valueGlyphWidth(text[i]) + (i ? 1 : 0);
  return width;
}

void drawValueText(const char *text, int x, int y, uint32_t colour = VALUE_WHITE) {
  for (int i = 0; text[i]; i++) {
    const char glyph = text[i];
    if (glyph >= '0' && glyph <= '9') {
      drawSevenSegmentDigit(x, y, glyph - '0', colour);
    } else if (glyph == ':') {
      fillValueArea(x, y + 3, 2, 2, colour);
      fillValueArea(x, y + 8, 2, 2, colour);
    } else if (glyph == '.') {
      fillValueArea(x, y + 10, 2, 2, colour);
    } else if (glyph == ',') {
      fillValueArea(x, y + 9, 2, 2, colour);
      fillValueArea(x, y + 11, 1, 1, colour);
    } else if (glyph == '+') {
      fillValueArea(x, y + 5, 6, 2, colour);
      fillValueArea(x + 2, y + 3, 2, 6, colour);
    } else if (glyph == 'P') {
      drawValueSegments(x, y, 0x73, colour);
    } else if (glyph == 'K') {
      // Units are labels, with the shared five-row typeface.
      for (int row = 0; row < 5; row++)
        for (int col = 0; col < 3; col++) {
          if (FONT_3X5['K' - 'A'][row] & (1 << (2 - col)))
            fillValueArea(x + col, y + 4 + row, 1, 1, colour);
        }
    }
    x += valueGlyphWidth(glyph) + 1;
  }
}

void drawCenteredValue(const char *text, int left, int width, int y, uint32_t colour = VALUE_WHITE) {
  drawValueText(text, left + (width - valueTextWidth(text)) / 2, y, colour);
}

uint8_t monthLength(uint16_t year, uint8_t month) {
  const uint8_t lengths[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
  if (month == 1 && (year % 4 == 0) && (year % 100 != 0 || year % 400 == 0)) return 29;
  return lengths[month];
}

// Clock art was drawn using manual LED intensity levels (0-63). Encode those
// levels as sRGB so standard gamma preserves the palette and adjustments affect it too.
const uint8_t clockIntensityToSrgb[64] = {
  0, 34, 50, 62, 71, 80, 87, 94, 100, 106, 111, 116, 121, 125, 130, 134,
  138, 142, 146, 149, 153, 156, 160, 163, 166, 169, 172, 175, 178, 181, 183, 186,
  189, 191, 194, 197, 199, 201, 204, 206, 209, 211, 213, 215, 218, 220, 222, 224,
  226, 228, 230, 232, 234, 236, 238, 240, 242, 244, 246, 248, 250, 251, 253, 255,
};
uint32_t clockRGB(uint8_t r, uint8_t g, uint8_t b) {
  return uint32_t(clockIntensityToSrgb[r]) | (uint32_t(clockIntensityToSrgb[g]) << 8)
         | (uint32_t(clockIntensityToSrgb[b]) << 16);
}

// Ten rows of scenery, separated from the clock by one fully dark row.
void drawClockLandscape(uint8_t scene) {
  const uint8_t sky[4][10][3] = {
    {{2,4,10},{3,5,12},{5,7,14},{8,9,15},{13,11,14},{20,14,11},{24,16,9},{16,11,8},{8,7,8},{4,5,7}},
    {{3,10,24},{3,12,26},{4,14,28},{5,16,30},{6,18,30},{8,20,29},{11,22,28},{12,22,26},{10,19,23},{7,15,20}},
    {{5,3,12},{7,4,15},{10,5,16},{15,6,16},{21,8,14},{28,11,12},{34,14,9},{25,10,8},{15,6,9},{7,4,8}},
    {{0,1,5},{0,1,6},{1,2,8},{1,2,9},{1,3,10},{2,4,11},{2,4,12},{2,4,10},{1,3,8},{1,2,6}}
  };
  const uint32_t farHill[4] = {clockRGB(6,10,13),clockRGB(8,19,14),clockRGB(9,6,12),clockRGB(3,5,11)};
  const uint32_t nearHill[4] = {clockRGB(3,7,8),clockRGB(4,12,6),clockRGB(5,3,7),clockRGB(1,2,5)};
  const uint8_t farHeight[9] = {8,6,4,7,8,6,5,7,8};
  const uint8_t nearHeight[9] = {9,8,9,7,8,9,7,8,9};
  for (int y = 0; y < 10; y++) {
    const uint8_t *color = sky[scene][y];
    for (int x = 0; x < 64; x++) pixels[22+y][x] = clockRGB(color[0],color[1],color[2]);
  }
  if (scene != 3) {
    const int sunX[3] = {29,33,48}, sunY[3] = {4,2,4};
    const uint32_t glow[3] = {clockRGB(30,17,6),clockRGB(28,30,18),clockRGB(44,14,5)};
    const uint32_t outerGlow[3] = {clockRGB(11,8,5),clockRGB(12,14,10),clockRGB(17,7,4)};
    const uint32_t sun[3] = {clockRGB(55,37,12),clockRGB(56,50,22),clockRGB(59,29,8)};
    for (int y = 0; y < 10; y++) for (int x = sunX[scene]-4; x <= sunX[scene]+4; x++) {
      const int dx = x-sunX[scene], dy = y-sunY[scene];
      const int distance = dx*dx + dy*dy;
      if (distance <= 5) pixels[22+y][x] = sun[scene];
      else if (distance <= 13) pixels[22+y][x] = glow[scene];
      else if (distance <= 30) pixels[22+y][x] = outerGlow[scene];
    }
    if (scene == 1) {
      for (int x = 5; x <= 15; x++) pixels[25][x] = clockRGB(18,25,31);
      for (int x = 7; x <= 12; x++) pixels[24][x] = clockRGB(24,31,36);
      for (int x = 47; x <= 57; x++) pixels[24][x] = clockRGB(17,24,30);
      for (int x = 50; x <= 54; x++) pixels[23][x] = clockRGB(24,31,36);
    }
  } else {
    // Lit crescent and sparse stars over the dark hills.
    for (int y = 0; y < 6; y++) for (int x = 47; x <= 53; x++) {
      const int dx = x-50, dy = y-2, cx = x-51, cy = y;
      if (dx*dx+dy*dy <= 9 && cx*cx+cy*cy > 5)
        pixels[22+y][x] = (dx*dx+dy*dy <= 5) ? clockRGB(36,44,52) : clockRGB(16,22,31);
    }
    const uint8_t stars[][2] = {{5,2},{14,0},{24,3},{31,1},{39,2},{60,1}};
    for (const auto &star : stars) pixels[22+star[1]][star[0]] = clockRGB(10,15,24);
    pixels[24][14] = clockRGB(19,24,32);
  }
  // Interpolate the two terrain silhouettes between eight-pixel landmarks.
  for (int x = 0; x < 64; x++) {
    const int segment = x/8, fraction = x%8;
    const int farY = (farHeight[segment]*(8-fraction)+farHeight[segment+1]*fraction)/8;
    const int nearY = (nearHeight[segment]*(8-fraction)+nearHeight[segment+1]*fraction)/8;
    for (int y = farY; y < 10; y++) pixels[22+y][x] = farHill[scene];
    for (int y = nearY; y < 10; y++) pixels[22+y][x] = nearHill[scene];
  }
}

// Clock demo runs at 60x speed: one simulated minute passes per real second.
void drawClockScene(uint8_t scene, uint32_t elapsedMinutes) {
  uint32_t totalMinutes = CLOCK_START_MINUTE[scene] + elapsedMinutes;
  uint16_t dayOffset = totalMinutes / 1440UL;
  const uint16_t minuteOfDay = totalMinutes % 1440UL;
  uint16_t year = 2026;
  uint8_t month = 11;  // Month index is zero-based, so 11 means December.
  uint8_t day = 23;
  uint8_t weekday = 3;
  for (uint16_t i = 0; i < dayOffset; i++) {
    if (++day > monthLength(year, month)) {
      day = 1;
      if (++month == 12) {
        month = 0;
        year++;
      }
    }
    weekday = (weekday + 1) % 7;
  }

  const uint8_t hour24 = minuteOfDay / 60;
  uint8_t hour12 = hour24 % 12;
  if (hour12 == 0) hour12 = 12;
  const uint8_t minute = minuteOfDay % 60;
  fillArea(0, 0, 64, 22, 0);
  drawClockLandscape(scene);

  // Reserve the leading hour cell so the colon and minutes never shift.
  char timeText[6];
  snprintf(timeText, sizeof(timeText), "%2u:%02u", hour12, minute);
  drawValueText(timeText, 10, 9);
  const uint8_t accent[4] = {27, 46, 43, 57}; // Sunrise, day, sunset and night.
  drawSmallText(hour24 < 12 ? "AM" : "PM", 48, 13, accent[scene]);

  char date[12];
  snprintf(date, sizeof(date), "%s %02u %s", WEEKDAYS[weekday], day, MONTHS[month]);
  fillArea(0, 0, 64, 8, 0);
  drawSmallText(date, (64 - smallTextWidth(date)) / 2, 2, accent[scene]);
}

void drawFocusCountdown(uint32_t elapsedSeconds) {
  const uint32_t startingSeconds = 24UL * 60UL + 38UL;
  const uint32_t remaining = elapsedSeconds >= startingSeconds ? 0 : startingSeconds - elapsedSeconds;
  const uint8_t minutes = remaining / 60;
  const uint8_t seconds = remaining % 60;
  // The stored timer occupied row 8, immediately below the title.
  fillArea(0, 8, 64, 14, 0);
  char timeText[6];
  snprintf(timeText, sizeof(timeText), "%02u:%02u", minutes, seconds);
  drawCenteredValue(timeText, 0, 64, 9);
}

void drawEventCountdown(uint32_t elapsedMinutes) {
  // Reuse the accelerated demo clock so the multi-day countdown changes during a bench session.
  const uint32_t startingMinutes = 3UL * 1440UL + 14UL * 60UL;
  const uint32_t remaining = elapsedMinutes >= startingMinutes ? 0 : startingMinutes - elapsedMinutes;
  const uint8_t days = remaining / 1440UL;
  const uint8_t hours = (remaining / 60UL) % 24;
  fillArea(30, 8, 23, 14, 0);
  char dayText[3];
  snprintf(dayText, sizeof(dayText), "%02u", days);
  drawCenteredValue(dayText, 30, 23, 9);
  char hourText[4];
  snprintf(hourText, sizeof(hourText), "%02uH", hours);
  fillArea(32, 23, 26, 7, 0);
  drawSmallText(hourText, 34, 24, 27);
}

void drawWorldClocks(uint32_t elapsedMinutes) {
  // All three sample clocks advance at the same 60x demo speed.
  const uint16_t start[3] = { 581, 1061, 1391 };
  const int x[2] = { 3, 40 };
  const int y[2] = { 8, 8 };
  for (uint8_t i = 0; i < 2; i++) {
    const uint16_t local = (start[i] + elapsedMinutes) % 1440;
    char timeText[6];
    snprintf(timeText, sizeof(timeText), "%02u:%02u", local / 60, local % 60);
    fillArea(i == 0 ? 0 : 34, y[i], 30, 6, 0);
    drawSmallText(timeText, x[i], y[i], 63);
  }
  const uint16_t local = (start[2] + elapsedMinutes) % 1440;
  fillArea(0, 20, 64, 12, 0);
  char timeText[6];
  snprintf(timeText, sizeof(timeText), "%02u:%02u", local / 60, local % 60);
  drawCenteredValue(timeText, 0, 64, 20);
}

void drawProgressBar(int y, uint8_t percent, uint8_t colour) {
  const int left = 5;
  const int width = 54;
  const int lit = width * percent / 100;
  for (int x = 0; x < width; x++) drawPixel(left + x, y, x < lit ? colour : 16);
}

void drawNextRaceCountdown(uint32_t elapsedMinutes) {
  const uint32_t startingMinutes = 2UL * 1440UL + 6UL * 60UL;
  const uint32_t remaining = elapsedMinutes >= startingMinutes ? 0 : startingMinutes - elapsedMinutes;
  const uint8_t days = remaining / 1440UL;
  fillArea(30, 8, 29, 12, 0);
  drawSevenSegmentDigit(36, 8, days);
  drawSmallText("D", 46, 12, 27);
  const uint8_t hours = (remaining / 60UL) % 24;
  char hourText[4];
  snprintf(hourText, sizeof(hourText), "%02uH", hours);
  fillArea(32, 21, 26, 5, 0);
  drawSmallText(hourText, 34, 21, 27);
}

void drawMusicProgress(uint32_t elapsedSeconds) {
  const uint16_t played = (134 + elapsedSeconds) % 220;
  // Keep playback progress in its original left-hand field, away from the timer.
  const int lit = played * 18UL / 220;
  for (int x = 0; x < 18; x++) drawPixel(3 + x, 25, x < lit ? 38 : 16);
  fillArea(22, 19, 42, 13, 0);
  char timeText[6];
  snprintf(timeText, sizeof(timeText), "%02u:%02u", played / 60, played % 60);
  drawCenteredValue(timeText, 22, 42, 19);
}

// Move the complete title up by one LED, leaving a blank row below it.
void liftTitle(uint8_t firstRow, uint8_t lastRow) {
  for (uint8_t y = firstRow; y <= lastRow; y++) {
    memcpy(pixels[y - 1], pixels[y], sizeof(pixels[y]));
  }
  memset(pixels[lastRow], 0, sizeof(pixels[lastRow]));
}

// Small layout corrections to the approved artwork where sections touch.
void spaceSceneArtwork(uint8_t scene) {
  switch (scene) {
    case 6:  // Gold and FX: separate the gold icon from the currency label.
      for (int y = 4; y <= 7; y++) {
        for (int x = 21; x <= 27; x++) pixels[y][x - 1] = pixels[y][x];
        pixels[y][27] = 0;
      }
      break;
    case 7:
      {  // Crypto: move the sparkline away from the coin and below the quote.
        const uint32_t trendColor = pixels[3][3];
        for (int y = 26; y <= 29; y++) {
          for (int x = 3; x <= 21; x++) {
            if (pixels[y][x] == trendColor && trendColor != 0) {
              pixels[y + 2][x + 22] = trendColor;
              pixels[y][x] = 0;
            }
          }
        }
        break;
      }
    case 8:  // Cricket: one blank row below the overs label and above run rate.
      for (int y = 23; y >= 15; y--) {
        for (int x = 40; x < 64; x++) pixels[y + 1][x] = pixels[y][x];
      }
      fillArea(40, 15, 24, 1, 0);
      // The middle wicket extended into the final overs-text row.
      pixels[14][48] = pixels[14][49] = 0;
      break;
    case 10:  // Keep a blank row between moving track markings and race statistics.
      memcpy(pixels[25] + 31, pixels[26] + 31, 33 * sizeof(pixels[0][0]));
      memset(pixels[26] + 31, 0, 33 * sizeof(pixels[0][0]));
      // Raise the two headings to leave a full 12-row position field.
      liftTitle(3, 7);
      for (int y = 10; y <= 14; y++) memcpy(pixels[y - 2], pixels[y], 31 * sizeof(pixels[0][0]));
      fillArea(0, 13, 31, 14, 0);
      break;
    case 14:  // Now playing title was immediately above the song name.
      liftTitle(2, 6);
      break;
    case 17:  // Price alert: keep the bell stem apart from the ticker label.
    case 19:  // Next race: keep the countdown apart from the title.
      liftTitle(3, 7);
      break;
    default:
      break;
  }
}

// Replace the baked-in main figures with the same font used by the live clocks.
// Each field is cleared in full before drawing so no older glyph pixels remain.
void drawPrimaryValues(uint8_t scene) {
  switch (scene) {
    case 4:  // Market pulse.
      fillArea(0, 9, 51, 12, 0);
      drawValueText("22,547", 3, 9);
      break;
    case 5:  // Portfolio.
      fillArea(0, 10, 64, 12, 0);
      drawValueText("+12.4K", 3, 10);
      break;
    case 6:  // Gold and FX.
      fillArea(0, 10, 64, 12, 0);
      drawCenteredValue("72,450", 0, 64, 10, VALUE_GOLD);
      break;
    case 7:  // Crypto watch, with the coin in the left column.
      fillArea(24, 9, 40, 12, 0);
      drawCenteredValue("67.4K", 24, 40, 9);
      break;
    case 8:  // Cricket score.
      fillArea(0, 10, 32, 12, 0);
      drawCenteredValue("178", 0, 32, 10);
      break;
    case 9:  // Both football scores have the same cell size.
      fillArea(0, 16, 24, 12, 0);
      fillArea(40, 16, 24, 12, 0);
      drawCenteredValue("2", 0, 24, 16, VALUE_GREEN);
      drawCenteredValue("1", 40, 24, 16, VALUE_AMBER);
      break;
    case 10:  // F1 race position.
      drawValueText("P1", 3, 14, VALUE_GREEN);
      break;
    case 11:  // Creator goal.
      fillArea(21, 9, 43, 14, 0);
      drawCenteredValue("128.4K", 21, 43, 9);
      break;
    case 17:  // Price alert.
      fillArea(0, 11, 46, 12, 0);
      drawValueText("3,840", 3, 11, VALUE_AMBER);
      break;
    case 18:  // Daily routine duration; MIN remains a small unit label.
      fillArea(30, 17, 19, 12, 0);
      drawCenteredValue("20", 30, 19, 17, VALUE_AMBER);
      break;
    default:
      break;
  }
}

// Match a complete stored flight glyph, preserving its existing pixel color.
uint32_t matchFlightGlyph(int x, int y, int width, const uint8_t *rows) {
  if (x < 0 || x + width > 64) return 0;
  const uint32_t colour = pixels[y][x];
  if (colour == 0) return 0;
  for (int row = 0; row < 5; row++) {
    for (int col = 0; col < width; col++) {
      uint32_t expected = (rows[row] & (1 << (width - col - 1))) ? colour : 0;
      if (pixels[y + row][x + col] != expected) return 0;
    }
  }
  return colour;
}

void writeFlightGlyph(int x, int y, int width, const uint8_t *rows, uint32_t colour) {
  for (int row = 0; row < 5; row++) {
    for (int col = 0; col < width; col++) {
      pixels[y + row][x + col] = (rows[row] & (1 << (width - col - 1))) ? colour : 0;
    }
  }
}

// Widen the old N by one column. Shift a following E right to retain its gap.
bool replaceFlightN(int x, int y) {
  const uint8_t oldN[5] = { 6, 5, 5, 5, 5 };
  const uint8_t oldE[5] = { 7, 4, 6, 4, 7 };
  const uint32_t colour = matchFlightGlyph(x, y, 3, oldN);
  if (!colour || x + 4 >= 64) return false;
  for (int row = 0; row < 5; row++)
    if (pixels[y + row][x + 3]) return false;
  const uint32_t eColour = matchFlightGlyph(x + 4, y, 3, oldE);
  if (eColour) {
    if (x + 7 >= 64) return false;
    for (int row = 0; row < 5; row++)
      if (pixels[y + row][x + 7]) return false;
    writeFlightGlyph(x + 5, y, 3, oldE, eColour);
    fillArea(x + 4, y, 1, 5, 0);
  } else {
    for (int row = 0; row < 5; row++)
      if (pixels[y + row][x + 4]) return false;
  }
  writeFlightGlyph(x, y, 4, FONT_N_4X5, colour);
  return true;
}

void replaceFlightM(int x, int y) {
  const uint8_t oldM[5] = { 17, 27, 21, 17, 17 };
  const uint32_t colour = matchFlightGlyph(x, y, 5, oldM);
  if (colour) writeFlightGlyph(x, y, 5, FONT_M_5X5, colour);
}

// Reuse the existing flight mockup's text and route frames.
void drawFlightFrame(uint32_t now) {
  const uint16_t position = flightLoopTime / 10000UL;
  const uint8_t page = (now / 5000UL) % 3;
  const uint8_t textIndex = position / 18;
  decodeFlightFrame(FLIGHT_TEXT_RUNS, FLIGHT_TEXT_OFFSETS,
                    page * 10 + textIndex, flightImagePixels);
  for (int y = 0; y < 30; y++)
    for (int x = 0; x < 36; x++)
      pixels[y][x] = expandColor(flightImagePixels[y * 37 + x]);
  decodeFlightFrame(FLIGHT_MAP_RUNS, FLIGHT_MAP_OFFSETS,
                    position, flightImagePixels);
  for (int y = 0; y < 30; y++) {
    pixels[y][36] = 0;  // Blank column separates flight details from the map.
    for (int x = 0; x < 27; x++) pixels[y][x + 37] = expandColor(flightImagePixels[y * 27 + x]);
  }
  for (int x = 0; x < 64; x++) {
    pixels[30][x] = 0;  // Blank row above the progress bar.
    pixels[31][x] = expandColor(x < flightLoopTime * 64UL / 1800000UL ? 11 : 16);
  }
  for (int x = 37; x <= 61; x++) {
    if (replaceFlightN(x, 0)) x += 3;  // Compass N or NE.
  }
  if (page == 2) {
    replaceFlightM(9, 8);    // REMAIN.
    replaceFlightN(23, 8);   // REMAIN, after the wider M in the stored flight font.
    replaceFlightM(25, 15);  // 02H 15M.
    replaceFlightN(1, 22);   // NE, when that heading is visible.
  }
}

// Disaster alert event screen (sample data), outside the rotation.
const uint32_t ALERT_BLINK_MS = 500UL;
const uint32_t ALERT_RED = 0x4C54FF;  // sRGB (255, 84, 76)
const uint32_t ALERT_INK = 0x080721;  // sRGB (33, 7, 8)
const uint32_t ALERT_ICE = 0xFFFAE0;  // sRGB (224, 250, 255)
const uint32_t ALERT_GOLD = 0x43BFFF; // sRGB (255, 191, 67)
bool alertActive = false;
bool alertInverted = false;  // Blink phase last drawn.
uint32_t alertStartedAt = 0;

// Centered 3x5 text in 24-bit colour: drawSmallText only takes 2-bit colours and has no '!'.
void drawAlertText(const char *text, int y, uint32_t colour, int scale = 1) {
  const uint8_t bang[5] = { 2, 2, 2, 0, 2 }, colon[5] = { 0, 2, 0, 2, 0 };
  int x = (64 - (int(strlen(text)) * 4 - 1) * scale) / 2;
  for (; *text; text++, x += 4 * scale) {
    const int glyph = fontIndex(*text);
    const uint8_t *rows = *text == '!' ? bang : *text == ':' ? colon
                          : glyph >= 0 ? FONT_3X5[glyph] : nullptr;
    if (!rows) continue;
    for (int row = 0; row < 5; row++)
      for (int col = 0; col < 3; col++)
        if (rows[row] & (4 >> col))
          fillValueArea(x + col * scale, y + row * scale, scale, scale, colour);
  }
}

bool alertPhase(uint32_t now) {
  return ((now - alertStartedAt) / ALERT_BLINK_MS) & 1;
}

void drawAlertScreen(uint32_t now) {
  alertInverted = alertPhase(now);
  fillValueArea(0, 0, 64, 32, 0);
  if (!alertInverted) fillValueArea(0, 0, 64, 8, ALERT_RED);
  drawAlertText("TEST ! ALERT", 1, alertInverted ? ALERT_RED : ALERT_INK);
  drawAlertText("FLOOD", 11, ALERT_ICE, 2);
  drawAlertText("KOCHI  TO 21:00", 25, ALERT_GOLD);
}

void renderCurrentScreen(uint32_t now) {
  if (alertActive) {
    drawAlertScreen(now);
    applyColorCorrection();
    redrawRequested = false;
    return;
  }
  if (currentScreen == FLIGHT_SCREEN) {
    drawFlightFrame(now);
  } else if (currentScreen == F1_SCREEN) {
    const uint8_t frame = ((now - f1AnimationStartedAt) / 80UL) % 12;
    drawPaletteFrame(F1_PALETTE_RUNS, F1_PALETTE_OFFSETS, frame);
  } else {
    drawPaletteFrame(SCENE_PALETTE_RUNS, SCENE_PALETTE_OFFSETS, currentScreen);
  }
  spaceSceneArtwork(currentScreen);
  drawPrimaryValues(currentScreen);
  if (currentScreen < 4) {
    const uint8_t scene = currentScreen;
    if (!clockStarted[scene]) {
      clockStarted[scene] = true;
      clockStartedAt[scene] = now;
    }
    const uint32_t elapsed = (now - clockStartedAt[scene]) / 1000UL;
    drawClockScene(scene, elapsed);
    clockLastMinute[scene] = elapsed;
  } else if (currentScreen == 12) {
    if (!focusStarted) {
      focusStarted = true;
      focusStartedAt = now;
    }
    const uint32_t elapsed = (now - focusStartedAt) / 1000UL;
    drawFocusCountdown(elapsed);
    focusLastSecond = elapsed;
  } else if (currentScreen == 13) {
    if (!countdownStarted) {
      countdownStarted = true;
      countdownStartedAt = now;
    }
    const uint32_t elapsed = (now - countdownStartedAt) / 1000UL;
    drawEventCountdown(elapsed);
    countdownLastMinute = elapsed;
  } else if (currentScreen == 14) {
    if (!musicStarted) {
      musicStarted = true;
      musicStartedAt = now;
    }
    const uint32_t elapsed = (now - musicStartedAt) / 1000UL;
    drawMusicProgress(elapsed);
    musicLastSecond = elapsed;
  } else if (currentScreen == 16) {
    if (!worldClockStarted) {
      worldClockStarted = true;
      worldClockStartedAt = now;
    }
    const uint32_t elapsed = (now - worldClockStartedAt) / 1000UL;
    drawWorldClocks(elapsed);
    worldClockLastMinute = elapsed;
  } else if (currentScreen == 19) {
    if (!nextRaceStarted) {
      nextRaceStarted = true;
      nextRaceStartedAt = now;
    }
    const uint32_t elapsed = (now - nextRaceStartedAt) / 1000UL;
    drawNextRaceCountdown(elapsed);
    nextRaceLastMinute = elapsed;
  } else if (currentScreen == 11 || currentScreen == 18) {
    const uint8_t slot = currentScreen == 11 ? 0 : 1;
    if (!progressStarted[slot]) {
      progressStarted[slot] = true;
      progressStartedAt[slot] = now;
    }
    const uint32_t elapsed = (now - progressStartedAt[slot]) / 1000UL;
    fillArea(0, 29, 64, 3, 0);  // One blank row above the progress bar.
    const uint8_t percent = slot == 0 ? 85 + (elapsed % 16) : 12 + (elapsed % 89);
    drawProgressBar(30, percent, slot == 0 ? 27 : 25);
    progressLastStep[slot] = elapsed;
  }
  applyColorCorrection();
  // The main loop packs the completed RGB777 frame for the scanner.
  redrawRequested = false;
}



void selectScreen(int step, uint32_t now) {

  currentScreen = (currentScreen + SCREEN_COUNT + step) % SCREEN_COUNT;

  screenChangedAt = now;

  f1AnimationStartedAt = now;

  lastFlightRender = now;

  redrawRequested = true;
  alertActive = false;

  Serial.print("Screen ");

  Serial.print(currentScreen + 1);

  Serial.println(" / 20");
}



void handleSerial(uint32_t now) {

  static char command[20];

  static uint8_t length = 0;
  static bool lineTooLong = false;

  while (Serial.available()) {

    const char incoming = Serial.read();

    if (incoming == '\r') continue;

    if (incoming != '\n') {
      if (length < sizeof(command) - 1 && !lineTooLong) command[length++] = incoming;
      else lineTooLong = true;
      continue;
    }
    if (lineTooLong) {
      Serial.println("Command too long");
      length = 0;
      lineTooLong = false;
      continue;
    }

    command[length] = '\0';

    if (!strcmp(command, "n")) selectScreen(1, now);

    else if (!strcmp(command, "p")) selectScreen(-1, now);

    else if (!strcmp(command, "alert")) {
      alertActive = true;
      alertStartedAt = now;
      redrawRequested = true;
      Serial.println("Alert shown");
    } else if (!strcmp(command, "clear")) {
      if (alertActive) {
        alertActive = false;
        screenChangedAt = now;
        redrawRequested = true;
        Serial.println("Alert cleared");
      }
    }

    else if (!strcmp(command, "pause")) {

      rotationPaused = true;

      Serial.println("Rotation paused");

    } else if (!strcmp(command, "resume")) {

      rotationPaused = false;

      screenChangedAt = now;

      Serial.println("Rotation resumed");

    } else if (!strcmp(command, "gamma")) {
      Serial.print("Gamma: ");
      Serial.println(gammaAdjustment, 2);
    } else if (!strncmp(command, "gamma ", 6)) {
      char *end = nullptr;
      const float requested = strtof(command + 6, &end);
      if (end != command + 6 && *end == '\0' && isfinite(requested) && requested >= 0.5f && requested <= 3.0f) {
        updateGammaTable(requested);
        redrawRequested = true;
        Serial.print("Gamma: ");
        Serial.println(gammaAdjustment, 2);
      } else Serial.println("Use gamma 0.5-3.0 (1.0 = IEC sRGB)");
    } else if (!strcmp(command, "dither")) {
      Serial.println(ditheringEnabled ? "Dither on" : "Dither off");
    } else if (!strcmp(command, "dither on") || !strcmp(command, "dither off")) {
      ditheringEnabled = !strcmp(command, "dither on");
      redrawRequested = true;
      Serial.println(ditheringEnabled ? "Dither on" : "Dither off");
    } else if (!strcmp(command, "rgb")) {
      Serial.print("RGB gains: "); Serial.print(redGain); Serial.print(' ');
      Serial.print(greenGain); Serial.print(' '); Serial.println(blueGain);
    } else if (!strncmp(command, "rgb ", 4)) {
      char *end = nullptr;
      long values[3];
      char *next = command + 4;
      bool valid = true;
      for (uint8_t i = 0; i < 3; i++) {
        values[i] = strtol(next, &end, 10);
        if (end == next || values[i] < 0 || values[i] > 200) { valid = false; break; }
        if (i < 2 && *end != ' ') { valid = false; break; }
        next = end;
        while (*next == ' ') next++;
      }
      if (valid && *next == '\0') {
        redGain = values[0]; greenGain = values[1]; blueGain = values[2];
        redrawRequested = true;
        Serial.println("RGB gains updated");
      } else Serial.println("Use rgb R G B, each 0-200");
    } else if (!strncmp(command, "brightness ", 11)) {
      char *end = nullptr;
      const long requested = strtol(command + 11, &end, 10);
      if (end != command + 11 && *end == '\0' && requested >= 0 && requested <= 255) {
        brightness = requested;
        Serial.print("Brightness: ");
        Serial.println(brightness);
      } else Serial.println("Use brightness 0-255");
    }

    length = 0;
  }
}



void setup() {

  pinMode(OE, OUTPUT);

  digitalWrite(OE, HIGH);

  const int outputs[] = { R1, G1, BLUE1, R2, G2, BLUE2,

                          ROW_A, ROW_B, ROW_C, ROW_D, CLK, LAT };

  for (int pin : outputs) pinMode(pin, OUTPUT);

  digitalWrite(CLK, LOW);

  digitalWrite(LAT, LOW);

  Serial.begin(115200);

  updateGammaTable(1.0f);
  Serial.println("OpenRadar: n, p, pause, resume, alert, clear, brightness 0-255, gamma 0.5-3.0, rgb R G B, dither on/off");
  Serial.println("Brightness starts at 200/255, gamma 1.0 = IEC sRGB, RGB gains 100/100/100, dithering on");



  screenChangedAt = millis();

  f1AnimationStartedAt = screenChangedAt;

  flightPreviousTime = screenChangedAt;

  if (!startCycleCounter()) {
    Serial.println("DWT cycle counter unavailable; 7-bit scan stopped");
  } else if (!startScanTimer()) {
    Serial.println("Display timer setup failed");
  }
}



// UNO R4 Minima port 1 carries all six RGB signals and the clock.

const uint32_t RGB_MASK = (1u << 5) | (1u << 4) | (1u << 3) |

                          (1u << 2) | (1u << 6) | (1u << 7);

const uint32_t CLOCK_MASK = 1u << 10;
const uint32_t OE_MASK = 1u << 14;  // A0 is P014 on UNO R4 Minima.



// Precompute the physical GPIO data for each bit plane. The drawing buffer
// packs RGB777 into bits 0/7/14; each plane still carries six HUB75 pins.
void buildScanPlanes(uint8_t back) {
  for (uint8_t plane = 0; plane < RGB_PLANES; plane++) {
    for (uint8_t row = 0; row < 16; row++) {
      for (uint8_t x = 0; x < 64; x += 4) {
        uint32_t packed = 0;
        for (uint8_t i = 0; i < 4; i++) {
          const uint32_t upper = uint32_t(pixels[row][x + i]) >> plane;
          const uint32_t lower = uint32_t(pixels[row + 16][x + i]) >> plane;
          const uint32_t portBits = ((upper & 1u) << 5) | ((upper & 128u) >> 3) |
              ((upper & 16384u) >> 11) | ((lower & 1u) << 2) |
              ((lower & 128u) >> 1) | ((lower & 16384u) >> 7);
          packed |= (portBits >> 2) << (i * 6);
        }
        const uint8_t offset = (x / 4) * 3;
        scanPlanes[back][plane][row][offset] = uint8_t(packed);
        scanPlanes[back][plane][row][offset + 1] = uint8_t(packed >> 8);
        scanPlanes[back][plane][row][offset + 2] = uint8_t(packed >> 16);
      }
    }
  }
  __DMB();
  frameReady = true;
}

// Shift four pixels per packed word. Precomputing the six signals saves work
// in the timer compared with extracting the RGB channels there.
void shiftRow(const uint8_t *data) {
  for (uint8_t offset = 0; offset < ROW_BYTES; offset += 3) {
    uint32_t packed = uint32_t(data[offset]) | (uint32_t(data[offset + 1]) << 8)
                      | (uint32_t(data[offset + 2]) << 16);
    for (uint8_t i = 0; i < 4; i++, packed >>= 6) {
      const uint32_t rgb = (packed & 63u) << 2;
      R_PORT1->PCNTR3 = rgb | ((RGB_MASK & ~rgb) << 16);
      __NOP(); __NOP(); __NOP(); __NOP();
      R_PORT1->PCNTR3 = CLOCK_MASK;
      __NOP(); __NOP(); __NOP(); __NOP();
      R_PORT1->PCNTR3 = CLOCK_MASK << 16;
    }
  }
}

void scanRow(timer_callback_args_t *) {
  static uint8_t row = 0;
  static uint8_t slot = 0;
  static uint8_t frameBrightness = 200;
  static uint16_t frameBaseOnCycles = 0;
  R_PORT0->PCNTR3 = OE_MASK;

  // Switch scan buffers only at the start of a full seven-bit frame.
  if (row == 0 && slot == 0) {
    if (frameReady) {
      front = 1 - front;
      frameReady = false;
    }
    frameBrightness = brightness;
    // Scale once per full frame; the slot path now only shifts this value.
    frameBaseOnCycles = (BASE_CYCLES * frameBrightness + 127u) / 255u;
  }
  const uint8_t plane = slot < 7 ? slot : 6; // Repeat the top bit in slot 7.
  shiftRow(scanPlanes[front][plane][row]);

  // The scan advances to another multiplexed row on every callback. Keep
  // updating these address lines for each row/plane slot.
  // D8/D9 are P304/P303, D10/D11 are P112/P109.
  const uint32_t rowPort3Mask = (1u << 4) | (1u << 3);
  const uint32_t rowPort1Mask = (1u << 12) | (1u << 9);
  const uint32_t rowPort3 = ((row & 1u) << 4) | ((row & 2u) << 2);
  const uint32_t rowPort1 = ((row & 4u) << 10) | ((row & 8u) << 6);
  R_PORT3->PCNTR3 = rowPort3 | ((rowPort3Mask & ~rowPort3) << 16);
  R_PORT1->PCNTR3 = rowPort1 | ((rowPort1Mask & ~rowPort1) << 16);
  R_PORT1->PCNTR3 = 1u << 11;
  __NOP(); __NOP(); __NOP(); __NOP();
  R_PORT1->PCNTR3 = 1u << 27;
  delayMicroseconds(1); // Match the working sketch's latch settling time.

  // Scale one base unit once, then target binary cycle multiples. DWT reads,
  // GPIO writes, and loop overhead add unmeasured time to each OE pulse.
  const uint8_t dwellPlane = plane < 6 ? plane : 5;
  const uint32_t onCycles = uint32_t(frameBaseOnCycles) << dwellPlane;
  if (onCycles) {
    R_PORT0->PCNTR3 = OE_MASK << 16;
    const uint32_t onStartedAt = DWT->CYCCNT;
    while (uint32_t(DWT->CYCCNT - onStartedAt) < onCycles) { }
    R_PORT0->PCNTR3 = OE_MASK;
  }
  // The remaining timer interval stays blank. Slots 6 and 7 repeat plane 6.
  if (++row == 16) {
    row = 0;
    if (++slot == SCAN_SLOTS) slot = 0;
  }
}

void loop() {

  const uint32_t now = millis();

  flightLoopTime = (flightLoopTime + (now - flightPreviousTime)) % 1800000UL;

  flightPreviousTime = now;

  handleSerial(now);



  if (!alertActive && !rotationPaused && now - screenChangedAt >= SCREEN_HOLD_MS) {

    selectScreen(1, now);
  }



  bool animationFrameDue = false;

  if (alertActive) {
    if (alertPhase(now) != alertInverted) redrawRequested = true;

  } else if (currentScreen < 4 && clockStarted[currentScreen]) {

    const uint32_t elapsed = (now - clockStartedAt[currentScreen]) / 1000UL;

    if (elapsed != clockLastMinute[currentScreen]) redrawRequested = true;

  } else if (currentScreen == 12 && focusStarted) {

    const uint32_t elapsed = (now - focusStartedAt) / 1000UL;

    if (elapsed != focusLastSecond) redrawRequested = true;

  } else if (currentScreen == 13 && countdownStarted) {

    const uint32_t elapsed = (now - countdownStartedAt) / 1000UL;

    if (elapsed != countdownLastMinute) redrawRequested = true;

  } else if (currentScreen == 14 && musicStarted) {

    const uint32_t elapsed = (now - musicStartedAt) / 1000UL;

    if (elapsed != musicLastSecond) redrawRequested = true;

  } else if (currentScreen == 16 && worldClockStarted) {

    const uint32_t elapsed = (now - worldClockStartedAt) / 1000UL;

    if (elapsed != worldClockLastMinute) redrawRequested = true;

  } else if (currentScreen == 19 && nextRaceStarted) {

    const uint32_t elapsed = (now - nextRaceStartedAt) / 1000UL;

    if (elapsed != nextRaceLastMinute) redrawRequested = true;

  } else if ((currentScreen == 11 || currentScreen == 18) && progressStarted[currentScreen == 11 ? 0 : 1]) {

    const uint8_t slot = currentScreen == 11 ? 0 : 1;

    const uint32_t elapsed = (now - progressStartedAt[slot]) / 1000UL;

    if (elapsed != progressLastStep[slot]) redrawRequested = true;
  }

  if (!alertActive && currentScreen == F1_SCREEN) {

    static uint8_t lastF1Frame = 255;

    const uint8_t frame = ((now - f1AnimationStartedAt) / 80UL) % 12;

    if (frame != lastF1Frame) {

      lastF1Frame = frame;

      animationFrameDue = true;
    }

  } else if (!alertActive && currentScreen == FLIGHT_SCREEN && now - lastFlightRender >= 250UL) {

    lastFlightRender = now;

    animationFrameDue = true;
  }



  if (!frameReady && (redrawRequested || animationFrameDue)) {

    renderCurrentScreen(now);
    buildScanPlanes(1 - front);
  }
}
