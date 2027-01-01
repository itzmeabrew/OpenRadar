#pragma once

#include "Graphics.h"
#include <cstdint>

namespace radar
{
struct ScreenViewData;

// Keeps a short, fixed-size history so dashboard updates never allocate memory.
struct SensorHistory
{
  static constexpr std::uint8_t kPressureSamples = 16;

  float minimumTemperatureC = 0.0f;
  float maximumTemperatureC = 0.0f;
  float minimumPressureHpa = 0.0f;
  float maximumPressureHpa = 0.0f;
  float pressure[kPressureSamples]{};
  std::uint32_t lastSampleMs = 0;
  std::uint8_t pressureCount = 0;
  std::uint8_t pressureNext = 0;
  bool hasTemperature = false;
  bool hasPressure = false;
  bool sampleStarted = false;

  void sample(bool sensorValid, float temperatureC, bool pressureValid, float pressureHpa, std::uint32_t nowMs);
};

std::uint32_t drawRoomDashboard(Canvas &canvas, const ScreenViewData &data, const SensorHistory &history, std::uint32_t elapsedMs);
void drawProgress(Canvas &canvas, int y, unsigned permille, Rgb888 ink);
void drawScrollingLabel(Canvas &canvas, int y, const char *text, Rgb888 ink, std::uint32_t elapsedMs);
} // namespace radar
