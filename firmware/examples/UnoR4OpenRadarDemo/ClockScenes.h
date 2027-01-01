// ClockScenes.h: the four clock faces (sunrise, day, sunset, night) and the
// clock that shows the time you set. Included from UnoR4OpenRadarDemo.ino.
//
// Every clock is drawn fresh each frame into drawBuffer:
//   1. a date line at the top,
//   2. the four-digit time in a big 6 x 12 font, with a "rolling" animation
//      when a minute changes,
//   3. a landscape (sky, sun or moon, hills, lake) in the bottom 11 rows.
#pragma once

// Colours in the drawing buffer are sRGB, with red in the low byte.
// Builds a 24-bit colour from three 8-bit values, red in the lowest byte.
constexpr uint32_t rgbInk(uint8_t r, uint8_t g, uint8_t b) {
  return uint32_t(r) | (uint32_t(g) << 8) | (uint32_t(b) << 16);
}

// Blend in 256 steps. Both endpoints are exact.
// amount = 0 gives colour a, amount = 256 gives colour b. Red and blue are
// blended together and green separately, so the 8-bit maths does not overflow.
uint32_t mixInk(uint32_t a, uint32_t b, unsigned amount) {
  const unsigned inv = 256 - amount;
  const uint32_t rb = ((a & 0xff00ffu) * inv + (b & 0xff00ffu) * amount) >> 8;
  const uint32_t g = ((a & 0xff00u) * inv + (b & 0xff00u) * amount) >> 8;
  return (rb & 0xff00ffu) | (g & 0xff00u);
}

// The colours for one clock scene: sky top, sky near the horizon, distant hills,
// the near bank, the water, and an accent colour for the sun or moon glow.
struct ClockPalette {
  uint32_t zenith, horizon, distant, foreground, water, accent;
};

// Four palettes, in order: sunrise, day, sunset, night.
const ClockPalette skies[] = {{rgbInk(52, 43, 110), rgbInk(255, 157, 99), rgbInk(115, 61, 104),
                               rgbInk(41, 33, 71), rgbInk(68, 59, 116), rgbInk(255, 180, 106)},
                              {rgbInk(21, 101, 191), rgbInk(126, 227, 248), rgbInk(47, 133, 144),
                               rgbInk(14, 77, 89), rgbInk(24, 122, 168), rgbInk(88, 226, 252)},
                              {rgbInk(81, 29, 112), rgbInk(255, 89, 48), rgbInk(128, 39, 89),
                               rgbInk(48, 23, 62), rgbInk(83, 37, 101), rgbInk(255, 126, 115)},
                              {rgbInk(9, 16, 48), rgbInk(39, 62, 127), rgbInk(24, 34, 78),
                               rgbInk(8, 14, 36), rgbInk(22, 42, 87), rgbInk(144, 168, 255)}};

