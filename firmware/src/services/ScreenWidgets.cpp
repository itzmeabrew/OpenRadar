#include "radar/ScreenWidgets.h"
#include "radar/Graphics.h"

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cstring>

namespace radar
{
    const char *const themeNames[kThemeCount] = {"classic", "aurora", "arcade", "amber", "radar", "minimal", "cyber"};

    bool parseTheme(const char *name, std::uint8_t &theme)
    {
        for (unsigned i = 0; i < kThemeCount; ++i)
            if (name && std::strcmp(name, themeNames[i]) == 0)
            {
                theme = i;
                return true;
            }
        return false;
    }

    // Open-Meteo weather_code. Snow and fog do not use the rain animation.
    std::uint8_t weatherEffect(int code)
    {
        if (code == 95 || code == 96 || code == 97 || code == 99) return 2;
        return (code >= 51 && code <= 67) || (code >= 80 && code <= 82) ? 1 : 0;
    }

    namespace
    {
        constexpr Rgb888 ramps[kThemeCount - 1][4] = {
            {{47,38,113}, {139,92,246}, {50,224,207}, {230,255,255}},
            {{78,38,151}, {244,56,116}, {255,163,46}, {255,255,197}},
            {{90,35,4}, {169,69,6}, {249,143,25}, {255,222,139}},
            {{4,63,41}, {5,132,69}, {45,220,113}, {203,255,189}},
            {{49,58,70}, {102,117,130}, {174,189,200}, {255,255,255}},
            {{64,20,131}, {224,39,198}, {20,207,252}, {253,230,255}}};

        Rgb888 tint(Rgb888 rgb, unsigned theme)
        {
            if (!theme || theme >= kThemeCount) return rgb;
            const unsigned luma = (54 * rgb.red + 183 * rgb.green + 19 * rgb.blue) / 256;
            const unsigned peak = std::max(rgb.red, std::max(rgb.green, rgb.blue));
            const unsigned level = (luma + peak) / 2;
            const unsigned stop = level / 64, mix = level % 64;
            const Rgb888 *ramp = ramps[theme - 1];
            const Rgb888 a = stop ? ramp[stop - 1] : Rgb888{};
            const Rgb888 b = ramp[stop];
            auto channel = [mix](unsigned lo, unsigned hi) {
                return static_cast<std::uint8_t>((lo * (64 - mix) + hi * mix + 32) / 64);
            };
            return {channel(a.red, b.red), channel(a.green, b.green), channel(a.blue, b.blue)};
        }

        // Translate and tint as we draw. A second full RGB canvas would cost 6144 bytes.
        class SceneCanvas final : public Canvas
        {
        public:
            SceneCanvas(Canvas &target, unsigned theme, int shift)
                : target_(target), theme_(theme), shift_(shift) {}
            std::uint16_t width() const override { return target_.width(); }
            std::uint16_t height() const override { return target_.height(); }
            void pixel(int x, int y, std::uint16_t rgb) override { pixelRgb(x, y, fromRgb565(rgb)); }
            void pixelRgb(int x, int y, Rgb888 rgb) override
            {
                if (x >= 0 && x < width() && x + shift_ >= 0 && x + shift_ < width() && y >= 0 && y < height())
                    target_.pixelRgb(x + shift_, y, tint(rgb, theme_));
            }
        private:
            Canvas &target_;
            unsigned theme_;
            int shift_;
        };

        unsigned permille(unsigned done, unsigned total)
        {
            return total ? static_cast<unsigned>(1000ULL * std::min(done, total) / total) : 0;
        }

        ScreenViewData currentViewData;
        constexpr Rgb888 white{240, 245, 255};
        constexpr Rgb888 teal{55, 220, 205};
        constexpr Rgb888 amber{255, 176, 72};
        constexpr Rgb888 blue{70, 145, 255};
        constexpr Rgb888 muted{82, 105, 125};

        const char *providerStatus(bool configured, bool valid, bool stale, bool offline)
        {
            if (!configured) return "NOT CONFIGURED";
            if (stale) return "STALE";
            if (offline) return valid ? "STALE / OFFLINE" : "OFFLINE";
            return valid ? "NO DATA" : "NO DATA";
        }

