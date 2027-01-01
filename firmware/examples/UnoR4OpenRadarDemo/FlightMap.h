// FlightMap.h: the moving flight map on the right of the flight screen.
// It shows a compass strip at the top, a scrolling river and terrain, and a
// small aircraft in a fixed position. Included from UnoR4OpenRadarDemo.ino.
#pragma once

// Interpolate the headings in the ten recorded three-minute flight samples.
// The route is 11 headings (in degrees) spaced 3 minutes apart, looping every 30 minutes.
// This works out the heading at any moment by blending the two nearest samples.
unsigned flightBearing(uint32_t ms) {
  const uint8_t route[] = {45, 45, 45, 50, 55, 60, 70, 80, 90, 90, 90};
  unsigned leg = (ms % 1800000UL) / 180000UL;
  return route[leg] + (route[leg + 1] - route[leg]) * (ms % 180000UL) / 180000UL;
}

// Draws the compass strip, the terrain and the aircraft for the given flight time.
void drawMovingFlightMap(uint32_t elapsedMs) {
  const unsigned bearing = flightBearing(elapsedMs);
  const uint32_t ice = rgbInk(226, 251, 255), cyan = rgbInk(63, 214, 252);
  const uint32_t gold = rgbInk(255, 184, 67);
  fillValueArea(37, 0, 27, 30, 0);
  // Keep compass labels in the right pane so the text page stays intact.
  // Compass strip: a tick every 9 degrees, with N, NE, E and SE labels every 45 degrees.
  // The strip moves left as the heading turns right.
  const char *labels[] = {"N", "NE", "E", "SE"};
  for (int tick = 0; tick <= 15; ++tick) {
    int x = 50 + (tick * 9 - int(bearing)) * 2 / 5;
    if (x < 37 || x >= 64) continue;
    if (tick % 5 == 0) {
      const char *label = labels[tick / 5];
      int left = x - smallTextWidth(label) / 2;
      if (left >= 37 && left + smallTextWidth(label) <= 64) drawSmallText(label, left, 0, 63);
    }
    pixels[6][x] = tick % 5 ? rgbInk(57, 121, 167) : cyan;
  }
  // The gold marker in the middle of the strip shows the current heading.
  fillValueArea(49, 6, 3, 1, gold);
  pixels[7][50] = gold;

  // Scroll terrain beneath the fixed nose. The river winds through shaded banks.
  // bends[] is the river's sideways position every row, repeated every 32 rows.
  const int8_t bends[] = {-3, -2, -1, 0,  0,  1,  2,  3,  4,  4,  5,  5,  4,  3,  3,  2,
                          1,  1,  0,  -1, -2, -3, -4, -5, -6, -6, -6, -5, -5, -4, -4, -3};
  // "scroll" moves the terrain down the screen, one row every 160 ms.
  const int scroll = (elapsedMs / 160UL) % 96;
  for (int y = 9; y < 30; ++y) {
    int ground = (96 + y - scroll) % 96;
    int river = 46 + bends[ground % 32];
    for (int x = 37; x <= 63; ++x) {
      int bank = abs(x - river);
      uint32_t ink = bank < 2 ? rgbInk(21, 89, 147)
                     : bank == 2
                         ? rgbInk(30, 95, 98)
                         : ((x / 4 + ground / 5) % 3 == 0 ? rgbInk(12, 55, 54) : rgbInk(13, 42, 50));
      if (bank > 3 && (x * 11 + ground * 7) % 41 == 0) ink = rgbInk(133, 118, 79);
      pixels[y][x] = ink;
    }
    // Small dashes on the centre line, to show the aircraft is moving over the ground.
    if (ground % 4 < 2) pixels[y][50] = cyan;
  }
  // A single-pixel fuselage widens into swept wings and a short tail.
  // Each entry is one 11-pixel row as a bit mask: a set bit means draw a pixel.
  const uint16_t silhouette[] = {0x020, 0x020, 0x020, 0x070, 0x0f8, 0x3fe,
                                 0x723, 0x020, 0x020, 0x070, 0x0d8};
  for (int y = 0; y < 11; ++y)
    for (int x = 0; x < 11; ++x)
      if (silhouette[y] & (1u << x)) pixels[14 + y][45 + x] = ice;
  // Red and green navigation lights on the wingtips, and a gold nose light.
  pixels[20][45] = rgbInk(255, 73, 67);
  pixels[20][55] = rgbInk(84, 255, 142);
  pixels[14][50] = gold;
}
