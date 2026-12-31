#pragma once

#include "Color.h"
#include <cstddef>
#include <cstdint>

namespace radar
{
    // Persistent IDs stay stable even when the user changes screen order.
    enum class ScreenId : std::uint8_t
    {
        ClockSunrise = 0,
        ClockDay,
        ClockSunset,
        ClockNight,
        Market,
        Portfolio,
        GoldFx,
        Crypto,
        Cricket,
        Football,
        F1,
        Creator,
        Focus,
        Event,
        Music,
        Flight,
        WorldClock,
        PriceAlert,
        Routine,
        NextRace,
        Calendar,
        Sensor,
        Weather,
        Quake,
        DisasterAlert,
        Message,
        Graphics
    };

    constexpr std::size_t kScreenCount = 27;
    constexpr std::size_t kMaxScreenFields = 8;
    constexpr std::size_t kMaxProviders = 12;

    enum class FieldValueType : std::uint8_t
    {
        Empty,
        Boolean,
        Integer,
        Number,
        Text,
        ProviderValue
    };

    // A small tagged union keeps per-screen values typed and bounded.
    struct TypedFieldValue
    {
        std::uint8_t fieldId = 0;
        FieldValueType type = FieldValueType::Empty;
        bool valid = false;
        union Value
        {
            bool boolean;
            std::int32_t integer;
            float number;
            char text[33]; // Screen labels and short field text are capped at 32 UTF-8 bytes.

            constexpr Value() : integer(0) {}
        } value{};
    };

    struct ScreenSettings
    {
        ScreenId id = ScreenId::ClockSunrise;
        bool enabled = false;
        std::uint16_t dwellSeconds = 10;
        std::uint8_t brightnessCap = 200;
        std::uint32_t visibleFieldMask = 0xffffffffu;
        TypedFieldValue fields[kMaxScreenFields]{};
    };

    // Secret storage is bounded and remains local to the device configuration.
    struct ProviderSettings
    {
        char providerId[65]{};
        char credential[257]{};
        std::uint32_t refreshSeconds = 0;
        bool enabled = false;
        bool credentialValid = false;
    };

    struct RoleColors
    {
        Rgb888 foreground{248, 251, 255};
        Rgb888 accent{80, 220, 255};
        Rgb888 background{4, 8, 20};
        Rgb888 warning{255, 160, 96};
    };

    // Cache and provider values are part of the frozen value contract, not a file format.
    struct CachePolicy
    {
        std::uint32_t maximumAgeSeconds = 0;
        std::uint32_t checkpointMinimumSeconds = 300;
        std::uint16_t maximumRecords = 32;
        std::uint16_t memoryBytes = 12 * 1024;
        std::uint32_t diskBytes = 64 * 1024;
    };

    // In-memory configuration stays fixed-size so it can be copied across tasks safely.
    struct Settings
    {
        std::uint16_t schemaVersion = 1;
        std::uint64_t generation = 0;
        ScreenSettings screens[kScreenCount]{};
        ScreenId order[kScreenCount]{};
        char message[161]{}; // The editable display message has its own 160-byte limit.
        std::uint8_t brightness = 200;
        std::uint8_t dayBrightness = 200;
        std::uint8_t nightBrightness = 8;
        std::uint8_t globalCap = 255;
        std::uint8_t dayCap = 255;
        std::uint8_t nightCap = 255;
        bool automaticBrightness = true;
        ColorCalibration calibration{};
        RoleColors colors{};
        ProviderSettings providers[kMaxProviders]{};
        CachePolicy cache{};
    };

    // Set catalog-keyed defaults without reading flash or changing global settings.
    Settings makeDefaultSettings();

} // namespace radar
