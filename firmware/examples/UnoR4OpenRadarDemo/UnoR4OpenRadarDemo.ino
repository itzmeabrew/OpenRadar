// ============================================================================
// OpenRadar offline screen demo for the Arduino UNO R4 Minima.
//
// What it does
//   Drives a 64 x 32 HUB75 RGB LED panel with a rotating set of screens:
//   clocks, weather-style scenes, a flight map, a room monitor, countdowns and
//   a flood alert. Nothing is fetched from the internet; all data is sample data.
//
// How a picture reaches the panel (in order)
//   1. Drawing code (clocks, scenes, text) writes 24-bit sRGB colours into
//      drawBuffer[32][64]. Each pixel is 3 bytes, red in the lowest byte.
//   2. applyColorCorrection() turns sRGB into 7-bit linear brightness per
//      channel, using a lookup table and a dither pattern, then packs the
//      result into 21 bits: red in bits 0-6, green in 7-13, blue in 14-20.
//   3. buildScanPlanes() splits those 7-bit values into seven "bit planes".
//      Plane 0 holds bit 0 of every pixel, plane 6 holds bit 6. The planes
//      are stored as ready-to-write GPIO bytes in scanPlanes[2][7][16][48].
//      There are two copies, so the drawing code can fill one while the
//      display scans the other.
//   4. scanRow() runs from a hardware timer interrupt about 12,800 times a
//      second. Each call lights one row of one bit plane for a set time
//      (brightness-controlled). Bit planes with bigger values stay lit longer,
//      which is how 7 bits of brightness come out of a simple on/off panel.
//
// Map of the sections (search for the section name)
//   Pin and scan setup        R1 ... OE, SCAN_SLOTS, startScanTimer()
//   Settings                  SCREEN_COUNT, CLOCK_SCREEN, *_HOLD_MS, CLOCK_MS_PER_MINUTE
//   Time keeping              SavedTime, loadTime(), keepTime(), setTime()
//   Colour correction         updateGammaTable(), quantizeChannel(), applyColorCorrection()
//   Text and shapes           FONT_3X5, drawSmallText(), drawValueText(), fillValueArea()
//   Screens                   ClockScenes.h, DisplayEffects.h, FlightMap.h, drawFlightFrame()
//   Startup and alert         drawStartup(), drawAlertScreen()
//   Screen selection          renderCurrentScreen(), selectScreen(), stepScreen()
//   Serial commands           handleSerial()
//   Panel driving             buildScanPlanes(), shiftRow(), scanRow() (interrupt)
//
// Settings to change (near the top of the file)
//   CLOCK_SCREEN        0 = slide through all screens; 1-4 = stay on one clock.
//   CLOCK_HOLD_MS       how long each clock stays during the slideshow.
//   FLIGHT_HOLD_MS      how long the flight screen stays (three pages share it).
//   SCREEN_HOLD_MS      how long every other screen stays.
//   CLOCK_MS_PER_MINUTE real time is 60000; the demo runs faster by default.
//   brightness          starting panel brightness (0-255), also set by serial.
//
// Serial Monitor commands (115200 baud)
//   n / p               next / previous screen
//   screen N            jump to screen 1-22
//   pause / resume      stop or restart the slideshow
//   alert / clear       show or hide the flood alert
//   time HH:MM          set the clock; time alone prints it
//   weather clear|rain|storm
//   theme NAME          classic, aurora, arcade, amber, radar, minimal or cyber
//   brightness 0-255    panel brightness
//   gamma 0.5-3.0       colour curve (1.0 is standard sRGB)
//   rgb R G B           per-channel gains, each 0-200 (100 = normal)
//   dither on|off       spatial dithering on or off
//   settle 1-5          microseconds the panel waits before each row lights
//
// Memory warning
//   The UNO R4 Minima has very little RAM (about 1 KB spare with this sketch).
//   The big arrays are drawBuffer (6 KB) and scanPlanes (about 10 KB), so the
//   sketch avoids extra buffers and keeps picture data in flash (const arrays).
//   Do not add large local arrays or new buffers without checking RAM first.
// ============================================================================

#include <EEPROM.h>
#include <FspTimer.h>
#include <math.h>
// Offline OpenRadar screen demo for Arduino UNO R4 Minima.
// HUB75 wiring matches UnoR4MatrixTest; power the panel separately and join grounds.


#include "ScenePalette.h"
#include "F1Palette.h"
#include "FlightImage.h"

// HUB75 signal pins used by the existing UNO R4 prototype.
// R, G, B = colour signals for the top half (1) and bottom half (2) of the panel.
const int R1 = 2, G1 = 3, BLUE1 = 4;
const int R2 = 5, G2 = 6, BLUE2 = 7;
// ROW_A..ROW_D select which row pair is lit (4 address lines = 16 row pairs).
const int ROW_A = 8, ROW_B = 9, ROW_C = 10, ROW_D = 11;
// CLK shifts pixel data in, LAT latches it to the outputs, OE (output enable)
// turns the LEDs on while low, so it is used to set the brightness time.
const int CLK = 12, LAT = 13, OE = A0;
// At brightness 255, the target base dwell is 48 cycles (1 us at 48 MHz).
// The highest bit uses two nominal 32 us slots to keep each pulse short.
const uint16_t BASE_CYCLES = 48;
volatile uint8_t brightness = 60;          // Global panel duty, from 0 to 255.
const uint8_t RGB_PLANES = 7;              // Bits per colour channel (0-127 brightness levels).
const uint8_t SCAN_SLOTS = 8;              // Plane 6 is repeated twice for its full weight.
const float SCAN_FREQUENCY_HZ = 12800.0f;  // 128 slots per frame, nominal 100 Hz.

// Drawing is independent of scanning. One RGB888/RGB777 drawing buffer and two
// packed RGB bit-plane buffers avoid reading pixels mid-render or mid-frame.
// Three bytes are enough for either a source RGB888 pixel or an output RGB777
// pixel. Packing avoids consuming the Arduino core's reserved heap and stack.
// Pixel: one picture element stored in 3 bytes, red in bytes[0].
// The = operator and the conversion to uint32_t let the rest of the code treat
// it like a plain 24-bit colour number.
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
Pixel drawBuffer[32][64];          // The picture being drawn, 32 rows by 64 columns.
Pixel (*pixels)[64] = drawBuffer;  // Short name used by all the drawing code.
// Each group of four pixels needs 24 bits (six RGB signals per pixel).
const uint8_t ROW_BYTES = 48;  // 16 groups of four pixels, 3 bytes each.
// scanPlanes[buffer][bit plane][row][byte]: ready-to-shift output data.
// Two buffers: "front" is being scanned, "back" is being built.
uint8_t scanPlanes[2][RGB_PLANES][16][ROW_BYTES];
volatile uint8_t front = 0;        // Index of the buffer the timer is scanning.
volatile bool frameReady = false;  // True when the back buffer holds a new frame.
FspTimer scanTimer;                // Hardware timer that calls scanRow().
void scanRow(timer_callback_args_t *);
// Starts the hardware timer in periodic mode. Each tick calls scanRow().
bool startScanTimer() {
  uint8_t type;
  int8_t channel = FspTimer::get_available_timer(type);
  if (channel < 0) return false;
  return scanTimer.begin(TIMER_MODE_PERIODIC, type, channel, SCAN_FREQUENCY_HZ, 0.0f, scanRow) && scanTimer.setup_overflow_irq() && scanTimer.open() && scanTimer.start();
}

