#pragma once

#include "ScreenCatalog.h"
#include "BasicWidgets.h"
#include "Scheduler.h"
#include "Settings.h"
#include "ClockScenes.h"
#include "Dashboard.h"

namespace radar
{
    constexpr unsigned kThemeCount = 7;
    extern const char *const themeNames[kThemeCount];
    bool parseTheme(const char *name, std::uint8_t &theme);
    std::uint8_t weatherEffect(int code);

    // Cached values that a screen may show. A provider is never called from render().
    struct ScreenViewData
    {
        LocalTime localTime{};
        LocalTime utcTime{};
        std::uint8_t theme = 0;
        std::uint8_t clockWeather = 0;
        SensorHistory history{};
        bool sensorValid = false;
        float temperatureC = 0.0f;
        float humidityPercent = 0.0f;
        bool pressureValid = false;
        float pressureHpa = 0.0f;
        bool weatherValid = false;
        bool weatherConfigured = false;
        bool weatherOffline = false;
        bool weatherStale = false;
        float weatherC = 0.0f;
        bool quakeValid = false;
        bool quakeConfigured = false;
        bool quakeOffline = false;
        bool quakeStale = false;
        bool quakeFound = false;
        float quakeMagnitude = 0.0f;
        bool alertValid = false;
        bool alertConfigured = false;
        bool alertOffline = false;
        bool alertActive = false;
        bool alertStale = false;
        char alertTitle[33]{};
        char message[161]{};
        bool focusConfigured = false;
        bool focusRunning = false;
        std::uint32_t focusRemainingSeconds = 0;
        std::uint32_t focusDurationSeconds = 0;
        bool eventConfigured = false;
        char eventLabel[33]{};
        std::int64_t utcEpoch = 0;
        std::int64_t eventTargetUtc = 0;
        std::uint32_t routineDayKey = 0;
        char routineLabel[33]{};
        bool routineConfigured = false;
        bool routineComplete = false;
        unsigned routineCount = 0;
        unsigned routineDone = 0;
    };

    // Runtime focus state is local. Persistence and user controls are supplied by Phase 3.
    struct FocusTimerState
    {
        bool configured = false;
        bool running = false;
        std::uint32_t remainingSeconds = 0;
        std::uint32_t lastTickMs = 0;
    };

    void startFocusTimer(FocusTimerState &timer, std::uint32_t nowMs);
    void pauseFocusTimer(FocusTimerState &timer, std::uint32_t nowMs);
    void updateFocusTimer(FocusTimerState &timer, std::uint32_t nowMs);
    void pauseFocusTimerForReboot(FocusTimerState &timer, std::uint32_t nowMs);

    struct RoutineBoard
    {
        std::uint32_t observedDayKey = 0;
        bool completed[8]{};
        bool enabled[8]{};
        char labels[8][33]{};
    };

    struct LocalEvent
    {
        bool configured = false;
        std::int64_t targetUtc = 0;
        char label[33]{};
    };

    std::uint32_t routineDayKey(const LocalTime &localTime);
    bool advanceRoutineDay(RoutineBoard &board, std::uint32_t candidateDayKey);

    // DST transitions are expressed in local wall time using month/week/weekday/hour.
    struct DstRule
    {
        bool enabled = false;
        std::uint8_t startMonth = 3;
        std::uint8_t startWeek = 2;
        std::uint8_t startWeekday = 0;
        std::uint8_t startHour = 2;
        std::uint8_t endMonth = 11;
        std::uint8_t endWeek = 1;
        std::uint8_t endWeekday = 0;
        std::uint8_t endHour = 2;
        std::int16_t adjustmentMinutes = 60;
    };

    struct TimeZoneRule
    {
        std::int16_t standardOffsetMinutes = 0;
        DstRule daylight{};
    };

    bool utcToLocal(std::int64_t utcEpoch, const TimeZoneRule &zone, LocalTime &localTime);

    // One instance renders one stable screen ID from an immutable cached snapshot.
    class CatalogWidget final : public Widget
    {
    public:
        CatalogWidget(ScreenId id, const ScreenViewData &data) : id_(id), data_(data) {}
        void enter(std::uint32_t nowMs) override;
        std::uint32_t render(Canvas &canvas, std::uint32_t nowMs) override;

    private:
        ScreenId id_;
        const ScreenViewData &data_;
        std::uint32_t drawContent(Canvas &canvas, std::uint32_t nowMs, std::uint32_t elapsedMs);
        std::uint32_t enteredMs_ = 0;
        bool sliding_ = false;
        ClockRoll roll_{};
    };

    // Bind the newest cached snapshot; rendering remains local and nonblocking.
    void setCatalogViewData(const ScreenViewData &data);

    // Phase 1 catalog factory; it returns a static widget for the supplied stable ID.
    Widget *createCatalogWidget(const ScreenSettings &settings);

    // Copy a settings permutation into Scheduler's runtime array and clamp dwell time.
    // Widgets are supplied by stable ID, so order never changes their identity.
    bool buildScreenSchedule(const Settings &settings, Widget *const widgets[kScreenCount],
                             Screen *output, std::size_t capacity);

} // namespace radar
