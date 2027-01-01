#pragma once

#include "radar/BasicWidgets.h"
#include "radar/Settings.h"

namespace radar
{
// Small state record keeps minute-roll animation local to each clock screen.
struct ClockRoll
{
  std::uint64_t minuteKey = 0;
  std::uint32_t startedMs = 0;
  bool initialized = false;
  bool rolling = false;
};

// Draw one real-time clock scene. Weather uses 0=clear, 1=rain, 2=storm.
std::uint32_t drawClockScene(Canvas &canvas, const LocalTime &time, ScreenId id, std::uint32_t nowMs, std::uint8_t weather, ClockRoll &roll);
} // namespace radar
