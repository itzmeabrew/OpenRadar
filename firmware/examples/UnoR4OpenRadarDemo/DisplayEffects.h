// DisplayEffects.h: colour themes, live meters and charts, and the slide-in
// effect used when the screen changes. Included from UnoR4OpenRadarDemo.ino.
#pragma once

// Four stops per palette, from shadows to highlights. Classic bypasses the ramp.
// Each row is one theme. The theme command picks one of these (theme 1-6).
const uint32_t themeRamp[6][4] = {
    {rgbInk(47, 38, 113), rgbInk(139, 92, 246), rgbInk(50, 224, 207), rgbInk(230, 255, 255)},
    {rgbInk(78, 38, 151), rgbInk(244, 56, 116), rgbInk(255, 163, 46), rgbInk(255, 255, 197)},
    {rgbInk(90, 35, 4), rgbInk(169, 69, 6), rgbInk(249, 143, 25), rgbInk(255, 222, 139)},
    {rgbInk(4, 63, 41), rgbInk(5, 132, 69), rgbInk(45, 220, 113), rgbInk(203, 255, 189)},
    {rgbInk(49, 58, 70), rgbInk(102, 117, 130), rgbInk(174, 189, 200), rgbInk(255, 255, 255)},
    {rgbInk(64, 20, 131), rgbInk(224, 39, 198), rgbInk(20, 207, 252), rgbInk(253, 230, 255)}};

// Re-colours one pixel with a theme. It measures how bright the pixel is, then
// picks a colour from the theme ramp at that brightness.
uint32_t themedPixel(uint32_t source, const uint32_t *ramp) {
  if (!source) return 0;
  const unsigned r = source & 255, g = (source >> 8) & 255, b = source >> 16;
  // Give saturated accents some of their peak channel so blue labels stay legible.
  unsigned level = ((54 * r + 183 * g + 19 * b) / 256 + max(r, max(g, b))) / 2;
  unsigned stop = level / 64;
  uint32_t lower = stop ? ramp[stop - 1] : 0;
  return mixInk(lower, ramp[stop], (level % 64) * 4);
}

// The room monitor screen (screen 22): temperature, humidity and pressure, with
// a trace that moves along the bottom. For the last 4 s of every 10 s it shows a min/max page.
void drawRoomDemo(uint32_t now) {
  fillValueArea(0, 0, 64, 32, 0);
  const uint32_t warm = rgbInk(255, 125, 68), cool = rgbInk(59, 205, 255);
  const uint32_t green = rgbInk(61, 226, 168);
  // Each sample lasts 1.6 s; the 16 samples repeat. profile[] is the fake data.
  const uint8_t sample = (now / 1600) % 16;
  const uint8_t profile[16] = {2, 3, 3, 2, 1, 2, 3, 4, 3, 4, 5, 5, 4, 3, 2, 1};
  const int temp = 22 + profile[sample] / 2;
  const int rh = 52 - profile[sample];
  const bool rangePage = now % 10000 >= 6000;
  const char *title = rangePage ? "DEMO  MIN MAX" : "ROOM DEMO";
  drawSmallText(title, (64 - smallTextWidth(title)) / 2, 1, 46);
  if (!rangePage) {
    // The sample stays in the comfortable range. A small smile marks this state.
    pixels[1][54] = pixels[1][58] = green;
    pixels[3][54] = pixels[3][58] = green;
    fillValueArea(55, 4, 3, 1, green);
  }

  // Two equal value cells, with independent room for each icon and unit.
  char value[6];
  snprintf(value, sizeof(value), "%d", rangePage ? 22 : temp);
  drawValueText(value, 11, 9, rangePage ? cool : VALUE_WHITE);
  drawSmallText("C", 26, 13, 43);
  snprintf(value, sizeof(value), "%d", rangePage ? 24 : rh);
  drawValueText(value, 43, 9, rangePage ? warm : VALUE_WHITE);
  if (rangePage) {
    // Min/max page: the "C" unit is drawn again, and two arrows show min and max.
    drawSmallText("C", 58, 13, 43);
    for (int i = 0; i < 3; ++i) {
      fillValueArea(3 + i, 14 + i, 5 - 2 * i, 1, cool);
      fillValueArea(35 + i, 15 - i, 5 - 2 * i, 1, warm);
    }
  } else {
    // Thermometer bulb and column, with the fill height following the sample.
    fillValueArea(4, 9, 3, 9, VALUE_WHITE);
    fillValueArea(5, 10, 1, 7, rgbInk(69, 45, 55));
    fillValueArea(5, 16 - profile[sample], 1, profile[sample] + 2, warm);
    fillValueArea(3, 17, 5, 3, warm);
    fillValueArea(4, 20, 3, 1, warm);
    // A shaded water drop and a five-pixel percent sign.
    for (int y = 0; y < 10; ++y) {
      int half = y < 7 ? y / 2 : 9 - y;
      fillValueArea(37 - half, 10 + y, 2 * half + 1, 1, mixInk(cool, rgbInk(42, 84, 192), y * 16));
    }
    fillValueArea(36, 15, 1, 2, VALUE_WHITE);
    for (int i = 0; i < 5; ++i)
      pixels[13 + i][62 - i] = cool;
    pixels[13][58] = pixels[17][62] = cool;
  }

  // The final sample on the trace matches the displayed pressure.
  snprintf(value, sizeof(value), "%u", 1010u + profile[sample]);
  drawSmallText(value, 2, 25, 63);
  drawSmallText("HPA", 19, 25, 46);
  // Pressure trace along the bottom: each column is a bar whose height follows profile[].
  for (int x = 0; x < 29; ++x) {
    int index = (sample + 2 + x / 2) % 16;
    int height = profile[index];
    if (x % 2) height = (height + profile[(index + 1) % 16]) / 2;
    fillValueArea(34 + x, 31 - height, 1, height, rgbInk(9, 55, 58));
    pixels[30 - height][34 + x] = x == 28 ? VALUE_WHITE : green;
  }
}

