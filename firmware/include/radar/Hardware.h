#pragma once
#include <cstdint>

namespace radar
{
    // OpenRadar-owned descriptions of panel geometry and verified hardware.
    struct PanelGeometry
    {
        std::uint16_t widthPixels;
        std::uint16_t heightPixels;
        std::uint16_t widthMm;
        std::uint16_t heightMm;
    };

    // Selected P4 panel geometry, pending physical verification.
    constexpr PanelGeometry targetPanel{64, 32, 256, 128};

    // Record verified facts only. Null and zero mean unknown.
    struct HardwareProfile
    {
        const char *boardModel = nullptr;
        const char *driverIc = nullptr;
        const char *panelInterface = nullptr;
        std::uint16_t scanDenominator = 0;
        std::uint32_t peakCurrentMa = 0;
        std::uint16_t inputHighMinMv = 0;
        std::uint16_t inputLowMaxMv = 0;
        std::uint32_t freeDmaBytes = 0;
        std::uint32_t largestDmaBlockBytes = 0;

        bool identificationComplete() const
        {
            return boardModel && *boardModel && driverIc && *driverIc && panelInterface && *panelInterface && scanDenominator != 0;
        }
    };

} // namespace radar