// The RA4M1 Cortex-M4 DWT counter gives sub-microsecond PWM timing. Check it
// actually advances before the ISR uses it, so a missing counter cannot hang.
// This check does not measure physical pulse timing.
// DWT->CYCCNT counts CPU clock cycles (48 MHz here), so it times the OE pulse
// more accurately than delayMicroseconds(). If it stays at 0, the sketch stops.
bool startCycleCounter() {
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  delayMicroseconds(1);
  return DWT->CYCCNT != 0;
}

const uint8_t SCREEN_COUNT = 22;
const uint8_t ALERT_SCREEN = 20;  // Flood alert retains its original screen number.
const uint8_t ROOM_SCREEN = 21;
const uint8_t FLIGHT_SCREEN = 15;
const uint8_t F1_SCREEN = 10;

// Which screens to show after startup:
//   0 = slide through all screens, with one clock showing the time you set
//   1 = stay on the sunrise clock    2 = stay on the day clock
//   3 = stay on the sunset clock     4 = stay on the night clock
// Typing n, p, "screen N" or alert in the Serial Monitor still works.
const int CLOCK_SCREEN = 0;
static_assert(CLOCK_SCREEN >= 0 && CLOCK_SCREEN <= 4, "CLOCK_SCREEN must be 0 (all screens), 1, 2, 3 or 4");

// The date the clocks show on the first day. The weekday is worked out from it.
// It moves on at midnight, but starts from here again after a reset.
const uint8_t DEMO_DAY = 31;
const uint8_t DEMO_MONTH = 12;  // 1 = January.
const uint16_t DEMO_YEAR = 2026;
static_assert(DEMO_MONTH >= 1 && DEMO_MONTH <= 12 && DEMO_DAY >= 1 && DEMO_DAY <= 31, "Check DEMO_DAY and DEMO_MONTH");

// How long each screen stays while sliding through them (CLOCK_SCREEN 0).
const uint32_t CLOCK_HOLD_MS = 12000UL;  // The clock.
const uint32_t FLIGHT_HOLD_MS = 6000UL;  // Flight, shared by its three pages.
const uint32_t SCREEN_HOLD_MS = 5000UL;  // Every other screen.

// How long one clock minute lasts, in milliseconds. 1000 = one minute per second,
// 60000 = real time. Each clock loops within its own part of the day.
const uint32_t CLOCK_MS_PER_MINUTE = 60000;
static_assert(CLOCK_MS_PER_MINUTE >= 250, "CLOCK_MS_PER_MINUTE must be at least 250");

bool redrawRequested = true;  // Set when something changed and the picture must be redrawn.

// The set time, used by the clock when CLOCK_SCREEN is 0. Type "time 17:51" to
// set it. It is kept in EEPROM, but cannot count while the board is off.
// EEPROM is the board's small permanent memory, so the time survives a reset.
// marker: a fixed tag that says "a time was saved here".
// minute: minutes since midnight.
// check: the inverse of minute and marker, used to reject damaged data.
struct SavedTime {
  uint16_t marker, minute, check;
};
const uint16_t TIME_MARKER = 0x4F52;
uint32_t daySeconds = 12UL * 3600UL;  // 12:00 until a time is set.
uint32_t daysPassed = 0;              // Full days counted since startup, shown as the date.
uint32_t secondCountedAt = 0;         // millis() value at the last whole second counted.
uint32_t timeSavedAt = 0;             // millis() value at the last EEPROM write.
bool timeWasSet = false;              // False until a time is typed or loaded from EEPROM.

// Writes the current time to EEPROM so it survives a reset.
void saveTime() {
  const uint16_t minute = daySeconds / 60;
  const SavedTime saved = { TIME_MARKER, minute, uint16_t(~(minute ^ TIME_MARKER)) };
  // Saving opens the core's flash driver, which changes flash settings. The panel
  // code runs from flash, so put them back and restart the code cache.
  const uint8_t flashWait = R_FACI_LP->FLWAITR;
  const uint8_t prefetch = R_FACI_LP->PFBER;
  EEPROM.put(0, saved);
  noInterrupts();
  R_FACI_LP->FLWAITR = flashWait;
  R_FACI_LP->PFBER = prefetch;
  R_FCACHE->FCACHEE = 0;
  R_FCACHE->FCACHEIV = 1;
  while (R_FCACHE->FCACHEIV) {}
  R_FCACHE->FCACHEE = 1;
  interrupts();
  timeSavedAt = millis();
}

// Reads the saved time at startup. Uses it only if the marker and check value agree.
void loadTime() {
  SavedTime saved;
  // Read the saved bytes straight from data flash, so the flash settings that the
  // panel code runs with stay as they are.
  R_FACI_LP->DFLCTL = 1;
  delayMicroseconds(10);  // Data flash needs a moment after it is enabled.
  memcpy(&saved, (const void *)0x40100000, sizeof(saved));
  if (saved.marker == TIME_MARKER && saved.minute < 1440 && saved.check == uint16_t(~(saved.minute ^ TIME_MARKER))) {
    daySeconds = saved.minute * 60UL;
    timeWasSet = true;
  }
  secondCountedAt = timeSavedAt = millis();
}

// Count whole seconds from millis(). Keeping the remainder avoids drift from
// the loop, and unsigned subtraction survives the millis() rollover.
// Also saves the time to EEPROM about once an hour, to limit wear on the memory.
void keepTime(uint32_t now) {
  while (now - secondCountedAt >= 1000UL) {
    secondCountedAt += 1000UL;
    if (++daySeconds >= 86400UL) {
      daySeconds = 0;
      ++daysPassed;
    }
  }
  if (timeWasSet && now - timeSavedAt >= 3600000UL) saveTime();
}

// Prints the time to the Serial Monitor, noting if it was never set.
void printTime() {
  char text[24];
  snprintf(text, sizeof(text), "Time: %02lu:%02lu%s", (unsigned long)(daySeconds / 3600), (unsigned long)(daySeconds / 60 % 60), timeWasSet ? "" : " (not set)");
  Serial.println(text);
}

// Accept exactly HH:MM on the 24-hour clock.
// Anything else is rejected with a message and the time stays as it was.
void setTime(const char *text, uint32_t now) {
  const bool shaped = strlen(text) == 5 && isdigit(text[0]) && isdigit(text[1]) && text[2] == ':' && isdigit(text[3]) && isdigit(text[4]);
  const int hour = shaped ? (text[0] - '0') * 10 + (text[1] - '0') : 24;
  const int minute = shaped ? (text[3] - '0') * 10 + (text[4] - '0') : 60;
  if (hour > 23 || minute > 59) {
    Serial.println("Use time HH:MM, 00:00 to 23:59");
    return;
  }
  daySeconds = hour * 3600UL + minute * 60UL;
  secondCountedAt = now;
  timeWasSet = true;
  saveTime();
  redrawRequested = true;
  printTime();
  if (CLOCK_SCREEN != 0) Serial.println("Saved. Set CLOCK_SCREEN to 0 to show it.");
}