// Draws the sky, sun or moon, hills, lake and any weather for one clock scene.
// scene: 0 sunrise, 1 day, 2 sunset, 3 night. ms: animation time.
// weather: 0 clear, 1 rain, 2 storm. dayIndex: days since start (moves the moon's shadow).
void drawClockLandscape(uint8_t scene, uint32_t ms, uint8_t weather, unsigned dayIndex) {
  const ClockPalette &sky = skies[scene];
  const bool night = scene == 3;
  const int sunX[] = {26, 38, 42, 41};
  const int cx = sunX[scene];
  // Reverse at the horizon so the sun never jumps two rows on wraparound.
  // "travel" goes 0,1,2,1,0... so the sun rises and sets smoothly.
  const int travel = 2 - abs(int((ms / 2000) % 4) - 2);
  const int cy = scene == 0 ? 26 - travel : scene == 2 ? 24 + travel : 24;
  const uint32_t light = night ? rgbInk(199, 230, 255) : rgbInk(255, 235, 151);
  // Sky and atmospheric halo. The moon's shadow advances with the demo date.
  for (int y = 21; y <= 28; ++y) {
    const uint32_t ink = mixInk(sky.zenith, sky.horizon, (y - 21) * 36);
    for (int x = 0; x < 64; ++x) {
      int dx = x - cx, dy = y - cy;
      int distance = dx * dx + dy * dy;
      uint32_t shade = ink;
      if (distance < 64) shade = mixInk(ink, sky.accent, (64 - distance) * (night ? 1 : 2));
      if (distance <= 7) {
        int shadow = int((dayIndex / 2 + 4) % 15) - 7;
        if (!night || (dx + shadow) * (dx + shadow) + (dy + 1) * (dy + 1) > 7) shade = light;
      }
      pixels[y][x] = weather ? mixInk(shade, rgbInk(34, 54, 88), 170) : shade;
    }
  }
  if (night && !weather) {
    // Stars: a fixed pattern on rows 21-25, skipping the area around the moon.
    for (int i = 0; i < 13; ++i) {
      int x = (i * 23 + 3) % 64;
      if (abs(x - cx) > 5) pixels[21 + (i * 3) % 5][x] = i % 3 ? sky.accent : light;
    }
    // A short meteor crosses the left half once per cycle.
    int phase = int(ms % 8500) - 2800;
    if (phase >= 0 && phase < 650) {
      int x = 6 + phase / 32, y = 21 + phase / 160;
      for (int i = 0; i < 5; ++i)
        pixels[y][x - i] = mixInk(light, sky.zenith, 50 * i);
    }
  } else {
    // Two clouds drift across at different speeds. Weather makes them grey.
    for (int i = 0; i < 2; ++i) {
      int x = int((ms / (i ? 390 : 530) + 19 + 38 * i) % 78) - 13;
      int y = 22 + 2 * i;
      uint32_t cloud =
          weather ? rgbInk(86, 105, 137) : mixInk(sky.horizon, VALUE_WHITE, scene == 1 ? 190 : 60);
      fillValueArea(x + 4, y, 5, 1, cloud);
      fillValueArea(x, y + 1, 13, 1, mixInk(cloud, sky.zenith, 72));
    }
    // A small bird-like mark on day scenes, moving left.
    if (scene == 1 && !weather) {
      int x = 62 - int((ms / 170) % 70);
      fillValueArea(x, 22, 2, 1, sky.foreground);
      fillValueArea(x + 2, 23, 1, 1, sky.foreground);
      fillValueArea(x + 3, 22, 2, 1, sky.foreground);
    }
  }

  // Unequal ridges frame a lake. Only the ripples and highlights move.
  // peaks[] sets the hill height every 4 columns; each column blends between two peaks.
  const uint8_t peaks[] = {5, 2, 6, 4, 7, 8, 8, 8, 8, 8, 8, 7, 5, 6, 2, 4, 5};
  for (int x = 0; x < 64; ++x) {
    int i = x / 4;
    int top = 21 + (peaks[i] * (4 - x % 4) + peaks[i + 1] * (x % 4)) / 4;
    for (int y = top; y < 29; ++y)
      pixels[y][x] = sky.distant;
    // Rows 29-31 are water. "wave" moves the ripples sideways over time.
    for (int y = 29; y < 32; ++y) {
      int wave = (x + int(ms / 240) + y * 7) % 13;
      uint32_t ink = wave < 3 ? mixInk(sky.water, sky.horizon, 56) : sky.water;
      if (abs(x - cx + (wave % 3) - 1) <= 33 - y && wave != 1)
        ink = mixInk(sky.water, light, weather ? 45 : 196 - (y - 29) * 49);
      pixels[y][x] = ink;
    }
    // The near bank at each edge of the picture.
    int bank = x < 32 ? x : 63 - x;
    if (bank < 19) fillValueArea(x, 26 + bank / 3, 1, 6, sky.foreground);
  }
  if (weather) {
    // Rain drops fall down the picture. Storm has more drops.
    for (int i = 0; i < (weather == 2 ? 24 : 14); ++i) {
      int y = (i * 5 + int(ms / 66)) % 11;
      int x = (i * 19 + 64 - y / 2) % 64;
      pixels[21 + y][x] = rgbInk(115, 182, 230);
    }
    // Lightning flashes briefly in storm mode, about every 4.7 seconds.
    if (weather == 2 && ms % 4700 < 200) {
      const int bolt[] = {48, 47, 46, 47, 46, 45};
      for (int i = 0; i < 6; ++i)
        pixels[22 + i][bolt[i]] = VALUE_GOLD;
    }
  }
}

// Turns minutes since midnight into the 12-hour clock text, e.g. " 9:05" or "12:00".
void clockDigits(unsigned minutes, char *text) {
  const unsigned hour = (minutes / 60) % 12;
  snprintf(text, 6, "%2u:%02u", hour ? hour : 12, minutes % 60);
}

// Each scene's part of the day, as minutes from midnight: sunrise 05:00-11:59,
// day 12:00-16:59, sunset 17:00-19:59 and night 20:00-04:59 (past midnight).
const uint16_t CLOCK_PART_BEGIN[4] = { 300, 720, 1020, 1200 };
const uint16_t CLOCK_PART_LENGTH[4] = { 420, 300, 180, 540 };

// The time shown after this many ticks, looping within the scene's part of the day.
uint32_t clockMinute(uint8_t scene, uint32_t ticks) {
  const uint32_t begin = CLOCK_PART_BEGIN[scene];
  return begin + (CLOCK_START_MINUTE[scene] - begin + ticks) % CLOCK_PART_LENGTH[scene];
}