// Draw a continuously filled bar with a fractional last pixel.
// permille: 0-1000 for how full the bar is. The bar grows brighter towards its right end.
void drawMeter(int x, int y, int width, unsigned permille, uint32_t ink) {
  const uint32_t track = rgbInk(35, 53, 78);
  int coverage = width * permille;
  for (int i = 0; i < width; ++i) {
    uint32_t color = mixInk(ink, VALUE_WHITE, 110 * i / width);
    if (coverage >= 1000)
      pixels[y][x + i] = color;
    else if (coverage > 0)
      pixels[y][x + i] = mixInk(track, color, coverage * 256 / 1000);
    else
      pixels[y][x + i] = track;
    coverage -= 1000;
  }
}

// Reveal the small market chart, including a shaded area below the trend.
// Screens 4 and 5 use two different sample trends. The line "draws" in over time.
void drawMarketChart(uint8_t screen, uint32_t elapsed) {
  const uint8_t samples[2][13] = {{1, 2, 2, 3, 2, 3, 5, 4, 4, 6, 7, 6, 8},
                                  {1, 1, 2, 2, 3, 4, 3, 4, 5, 6, 6, 7, 8}};
  const uint32_t ink = screen == 4 ? VALUE_GREEN : rgbInk(72, 179, 255);
  // Points appear one every 50 ms until 1.2 s, then the whole chart is shown.
  const unsigned visible = elapsed >= 1200 ? 25 : 1 + elapsed / 50;
  // The baked market trace reaches row 20, beside the rightmost digit.
  fillValueArea(51, 20, 13, 1, 0);
  fillValueArea(37, 21, 27, 11, 0);
  for (unsigned i = 0; i < visible; ++i) {
    const uint8_t *points = samples[screen - 4];
    int value = points[i / 2];
    if (i % 2) value = (value + points[i / 2 + 1]) / 2;
    int x = 38 + i;
    for (int j = 0; j < value; ++j)
      pixels[30 - j][x] = mixInk(0, ink, 50 + 12 * j);
    pixels[30 - value][x] = i + 1 == visible ? VALUE_WHITE : ink;
  }
}

