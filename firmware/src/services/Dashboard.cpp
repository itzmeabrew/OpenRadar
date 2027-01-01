#include "radar/Dashboard.h"

#include "radar/ScreenWidgets.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace radar
{
namespace
{
constexpr Rgb888 kBackground{3, 8, 16};
constexpr Rgb888 kTrack{24, 39, 55};
constexpr Rgb888 kWhite{244, 248, 255};
constexpr Rgb888 kTeal{48, 220, 196};
constexpr Rgb888 kBlue{66, 170, 255};
constexpr Rgb888 kAmber{255, 183, 79};

Rgb888 blend(Rgb888 from, Rgb888 to, unsigned amount)
{
  amount = std::min(amount, 255u);
  return {static_cast<std::uint8_t>((from.red * (255 - amount) + to.red * amount) / 255), static_cast<std::uint8_t>((from.green * (255 - amount) + to.green * amount) / 255),
          static_cast<std::uint8_t>((from.blue * (255 - amount) + to.blue * amount) / 255)};
}

void clearRow(Canvas &canvas, int y, Rgb888 color)
{
  fillRect(canvas, 0, y, canvas.width(), 6, color);
}

void line(Canvas &canvas, int x0, int y0, int x1, int y1, Rgb888 color)
{
  const int dx = std::abs(x1 - x0);
  const int sx = x0 < x1 ? 1 : -1;
  const int dy = -std::abs(y1 - y0);
  const int sy = y0 < y1 ? 1 : -1;
  int error = dx + dy;
  for (;;)
  {
    fillRect(canvas, x0, y0, 1, 1, color);
    if (x0 == x1 && y0 == y1)
      return;
    const int twiceError = 2 * error;
    if (twiceError >= dy)
    {
      error += dy;
      x0 += sx;
    }
    if (twiceError <= dx)
    {
      error += dx;
      y0 += sy;
    }
  }
}

bool validTemperature(float value)
{
  return std::isfinite(value) && value >= -40.0f && value <= 85.0f;
}

bool validPressure(float value)
{
  return std::isfinite(value) && value >= 300.0f && value <= 1200.0f;
}

float pressureAt(const SensorHistory &history, std::uint8_t position)
{
  const std::uint8_t oldest = history.pressureCount == SensorHistory::kPressureSamples ? history.pressureNext : 0;
  return history.pressure[(oldest + position) % SensorHistory::kPressureSamples];
}

void drawPressureChart(Canvas &canvas, const SensorHistory &history)
{
  constexpr int left = 35;
  constexpr int right = 62;
  constexpr int top = 25;
  constexpr int bottom = 30;
  fillRect(canvas, left, top, right - left + 1, bottom - top + 1, kBackground);
  if (!history.pressureCount)
    return;

  float low = pressureAt(history, 0);
  float high = low;
  for (std::uint8_t i = 1; i < history.pressureCount; ++i)
  {
    low = std::min(low, pressureAt(history, i));
    high = std::max(high, pressureAt(history, i));
  }
  if (high - low < 1.0f)
  {
    low -= 0.5f;
    high += 0.5f;
  }

  int previousX = left;
  int previousY = bottom - static_cast<int>((pressureAt(history, 0) - low) * (bottom - top) / (high - low) + 0.5f);
  fillRect(canvas, previousX, previousY, 1, 1, kWhite);
  for (int x = left + 1; x <= right; ++x)
  {
    const float position = static_cast<float>(x - left) * (history.pressureCount - 1) / static_cast<float>(right - left);
    const std::uint8_t first = static_cast<std::uint8_t>(position);
    const std::uint8_t second = std::min<std::uint8_t>(first + 1, history.pressureCount - 1);
    const float part = position - first;
    const float firstSample = pressureAt(history, first);
    const float sample = firstSample + (pressureAt(history, second) - firstSample) * part;
    const int y = bottom - static_cast<int>((sample - low) * (bottom - top) / (high - low) + 0.5f);
    line(canvas, previousX, previousY, x, y, kTeal);
    previousX = x;
    previousY = y;
  }
  fillRect(canvas, right, previousY, 1, 1, kWhite);
}
} // namespace

// C++14 needs this definition because std::min() takes the constant by reference.
constexpr std::uint8_t SensorHistory::kPressureSamples;

void SensorHistory::sample(bool sensorValid, float temperatureC, bool pressureValid, float pressureHpa, std::uint32_t nowMs)
{
  if (sensorValid && validTemperature(temperatureC))
  {
    if (!hasTemperature)
    {
      minimumTemperatureC = maximumTemperatureC = temperatureC;
      hasTemperature = true;
    }
    else
    {
      minimumTemperatureC = std::min(minimumTemperatureC, temperatureC);
      maximumTemperatureC = std::max(maximumTemperatureC, temperatureC);
    }
  }
  if (pressureValid && validPressure(pressureHpa))
  {
    if (!hasPressure)
    {
      minimumPressureHpa = maximumPressureHpa = pressureHpa;
      hasPressure = true;
    }
    else
    {
      minimumPressureHpa = std::min(minimumPressureHpa, pressureHpa);
      maximumPressureHpa = std::max(maximumPressureHpa, pressureHpa);
    }
  }

  // Sample at most every 10 seconds even when the display loop runs faster.
  if (sampleStarted && nowMs - lastSampleMs < 10000)
    return;
  sampleStarted = true;
  lastSampleMs = nowMs;
  if (pressureValid && validPressure(pressureHpa))
  {
    pressure[pressureNext] = pressureHpa;
    pressureNext = static_cast<std::uint8_t>((pressureNext + 1) % kPressureSamples);
    pressureCount = std::min<std::uint8_t>(pressureCount + 1, kPressureSamples);
  }
}

void drawProgress(Canvas &canvas, int y, unsigned permille, Rgb888 ink)
{
  permille = std::min(permille, 1000u);
  const unsigned coverage = permille * static_cast<unsigned>(canvas.width());
  for (int x = 0; x < canvas.width(); ++x)
  {
    const unsigned pixelCoverage = coverage > static_cast<unsigned>(x) * 1000 ? std::min(1000u, coverage - static_cast<unsigned>(x) * 1000) : 0;
    const Rgb888 shade = blend(ink, kWhite, static_cast<unsigned>(x) * 90 / static_cast<unsigned>(std::max<int>(1, canvas.width())));
    fillRect(canvas, x, y, 1, 1, blend(kTrack, shade, pixelCoverage * 255 / 1000));
  }
}

void drawScrollingLabel(Canvas &canvas, int y, const char *text, Rgb888 ink, std::uint32_t elapsedMs)
{
  clearRow(canvas, y, kBackground);
  if (!text || !*text)
    return;
  const int overflow = textWidth(text) - canvas.width();
  if (overflow <= 0)
  {
    centerText(canvas, y, text, ink);
    return;
  }
  const unsigned travel = static_cast<unsigned>(2 * overflow + 20);
  const unsigned phase = elapsedMs / 100u % travel;
  const int offset = std::min(overflow, std::max(0, std::min(static_cast<int>(phase) - 10, static_cast<int>(travel) - static_cast<int>(phase))));
  drawText(canvas, -offset, y, text, ink);
}

std::uint32_t drawRoomDashboard(Canvas &canvas, const ScreenViewData &data, const SensorHistory &history, std::uint32_t elapsedMs)
{
  const bool rangePage = elapsedMs % 10000u >= 7000u;
  const bool pressureValid = data.pressureValid && validPressure(data.pressureHpa);
  centerText(canvas, 1, rangePage ? "RANGE HPA" : "ROOM", kTeal);

  if (!rangePage)
  {
    // Keep each sensor icon and value inside its own column.
    fillRect(canvas, 2, 9, 2, 7, kWhite);
    fillRect(canvas, 3, 10, 1, 5, kAmber);
    fillRect(canvas, 1, 15, 4, 3, kAmber);
    fillRect(canvas, 38, 9, 1, 1, kBlue);
    fillRect(canvas, 37, 10, 3, 1, kBlue);
    fillRect(canvas, 36, 11, 5, 3, kBlue);
    fillRect(canvas, 37, 14, 3, 1, kBlue);
    fillRect(canvas, 38, 15, 1, 1, kBlue);
    if (data.sensorValid && validTemperature(data.temperatureC))
    {
      char value[12]{};
      std::snprintf(value, sizeof(value), "%.1f", static_cast<double>(data.temperatureC));
      drawText(canvas, 7, 10, value, kWhite);
      drawText(canvas, 28, 10, "C", kAmber);
    }
    else
    {
      drawText(canvas, 7, 10, "--.-", kAmber);
      drawText(canvas, 28, 10, "C", kAmber);
    }

    if (data.sensorValid && std::isfinite(data.humidityPercent) && data.humidityPercent >= 0.0f && data.humidityPercent <= 100.0f)
    {
      char value[8]{};
      std::snprintf(value, sizeof(value), "%.0f", static_cast<double>(data.humidityPercent));
      drawText(canvas, 43, 10, value, kWhite);
      drawText(canvas, 57, 10, "%", kBlue);
      drawProgress(canvas, 22, static_cast<unsigned>(data.humidityPercent * 10.0f), kBlue);
    }
    else
    {
      drawText(canvas, 43, 10, "--", kBlue);
      drawText(canvas, 51, 10, "%", kBlue);
      drawProgress(canvas, 22, 0, kBlue);
    }
    if (pressureValid)
    {
      char value[16]{};
      std::snprintf(value, sizeof(value), "%.0f HPA", static_cast<double>(data.pressureHpa));
      drawText(canvas, 0, 26, value, kTeal);
      drawPressureChart(canvas, history);
    }
    else
      drawText(canvas, 1, 26, "NO BMP", kAmber);
  }
  else
  {
    drawText(canvas, 1, 8, "T MIN", kAmber);
    drawText(canvas, 34, 8, "T MAX", kAmber);
    if (history.hasTemperature)
    {
      char value[12]{};
      std::snprintf(value, sizeof(value), "%.1fC", static_cast<double>(history.minimumTemperatureC));
      drawText(canvas, 1, 14, value, kWhite);
      std::snprintf(value, sizeof(value), "%.1fC", static_cast<double>(history.maximumTemperatureC));
      drawText(canvas, 34, 14, value, kWhite);
    }
    else
    {
      drawText(canvas, 1, 14, "--.-C", kAmber);
      drawText(canvas, 34, 14, "--.-C", kAmber);
    }
    drawText(canvas, 1, 20, "P MIN", kTeal);
    drawText(canvas, 34, 20, "P MAX", kTeal);
    if (history.hasPressure)
    {
      char value[8]{};
      std::snprintf(value, sizeof(value), "%.0f", static_cast<double>(history.minimumPressureHpa));
      drawText(canvas, 1, 26, value, kWhite);
      std::snprintf(value, sizeof(value), "%.0f", static_cast<double>(history.maximumPressureHpa));
      drawText(canvas, 34, 26, value, kWhite);
    }
    else
    {
      drawText(canvas, 1, 26, "----", kAmber);
      drawText(canvas, 34, 26, "----", kAmber);
    }
  }
  return 100;
}
} // namespace radar
