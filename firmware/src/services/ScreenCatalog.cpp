#include "radar/ScreenCatalog.h"
#include "radar/ScreenWidgets.h"
#include <cstring>

namespace radar
{
    namespace
    {
        // The Phase 2 widgets can add visible fields without changing these typed contracts.
        constexpr FieldDescriptor fields[kScreenCount] = {
            {0, "timezone", ScreenFieldType::Text, 0, 0, 0, "", 32, DependencyClock},
            {0, "format24", ScreenFieldType::Boolean, 0, 1, 1, nullptr, 0, DependencyClock},
            {0, "timezone", ScreenFieldType::Text, 0, 0, 0, "", 32, DependencyClock},
            {0, "timezone", ScreenFieldType::Text, 0, 0, 0, "", 32, DependencyClock},
            {0, "symbol", ScreenFieldType::Text, 0, 0, 0, "", 32, DependencyMarketQuotes},
            {0, "positionCount", ScreenFieldType::Integer, 1, 8, 1, nullptr, 0, DependencyMarketQuotes},
            {0, "metal", ScreenFieldType::Text, 0, 0, 0, "gold", 32, DependencyGoldFx},
            {0, "coinId", ScreenFieldType::Text, 0, 0, 0, "", 32, DependencyCrypto},
            {0, "matchId", ScreenFieldType::Text, 0, 0, 0, "", 32, DependencyCricket},
            {0, "competitionId", ScreenFieldType::Text, 0, 0, 0, "", 32, DependencyFootball},
            {0, "season", ScreenFieldType::Integer, 0, 2200, 0, nullptr, 0, DependencyF1},
            {0, "channelId", ScreenFieldType::Text, 0, 0, 0, "", 32, DependencyCreator},
            {0, "durationSeconds", ScreenFieldType::Integer, 60, 86400, 1500, nullptr, 0, DependencyNone},
            {0, "label", ScreenFieldType::Text, 0, 0, 0, "", 32, DependencyClock},
            {0, "mode", ScreenFieldType::Text, 0, 0, 0, "local", 32, DependencyMusic},
            {0, "icao24", ScreenFieldType::Text, 0, 0, 0, "", 32, DependencyFlight},
            {0, "timezone1", ScreenFieldType::Text, 0, 0, 0, "UTC", 32, DependencyClock},
            {0, "threshold", ScreenFieldType::Number, 0, 1000000000, 0, nullptr, 0, DependencyMarketQuotes},
            {0, "label", ScreenFieldType::Text, 0, 0, 0, "", 32, DependencyClock},
            {0, "series", ScreenFieldType::Text, 0, 0, 0, "F1", 32, DependencyF1 | DependencyClock},
            {0, "format24", ScreenFieldType::Boolean, 0, 1, 1, nullptr, 0, DependencyClock},
            {0, "units", ScreenFieldType::Text, 0, 0, 0, "metric", 32, DependencySensor},
            {0, "units", ScreenFieldType::Text, 0, 0, 0, "metric", 32, DependencyWeather | DependencyClock},
            {0, "minimumMagnitude", ScreenFieldType::Number, 0, 10, 4, nullptr, 0, DependencyQuake},
            {0, "feedId", ScreenFieldType::Text, 0, 0, 0, "", 32, DependencyAlerts},
            {0, "message", ScreenFieldType::Text, 0, 0, 0, "", 32, DependencyNone},
            {0, "palette", ScreenFieldType::Integer, 0, 255, 0, nullptr, 0, DependencyNone}};

