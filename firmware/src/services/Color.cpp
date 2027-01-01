#include "radar/Color.h"

#include <cmath>

namespace radar
{
    namespace
    {
        // This fixed matrix makes shading stationary, so no frame-to-frame flicker appears.
        constexpr std::uint8_t bayer4[16] = {0, 8, 2, 10, 12, 4, 14, 6,
                                             3, 11, 1, 9, 15, 7, 13, 5};
    }

    ColorCorrector::ColorCorrector()
    {
        rebuildGammaTable();
    }

    bool isValidCalibration(const ColorCalibration &settings)
    {
        return settings.depthBits >= 5 && settings.depthBits <= 8 &&
               settings.redGainPercent <= 200 && settings.greenGainPercent <= 200 &&
               settings.blueGainPercent <= 200 && std::isfinite(settings.gammaAdjustment) &&
               settings.gammaAdjustment >= 0.5f && settings.gammaAdjustment <= 3.0f;
    }

    std::uint8_t applyBrightnessCaps(std::uint8_t selectedLevel,
                                     std::uint8_t globalCap,
                                     std::uint8_t screenCap,
                                     std::uint8_t measuredPowerCap,
                                     std::uint8_t keypadPercent)
    {
        std::uint8_t capped = selectedLevel;
        if (globalCap < capped)
            capped = globalCap;
        if (screenCap < capped)
            capped = screenCap;
        if (measuredPowerCap < capped)
            capped = measuredPowerCap;
        const std::uint8_t safeKeypadPercent = keypadPercent > 100 ? 100 : keypadPercent;
        return static_cast<std::uint8_t>((static_cast<std::uint16_t>(capped) *
                                          safeKeypadPercent) / 100u);
    }

    bool ColorCorrector::configure(const ColorCalibration &settings)
    {
        if (!isValidCalibration(settings))
            return false;

        settings_ = settings;
        rebuildGammaTable();
        return true;
    }

    void ColorCorrector::rebuildGammaTable()
    {
        const float maximumCode = static_cast<float>((1u << settings_.depthBits) - 1u);
        for (unsigned source = 0; source < 256; ++source)
        {
            const float encoded = static_cast<float>(source) / 255.0f;
            // IEC sRGB first converts encoded light into linear light.
            const float linear = encoded <= 0.04045f
                                     ? encoded / 12.92f
                                     : std::pow((encoded + 0.055f) / 1.055f, 2.4f);
            // This matches the accepted Arduino PoC: larger values darken midtones.
            const float adjusted = std::pow(linear, settings_.gammaAdjustment);
            gammaTable_[source] = static_cast<std::uint16_t>(
                std::lround(maximumCode * 256.0f * adjusted));
        }
    }

    std::uint16_t ColorCorrector::intensityQ8(std::uint8_t source,
                                               std::uint8_t gainPercent) const
    {
        // A unity gain leaves the lookup-table value exactly unchanged.
        if (gainPercent == 100)
            return gammaTable_[source];
        // Integer rounding keeps gain adjustment repeatable across builds.
        const std::uint32_t scaled =
            (static_cast<std::uint32_t>(gammaTable_[source]) * gainPercent + 50u) / 100u;
        // At 8 bits a gain above 100% can pass 16 bits, so clamp instead of wrapping.
        return static_cast<std::uint16_t>(scaled > 0xffffu ? 0xffffu : scaled);
    }

    std::uint8_t ColorCorrector::quantize(std::uint16_t intensity,
                                          std::uint8_t threshold) const
    {
        const std::uint16_t maxCode = static_cast<std::uint16_t>((1u << settings_.depthBits) - 1u);
        const std::uint16_t whole = static_cast<std::uint16_t>(intensity >> 8);
        const std::uint16_t rounded = static_cast<std::uint16_t>(
            whole + ((intensity & 0xffu) >= threshold ? 1u : 0u));
        return static_cast<std::uint8_t>(rounded > maxCode ? maxCode : rounded);
    }

    Rgb888 ColorCorrector::convert(Rgb888 source, std::uint8_t x, std::uint8_t y) const
    {
        // Black remains zero for all valid gains, gamma values and thresholds.
        if (source.red == 0 && source.green == 0 && source.blue == 0)
            return {};

        // One shared threshold for all channels prevents colored speckles in neutral grays.
        const std::uint8_t threshold = settings_.spatialDither
                                           ? static_cast<std::uint8_t>(
                                                 8u + 16u * bayer4[((y & 3u) << 2u) | (x & 3u)])
                                           : 128u;
        return {quantize(intensityQ8(source.red, settings_.redGainPercent), threshold),
                quantize(intensityQ8(source.green, settings_.greenGainPercent), threshold),
                quantize(intensityQ8(source.blue, settings_.blueGainPercent), threshold)};
    }

} // namespace radar