uint8_t currentScreen = CLOCK_SCREEN > 0 ? CLOCK_SCREEN - 1 : 0;  // Index 0-21 of the screen on show.
bool rotationPaused = false;                                      // True after "pause": the slideshow stops advancing.
// Keep every scan slot enabled to avoid low-frequency brightness flicker.
uint32_t screenChangedAt = 0;                 // millis() when the current screen started.
uint32_t lastAnimationAt = 0;                 // millis() of the last animated redraw.
uint32_t flightLoopTime = 0;                  // Flight-map clock, wraps every 30 minutes of demo time.
uint32_t flightPreviousTime = 0;              // millis() at the previous loop, used to advance flightLoopTime.
uint32_t f1AnimationStartedAt = 0;            // Start time of the F1 GIF animation.
uint32_t clockStartedAt[4] = { 0, 0, 0, 0 };  // Each fixed clock starts counting when first shown.
uint8_t weatherMode = 0;                      // 0 = clear, 1 = rain, 2 = storm.
uint8_t visualTheme = 0;                      // 0 = classic colours, 1-6 = themes from DisplayEffects.h.
volatile uint8_t settleMicros = 3;            // Serial adjusts this byte between scan calls.
uint32_t transitionStartedAt = 0;             // When the slide-in effect started.
bool clockStarted[4] = { false, false, false, false };
uint32_t focusStartedAt = 0;   // Start of the focus countdown (screen 13).
uint32_t focusLastSecond = 0;  // Last whole second drawn, so we redraw only when it changes.
bool focusStarted = false;
uint32_t countdownStartedAt = 0;  // Start of the event countdown (screen 14).
uint32_t countdownLastMinute = 0;
bool countdownStarted = false;
uint32_t worldClockStartedAt = 0;  // Start of the world clocks (screen 17).
uint32_t worldClockLastMinute = 0;
bool worldClockStarted = false;
uint32_t musicStartedAt = 0;  // Start of the music progress bar.
bool musicStarted = false;
uint32_t progressStartedAt[2] = { 0, 0 };  // Start times for the two progress-bar screens.
bool progressStarted[2] = { false, false };
uint32_t nextRaceStartedAt = 0;  // Start of the next-race countdown (screen 20).
uint32_t nextRaceLastMinute = 0;
bool nextRaceStarted = false;

// A tiny 3 x 5 font keeps updated dates readable on the 64 x 32 panel.
// Each row of a glyph is 5 bytes. Each byte uses its lowest 3 bits, one per pixel
// (bit 2 = leftmost pixel). Order: A-Z first, then 0-9.
const uint8_t FONT_3X5[36][5] = {
  { 2, 5, 7, 5, 5 },  // A
  { 6, 5, 6, 5, 6 },  // B
  { 7, 4, 4, 4, 7 },  // C
  { 6, 5, 5, 5, 6 },  // D
  { 7, 4, 6, 4, 7 },  // E
  { 7, 4, 6, 4, 4 },  // F
  { 7, 4, 5, 5, 7 },  // G
  { 5, 5, 7, 5, 5 },  // H
  { 7, 2, 2, 2, 7 },  // I
  { 3, 1, 1, 5, 2 },  // J
  { 5, 5, 6, 5, 5 },  // K
  { 4, 4, 4, 4, 7 },  // L
  { 5, 7, 5, 5, 5 },  // M
  { 5, 6, 5, 3, 5 },  // N
  { 2, 5, 5, 5, 2 },  // O
  { 6, 5, 6, 4, 4 },  // P
  { 7, 5, 5, 7, 1 },  // Q
  { 6, 5, 6, 5, 5 },  // R
  { 7, 4, 7, 1, 7 },  // S
  { 7, 2, 2, 2, 2 },  // T
  { 5, 5, 5, 5, 7 },  // U
  { 5, 5, 5, 5, 2 },  // V
  { 5, 5, 7, 5, 5 },  // W
  { 5, 5, 2, 5, 5 },  // X
  { 5, 5, 2, 2, 2 },  // Y
  { 7, 1, 2, 4, 7 },  // Z
  { 7, 5, 5, 5, 7 },  // 0
  { 2, 6, 2, 2, 7 },  // 1
  { 7, 1, 7, 4, 7 },  // 2
  { 7, 1, 7, 1, 7 },  // 3
  { 5, 5, 7, 1, 1 },  // 4
  { 7, 4, 7, 1, 7 },  // 5
  { 7, 4, 7, 5, 7 },  // 6
  { 7, 1, 2, 2, 2 },  // 7
  { 7, 5, 7, 5, 7 },  // 8
  { 7, 5, 7, 1, 7 },  // 9
};
// Distinct compact letter shapes requested for labels: lowercase m, uppercase
// N and W. Wider letters keep their shapes clear on the small panel font.
// Each byte is a row; the bits set the pixels, as in FONT_3X5.
const uint8_t FONT_M_5X5[5] = { 27, 27, 21, 21, 21 };
const uint8_t FONT_N_4X5[5] = { 9, 13, 11, 9, 9 };
const uint8_t FONT_W_5X5[5] = { 17, 17, 21, 21, 10 };