        void header(Canvas &canvas, const char *title, Rgb888 accent = teal)
        {
            // Header and body are separated by one dark pixel row.
            centerText(canvas, 1, title, accent);
            fillRect(canvas, 2, 9, 60, 1, muted);
        }

        void unavailable(Canvas &canvas, const char *title, const char *status = "NOT CONFIGURED")
        {
            header(canvas, title, amber);
            centerText(canvas, 15, status, amber);
            centerText(canvas, 26, "LOCAL DATA ONLY", muted);
        }

        bool validDate(const LocalTime &time)
        {
            if (!time.valid || time.month < 1 || time.month > 12 || time.day < 1 ||
                time.weekday > 6 || time.year < 1 || time.hour > 23 || time.minute > 59)
                return false;
            const unsigned monthDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
            const bool leap = time.year % 4 == 0 && (time.year % 100 != 0 || time.year % 400 == 0);
            return time.day <= monthDays[time.month - 1] + ((time.month == 2 && leap) ? 1u : 0u);
        }

        std::int64_t daysFromCivil(int year, unsigned month, unsigned day)
        {
            year -= month <= 2;
            const int era = (year >= 0 ? year : year - 399) / 400;
            const unsigned yearOfEra = static_cast<unsigned>(year - era * 400);
            const unsigned dayOfYear = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
            const unsigned dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
            return static_cast<std::int64_t>(era) * 146097 + dayOfEra - 719468;
        }

