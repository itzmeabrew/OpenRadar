#pragma once
#include "Display.h"

namespace radar
{
    namespace color
    {
        constexpr std::uint16_t black = 0x0000;
        constexpr std::uint16_t white = 0xFFFF;
        constexpr std::uint16_t mint = 0x57F7;
        constexpr std::uint16_t amber = 0xFDE8;
        constexpr std::uint16_t blue = 0x45DF;
        constexpr std::uint16_t dim = 0x330C;
    }

    void fillRect(Canvas &canvas, int x, int y, int width, int height, std::uint16_t rgb);
    void fillRect(Canvas &canvas, int x, int y, int width, int height, Rgb888 rgb);
    void clear(Canvas &canvas);
    int textWidth(const char *text, int scale = 1);
    void drawText(Canvas &canvas, int x, int y, const char *text, std::uint16_t rgb, int scale = 1);
    void drawText(Canvas &canvas, int x, int y, const char *text, Rgb888 rgb, int scale = 1);
    void drawClockTime(Canvas &canvas, int x, int y, std::uint8_t hour, std::uint8_t minute, Rgb888 rgb);
    // Startup: the logo draws itself, then a loading sweep with a real stage name.
    constexpr std::uint32_t kStartupIntroMs = 2000;
    void drawStartup(Canvas &canvas, std::uint32_t elapsedMs, const char *stage);
    void centerText(Canvas &canvas, int y, const char *text, std::uint16_t rgb, int scale = 1);
    void centerText(Canvas &canvas, int y, const char *text, Rgb888 rgb, int scale = 1);
} // namespace radar