// Reuse the compact font. Scroll a long title only within its own field.
// If the title is wider than its field, it slides left and back again.
void drawTrackTitle(const char *title, uint32_t elapsed, int y = 7, int width = 39, uint32_t colour = 63) {
  const int x = 24;
  const int overflow = smallTextWidth(title) - width;
  int offset = 0;
  if (overflow > 0) {
    const int phase = (elapsed / 110) % (2 * overflow + 20);
    offset = min(overflow, max(0, min(phase - 10, 2 * overflow + 20 - phase)));
  }
  fillArea(x, y, width, 5, 0);
  drawSmallText(title, x - offset, y, colour, x, x + width);
}

// Runs after each screen is drawn, before colour correction. It adds the live
// bits (charts, meters, scrolling titles) and then the slide-in effect.
void applyDisplayEffects(uint8_t screen, uint32_t now, uint8_t theme, uint32_t sinceChange) {
  if (screen == 4 || screen == 5) drawMarketChart(screen, sinceChange);
  if (screen == 4) {
    fillArea(0, 0, 64, 9, 0);
    drawSmallText("NIFTY50", 1, 2, 46);
    drawSmallText("15M DLY", 34, 2, 57);
  }
  if (screen == 7) {
    // Keep the coin, percentage and trace in separate columns and rows.
    fillArea(24, 27, 40, 5, 0);
    const int heights[] = {0, 1, 1, 2, 1, 2, 2, 3, 2, 2, 3, 2, 3};
    for (int x = 0; x < 26; ++x)
      pixels[31 - heights[x / 2]][26 + x] = VALUE_GREEN;
  }
  if (screen == 19) {
    fillArea(25, 27, 39, 5, 0);
    drawSmallText("MONACO GP", 25, 27, 57);
  }
  if (screen == 11 || screen == 18) {
    // Progress bars: each one fills from a start point and wraps back.
    uint8_t slot = screen == 11 ? 0 : 1;
    unsigned base = slot == 0 ? 850 : 120;
    unsigned progress = base + ((now - progressStartedAt[slot]) / 100) % ((1000 - base) + 10);
    drawMeter(5, 30, 54, min(progress, 1000u), slot == 0 ? VALUE_GOLD : VALUE_GREEN);
  }
  if (screen == 14) {
    // Now-playing mock: two scrolling text lines, a tiny equaliser and a progress bar.
    fillArea(24, 7, 40, 11, 0);  // Clear the old title and artist art.
    drawTrackTitle("LOVE STORY", sinceChange);
    // The artist scrolls in a narrower field that stops short of the equalizer.
    drawTrackTitle("TAYLOR SWIFT", sinceChange, 13, 23, 46);
    // Small equalizer bars decorate the mock player.
    for (int i = 0; i < 5; ++i) {
      int h = 1 + int((now / 160 + 3 * i) % 5);
      fillValueArea(49 + 3 * i, 18 - h, 2, h, rgbInk(157, 112, 235));
    }
    const unsigned played = (134000UL + (now - musicStartedAt) % 235000UL) % 235000UL;
    drawMeter(3, 25, 18, played / 235, rgbInk(213, 94, 249));
  }
  if (screen == 15) drawMeter(0, 31, 64, flightLoopTime / 1800UL, VALUE_GOLD);

  // Themes: re-colour the whole picture with a theme ramp (theme 1-6; 0 = classic).
  if (theme && theme <= 6) {
    for (int y = 0; y < 32; ++y)
      for (int x = 0; x < 64; ++x)
        pixels[y][x] = themedPixel(pixels[y][x], themeRamp[theme - 1]);
  }
  // Slide-in: for the first 280 ms after a change, the picture moves in from the side.
  // The shift is large at first and eases to zero (quadratic curve).
  // Ease in without another framebuffer. Move whole rows safely even if they overlap.
  if (sinceChange >= 280) return;
  unsigned left = 280 - sinceChange;
  unsigned shift = (10 * left * left + 39200) / 78400;
  if (!shift) return;
  // Odd screens slide from the left, even screens from the right.
  for (auto &row : drawBuffer) {
    int from = (screen & 1) ? 0 : shift;
    int to = shift - from;
    memmove(row + to, row + from, (64 - shift) * sizeof(Pixel));
    memset(row + (to ? 0 : 64 - shift), 0, shift * sizeof(Pixel));
  }
}
