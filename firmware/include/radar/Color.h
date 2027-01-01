#pragma once

#include <cstdint>

namespace radar
{
    // Rgb888 stores one full sRGB byte for red, green, and blue.
    struct Rgb888
    {
        std::uint8_t red = 0;
        std::uint8_t green = 0;
        std::uint8_t blue = 0;

        constexpr Rgb888() = default;
        constexpr Rgb888(std::uint8_t r, std::uint8_t g, std::uint8_t b)
            : red(r), green(g), blue(b) {}
    };

    // Expand an older RGB565 color back to its 8-bit sRGB channel values.
    inline Rgb888 fromRgb565(std::uint16_t color)
    {
        const std::uint8_t red5 = static_cast<std::uint8_t>((color >> 11) & 0x1f);
        const std::uint8_t green6 = static_cast<std::uint8_t>((color >> 5) & 0x3f);
        const std::uint8_t blue5 = static_cast<std::uint8_t>(color & 0x1f);
        return {static_cast<std::uint8_t>((red5 << 3) | (red5 >> 2)),
                static_cast<std::uint8_t>((green6 << 2) | (green6 >> 4)),
                static_cast<std::uint8_t>((blue5 << 3) | (blue5 >> 2))};
    }

    // Keep the top 5/6/5 bits when a legacy caller needs an RGB565 color.
    inline std::uint16_t toRgb565(Rgb888 color)
    {
        return static_cast<std::uint16_t>(((color.red >> 3) << 11) |
                                          ((color.green >> 2) << 5) |
                                          (color.blue >> 3));
    }

    // Validated in-memory defaults used before any web configuration exists.
    struct ColorCalibration
    {
#ifdef PIXEL_COLOR_DEPTH_BITS
        std::uint8_t depthBits = PIXEL_COLOR_DEPTH_BITS; // Match the panel driver's build setting.
#else
        std::uint8_t depthBits = 8;
#endif
        std::uint8_t redGainPercent = 100;
        std::uint8_t greenGainPercent = 100;
        std::uint8_t blueGainPercent = 100;
        float gammaAdjustment = 1.0f;
        bool spatialDither = true;
    };

    // Converts source sRGB into the low-aligned color bits consumed by HUB75 DMA.
    // The pinned driver reads the least significant 'depthBits' of each channel.
    class ColorCorrector final
    {
    public:
        ColorCorrector();

        // Reject bad values and retain the previous working calibration.
        bool configure(const ColorCalibration &settings);
        const ColorCalibration &settings() const { return settings_; }

        // Return 8-bit channels containing only the low-aligned driver color code.
        Rgb888 convert(Rgb888 source, std::uint8_t x, std::uint8_t y) const;

        // Return a channel's Q8 corrected intensity for native reference checks.
        std::uint16_t intensityQ8(std::uint8_t source, std::uint8_t gainPercent) const;

        // Convert one Q8 intensity to a low-aligned code using the selected threshold.
        std::uint8_t quantize(std::uint16_t intensity, std::uint8_t threshold) const;

    private:
        void rebuildGammaTable();
        ColorCalibration settings_{};
        std::uint16_t gammaTable_[256]{};
    };

    // Apply the stored gamma and gain limits to untrusted user input.
    bool isValidCalibration(const ColorCalibration &settings);

    // Apply screen/global/power caps once, then reduce with the keypad percentage.
    std::uint8_t applyBrightnessCaps(std::uint8_t selectedLevel,
                                     std::uint8_t globalCap,
                                     std::uint8_t screenCap,
                                     std::uint8_t measuredPowerCap,
                                     std::uint8_t keypadPercent);

} // namespace radar
