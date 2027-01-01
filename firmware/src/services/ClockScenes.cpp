#include "radar/ClockScenes.h"

#include "radar/Graphics.h"

#include <cstdio>
#include <cstdlib>

namespace radar
{
namespace
{
struct Palette
{
  Rgb888 skyTop;
  Rgb888 skyBottom;
  Rgb888 ridge;
  Rgb888 land;
  Rgb888 water;
  Rgb888 accent;
  Rgb888 light;
};

constexpr Palette scenes[] = {{{52, 43, 110}, {255, 157, 99}, {115, 61, 104}, {41, 33, 71}, {68, 59, 116}, {255, 180, 106}, {255, 235, 151}},
                              {{21, 101, 191}, {126, 227, 248}, {47, 133, 144}, {14, 77, 89}, {24, 122, 168}, {88, 226, 252}, {255, 245, 176}},
                              {{81, 29, 112}, {255, 89, 48}, {128, 39, 89}, {48, 23, 62}, {83, 37, 101}, {255, 126, 115}, {255, 206, 151}},
                              {{9, 16, 48}, {39, 62, 127}, {24, 34, 78}, {8, 14, 36}, {22, 42, 87}, {144, 168, 255}, {199, 230, 255}}};

Rgb888 blend(Rgb888 a, Rgb888 b, unsigned amount)
{
  const unsigned inverse = 256 - amount;
  return {static_cast<std::uint8_t>((a.red * inverse + b.red * amount) >> 8), static_cast<std::uint8_t>((a.green * inverse + b.green * amount) >> 8),
          static_cast<std::uint8_t>((a.blue * inverse + b.blue * amount) >> 8)};
}

void pixel(Canvas &canvas, int x, int y, Rgb888 color)
{
  if (x >= 0 && x < 64 && y >= 0 && y < 32)
    canvas.pixelRgb(x, y, color);
}

void box(Canvas &canvas, int x, int y, int width, int height, Rgb888 color)
{
  fillRect(canvas, x, y, width, height, color);
}

void smallText(Canvas &canvas, int x, int y, const char *text, Rgb888 color)
{
  drawText(canvas, x, y, text, color, 1);
}

// Match the UNO's 6x12 cells, beveled corners and centered numeral 1.
// Read a single row at a time so rolling digits need no scratch framebuffer.
std::uint8_t digitRow(char digit, int row)
{
  constexpr std::uint8_t segments[] = {63, 6, 91, 79, 102, 109, 125, 7, 127, 111};
  if (digit < '0' || digit > '9') return 0;
  if (digit == '1')
  {
    if (row >= 10) return row == 10 ? 63 : 30;
    return row == 1 || row == 2 ? 14 : 12;
  }
  const unsigned on = segments[digit - '0'];
  if (row < 2 && (on & 1)) return row ? 63 : 30;
  if (row >= 10 && (on & 8)) return row == 10 ? 63 : 30;
  if ((row == 5 || row == 6) && (on & 64)) return 63;
  const bool left = on & (row < 6 ? 32 : 16);
  const bool right = on & (row < 6 ? 2 : 4);
  return (left ? 3 : 0) | (right ? 48 : 0);
}

unsigned hour12(unsigned hour)
{
  hour %= 12;
  return hour ? hour : 12;
}

std::uint64_t minuteKey(const LocalTime &time)
{
  static constexpr unsigned monthDays[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
  const unsigned year = time.year;
  unsigned days = monthDays[time.month - 1] + time.day - 1;
  const bool leap = time.year % 4 == 0 && (time.year % 100 != 0 || time.year % 400 == 0);
  if (leap && time.month > 2)
    ++days;
  const std::uint64_t priorYears = year ? year - 1u : 0u;
  const std::uint64_t absoluteDays = static_cast<std::uint64_t>(year) * 365u + priorYears / 4u - priorYears / 100u + priorYears / 400u + days;
  return absoluteDays * 1440u + static_cast<unsigned>(time.hour) * 60u + time.minute;
}

void drawLandscape(Canvas &canvas, const Palette &sky, unsigned scene, std::uint32_t nowMs, std::uint8_t weather, unsigned day)
{
  const bool night = scene == 3;
  const int centerX[] = {26, 38, 42, 41};
  const int cx = centerX[scene];
  const int travel = 2 - std::abs(static_cast<int>((nowMs / 2000) % 4) - 2);
  const int cy = scene == 0 ? 26 - travel : scene == 2 ? 24 + travel : 24;
  const Rgb888 stormTint{34, 54, 88};

  // Blend a small sky gradient behind the sun or moon.
  for (int y = 21; y <= 31; ++y)
  {
    const Rgb888 skyRow = blend(sky.skyTop, sky.skyBottom, (y - 21) * 25);
    for (int x = 0; x < 64; ++x)
      pixel(canvas, x, y, weather ? blend(skyRow, stormTint, 170) : skyRow);
  }

  // Draw a softly shaded sun or a moon with a moving crescent.
  for (int y = cy - 3; y <= cy + 3; ++y)
    for (int x = cx - 3; x <= cx + 3; ++x)
    {
      const int dx = x - cx;
      const int dy = y - cy;
      const int distance = dx * dx + dy * dy;
      if (distance > 10)
        continue;
      Rgb888 ink = blend(sky.skyBottom, sky.accent, static_cast<unsigned>((10 - distance) * 16));
      if (distance <= 5)
      {
        const int shadow = static_cast<int>((day / 2 + 4) % 5) - 2;
        if (!night || (dx + shadow) * (dx + shadow) + (dy + 1) * (dy + 1) > 5)
          ink = sky.light;
      }
      pixel(canvas, x, y, weather ? blend(ink, stormTint, 140) : ink);
    }

  // Move two small cloud bands across the top of the landscape.
  for (int cloud = 0; cloud < 2; ++cloud)
  {
    const int x = static_cast<int>((nowMs / (cloud ? 390 : 530) + 19 + 38 * cloud) % 78) - 13;
    const int y = 22 + 2 * cloud;
    const Rgb888 cloudColor = weather ? Rgb888{86, 105, 137} : blend(sky.skyBottom, sky.light, scene == 1 ? 190 : 60);
    box(canvas, x + 4, y, 5, 1, cloudColor);
    box(canvas, x, y + 1, 13, 1, blend(cloudColor, sky.skyTop, 72));
  }

  // Layer mountain ridges above a three-row lake.
  constexpr std::uint8_t peaks[] = {5, 2, 6, 4, 7, 8, 8, 8, 8, 8, 8, 7, 5, 6, 2, 4, 5};
  for (int x = 0; x < 64; ++x)
  {
    const int segment = x / 4;
    const int top = 21 + (peaks[segment] * (4 - x % 4) + peaks[segment + 1] * (x % 4)) / 4;
    for (int y = top; y < 29; ++y)
      pixel(canvas, x, y, sky.ridge);
    for (int y = 29; y < 32; ++y)
    {
      const int wave = (x + static_cast<int>(nowMs / 240) + y * 7) % 13;
      Rgb888 water = wave < 3 ? blend(sky.water, sky.skyBottom, 56) : sky.water;
      if (std::abs(x - cx + (wave % 3) - 1) <= 33 - y && wave != 1)
        water = blend(sky.water, sky.light, weather ? 45 : 196 - (y - 29) * 49);
      pixel(canvas, x, y, water);
    }
  }

  // Rain streaks and brief lightning stay in the landscape area.
  if (weather)
  {
    const int drops = weather == 2 ? 24 : 14;
    for (int i = 0; i < drops; ++i)
    {
      const int y = (i * 5 + static_cast<int>(nowMs / 66)) % 11;
      const int x = (i * 19 + 64 - y / 2) % 64;
      pixel(canvas, x, 21 + y, {115, 182, 230});
    }
    if (weather == 2 && nowMs % 4700 < 200)
    {
      constexpr int bolt[] = {48, 47, 46, 47, 46, 45};
      for (int i = 0; i < 6; ++i)
        pixel(canvas, bolt[i], 22 + i, {255, 220, 112});
    }
  }
}
} // namespace

std::uint32_t drawClockScene(Canvas &canvas, const LocalTime &time, ScreenId id, std::uint32_t nowMs, std::uint8_t weather, ClockRoll &roll)
{
  unsigned scene = static_cast<unsigned>(id);
  if (scene > 3)
    scene = 0;
  const Palette &sky = scenes[scene];

  if (canvas.width() != 64 || canvas.height() != 32 || !time.valid || time.year == 0 || time.month < 1 || time.month > 12 || time.day < 1 || time.day > 31 || time.hour > 23 || time.minute > 59)
  {
    smallText(canvas, 9, 5, "LOCAL CLOCK", sky.accent);
    smallText(canvas, 13, 16, "RTC NOT SET", sky.light);
    return 1000;
  }

  static constexpr const char *const weekdays[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
  static constexpr const char *const months[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
  char date[12]{};
  std::snprintf(date, sizeof(date), "%s %02u %s", weekdays[time.weekday % 7], unsigned(time.day), months[time.month - 1]);
  smallText(canvas, (64 - textWidth(date)) / 2, 1, date, sky.accent);

  const unsigned hour = hour12(time.hour);
  char digits[4] = {hour >= 10 ? static_cast<char>('0' + hour / 10) : ' ', static_cast<char>('0' + hour % 10), static_cast<char>('0' + time.minute / 10), static_cast<char>('0' + time.minute % 10)};
  const int positions[] = {9, 17, 29, 37};
  const std::uint64_t currentKey = minuteKey(time);
  if (!roll.initialized)
  {
    roll.minuteKey = currentKey;
    roll.startedMs = nowMs;
    roll.initialized = true;
    roll.rolling = false;
  }
  else if (roll.minuteKey != currentKey)
  {
    roll.rolling = currentKey == roll.minuteKey + 1u;
    roll.minuteKey = currentKey;
    roll.startedMs = nowMs;
  }

  std::uint32_t elapsed = 0;
  if (roll.rolling)
  {
    elapsed = nowMs - roll.startedMs;
    if (elapsed >= 220u)
      roll.rolling = false;
  }
  char previous[4]{};
  if (roll.rolling)
  {
    unsigned oldMinute = time.minute == 0 ? 59 : time.minute - 1;
    unsigned oldHour = time.minute == 0 ? (time.hour + 23) % 24 : time.hour;
    oldHour = hour12(oldHour);
    previous[0] = oldHour >= 10 ? static_cast<char>('0' + oldHour / 10) : ' ';
    previous[1] = static_cast<char>('0' + oldHour % 10);
    previous[2] = static_cast<char>('0' + oldMinute / 10);
    previous[3] = static_cast<char>('0' + oldMinute % 10);
  }
  const int shift = roll.rolling ? static_cast<int>(elapsed * 12u / 220u) : 12;
  for (int index = 0; index < 4; ++index)
  {
    const bool change = roll.rolling && previous[index] != digits[index];
    for (int y = 0; y < 12; ++y)
    {
      const int sourceRow = change ? y + shift : y + 12;
      const auto mask = digitRow(sourceRow < 12 ? previous[index] : digits[index], sourceRow % 12);
      for (int col = 0; col < 6; ++col)
        if (mask & (1u << col)) pixel(canvas, positions[index] + col, 8 + y, {248, 251, 255});
    }
  }
  box(canvas, 25, 11, 2, 2, sky.accent);
  box(canvas, 25, 16, 2, 2, sky.accent);
  smallText(canvas, 47, 12, time.hour < 12 ? "AM" : "PM", sky.accent);

  drawLandscape(canvas, sky, scene, nowMs, weather > 2 ? 0 : weather, static_cast<unsigned>(currentKey / 1440));
  return roll.rolling ? 30u : 80u;
}
} // namespace radar