// Minute of the day at which each clock starts (435 = 07:15, 720 = 12:00, and so on).
const uint16_t CLOCK_START_MINUTE[4] = { 435, 720, 1122, 1350 };
const char *WEEKDAYS[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
const char *MONTHS[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                           "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };



// IEC 61966-2-1 inverse sRGB transfer function. Gamma 1.0 is the standard
// curve; the additional exponent adjusts the linear intensity for the panel.
// Screen colours are stored as sRGB, which is not linear. Brightness on an LED
// is linear, so this curve converts the colours before they are shown.
float gammaAdjustment = 1.0f;
uint16_t srgbToPwm[256];                                 // Lookup table: sRGB value (0-255) to 8.8 fixed-point brightness.
uint8_t redGain = 100, greenGain = 100, blueGain = 100;  // Per-channel gain in percent (100 = normal).
// A stationary 4x4 Bayer threshold pattern. No frame counter or temporal dithering.
// Dithering: when a brightness falls between two 7-bit levels, the threshold
// decides which one each pixel gets, so the average looks smooth. The pattern
// is fixed in place, so it does not shimmer from frame to frame.
const uint8_t BAYER4[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
bool ditheringEnabled = true;

// Builds the sRGB-to-brightness lookup table for the given gamma adjustment.
// Runs once at startup and again if "gamma" is changed, so the per-pixel work stays small.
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
// Turns one channel (0-255 sRGB) into a 7-bit level (0-127).
// The whole number part is the level. If the fraction beats the threshold,
// the level goes up by one. The threshold changes per pixel (dithering).
uint8_t quantizeChannel(uint8_t source, uint8_t gain, uint8_t threshold) {
  // The default calibration is the common path. Skip multiply/divide there.
  // Non-default gains still use the same rounded linear-light scaling.
  const uint32_t intensity = gain == 100 ? srgbToPwm[source]
                                         : (uint32_t(srgbToPwm[source]) * gain + 50u) / 100u;
  const uint32_t level = (intensity >> 8) + ((intensity & 255u) >= threshold);
  return uint8_t(level > 127u ? 127u : level);
}

// Converts every pixel in drawBuffer from sRGB to packed 7-bit RGB (RGB777).
// Runs before the frame is copied into the bit planes.
void applyColorCorrection() {
  for (int y = 0; y < 32; y++) {
    for (int x = 0; x < 64; x++) {
      const uint32_t color = pixels[y][x];
      // Black is already zero in both RGB888 and RGB777.
      if (color == 0) continue;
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

// Old colour codes use 2 bits per channel (0-3). Spreads them to 0-255.
uint32_t expandColor(uint8_t color) {
  // Legacy runtime and flight colors store only two bits per source channel.
  const uint32_t r = (color & 3) * 85u;
  const uint32_t g = ((color >> 2) & 3) * 85u;
  const uint32_t b = ((color >> 4) & 3) * 85u;
  return r | (g << 8) | (b << 16);
}

// Decode the original RGB888 sRGB artwork into the drawing buffer.
// The artwork is stored as runs: a count and a colour, so long flat areas take
// little flash memory. Each run is 8 bits of length and 24 bits of colour.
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
      if (x == 64) {
        x = 0;
        y++;
      }
    }
  }
}

// Draws the 37x30 flight text page straight into the drawing buffer, so it needs
// no RAM of its own.
// Same run format as drawPaletteFrame, but each run is a count and a 2-bit colour index.
void decodeFlightFrame(const uint8_t *runs, const uint16_t *offsets, uint16_t frame) {
  uint16_t output = 0;
  for (uint16_t i = offsets[frame]; i < offsets[frame + 1]; i += 2) {
    const uint32_t colour = expandColor(runs[i + 1]);
    for (uint8_t n = 0; n < runs[i]; ++n, ++output) pixels[output / 37][output % 37] = colour;
  }
}

// Runtime text retains the familiar compact color constants, expanded to 24-bit source sRGB.
// Sets one pixel, ignoring anything outside the 64 x 32 panel.
void drawPixel(int x, int y, uint8_t colour) {
  if (x >= 0 && x < 64 && y >= 0 && y < 32) pixels[y][x] = expandColor(colour);
}

// Fills a rectangle with one colour. Anything outside the panel is clipped away.
void fillArea(int x, int y, int width, int height, uint8_t colour) {
  // Clip once, then write a contiguous span without per-pixel bounds checks.
  const int left = max(0, x), top = max(0, y);
  const int right = min(64, x + width), bottom = min(32, y + height);
  if (left >= right || top >= bottom) return;
  const uint32_t source = expandColor(colour);
  for (int row = top; row < bottom; row++)
    for (int col = left; col < right; col++) pixels[row][col] = source;
}

// Maps a character to its index in FONT_3X5 (A-Z = 0-25, 0-9 = 26-35), or -1 if none.
int fontIndex(char value) {
  if (value >= 'A' && value <= 'Z') return value - 'A';
  if (value >= '0' && value <= '9') return 26 + value - '0';
  return -1;
}

// Width in pixels of a small-font glyph. M and W are wider, N is narrower.
int smallGlyphWidth(char glyph) {
  if (glyph == 'M' || glyph == 'm' || glyph == 'W' || glyph == 'w') return 5;
  if (glyph == 'N' || glyph == 'n') return 4;
  return 3;
}

// Total width of a string in the small font, including the 1-pixel gaps.
int smallTextWidth(const char *text) {
  int width = 0;
  for (int i = 0; text[i]; i++) width += smallGlyphWidth(text[i]) + (i ? 1 : 0);
  return width;
}

// Draws text in the small 3x5 font. left and right clip it to a sub-area of the panel.
void drawSmallText(const char *text, int x, int y, uint8_t colour, int left = 0, int right = 64) {
  for (int i = 0; text[i] != '\0'; x += smallGlyphWidth(text[i]) + 1, i++) {
    if (text[i] == ':') {
      if (x + 1 < left || x + 1 >= right) continue;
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
        if (x + col >= left && x + col < right && (rows[row] & (1 << (width - col - 1)))) {
          drawPixel(x + col, y + row, colour);
        }
      }
    }
  }
}

// All prominent numbers use a 6 x 12 cell, two-pixel strokes and a one-pixel gap.
// Small units and secondary information keep the compact 3 x 5 font.
const uint32_t VALUE_WHITE = 0xFFFBF8;  // sRGB (248, 251, 255)
const uint32_t VALUE_AMBER = 0x92A0FF;  // sRGB (255, 160, 146)
const uint32_t VALUE_GOLD = 0xACE0FF;   // sRGB (255, 224, 172)
const uint32_t VALUE_GREEN = 0xD7FB79;  // sRGB (121, 251, 215)

// Fills a rectangle with a 24-bit sRGB colour (used by the big numbers and scenes).
void fillValueArea(int x, int y, int width, int height, uint32_t colour) {
  const int left = max(0, x), top = max(0, y);
  const int right = min(64, x + width), bottom = min(32, y + height);
  if (left >= right || top >= bottom) return;
  for (int row = top; row < bottom; row++)
    for (int col = left; col < right; col++) pixels[row][col] = colour;
}

// Draws the lit segments of one big digit. The bits in "on" pick which of the
// seven segments to light, in the usual seven-segment order.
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

// Draws one big digit (0-9) in a 6 x 12 cell. The 1 gets its own shape.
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

// Width of one big-font character, in pixels.
int valueGlyphWidth(char glyph) {
  if (glyph == ':' || glyph == '.' || glyph == ',') return 2;
  if (glyph == 'K') return 3;
  return 6;
}

// Total width of a string in the big font.
int valueTextWidth(const char *text) {
  int width = 0;
  for (int i = 0; text[i]; i++) width += valueGlyphWidth(text[i]) + (i ? 1 : 0);
  return width;
}

// Draws a string in the big font: digits, colon, decimal point, comma, plus, P and K.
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

// Draws a big-font string centred inside a horizontal band.
void drawCenteredValue(const char *text, int left, int width, int y, uint32_t colour = VALUE_WHITE) {
  drawValueText(text, left + (width - valueTextWidth(text)) / 2, y, colour);
}

// Days in a month, allowing for leap years.
uint8_t monthLength(uint16_t year, uint8_t month) {
  const uint8_t lengths[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
  if (month == 1 && (year % 4 == 0) && (year % 100 != 0 || year % 400 == 0)) return 29;
  return lengths[month];
}

// Demo clocks run at 60x speed. The date, digits and landscape have separate rows.
// ClockScenes.h: the four clock faces (sky, sun, moon, stars, weather) and the set-time clock.
#include "ClockScenes.h"

// Focus countdown (screen 13): counts down from 24:38 and stops at 00:00.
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

// Event countdown (screen 14): days and hours left until a fixed date.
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

// World clocks (screen 17): two small city clocks and one large clock.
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

// Next race countdown (screen 20): days and hours to a fixed race start.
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

// Music progress time (screen 15): the elapsed time of a song that runs 3:55.
void drawMusicProgress(uint32_t elapsedSeconds) {
  const uint16_t played = (134 + elapsedSeconds) % 235;  // Love Story runs 3:55.
  // The meter is drawn separately so it can move between timer ticks.
  fillArea(22, 19, 42, 13, 0);
  char timeText[6];
  snprintf(timeText, sizeof(timeText), "%02u:%02u", played / 60, played % 60);
  drawCenteredValue(timeText, 22, 42, 19);
}

// Move the complete title up by one LED, leaving a blank row below it.
// Used by spaceSceneArtwork() to make room for the numbers under a title.
void liftTitle(uint8_t firstRow, uint8_t lastRow) {
  for (uint8_t y = firstRow; y <= lastRow; y++) {
    memcpy(pixels[y - 1], pixels[y], sizeof(pixels[y]));
  }
  memset(pixels[lastRow], 0, sizeof(pixels[lastRow]));
}

// Small layout corrections to the approved artwork where sections touch.
// Runs after a scene is drawn and moves a few pixels so nothing overlaps.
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
// Scene numbers come from the artwork; the big figures are redrawn as text.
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
// Returns the glyph's colour if the pixels already match the expected shape, else 0.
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

// Draws a 3 to 5 pixel wide glyph of the given shape and colour.
void writeFlightGlyph(int x, int y, int width, const uint8_t *rows, uint32_t colour) {
  for (int row = 0; row < 5; row++) {
    for (int col = 0; col < width; col++) {
      pixels[y + row][x + col] = (rows[row] & (1 << (width - col - 1))) ? colour : 0;
    }
  }
}

// Widen the old N by one column. Shift a following E right to retain its gap.
// Returns false and changes nothing if the pixels are not the expected old N
// or there is no room for the wider letter.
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

// Swaps an old M in the flight text for the new, clearer M shape.
void replaceFlightM(int x, int y) {
  const uint8_t oldM[5] = { 17, 27, 21, 17, 17 };
  const uint32_t colour = matchFlightGlyph(x, y, 5, oldM);
  if (colour) writeFlightGlyph(x, y, 5, FONT_M_5X5, colour);
}

// FlightMap.h: the moving map (scrolling river, terrain, plane and compass).
#include "FlightMap.h"

// Reuse the three flight information pages alongside a continuously moving map.
// The text page (0-2) is drawn left, the map on the right, and page 2 edits some letters.
void drawFlightFrame(uint32_t now) {
  const uint8_t page = ((now - screenChangedAt) / (FLIGHT_HOLD_MS / 3)) % 3;
  const uint8_t sample = flightLoopTime / 180000UL;
  decodeFlightFrame(FLIGHT_TEXT_RUNS, FLIGHT_TEXT_OFFSETS, page * 10 + sample);
  for (int y = 0; y < 30; ++y) pixels[y][36] = 0;  // One blank column between the map and text.
  if (page == 2) {
    replaceFlightM(9, 8);
    replaceFlightN(23, 8);
    replaceFlightM(25, 15);
    const unsigned bearing = flightBearing(flightLoopTime);
    char course[8];
    snprintf(course, sizeof(course), "%s %03u", bearing < 68 ? "NE" : "E", bearing);
    fillArea(0, 22, 36, 6, 0);
    drawSmallText(course, 1, 22, 63);
  }
  drawMovingFlightMap(flightLoopTime);
  fillArea(0, 30, 64, 1, 0);
  // The progress meter occupies row 31 after the page is rendered.
}

// Disaster alert event screen (sample data), outside the rotation.
// The alert flashes between a red-background and an inverted red-text design every 500 ms.
const uint32_t ALERT_BLINK_MS = 500UL;
const uint32_t ALERT_RED = 0x4C54FF;   // sRGB (255, 84, 76)
const uint32_t ALERT_INK = 0x080721;   // sRGB (33, 7, 8)
const uint32_t ALERT_ICE = 0xFFFAE0;   // sRGB (224, 250, 255)
const uint32_t ALERT_GOLD = 0x43BFFF;  // sRGB (255, 191, 67)
bool alertActive = false;              // True while the alert is shown (set by "alert").
bool alertInverted = false;            // Blink phase last drawn.
uint32_t alertStartedAt = 0;           // When the blink started, so the phase starts at red.

// Centered 3x5 text in 24-bit colour: drawSmallText only takes 2-bit colours and has no '!'.
// scale = 2 makes each letter pixel a 2 x 2 block, for the big FLOOD word.
void drawAlertText(const char *text, int y, uint32_t colour, int scale = 1) {
  const uint8_t bang[5] = { 2, 2, 2, 0, 2 }, colon[5] = { 0, 2, 0, 2, 0 };
  int x = (64 - (int(strlen(text)) * 4 - 1) * scale) / 2;
  for (; *text; text++, x += 4 * scale) {
    const int glyph = fontIndex(*text);
    const uint8_t *rows = *text == '!' ? bang : *text == ':' ? colon
                                              : glyph >= 0   ? FONT_3X5[glyph]
                                                             : nullptr;
    if (!rows) continue;
    for (int row = 0; row < 5; row++)
      for (int col = 0; col < 3; col++)
        if (rows[row] & (4 >> col))
          fillValueArea(x + col * scale, y + row * scale, scale, scale, colour);
  }
}

// The logo name, in the same 3x5 font, with the panel's wider N.
// Used by the startup animation.
void drawLogoText(const char *text, int x, int y, uint32_t colour) {
  for (; *text; text++) {
    const bool wide = *text == 'N';
    const int width = wide ? 4 : 3;
    const int glyph = fontIndex(*text);
    const uint8_t *rows = wide ? FONT_N_4X5 : glyph >= 0 ? FONT_3X5[glyph]
                                                         : nullptr;
    if (rows)
      for (int row = 0; row < 5; row++)
        for (int col = 0; col < width; col++)
          if (rows[row] & (1 << (width - col - 1))) fillValueArea(x + col, y + row, 1, 1, colour);
    x += width + 1;
  }
}

// Returns true on alternate 500 ms blink phases of the flood alert.
bool alertPhase(uint32_t now) {
  return ((now - alertStartedAt) / ALERT_BLINK_MS) & 1;
}

// Draws the flood alert: a blinking red banner, large FLOOD, and the sample time line.
void drawAlertScreen(uint32_t now) {
  alertInverted = alertPhase(now);
  fillValueArea(0, 0, 64, 32, 0);
  if (!alertInverted) fillValueArea(0, 0, 64, 8, ALERT_RED);
  drawAlertText("TEST ! ALERT", 1, alertInverted ? ALERT_RED : ALERT_INK);
  drawAlertText("FLOOD", 11, ALERT_ICE, 2);
  drawAlertText("KOCHI  TO 21:00", 25, ALERT_GOLD);
}

// Startup: the logo draws itself, then a short loading sweep. The demo is
// offline, so there is no status text. Matches the ESP32 firmware's animation.
// Timeline (ms after power-up): 0-3000 logo draws; then a radar sweep with a
// test square. The startup ends after STARTUP_END_MS, or early on serial input.
const uint32_t STARTUP_INTRO_MS = 3000;
const uint32_t STARTUP_END_MS = 15000;
const uint32_t LOGO_CYAN = 0xFFDC50;       // sRGB (80, 220, 255)
const uint32_t LOGO_DIM = 0x705618;        // sRGB (24, 86, 112)
const uint32_t LOGO_TRAIL = 0xAA8C3C;      // sRGB (60, 140, 170)
const uint32_t LOGO_AMBER = 0x00B0FF;      // sRGB (255, 176, 0)
const uint32_t LOGO_AMBER_DIM = 0x003750;  // sRGB (80, 55, 0)
bool startingUp = true;                    // True until the startup animation ends.
uint32_t startupStartedAt = 0;

// Circle outline, clockwise from startDegrees (0 is right) for sweepDegrees.
// Draws each pixel whose distance from the centre is close to the radius.
void drawArc(int cx, int cy, float radius, float startDegrees, float sweepDegrees, uint32_t colour) {
  const int reach = int(radius) + 1;
  for (int dy = -reach; dy <= reach; dy++) {
    for (int dx = -reach; dx <= reach; dx++) {
      const float distance = sqrtf(float(dx * dx + dy * dy));
      if (distance < radius - 0.6f || distance >= radius + 0.6f) continue;
      float turned = startDegrees - atan2f(float(-dy), float(dx)) * 57.29578f;
      while (turned < 0) turned += 360;
      while (turned >= 360) turned -= 360;
      if (turned <= sweepDegrees) fillValueArea(cx + dx, cy + dy, 1, 1, colour);
    }
  }
}

// Draws a straight line of pixels between two points (a simple line algorithm).
void drawRay(int x0, int y0, int x1, int y1, uint32_t colour) {
  const int steps = max(abs(x1 - x0), abs(y1 - y0));
  for (int i = 0; i <= steps; i++) {
    const float part = steps ? float(i) / steps : 0.0f;
    fillValueArea(int(lroundf(x0 + (x1 - x0) * part)), int(lroundf(y0 + (y1 - y0) * part)), 1, 1, colour);
  }
}

// Turns a time into a 0.0-1.0 fraction between two times, clamped at both ends.
// Used to animate the logo parts one after another.
float startupFraction(uint32_t ms, uint32_t from, uint32_t to) {
  if (ms <= from) return 0.0f;
  return ms >= to ? 1.0f : float(ms - from) / (to - from);
}

// Draws one frame of the startup animation for the given time since power-up.
void drawStartup(uint32_t ms) {
  fillValueArea(0, 0, 64, 32, 0);
  if (ms < STARTUP_INTRO_MS) {
    drawArc(15, 16, 12, 20, 310 * startupFraction(ms, 100, 900), LOGO_CYAN);
    if (ms >= 400) drawArc(15, 16, 6, 0, 360, LOGO_DIM);
    const int ray = int(lroundf(9 * startupFraction(ms, 900, 1300)));
    if (ray > 0) drawRay(15, 16, 15 + ray, 16 - ray, VALUE_WHITE);
    fillValueArea(14, 15, 3, 3, VALUE_WHITE);
    if (ms >= 1300) fillValueArea(24, 5, 3, 3, LOGO_AMBER);
    if (ms >= 1400) drawLogoText("OPEN", 37, 10, VALUE_WHITE);
    if (ms >= 1550) drawLogoText("RADAR", 37, 17, LOGO_CYAN);
    return;
  }
  const uint32_t turn = (ms - STARTUP_INTRO_MS) % 1200;  // One sweep lasts 1.2 s.
  const float angle = 45.0f - 360.0f * turn / 1200;
  drawArc(32, 16, 10, 20, 310, LOGO_CYAN);
  // Place the expanding range ring behind the sweep.
  drawArc(32, 16, 2 + turn / 170, 0, 360, rgbInk(22, 78, 94));
  for (int trail = 2; trail >= 0; trail--) {
    const float radians = (angle + trail * 22.0f) * 0.0174533f;
    drawRay(32, 16, 32 + int(lroundf(8 * cosf(radians))), 16 - int(lroundf(8 * sinf(radians))),
            trail == 0 ? VALUE_WHITE : trail == 1 ? LOGO_TRAIL
                                                  : LOGO_DIM);
  }
  fillValueArea(31, 15, 3, 3, VALUE_WHITE);
  fillValueArea(39, 7, 3, 3, turn < 400 ? LOGO_AMBER : LOGO_AMBER_DIM);
  // Bottom-right test square: pure red, green, then blue, half a second each.
  const uint32_t rgb[3] = { 0x0000FF, 0x00FF00, 0xFF0000 };
  fillValueArea(59, 27, 4, 4, rgb[((ms - STARTUP_INTRO_MS) / 500) % 3]);
}

// DisplayEffects.h: colour themes, the market chart, and the slide-in effect.
#include "DisplayEffects.h"

// Draws whichever screen is current into drawBuffer, then colour-corrects it.
// Each branch draws one kind of screen; the extra steps after them add labels,
// blanking and the moving bars.
void renderCurrentScreen(uint32_t now) {
  if (startingUp) {
    drawStartup(now - startupStartedAt);
    applyColorCorrection();
    redrawRequested = false;
    return;
  }
  if (alertActive || currentScreen == ALERT_SCREEN) {
    drawAlertScreen(now);
    applyColorCorrection();
    redrawRequested = false;
    return;
  }
  if (currentScreen == ROOM_SCREEN) {
    drawRoomDemo(now);
  } else if (currentScreen == FLIGHT_SCREEN) {
    drawFlightFrame(now);
  } else if (currentScreen == F1_SCREEN) {
    const uint8_t frame = ((now - f1AnimationStartedAt) / 80UL) % 12;
    drawPaletteFrame(F1_PALETTE_RUNS, F1_PALETTE_OFFSETS, frame);
  } else if (currentScreen < 4 && CLOCK_SCREEN == 0) {
    drawSetClock(now, weatherMode);
  } else if (currentScreen < 4) {
    if (!clockStarted[currentScreen]) {
      clockStarted[currentScreen] = true;
      clockStartedAt[currentScreen] = now;
    }
    drawAnimatedClock(currentScreen, now - clockStartedAt[currentScreen], weatherMode);
  } else {
    drawPaletteFrame(SCENE_PALETTE_RUNS, SCENE_PALETTE_OFFSETS, currentScreen);
  }
  if (currentScreen != ROOM_SCREEN && currentScreen != FLIGHT_SCREEN && currentScreen >= 4) {
    spaceSceneArtwork(currentScreen);
    drawPrimaryValues(currentScreen);
  }
  if (currentScreen == 12) {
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
    fillArea(0, 29, 64, 3, 0);  // One blank row above the progress bar.
  }
  applyDisplayEffects(currentScreen, now, visualTheme, now - transitionStartedAt);
  applyColorCorrection();
  // The main loop packs the completed RGB777 frame for the scanner.
  redrawRequested = false;
}



// Moves to the next or previous screen and resets the timers for it.
void selectScreen(int step, uint32_t now) {

  currentScreen = (currentScreen + SCREEN_COUNT + step) % SCREEN_COUNT;

  screenChangedAt = now;
  transitionStartedAt = now;

  f1AnimationStartedAt = now;

  lastAnimationAt = now;

  redrawRequested = true;
  alertActive = false;
  if (currentScreen == ALERT_SCREEN) alertStartedAt = now;  // Start the blink on red.

  Serial.print("Screen ");

  Serial.print(currentScreen + 1);

  Serial.print(" / ");
  Serial.println(SCREEN_COUNT);
}



// n, p and the rotation. With CLOCK_SCREEN 0 screens 1-4 are the same clock,
// so stepping shows it only once.
void stepScreen(int direction, uint32_t now) {
  int next = (currentScreen + SCREEN_COUNT + direction) % SCREEN_COUNT;
  if (CLOCK_SCREEN == 0 && next >= 1 && next <= 3) next = direction > 0 ? 4 : 0;
  selectScreen(next - currentScreen, now);
}

// Reads Serial Monitor text one character at a time and runs complete commands.
// Each line ends with a newline. Lines longer than 19 characters are rejected.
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

    if (!strcmp(command, "n")) stepScreen(1, now);

    else if (!strcmp(command, "p")) stepScreen(-1, now);

    else if (!strcmp(command, "time")) printTime();

    else if (!strncmp(command, "time ", 5)) setTime(command + 5, now);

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

    } else if (!strncmp(command, "screen ", 7)) {
      char *end = nullptr;
      const long requested = strtol(command + 7, &end, 10);
      if (end != command + 7 && *end == '\0' && requested >= 1 && requested <= SCREEN_COUNT)
        selectScreen(int(requested - 1) - currentScreen, now);
      else Serial.println("Use screen 1-22");
    } else if (!strncmp(command, "weather ", 8)) {
      const char *mode = command + 8;
      if (!strcmp(mode, "clear")) weatherMode = 0;
      else if (!strcmp(mode, "rain")) weatherMode = 1;
      else if (!strcmp(mode, "storm")) weatherMode = 2;
      else {
        Serial.println("Use weather clear/rain/storm");
        length = 0;
        continue;
      }
      redrawRequested = true;
      Serial.println("Weather effect updated");
    } else if (!strncmp(command, "theme ", 6)) {
      const char *mode = command + 6;
      const char *names[] = { "classic", "aurora", "arcade", "amber", "radar", "minimal", "cyber" };
      uint8_t selected = 0;
      while (selected < 7 && strcmp(mode, names[selected])) ++selected;
      if (selected == 7) Serial.println("Theme: classic/aurora/arcade/amber/radar/minimal/cyber");
      else {
        visualTheme = selected;
        redrawRequested = true;
        Serial.println("Theme updated");
      }
    } else if (!strncmp(command, "settle ", 7)) {
      char *end = nullptr;
      const long requested = strtol(command + 7, &end, 10);
      if (end != command + 7 && *end == '\0' && requested >= 1 && requested <= 5) {
        settleMicros = requested;
        Serial.println("Latch settle time updated");
      } else Serial.println("Use settle 1-5");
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
      Serial.print("RGB gains: ");
      Serial.print(redGain);
      Serial.print(' ');
      Serial.print(greenGain);
      Serial.print(' ');
      Serial.println(blueGain);
    } else if (!strncmp(command, "rgb ", 4)) {
      char *end = nullptr;
      long values[3];
      char *next = command + 4;
      bool valid = true;
      for (uint8_t i = 0; i < 3; i++) {
        values[i] = strtol(next, &end, 10);
        if (end == next || values[i] < 0 || values[i] > 200) {
          valid = false;
          break;
        }
        if (i < 2 && *end != ' ') {
          valid = false;
          break;
        }
        next = end;
        while (*next == ' ') next++;
      }
      if (valid && *next == '\0') {
        redGain = values[0];
        greenGain = values[1];
        blueGain = values[2];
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



// Runs once at power-up: sets pins, starts serial, builds the gamma table,
// loads the saved time and starts the scan timer.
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
  Serial.println("OpenRadar n/p pause/resume screen 1-22 alert/clear time HH:MM");
  loadTime();
  printTime();
  Serial.println("theme classic/aurora/arcade/amber/radar/minimal/cyber; weather clear/rain/storm");
  Serial.println("brightness 0-255 gamma 0.5-3.0 rgb R G B dither on/off settle 1-5");
  Serial.print("Brightness starts at ");
  Serial.print(brightness);
  Serial.println("/255, gamma 1.0 IEC sRGB, spatial dither on.");



  screenChangedAt = millis();
  startupStartedAt = screenChangedAt;
  transitionStartedAt = screenChangedAt;

  f1AnimationStartedAt = screenChangedAt;

  flightPreviousTime = screenChangedAt;

  if (!startCycleCounter()) {
    Serial.println("DWT cycle counter unavailable; 7-bit scan stopped");
  } else if (!startScanTimer()) {
    Serial.println("Display timer setup failed");
  }
}



// UNO R4 Minima port 1 carries all six RGB signals and the clock.
// Direct port writes: the R4 has GPIO "ports". Each bit in these masks is one
// pin on port 1 (for example bit 5 = P105). Writing a bit pattern at once is much
// faster than calling digitalWrite() for each pin, which the scan needs.

const uint32_t RGB_MASK = (1u << 5) | (1u << 4) | (1u << 3) |

                          (1u << 2) | (1u << 6) | (1u << 7);

const uint32_t CLOCK_MASK = 1u << 10;
const uint32_t OE_MASK = 1u << 14;  // A0 is P014 on UNO R4 Minima.



// Precompute the physical GPIO data for each bit plane. The drawing buffer
// packs RGB777 into bits 0/7/14; each plane still carries six HUB75 pins.
// This is the bit-plane step: for each plane, it takes one bit from every
// channel of every pixel and packs the six results into the bytes the timer
// will shift out. Only 4 pixels fit in each 24-bit group (6 bits each).
// Done ahead of time, so the timer interrupt does no per-pixel work.
void buildScanPlanes(uint8_t back) {
  for (uint8_t row = 0; row < 16; row++) {
    for (uint8_t x = 0, offset = 0; x < 64; x += 4, offset += 3) {
      // Read these eight pixels once, then reuse them for all seven planes.
      uint32_t upperPixels[4], lowerPixels[4];
      for (uint8_t i = 0; i < 4; i++) {
        upperPixels[i] = uint32_t(pixels[row][x + i]);
        lowerPixels[i] = uint32_t(pixels[row + 16][x + i]);
      }
      for (uint8_t plane = 0; plane < RGB_PLANES; plane++) {
        uint32_t packed = 0;
        for (uint8_t i = 0; i < 4; i++) {
          const uint32_t upper = upperPixels[i] >> plane;
          const uint32_t lower = lowerPixels[i] >> plane;
          const uint32_t portBits = ((upper & 1u) << 5) | ((upper & 128u) >> 3) | ((upper & 16384u) >> 11) | ((lower & 1u) << 2) | ((lower & 128u) >> 1) | ((lower & 16384u) >> 7);
          packed |= (portBits >> 2) << (i * 6);
        }
        scanPlanes[back][plane][row][offset] = uint8_t(packed);
        scanPlanes[back][plane][row][offset + 1] = uint8_t(packed >> 8);
        scanPlanes[back][plane][row][offset + 2] = uint8_t(packed >> 16);
      }
    }
  }
  __DMB();
  frameReady = true;
}

// The panel code's speed depends on where it sits in flash. In some positions,
// light leaked into neighbouring pixels, so an unrelated edit could bring the
// leak back. PANEL_CODE always starts a function 4 bytes after an 8-byte
// boundary, the position that was clean on the panel. The "@" comments out the
// rest of the line that GCC writes. Keep it on shiftRow() and scanRow().
#define PANEL_CODE(name) __attribute__((noinline, section(".text." name ",\"ax\",%progbits\n.balign 8\nnop.w\n@")))

// Shift four pixels per packed word. Precomputing the six signals saves work
// in the timer compared with extracting the RGB channels there.
// Clocks one row of data out to the panel, one pixel at a time: put the colour
// bits on the pins, pulse CLK high, then low. The NOPs add the short delays
// the panel needs between edges.
PANEL_CODE("shiftRow")
void shiftRow(const uint8_t *data) {
  for (uint8_t offset = 0; offset < ROW_BYTES; offset += 3) {
    uint32_t packed = uint32_t(data[offset]) | (uint32_t(data[offset + 1]) << 8)
                      | (uint32_t(data[offset + 2]) << 16);
    for (uint8_t i = 0; i < 4; i++, packed >>= 6) {
      const uint32_t rgb = (packed & 63u) << 2;
      R_PORT1->PCNTR3 = rgb | ((RGB_MASK & ~rgb) << 16);
      __NOP();
      __NOP();
      __NOP();
      __NOP();
      R_PORT1->PCNTR3 = CLOCK_MASK;
      __NOP();
      __NOP();
      __NOP();
      __NOP();
      R_PORT1->PCNTR3 = CLOCK_MASK << 16;
    }
  }
}

// Interrupt routine, called by the hardware timer about 12,800 times a second.
// Each call does one slot: it shows one row of one bit plane, lit for a time that
// depends on the bit's weight. Slot 0 of each frame also swaps the buffers.
// The "brightness timing" is the OE pulse: OE low lights the LEDs. Its length is
// set by DWT->CYCCNT, so bit 0 is the shortest and each higher bit is twice as long.
// Planes 0-5 get weights 1,2,4,8,16,32. Plane 6 uses weight 32 and is repeated in
// slots 6 and 7 for the full 64-unit total. 16 rows x 8 slots = one frame.
PANEL_CODE("scanRow")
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
  const uint8_t plane = slot < 7 ? slot : 6;  // Repeat the top bit in slot 7.
  shiftRow(scanPlanes[front][plane][row]);

  // The scan advances to another multiplexed row on every callback. Keep
  // updating these address lines for each row/plane slot.
  // D8/D9 are P304/P303, D10/D11 are P112/P109.
  // The row number (0-15) is split across the four ROW lines on two ports.
  const uint32_t rowPort3Mask = (1u << 4) | (1u << 3);
  const uint32_t rowPort1Mask = (1u << 12) | (1u << 9);
  const uint32_t rowPort3 = ((row & 1u) << 4) | ((row & 2u) << 2);
  const uint32_t rowPort1 = ((row & 4u) << 10) | ((row & 8u) << 6);
  R_PORT3->PCNTR3 = rowPort3 | ((rowPort3Mask & ~rowPort3) << 16);
  R_PORT1->PCNTR3 = rowPort1 | ((rowPort1Mask & ~rowPort1) << 16);
  R_PORT1->PCNTR3 = 1u << 11;  // Latch the shifted data into the panel.
  __NOP();
  __NOP();
  __NOP();
  __NOP();
  R_PORT1->PCNTR3 = 1u << 27;       // Latch low again.
  delayMicroseconds(settleMicros);  // Keep OE blank while panel outputs settle.

  // Scale one base unit once, then target binary cycle multiples. DWT reads,
  // GPIO writes, and loop overhead add unmeasured time to each OE pulse.
  const uint8_t dwellPlane = plane < 6 ? plane : 5;
  const uint32_t onCycles = uint32_t(frameBaseOnCycles) << dwellPlane;
  if (onCycles) {
    R_PORT0->PCNTR3 = OE_MASK << 16;  // OE low: LEDs on.
    const uint32_t onStartedAt = DWT->CYCCNT;
    while (uint32_t(DWT->CYCCNT - onStartedAt) < onCycles) {}
    R_PORT0->PCNTR3 = OE_MASK;  // OE high: LEDs off.
  }
  // The remaining timer interval stays blank. Slots 6 and 7 repeat plane 6.
  if (++row == 16) {
    row = 0;
    if (++slot == SCAN_SLOTS) slot = 0;
  }
}

// Main loop: runs all the time between interrupts. It handles serial input,
// keeps the clock, moves to the next screen when due, and redraws the picture
// into the back buffer when something has changed. It never touches the pins itself.
void loop() {

  const uint32_t now = millis();

  flightLoopTime = (flightLoopTime + (now - flightPreviousTime)) % 1800000UL;

  flightPreviousTime = now;

  handleSerial(now);
  keepTime(now);

  if (startingUp) {
    // An alert or a screen change ends the startup early.
    if (alertActive || screenChangedAt != startupStartedAt || now - startupStartedAt >= STARTUP_END_MS) {
      startingUp = false;
      transitionStartedAt = now;
      screenChangedAt = now;
      f1AnimationStartedAt = now;
      redrawRequested = true;
    } else {
      static uint32_t lastStartupFrame = 0;
      if (!frameReady && now - lastStartupFrame >= 40UL) {
        lastStartupFrame = now;
        renderCurrentScreen(now);
        buildScanPlanes(1 - front);
      }
      return;
    }
  }



  if (CLOCK_SCREEN == 0 && !alertActive && !rotationPaused && now - screenChangedAt >= (currentScreen < 4 ? CLOCK_HOLD_MS : currentScreen == FLIGHT_SCREEN ? FLIGHT_HOLD_MS
                                                                                                                                                           : SCREEN_HOLD_MS)) {

    stepScreen(1, now);
  }



  bool animationFrameDue = false;

  if (alertActive || currentScreen == ALERT_SCREEN) {
    if (alertPhase(now) != alertInverted) redrawRequested = true;

  } else if (currentScreen == 12 && focusStarted) {

    const uint32_t elapsed = (now - focusStartedAt) / 1000UL;

    if (elapsed != focusLastSecond) redrawRequested = true;

  } else if (currentScreen == 13 && countdownStarted) {

    const uint32_t elapsed = (now - countdownStartedAt) / 1000UL;

    if (elapsed != countdownLastMinute) redrawRequested = true;

  } else if (currentScreen == 16 && worldClockStarted) {

    const uint32_t elapsed = (now - worldClockStartedAt) / 1000UL;

    if (elapsed != worldClockLastMinute) redrawRequested = true;

  } else if (currentScreen == 19 && nextRaceStarted) {

    const uint32_t elapsed = (now - nextRaceStartedAt) / 1000UL;

    if (elapsed != nextRaceLastMinute) redrawRequested = true;
  }

  // The timer continues scanning the front buffer while the sketch draws.
  // Schedule one final frame after the slide, including for static artwork.
  if (!alertActive && currentScreen != ALERT_SCREEN) {
    const bool sliding = now - transitionStartedAt < 280UL;
    const bool chart = currentScreen == 4 || currentScreen == 5;
    const uint32_t effectDuration = chart ? 1200UL : 280UL;
    const bool effectPending = lastAnimationAt - transitionStartedAt < effectDuration;
    const bool animated = currentScreen < 4 || currentScreen == F1_SCREEN || currentScreen == FLIGHT_SCREEN || currentScreen == ROOM_SCREEN || currentScreen == 11 || currentScreen == 14 || currentScreen == 18;
    const uint32_t interval = sliding || currentScreen < 4 ? 40UL : 80UL;
    animationFrameDue = (animated || effectPending) && now - lastAnimationAt >= interval;
  }

  if (!frameReady && (redrawRequested || animationFrameDue)) {
    lastAnimationAt = now;

    renderCurrentScreen(now);
    buildScanPlanes(1 - front);
  }
}