        void civilFromDays(std::int64_t days, int &year, unsigned &month, unsigned &day)
        {
            days += 719468;
            const std::int64_t era = (days >= 0 ? days : days - 146096) / 146097;
            const unsigned dayOfEra = static_cast<unsigned>(days - era * 146097);
            const unsigned yearOfEra = (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
            year = static_cast<int>(yearOfEra) + static_cast<int>(era * 400);
            const unsigned dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
            const unsigned monthPrime = (5 * dayOfYear + 2) / 153;
            day = dayOfYear - (153 * monthPrime + 2) / 5 + 1;
            month = monthPrime + (monthPrime < 10 ? 3 : -9);
            year += month <= 2;
        }

        unsigned weekdayForDate(int year, unsigned month, unsigned day)
        {
            const std::int64_t weekday = (daysFromCivil(year, month, day) + 4) % 7;
            return static_cast<unsigned>((weekday + 7) % 7);
        }

        unsigned monthLength(int year, unsigned month)
        {
            static const unsigned values[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
            const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
            return values[month - 1] + ((month == 2 && leap) ? 1u : 0u);
        }

        std::int64_t transitionUtc(int year, std::uint8_t month, std::uint8_t week,
                                   std::uint8_t weekday, std::uint8_t hour, int localOffset)
        {
            const unsigned first = weekdayForDate(year, month, 1);
            unsigned day = 1 + (weekday + 7 - first) % 7 + (week - 1) * 7;
            if (day > monthLength(year, month)) day -= 7; // Week 5 is the final occurrence.
            return daysFromCivil(year, month, day) * 86400 + hour * 3600 -
                   static_cast<std::int64_t>(localOffset) * 60;
        }

        bool daylightAt(std::int64_t utc, int year, const TimeZoneRule &zone)
        {
            const DstRule &rule = zone.daylight;
            if (!rule.enabled || rule.startMonth < 1 || rule.startMonth > 12 ||
                rule.endMonth < 1 || rule.endMonth > 12 || rule.startWeek < 1 || rule.startWeek > 5 ||
                rule.endWeek < 1 || rule.endWeek > 5 || rule.startWeekday > 6 || rule.endWeekday > 6 ||
                rule.startHour > 23 || rule.endHour > 23 || rule.adjustmentMinutes < 0 ||
                rule.adjustmentMinutes > 120) return false;
            const std::int64_t start = transitionUtc(year, rule.startMonth, rule.startWeek,
                rule.startWeekday, rule.startHour, zone.standardOffsetMinutes);
            const std::int64_t end = transitionUtc(year, rule.endMonth, rule.endWeek,
                rule.endWeekday, rule.endHour, zone.standardOffsetMinutes + rule.adjustmentMinutes);
            return start < end ? utc >= start && utc < end : utc >= start || utc < end;
        }

        const char *titleFor(ScreenId id)
        {
            switch (id)
            {
            case ScreenId::Market: return "MARKET";
            case ScreenId::Portfolio: return "PORTFOLIO";
            case ScreenId::GoldFx: return "GOLD / FX";
            case ScreenId::Crypto: return "CRYPTO";
            case ScreenId::Cricket: return "CRICKET";
            case ScreenId::Football: return "FOOTBALL";
            case ScreenId::F1: return "F1";
            case ScreenId::Creator: return "CREATOR";
            case ScreenId::Event: return "EVENT";
            case ScreenId::Music: return "MUSIC";
            case ScreenId::Flight: return "FLIGHT";
            case ScreenId::WorldClock: return "WORLD CLOCK";
            case ScreenId::PriceAlert: return "PRICE ALERT";
            case ScreenId::NextRace: return "NEXT RACE";
            case ScreenId::Weather: return "WEATHER";
            case ScreenId::Quake: return "QUAKE WATCH";
            case ScreenId::DisasterAlert: return "ALERTS";
            default: return "OPENRADAR";
            }
        }
    }

    void CatalogWidget::enter(std::uint32_t nowMs)
    {
        enteredMs_ = nowMs;
        sliding_ = id_ != ScreenId::DisasterAlert;
        roll_ = ClockRoll{};
    }

    std::uint32_t CatalogWidget::render(Canvas &canvas, std::uint32_t nowMs)
    {
        const std::uint32_t elapsed = nowMs - enteredMs_;
        if (elapsed >= 280) sliding_ = false;
        const unsigned left = sliding_ ? 280 - elapsed : 0;
        const int shift = (10 * left * left + 39200) / 78400;
        const unsigned theme = id_ == ScreenId::DisasterAlert ? 0 : data_.theme;
        SceneCanvas styled(canvas, theme, static_cast<unsigned>(id_) % 2 ? shift : -shift);
        Canvas &target = theme || shift ? static_cast<Canvas &>(styled) : canvas;
        const std::uint32_t delayMs = drawContent(target, nowMs, elapsed);
        return sliding_ ? 20 : delayMs;
    }

    std::uint32_t CatalogWidget::drawContent(Canvas &canvas, std::uint32_t nowMs, std::uint32_t elapsedMs)
    {
        char value[24]{};
        switch (id_)
        {
        case ScreenId::ClockSunrise:
        case ScreenId::ClockDay:
        case ScreenId::ClockSunset:
        case ScreenId::ClockNight:
            if (!validDate(data_.localTime))
            {
                unavailable(canvas, "LOCAL CLOCK", "RTC NOT SET");
                return 1000;
            }
            return drawClockScene(canvas, data_.localTime, id_, nowMs, data_.clockWeather, roll_);
        case ScreenId::Calendar:
            if (!validDate(data_.localTime))
                unavailable(canvas, "CALENDAR", "RTC NOT SET");
            else
            {
                static const char *const months[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                                      "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
                std::snprintf(value, sizeof(value), "%02u %s", unsigned(data_.localTime.day),
                              months[data_.localTime.month - 1]);
                header(canvas, "CALENDAR", amber);
                centerText(canvas, 13, value, white, 2);
                std::snprintf(value, sizeof(value), "%04u", unsigned(data_.localTime.year));
                centerText(canvas, 26, value, teal);
            }
            return 1000;
        case ScreenId::Sensor:
            return drawRoomDashboard(canvas, data_, data_.history, elapsedMs);
        case ScreenId::Weather:
            if (!data_.weatherValid)
                unavailable(canvas, titleFor(id_), providerStatus(data_.weatherConfigured, false,
                                                                  data_.weatherStale, data_.weatherOffline));
            else if (data_.weatherStale)
                unavailable(canvas, titleFor(id_), providerStatus(data_.weatherConfigured, true,
                                                                  true, data_.weatherOffline));
            else
            {
                header(canvas, titleFor(id_));
                std::snprintf(value, sizeof(value), "%.1f C", double(data_.weatherC));
                centerText(canvas, 13, value, white, 2);
                centerText(canvas, 26, "LOCAL FEED", teal);
            }
            return 1000;
        case ScreenId::Quake:
            if (!data_.quakeValid)
                unavailable(canvas, titleFor(id_), providerStatus(data_.quakeConfigured, false,
                                                                  data_.quakeStale, data_.quakeOffline));
            else if (data_.quakeStale)
                unavailable(canvas, titleFor(id_), providerStatus(data_.quakeConfigured, true,
                                                                  true, data_.quakeOffline));
            else if (!data_.quakeFound)
            {
                header(canvas, titleFor(id_));
                centerText(canvas, 16, "NO EVENTS", teal);
            }
            else
            {
                header(canvas, titleFor(id_), amber);
                std::snprintf(value, sizeof(value), "M %.1f", double(data_.quakeMagnitude));
                centerText(canvas, 13, value, white, 2);
                centerText(canvas, 26, "RECENT EVENT", amber);
            }
            return 1000;
        case ScreenId::DisasterAlert:
            if (!data_.alertValid)
                unavailable(canvas, titleFor(id_), providerStatus(data_.alertConfigured, false,
                                                                  data_.alertStale, data_.alertOffline));
            else if (data_.alertStale)
                unavailable(canvas, titleFor(id_), providerStatus(data_.alertConfigured, true,
                                                                  true, data_.alertOffline));
            else if (!data_.alertActive)
            {
                header(canvas, titleFor(id_));
                centerText(canvas, 16, "NO ACTIVE ALERT", teal);
            }
            else
            {
                header(canvas, titleFor(id_), amber);
                drawScrollingLabel(canvas, 16, data_.alertTitle[0] ? data_.alertTitle : "ACTIVE ALERT", white, elapsedMs);
                return textWidth(data_.alertTitle) > 64 ? 80 : 1000;
            }
            return 1000;
        case ScreenId::Message:
            header(canvas, "MESSAGE");
            if (data_.message[0])
                drawScrollingLabel(canvas, 16, data_.message, white, elapsedMs);
            else
                centerText(canvas, 16, "NO MESSAGE", muted);
            return textWidth(data_.message) > 64 ? 80 : 1000;
        case ScreenId::Graphics:
            header(canvas, "OPENRADAR", teal);
            // A moving equalizer with a dark row below the header.
            for (unsigned i = 0; i < 15; ++i)
            {
                const int phase = (i * 5 + nowMs / 90) % 32;
                const int height = 18 - std::abs(phase - 16);
                fillRect(canvas, 3 + i * 4, 30 - height, 3, height, i % 2 ? blue : teal);
                fillRect(canvas, 3 + i * 4, 29 - height, 3, 1, white);
            }
            return 90;
        case ScreenId::Focus:
            if (!data_.focusConfigured)
                unavailable(canvas, "FOCUS TIMER", "NO TIMER SET");
            else
            {
                header(canvas, "FOCUS TIMER");
                std::snprintf(value, sizeof(value), "%02u:%02u",
                    unsigned(data_.focusRemainingSeconds / 60), unsigned(data_.focusRemainingSeconds % 60));
                centerText(canvas, 13, value, white, 2);
                if (data_.focusDurationSeconds)
                    drawProgress(canvas, 24, 1000 - permille(data_.focusRemainingSeconds, data_.focusDurationSeconds), teal);
                centerText(canvas, 26, data_.focusRemainingSeconds == 0 ? "COMPLETE" :
                           (data_.focusRunning ? "RUNNING" : "PAUSED"), teal);
            }
            return 1000;
        case ScreenId::Routine:
            if (!data_.routineConfigured || !data_.routineLabel[0])
                unavailable(canvas, "ROUTINE", "NO TASK SET");
            else
            {
                header(canvas, "TODAY'S ROUTINE");
                drawScrollingLabel(canvas, 14, data_.routineLabel, white, elapsedMs);
                if (data_.routineCount)
                    drawProgress(canvas, 22, permille(data_.routineDone, data_.routineCount), teal);
                centerText(canvas, 26, data_.routineComplete ? "COMPLETE" : "TODAY", teal);
            }
            return textWidth(data_.routineLabel) > 64 ? 80 : 1000;
        case ScreenId::Event:
            if (!data_.eventConfigured || !data_.eventLabel[0])
                unavailable(canvas, titleFor(id_), "NO EVENT SET");
            else if (data_.utcEpoch <= 0 || data_.eventTargetUtc <= 0)
                unavailable(canvas, titleFor(id_), "TIME NOT SET");
            else
            {
                const std::int64_t remaining = data_.eventTargetUtc > data_.utcEpoch
                    ? data_.eventTargetUtc - data_.utcEpoch : 0;
                drawScrollingLabel(canvas, 1, data_.eventLabel, amber, elapsedMs);
                fillRect(canvas, 2, 9, 60, 1, muted);
                if (remaining >= 86400)
                    std::snprintf(value, sizeof(value), "%lldD %02lldH",
                        static_cast<long long>(remaining / 86400),
                        static_cast<long long>((remaining % 86400) / 3600));
                else
                    std::snprintf(value, sizeof(value), "%02lld:%02lld",
                        static_cast<long long>(remaining / 3600),
                        static_cast<long long>((remaining % 3600) / 60));
                centerText(canvas, 16, value, white, textWidth(value, 2) <= 64 ? 2 : 1);
                return textWidth(data_.eventLabel) > 64 ? 80 : 1000;
            }
            return 1000;
        case ScreenId::WorldClock:
            if (!validDate(data_.utcTime)) unavailable(canvas, titleFor(id_), "RTC NOT SET");
            else
            {
                header(canvas, titleFor(id_));
                std::snprintf(value, sizeof(value), "%02u:%02u UTC", unsigned(data_.utcTime.hour),
                              unsigned(data_.utcTime.minute));
                centerText(canvas, 13, value, white);
                centerText(canvas, 24, "WORLD TIME", teal);
            }
            return 1000;
        case ScreenId::Market:
        case ScreenId::Portfolio:
        case ScreenId::GoldFx:
        case ScreenId::Crypto:
        case ScreenId::Cricket:
        case ScreenId::Football:
        case ScreenId::F1:
        case ScreenId::Creator:
        case ScreenId::Music:
        case ScreenId::Flight:
        case ScreenId::PriceAlert:
        case ScreenId::NextRace:
            unavailable(canvas, titleFor(id_), "PROVIDER NOT SET");
            return 1000;
        }
        unavailable(canvas, "UNKNOWN SCREEN");
        return 1000;
    }

    void startFocusTimer(FocusTimerState &timer, std::uint32_t nowMs)
    {
        if (timer.configured && timer.remainingSeconds)
        {
            timer.running = true;
            timer.lastTickMs = nowMs;
        }
    }

    void updateFocusTimer(FocusTimerState &timer, std::uint32_t nowMs)
    {
        if (!timer.running) return;
        const std::uint32_t elapsedMs = nowMs - timer.lastTickMs; // Wrap-safe millis() subtraction.
        const std::uint32_t elapsedSeconds = elapsedMs / 1000;
        if (!elapsedSeconds) return;
        timer.lastTickMs += elapsedSeconds * 1000;
        if (elapsedSeconds >= timer.remainingSeconds)
        {
            timer.remainingSeconds = 0;
            timer.running = false;
        }
        else
            timer.remainingSeconds -= elapsedSeconds;
    }

    void pauseFocusTimer(FocusTimerState &timer, std::uint32_t nowMs)
    {
        updateFocusTimer(timer, nowMs);
        timer.running = false;
    }

    void pauseFocusTimerForReboot(FocusTimerState &timer, std::uint32_t nowMs)
    {
        pauseFocusTimer(timer, nowMs); // Phase 3 persistence stores this paused remainder.
    }

    std::uint32_t routineDayKey(const LocalTime &localTime)
    {
        return validDate(localTime) ? static_cast<std::uint32_t>(localTime.year) * 10000u +
            static_cast<std::uint32_t>(localTime.month) * 100u + localTime.day : 0u;
    }

    bool advanceRoutineDay(RoutineBoard &board, std::uint32_t candidateDayKey)
    {
        if (!candidateDayKey || candidateDayKey <= board.observedDayKey) return false;
        board.observedDayKey = candidateDayKey;
        for (bool &completed : board.completed) completed = false;
        return true;
    }

    bool utcToLocal(std::int64_t utcEpoch, const TimeZoneRule &zone, LocalTime &localTime)
    {
        if (zone.standardOffsetMinutes < -14 * 60 || zone.standardOffsetMinutes > 14 * 60)
            return false;
        std::int64_t day = utcEpoch / 86400;
        std::int64_t seconds = utcEpoch % 86400;
        if (seconds < 0) { seconds += 86400; --day; }
        int year = 0;
        unsigned month = 0, date = 0;
        civilFromDays(day, year, month, date);
        const bool daylight = daylightAt(utcEpoch, year, zone);
        const int offset = zone.standardOffsetMinutes +
            (daylight ? zone.daylight.adjustmentMinutes : 0);
        const std::int64_t localSeconds = seconds + static_cast<std::int64_t>(offset) * 60;
        day += localSeconds / 86400;
        seconds = localSeconds % 86400;
        if (seconds < 0) { seconds += 86400; --day; }
        civilFromDays(day, year, month, date);
        if (year < 1 || year > 9999) return false;
        localTime.valid = true;
        localTime.hour = static_cast<std::uint8_t>(seconds / 3600);
        localTime.minute = static_cast<std::uint8_t>((seconds % 3600) / 60);
        localTime.second = static_cast<std::uint8_t>(seconds % 60);
        std::int64_t weekday = (day + 4) % 7;
        if (weekday < 0) weekday += 7;
        localTime.weekday = static_cast<std::uint8_t>(weekday);
        localTime.day = static_cast<std::uint8_t>(date);
        localTime.month = static_cast<std::uint8_t>(month);
        localTime.year = static_cast<std::uint16_t>(year);
        return true;
    }

    void setCatalogViewData(const ScreenViewData &data)
    {
        currentViewData = data;
    }

    Widget *createCatalogWidget(const ScreenSettings &settings)
    {
        // Static instances avoid per-screen heap allocation and share one view model.
        static CatalogWidget widgets[kScreenCount] = {
            {ScreenId::ClockSunrise, currentViewData}, {ScreenId::ClockDay, currentViewData},
            {ScreenId::ClockSunset, currentViewData}, {ScreenId::ClockNight, currentViewData},
            {ScreenId::Market, currentViewData}, {ScreenId::Portfolio, currentViewData},
            {ScreenId::GoldFx, currentViewData}, {ScreenId::Crypto, currentViewData},
            {ScreenId::Cricket, currentViewData}, {ScreenId::Football, currentViewData},
            {ScreenId::F1, currentViewData}, {ScreenId::Creator, currentViewData},
            {ScreenId::Focus, currentViewData}, {ScreenId::Event, currentViewData},
            {ScreenId::Music, currentViewData}, {ScreenId::Flight, currentViewData},
            {ScreenId::WorldClock, currentViewData}, {ScreenId::PriceAlert, currentViewData},
            {ScreenId::Routine, currentViewData}, {ScreenId::NextRace, currentViewData},
            {ScreenId::Calendar, currentViewData}, {ScreenId::Sensor, currentViewData},
            {ScreenId::Weather, currentViewData}, {ScreenId::Quake, currentViewData},
            {ScreenId::DisasterAlert, currentViewData}, {ScreenId::Message, currentViewData},
            {ScreenId::Graphics, currentViewData}};
        const std::size_t index = static_cast<std::size_t>(settings.id);
        return index < kScreenCount ? &widgets[index] : nullptr;
    }

    bool buildScreenSchedule(const Settings &settings, Widget *const widgets[kScreenCount],
                             Screen *output, std::size_t capacity)
    {
        if (!output || capacity < kScreenCount)
            return false;
        bool seen[kScreenCount]{};
        for (std::size_t position = 0; position < kScreenCount; ++position)
        {
            const std::size_t id = static_cast<std::size_t>(settings.order[position]);
            if (id >= kScreenCount || seen[id] || settings.screens[id].id != settings.order[position])
                return false;
            seen[id] = true;
            const std::uint16_t requested = settings.screens[id].dwellSeconds;
            const std::uint16_t seconds = requested < 1 ? 1 : requested > 300 ? 300 : requested;
            output[position] = {widgets[id], static_cast<std::uint32_t>(seconds) * 1000u,
                                settings.screens[id].enabled};
        }
        return true;
    }
} // namespace radar