// minutes counts from midnight on the first day. rollMs is how long ago the
// minute changed, and animationMs drives the moving landscape.
// The rolling digits: when a minute changes, the old digit slides up and the
// new one comes in from below, over about 200 ms (shift grows 0 to 12 rows).
void drawClockFace(uint8_t scene, uint32_t minutes, uint32_t before, uint32_t rollMs, uint32_t animationMs, uint8_t weather) {
  fillValueArea(0, 0, 64, 32, 0);
  // Day one is DEMO_DAY/DEMO_MONTH/DEMO_YEAR.
  // Works out the date from the day count, moving across months and years.
  const unsigned days = minutes / 1440;
  uint16_t year = DEMO_YEAR;
  uint8_t month = DEMO_MONTH - 1;
  unsigned day = DEMO_DAY + days;
  // Weekday of day one, 0 = Sunday (Sakamoto's method).
  const uint8_t offsets[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
  const unsigned y = DEMO_YEAR - (DEMO_MONTH < 3);
  const unsigned firstWeekday = (y + y / 4 - y / 100 + y / 400 + offsets[month] + DEMO_DAY) % 7;
  while (day > monthLength(year, month)) {
    day -= monthLength(year, month);
    if (++month == 12) {
      month = 0;
      ++year;
    }
  }
  char date[12], current[6], previous[6];
  snprintf(date, sizeof(date), "%s %02u %s", WEEKDAYS[(firstWeekday + days) % 7], day, MONTHS[month]);
  const uint32_t accent = skies[scene].accent;
  drawSmallText(date, (64 - smallTextWidth(date)) / 2, 1, 63);
  drawSmallText(minutes % 1440 < 720 ? "AM" : "PM", 47, 12, 63);
  // Recolour the date and AM/PM text in the scene's accent colour.
  for (int y = 1; y < 17; ++y)
    for (int x = 0; x < 64; ++x)
      if (uint32_t(pixels[y][x])) pixels[y][x] = accent;

  // Draw the incoming digit in the landscape's space, then scroll just its cell.
  clockDigits(minutes, current);
  clockDigits(before, previous);
  const int shift = min(12, int(rollMs / 16));
  const int xPos[] = {9, 17, 25, 29, 37};
  for (int i = 0; i < 5; ++i) {
    const int x = xPos[i];
    if (i == 2) {
      drawValueText(":", x, 8, accent);
    } else if (previous[i] != current[i] && shift < 12) {
      if (previous[i] != ' ') drawSevenSegmentDigit(x, 8, previous[i] - '0');
      if (current[i] != ' ') drawSevenSegmentDigit(x, 20, current[i] - '0');
      // Move the 6-pixel-wide cell up by "shift" rows.
      for (int y = 8; y < 20; ++y)
        for (int j = x; j < x + 6; ++j)
          pixels[y][j] = pixels[y + shift][j];
    } else if (current[i] != ' ')
      drawSevenSegmentDigit(x, 8, current[i] - '0');
  }
  fillValueArea(0, 20, 64, 1, 0);
  drawClockLandscape(scene, animationMs, weather, days);
}

// A fixed preview scene (CLOCK_SCREEN 1-4, or the demo's preset times).
// Demo time: each clock minute lasts CLOCK_MS_PER_MINUTE milliseconds.
void drawAnimatedClock(uint8_t scene, uint32_t elapsedMs, uint8_t weather) {
  const uint32_t ticks = elapsedMs / CLOCK_MS_PER_MINUTE;
  const uint32_t minutes = clockMinute(scene, ticks);
  drawClockFace(scene, minutes, ticks ? clockMinute(scene, ticks - 1) : minutes,
                elapsedMs % CLOCK_MS_PER_MINUTE, elapsedMs, weather);
}

// The set time, with the scene that matches the part of the day.
// Used when CLOCK_SCREEN is 0 and the time came from "time HH:MM" or EEPROM.
void drawSetClock(uint32_t now, uint8_t weather) {
  const uint32_t minuteOfDay = daySeconds / 60;
  uint8_t scene = 3;  // Night, 20:00-04:59.
  for (uint8_t part = 0; part < 3; ++part)
    if (minuteOfDay >= CLOCK_PART_BEGIN[part] && minuteOfDay < uint32_t(CLOCK_PART_BEGIN[part] + CLOCK_PART_LENGTH[part])) scene = part;
  const uint32_t minutes = daysPassed * 1440UL + minuteOfDay;
  const uint32_t rollMs = (daySeconds % 60) * 1000UL + (now - secondCountedAt);
  // 1439 minutes later shows the same digits as one minute earlier.
  drawClockFace(scene, minutes, minutes + 1439, rollMs, now, weather);
}