        // Every name matches the persistent ID table in the migration contract.
        constexpr ScreenDescriptor catalog[kScreenCount] = {
            {ScreenId::ClockSunrise, "clock_sunrise", true, 10, &fields[0], 1, DependencyClock, createCatalogWidget},
            {ScreenId::ClockDay, "clock_day", true, 10, &fields[1], 1, DependencyClock, createCatalogWidget},
            {ScreenId::ClockSunset, "clock_sunset", true, 10, &fields[2], 1, DependencyClock, createCatalogWidget},
            {ScreenId::ClockNight, "clock_night", true, 10, &fields[3], 1, DependencyClock, createCatalogWidget},
            {ScreenId::Market, "market", false, 10, &fields[4], 1, DependencyMarketQuotes, createCatalogWidget},
            {ScreenId::Portfolio, "portfolio", false, 10, &fields[5], 1, DependencyMarketQuotes, createCatalogWidget},
            {ScreenId::GoldFx, "gold_fx", false, 10, &fields[6], 1, DependencyGoldFx, createCatalogWidget},
            {ScreenId::Crypto, "crypto", false, 10, &fields[7], 1, DependencyCrypto, createCatalogWidget},
            {ScreenId::Cricket, "cricket", false, 10, &fields[8], 1, DependencyCricket, createCatalogWidget},
            {ScreenId::Football, "football", false, 10, &fields[9], 1, DependencyFootball, createCatalogWidget},
            {ScreenId::F1, "f1", false, 10, &fields[10], 1, DependencyF1, createCatalogWidget},
            {ScreenId::Creator, "creator", false, 10, &fields[11], 1, DependencyCreator, createCatalogWidget},
            {ScreenId::Focus, "focus", true, 10, &fields[12], 1, DependencyNone, createCatalogWidget},
            {ScreenId::Event, "event", false, 10, &fields[13], 1, DependencyClock, createCatalogWidget},
            {ScreenId::Music, "music", false, 10, &fields[14], 1, DependencyMusic, createCatalogWidget},
            {ScreenId::Flight, "flight", false, 10, &fields[15], 1, DependencyFlight, createCatalogWidget},
            {ScreenId::WorldClock, "world_clock", false, 10, &fields[16], 1, DependencyClock, createCatalogWidget},
            {ScreenId::PriceAlert, "price_alert", false, 10, &fields[17], 1, DependencyMarketQuotes, createCatalogWidget},
            {ScreenId::Routine, "routine", false, 10, &fields[18], 1, DependencyClock, createCatalogWidget},
            {ScreenId::NextRace, "next_race", false, 10, &fields[19], 1, DependencyF1 | DependencyClock, createCatalogWidget},
            {ScreenId::Calendar, "calendar", true, 10, &fields[20], 1, DependencyClock, createCatalogWidget},
            {ScreenId::Sensor, "sensor", true, 10, &fields[21], 1, DependencySensor, createCatalogWidget},
            {ScreenId::Weather, "weather", false, 5, &fields[22], 1, DependencyWeather | DependencyClock, createCatalogWidget},
            {ScreenId::Quake, "quake", false, 5, &fields[23], 1, DependencyQuake, createCatalogWidget},
            {ScreenId::DisasterAlert, "disaster_alert", false, 10, &fields[24], 1, DependencyAlerts, createCatalogWidget},
            {ScreenId::Message, "message", false, 10, &fields[25], 1, DependencyNone, createCatalogWidget},
            {ScreenId::Graphics, "graphics", true, 5, &fields[26], 1, DependencyNone, createCatalogWidget}};
    }

    const ScreenDescriptor *screenCatalog()
    {
        return catalog;
    }

    const ScreenDescriptor *findScreen(ScreenId id)
    {
        const auto index = static_cast<std::size_t>(id);
        return index < kScreenCount && catalog[index].id == id ? &catalog[index] : nullptr;
    }

    const char *screenIdName(ScreenId id)
    {
        const ScreenDescriptor *descriptor = findScreen(id);
        return descriptor ? descriptor->name : "unknown";
    }

    bool parseScreenId(const char *name, ScreenId &id)
    {
        if (!name)
            return false;
        for (const ScreenDescriptor &descriptor : catalog)
        {
            if (std::strcmp(name, descriptor.name) == 0)
            {
                id = descriptor.id;
                return true;
            }
        }
        return false;
    }

    Settings makeDefaultSettings()
    {
        Settings settings;
        for (std::size_t index = 0; index < kScreenCount; ++index)
        {
            settings.screens[index].id = catalog[index].id;
            settings.screens[index].enabled = catalog[index].enabledByDefault;
            settings.screens[index].dwellSeconds = catalog[index].dwellSeconds;
            settings.screens[index].brightnessCap = 200;
            settings.order[index] = catalog[index].id;

            // Copy one bounded typed default from the immutable field descriptor.
            const FieldDescriptor &descriptor = catalog[index].fields[0];
            TypedFieldValue &value = settings.screens[index].fields[0];
            value.fieldId = descriptor.id;
            value.valid = true;
            switch (descriptor.type)
            {
            case ScreenFieldType::Boolean:
                value.type = FieldValueType::Boolean;
                value.value.boolean = descriptor.defaultValue != 0;
                break;
            case ScreenFieldType::Integer:
                value.type = FieldValueType::Integer;
                value.value.integer = static_cast<std::int32_t>(descriptor.defaultValue);
                break;
            case ScreenFieldType::Number:
                value.type = FieldValueType::Number;
                value.value.number = descriptor.defaultValue;
                break;
            case ScreenFieldType::ProviderValue:
                value.type = FieldValueType::ProviderValue;
                break;
            case ScreenFieldType::Text:
                value.type = FieldValueType::Text;
                if (descriptor.defaultText)
                {
                    std::size_t textIndex = 0;
                    while (textIndex + 1 < sizeof(value.value.text) && descriptor.defaultText[textIndex])
                    {
                        value.value.text[textIndex] = descriptor.defaultText[textIndex];
                        ++textIndex;
                    }
                    value.value.text[textIndex] = '\0';
                }
                break;
            }
        }
        return settings;
    }

} // namespace radar
