#pragma once

#include "Settings.h"
#include "Widget.h"
#include <cstddef>
#include <cstdint>

namespace radar
{
    enum class ScreenFieldType : std::uint8_t
    {
        Boolean,
        Integer,
        Number,
        Text,
        ProviderValue
    };

    enum ScreenDependency : std::uint32_t
    {
        DependencyNone = 0,
        DependencyClock = 1u << 0,
        DependencyMarketQuotes = 1u << 1,
        DependencyGoldFx = 1u << 2,
        DependencyCrypto = 1u << 3,
        DependencyCricket = 1u << 4,
        DependencyFootball = 1u << 5,
        DependencyF1 = 1u << 6,
        DependencyCreator = 1u << 7,
        DependencyMusic = 1u << 8,
        DependencyFlight = 1u << 9,
        DependencySensor = 1u << 10,
        DependencyWeather = 1u << 11,
        DependencyQuake = 1u << 12,
        DependencyAlerts = 1u << 13
    };

    struct FieldDescriptor
    {
        std::uint8_t id;
        const char *name;
        ScreenFieldType type;
        float minimum;
        float maximum;
        float defaultValue;
        const char *defaultText;
        std::uint8_t maximumTextBytes;
        std::uint32_t dependencyMask;
    };

    // Phase 2 supplies actual widget factories; the Phase 1 catalog is immutable metadata.
    using ScreenFactory = Widget *(*)(const ScreenSettings &settings);

    struct ScreenDescriptor
    {
        ScreenId id;
        const char *name;
        bool enabledByDefault;
        std::uint16_t dwellSeconds;
        const FieldDescriptor *fields;
        std::uint8_t fieldCount;
        std::uint32_t dependencyMask;
        ScreenFactory factory;
    };

    const ScreenDescriptor *screenCatalog();
    const ScreenDescriptor *findScreen(ScreenId id);
    const char *screenIdName(ScreenId id);
    bool parseScreenId(const char *name, ScreenId &id);

} // namespace radar
