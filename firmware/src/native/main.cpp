#include "radar/Hardware.h"
#include "radar/Color.h"
#include "radar/BasicWidgets.h"
#include "radar/DashboardPolicy.h"
#include "radar/Graphics.h"
#include "radar/ScreenCatalog.h"
#include "radar/ScreenWidgets.h"
#include "radar/Settings.h"
#include "radar/Scheduler.h"
#include "Simulator.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <cstring>
#include <cmath>
#include <limits>
#include <type_traits>

using namespace radar;

static void checkPhase1Foundation()
{
    static_assert(sizeof(Rgb888) * 64 * 32 == 6144, "RGB888 frame source is 6 KiB");
    static_assert(std::is_trivially_copyable<Settings>::value,
                  "Fixed Settings values can move between tasks by copy");
    DisplayStartupGate failedStart;
    failedStart.beginBlank();
    failedStart.driverInitialized(false);
    failedStart.bufferCleared();
    failedStart.driverInitialized(true); // A later success cannot reopen a failed boot sequence.
    assert(failedStart.staysBlank() && !failedStart.releaseBuffer());
    DisplayStartupGate successfulStart;
    successfulStart.beginBlank();
    successfulStart.driverInitialized(true);
    assert(!successfulStart.releaseBuffer());
    successfulStart.bufferCleared();
    assert(!successfulStart.releaseBuffer());
    successfulStart.bufferCleared();
    assert(successfulStart.releaseBuffer() && !successfulStart.staysBlank());
    for (unsigned color = 0; color <= 0xffff; ++color)
        assert(toRgb565(fromRgb565(static_cast<std::uint16_t>(color))) == color);

    ColorCorrector corrector;
    ColorCalibration calibration;
    calibration.depthBits = 7;
    calibration.spatialDither = false;
    assert(corrector.configure(calibration));
    assert(corrector.convert({0, 0, 0}, 0, 0).red == 0);
    assert(corrector.convert({128, 128, 128}, 0, 0).red == 27);
    assert(corrector.convert({255, 255, 255}, 0, 0).red == 127);

    const float linear = std::pow((128.0f / 255.0f + 0.055f) / 1.055f, 2.4f);
    for (float gamma : {0.5f, 1.0f, 3.0f})
    {
        calibration.gammaAdjustment = gamma;
        assert(corrector.configure(calibration));
        assert(corrector.intensityQ8(128, 100) == static_cast<std::uint16_t>(
            std::lround(127.0f * 256.0f * std::pow(linear, gamma))));
    }

    calibration.gammaAdjustment = 1.0f;
    calibration.redGainPercent = 200;
    assert(corrector.configure(calibration));
    assert(corrector.intensityQ8(128, 200) ==
           (static_cast<std::uint32_t>(corrector.intensityQ8(128, 100)) * 200u + 50u) / 100u);
    calibration.blueGainPercent = 201;
    const auto priorGain = corrector.settings().blueGainPercent;
    assert(!corrector.configure(calibration) && corrector.settings().blueGainPercent == priorGain);
    calibration = ColorCalibration{};
    calibration.gammaAdjustment = std::numeric_limits<float>::quiet_NaN();
    assert(!corrector.configure(calibration));

    // With scripts/patch_hub75.py the pinned driver's NO_CIE1931 path masks 1 << plane,
    // starting at plane zero. Unpatched 3.0.12 masks with the plane number instead.
    for (std::uint8_t depth = 5; depth <= 8; ++depth)
    {
        calibration = ColorCalibration{};
        calibration.depthBits = depth;
        calibration.spatialDither = false;
        assert(corrector.configure(calibration));
        const unsigned maximum = (1u << depth) - 1u;
        for (unsigned code = 0; code <= maximum; ++code)
        {
            const std::uint8_t output = corrector.quantize(static_cast<std::uint16_t>(code << 8), 128);
            assert(output == code);
            for (std::uint8_t plane = 0; plane < depth; ++plane)
                assert(((output & (1u << plane)) != 0) == ((code & (1u << plane)) != 0));
        }
    }
    // At 8 bits a 200% gain passes 16 bits: it must clamp to white, not wrap to dark.
    calibration = ColorCalibration{};
    calibration.depthBits = 8;
    calibration.redGainPercent = 200;
    calibration.spatialDither = false;
    assert(corrector.configure(calibration));
    assert(corrector.intensityQ8(255, 200) == 0xffff);
    assert(corrector.convert({255, 255, 255}, 0, 0).red == 255);
    calibration.redGainPercent = 100;

    calibration.depthBits = 7;
    calibration.spatialDither = true;
    assert(corrector.configure(calibration));
    const Rgb888 ditherA = corrector.convert({128, 128, 128}, 0, 0);
    const Rgb888 ditherB = corrector.convert({128, 128, 128}, 1, 0);
    assert(ditherA.red == ditherA.green && ditherA.green == ditherA.blue && ditherA.red == 28);
    assert(ditherB.red == ditherB.green && ditherB.green == ditherB.blue && ditherB.red == 27);
    assert(corrector.convert({128, 128, 128}, 0, 0).red == ditherA.red);

    assert(applyBrightnessCaps(200, 255, 200, 255, 100) == 200);
    assert(applyBrightnessCaps(200, 255, 200, 255, 50) == 100);
    assert(applyBrightnessCaps(200, 255, 200, 255, 25) == 50);
    assert(applyBrightnessCaps(200, 255, 200, 255, 10) == 20);
    assert(applyBrightnessCaps(80, 255, 200, 255, 100) == 80);
    assert(applyBrightnessCaps(200, 100, 80, 60, 50) == 30);

    const ScreenDescriptor *catalog = screenCatalog();
    const Settings defaults = makeDefaultSettings();
    const char *names[kScreenCount] = {
        "clock_sunrise", "clock_day", "clock_sunset", "clock_night", "market", "portfolio",
        "gold_fx", "crypto", "cricket", "football", "f1", "creator", "focus", "event",
        "music", "flight", "world_clock", "price_alert", "routine", "next_race", "calendar",
        "sensor", "weather", "quake", "disaster_alert", "message", "graphics"};
    for (std::size_t index = 0; index < kScreenCount; ++index)
    {
        assert(static_cast<std::size_t>(catalog[index].id) == index);
        assert(std::strcmp(catalog[index].name, names[index]) == 0);
        assert(defaults.screens[index].id == catalog[index].id);
        assert(defaults.order[index] == catalog[index].id);
        assert(defaults.screens[index].dwellSeconds == catalog[index].dwellSeconds);
        assert(defaults.screens[index].brightnessCap == 200);
        assert(catalog[index].fieldCount == 1 && catalog[index].fields != nullptr);
        assert(catalog[index].factory != nullptr);
        assert(catalog[index].fields[0].name != nullptr);
        if (catalog[index].fields[0].type == ScreenFieldType::Text)
        {
            if (catalog[index].id == ScreenId::Message)
                assert(catalog[index].fields[0].maximumTextBytes <= sizeof(defaults.message) - 1);
            else
                assert(catalog[index].fields[0].maximumTextBytes <=
                       sizeof(defaults.screens[index].fields[0].value.text) - 1);
        }
        assert(defaults.screens[index].fields[0].valid);
        assert(defaults.screens[index].fields[0].fieldId == catalog[index].fields[0].id);
        assert(defaults.screens[index].fields[0].type != FieldValueType::Empty);
    }
    assert(defaults.brightness == 200 && defaults.calibration.gammaAdjustment == 1.0f);
    for (std::size_t index : {0u, 1u, 2u, 3u, 12u, 20u, 21u, 26u})
        assert(defaults.screens[index].enabled);
    assert(defaults.screens[22].dwellSeconds == 5 && defaults.screens[23].dwellSeconds == 5 &&
           defaults.screens[26].dwellSeconds == 5);
    ScreenId id{};
    assert(parseScreenId("flight", id) && id == ScreenId::Flight);
    assert(!parseScreenId("invalid", id));

    Simulator calibrated;
    calibration = ColorCalibration{};
    calibration.depthBits = 7;
    calibration.spatialDither = false;
    assert(calibrated.setColorCalibration(calibration));
    calibrated.pixelRgb(2, 3, {128, 128, 128});
    calibrated.present();
    assert(calibrated.displayedDriverCode(2, 3).red == 27);

    auto renderGlyph = [](char symbol) {
        Simulator glyph;
        clear(glyph);
        const char text[] = {symbol, '\0'};
        drawText(glyph, 0, 0, text, color::white);
        glyph.present();
        return glyph;
    };
    const Simulator letterM = renderGlyph('M');
    const Simulator letterN = renderGlyph('N');
    const Simulator letterH = renderGlyph('H');
    const Simulator letterW = renderGlyph('W');
    const Simulator letterm = renderGlyph('m');
    assert(letterM.displayedRgb(3, 1).red != letterN.displayedRgb(3, 1).red);
    assert(letterH.displayedRgb(1, 3).red != letterW.displayedRgb(1, 3).red);
    assert(letterM.displayedRgb(0, 0).red != letterm.displayedRgb(0, 0).red);

    Simulator clockDigits;
    clear(clockDigits);
    drawClockTime(clockDigits, 0, 1, 12, 34, {255, 255, 255});
    clockDigits.present();
    for (int y = 1; y < 15; ++y)
        assert(clockDigits.displayedRgb(10, y).red == 0 && clockDigits.displayedRgb(11, y).red == 0);

    Simulator clipped;
    clear(clipped);
    fillRect(clipped, -3, -2, 5, 4, {255, 0, 0});
    drawText(clipped, 63, 30, "N", {255, 255, 255}, 2);
    clipped.present();
    assert(clipped.displayedRgb(0, 0).red == 255);
    assert(clipped.outOfBounds() == 0);
}

static void checkHardware() {
    radar::HardwareProfile profile;
    assert(!profile.identificationComplete());
    assert(profile.freeDmaBytes == 0 && profile.peakCurrentMa == 0);
    profile.boardModel = "mock-board";
    profile.driverIc = "mock-driver";
    profile.panelInterface = "mock-interface";
    assert(!profile.identificationComplete());
    profile.scanDenominator = 2;
    assert(profile.identificationComplete());
    profile.driverIc = "";
    assert(!profile.identificationComplete());
}

static void checkScheduler() {
    Simulator display;
    NoticeWidget a("ONE", "FIRST", "TEST");
    NoticeWidget b("TWO", "SECOND", "TEST");
    Screen screens[] = {{&a, 100, true}, {nullptr, 100, true}, {&b, 100, true}};
    Scheduler scheduler(display, screens, 3);
    const std::uint32_t start = 0xffffffd0u;
    scheduler.tick(start);
    assert(scheduler.activeIndex() == 0 && display.presentations() == 1);
    scheduler.tick(start + 99);
    assert(display.presentations() == 1);
    scheduler.tick(start + 100);
    assert(scheduler.activeIndex() == 2 && display.presentations() == 2);
    scheduler.previous(start + 100);
    assert(scheduler.activeIndex() == 0);
    scheduler.next(start + 100);
    assert(scheduler.activeIndex() == 2);
    screens[0].enabled = screens[2].enabled = false;
    scheduler.tick(start + 101);
    assert(scheduler.activeIndex() == 3 && display.presentations() == 3);
    scheduler.tick(start + 102);
    assert(display.presentations() == 3);
    screens[0].enabled = true;
    scheduler.tick(start + 103);
    assert(scheduler.activeIndex() == 0 && display.presentations() == 4);
    scheduler.tick(start + 104);
    assert(display.presentations() == 4);
    scheduler.pauseRotation(true, start + 104);
    assert(!scheduler.show(1, start + 104) && !scheduler.show(3, start + 104));
    screens[2].enabled = true;
    assert(scheduler.show(2, start + 105));
    scheduler.tick(start + 400);
    assert(scheduler.activeIndex() == 2);
    scheduler.pauseRotation(false, start + 400);
    scheduler.tick(start + 500);
    assert(scheduler.activeIndex() == 0);
    assert(display.outOfBounds() == 0);
}

static void checkLocalScreenState() {
    // Focus time keeps wrap-safe remaining seconds and pauses before a reboot.
    FocusTimerState focus;
    focus.configured = true;
    focus.remainingSeconds = 1500;
    const std::uint32_t start = 0xffffff00u;
    startFocusTimer(focus, start);
    updateFocusTimer(focus, start + 3500u);
    assert(focus.running && focus.remainingSeconds == 1497);
    pauseFocusTimerForReboot(focus, start + 5500u);
    assert(!focus.running && focus.remainingSeconds == 1495);
    startFocusTimer(focus, start + 9000u);
    updateFocusTimer(focus, start + 15000u);
    assert(focus.remainingSeconds == 1489);

    // A clock rollback cannot clear today's completed routine; a later date can.
    LocalTime local;
    local.valid = true;
    local.year = 2026;
    local.month = 12;
    local.day = 31;
    local.weekday = 4;
    const std::uint32_t today = routineDayKey(local);
    assert(today == 20261231u);
    RoutineBoard routine;
    routine.observedDayKey = 20261230u;
    routine.completed[0] = true;
    assert(advanceRoutineDay(routine, today));
    assert(!routine.completed[0] && routine.observedDayKey == today);
    routine.completed[0] = true;
    assert(!advanceRoutineDay(routine, 20261229u));
    assert(routine.completed[0] && routine.observedDayKey == today);
    assert(!advanceRoutineDay(routine, 0));

    // Fixed offsets and US-style DST boundaries convert UTC without libc timezone state.
    TimeZoneRule zone;
    zone.standardOffsetMinutes = 330;
    LocalTime converted;
    assert(utcToLocal(1767225600LL, zone, converted)); // 2026-01-01 00:00 UTC.
    assert(converted.year == 2026 && converted.month == 1 && converted.day == 1 &&
           converted.hour == 5 && converted.minute == 30 && converted.weekday == 4);
    zone.standardOffsetMinutes = -300;
    zone.daylight.enabled = true;
    zone.daylight.startMonth = 3;
    zone.daylight.startWeek = 2;
    zone.daylight.startWeekday = 0;
    zone.daylight.startHour = 2;
    zone.daylight.endMonth = 11;
    zone.daylight.endWeek = 1;
    zone.daylight.endWeekday = 0;
    zone.daylight.endHour = 2;
    zone.daylight.adjustmentMinutes = 60;
    assert(utcToLocal(1772953140LL, zone, converted) && converted.hour == 1 && converted.minute == 59);
    assert(utcToLocal(1772953200LL, zone, converted) && converted.hour == 3 && converted.minute == 0);
    assert(utcToLocal(1793512740LL, zone, converted) && converted.hour == 1 && converted.minute == 59);
    assert(utcToLocal(1793512800LL, zone, converted) && converted.hour == 1 && converted.minute == 0);
    zone.standardOffsetMinutes = 900;
    assert(!utcToLocal(1767225600LL, zone, converted));
    zone.standardOffsetMinutes = 0;
    assert(utcToLocal(-3600LL, zone, converted));
    assert(converted.year == 1969 && converted.month == 12 && converted.day == 31 &&
           converted.hour == 23 && converted.weekday == 3);
}

static bool sameFrame(const Simulator &a, const Simulator &b) {
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x)
            if (a.displayedRgb(x, y).red != b.displayedRgb(x, y).red ||
                a.displayedRgb(x, y).green != b.displayedRgb(x, y).green ||
                a.displayedRgb(x, y).blue != b.displayedRgb(x, y).blue) return false;
    return true;
}

static void checkScreenContentStates() {
    ScreenViewData state;
    ScreenSettings weatherSettings;
    weatherSettings.id = ScreenId::Weather;
    Widget *weather = screenCatalog()[static_cast<std::size_t>(ScreenId::Weather)].factory(weatherSettings);
    Simulator noData;
    state.weatherConfigured = true;
    setCatalogViewData(state);
    clear(noData);
    weather->render(noData, 0);
    noData.present();
    Simulator offline;
    state.weatherOffline = true;
    setCatalogViewData(state);
    clear(offline);
    weather->render(offline, 0);
    offline.present();
    assert(!sameFrame(noData, offline)); // "NO DATA" and "OFFLINE" render distinct states.

    // A valid numeric zero renders a value, unlike a missing sensor sample.
    ScreenSettings sensorSettings;
    sensorSettings.id = ScreenId::Sensor;
    Widget *sensor = screenCatalog()[static_cast<std::size_t>(ScreenId::Sensor)].factory(sensorSettings);
    Simulator zero;
    state = ScreenViewData{};
    state.sensorValid = true;
    state.temperatureC = 0.0f;
    state.humidityPercent = 0.0f;
    setCatalogViewData(state);
    clear(zero);
    sensor->render(zero, 0);
    zero.present();
    Simulator missing;
    state.sensorValid = false;
    setCatalogViewData(state);
    clear(missing);
    sensor->render(missing, 0);
    missing.present();
    assert(!sameFrame(zero, missing));

    // Stale alert snapshots suppress the active-alert body state.
    ScreenSettings alertSettings;
    alertSettings.id = ScreenId::DisasterAlert;
    Widget *alert = screenCatalog()[static_cast<std::size_t>(ScreenId::DisasterAlert)].factory(alertSettings);
    Simulator stale;
    state = ScreenViewData{};
    state.alertValid = state.alertConfigured = state.alertActive = state.alertStale = true;
    std::snprintf(state.alertTitle, sizeof(state.alertTitle), "%s", "TEST ALERT");
    setCatalogViewData(state);
    clear(stale);
    alert->render(stale, 0);
    stale.present();
    Simulator active;
    state.alertStale = false;
    setCatalogViewData(state);
    clear(active);
    alert->render(active, 0);
    active.present();
    assert(!sameFrame(stale, active));

    // Local event countdown changes with UTC time and clamps at due-now.
    ScreenSettings eventSettings;
    eventSettings.id = ScreenId::Event;
    Widget *event = screenCatalog()[static_cast<std::size_t>(ScreenId::Event)].factory(eventSettings);
    Simulator eventFuture;
    state = ScreenViewData{};
    state.eventConfigured = true;
    std::snprintf(state.eventLabel, sizeof(state.eventLabel), "%s", "TEST DAY");
    state.utcEpoch = 1793512800LL;
    state.eventTargetUtc = state.utcEpoch + 2 * 86400;
    setCatalogViewData(state);
    clear(eventFuture);
    event->render(eventFuture, 0);
    eventFuture.present();
    Simulator eventDue;
    state.utcEpoch = state.eventTargetUtc + 3600;
    setCatalogViewData(state);
    clear(eventDue);
    event->render(eventDue, 0);
    eventDue.present();
    assert(!sameFrame(eventFuture, eventDue));

    // Routine task labels and completion state are both visible local state.
    ScreenSettings routineSettings;
    routineSettings.id = ScreenId::Routine;
    Widget *routineWidget = screenCatalog()[static_cast<std::size_t>(ScreenId::Routine)].factory(routineSettings);
    Simulator routineOpen;
    state = ScreenViewData{};
    state.routineConfigured = true;
    std::snprintf(state.routineLabel, sizeof(state.routineLabel), "%s", "TAKE WALK");
    setCatalogViewData(state);
    clear(routineOpen);
    routineWidget->render(routineOpen, 0);
    routineOpen.present();
    Simulator routineComplete;
    state.routineComplete = true;
    setCatalogViewData(state);
    clear(routineComplete);
    routineWidget->render(routineComplete, 0);
    routineComplete.present();
    assert(!sameFrame(routineOpen, routineComplete));

    // Focus pause and completion render different explicit states.
    ScreenSettings focusSettings;
    focusSettings.id = ScreenId::Focus;
    Widget *focusWidget = screenCatalog()[static_cast<std::size_t>(ScreenId::Focus)].factory(focusSettings);
    Simulator focusPaused;
    state = ScreenViewData{};
    state.focusConfigured = true;
    state.focusRemainingSeconds = 1500;
    setCatalogViewData(state);
    clear(focusPaused);
    focusWidget->render(focusPaused, 0);
    focusPaused.present();
    Simulator focusDone;
    state.focusRemainingSeconds = 0;
    setCatalogViewData(state);
    clear(focusDone);
    focusWidget->render(focusDone, 0);
    focusDone.present();
    assert(!sameFrame(focusPaused, focusDone));

    // Header/body layouts retain a dark LED row between separated regions.
    ScreenViewData fixture;
    fixture.localTime.valid = true;
    fixture.localTime.year = 2026;
    fixture.localTime.month = 12;
    fixture.localTime.day = 20;
    fixture.localTime.weekday = 0;
    setCatalogViewData(fixture);
    Simulator spacing;
    for (std::size_t i = 0; i < kScreenCount; ++i) {
        Widget *widget = screenCatalog()[i].factory(makeDefaultSettings().screens[i]);
        clear(spacing);
        widget->render(spacing, 0);
        spacing.present();
        // Clocks and room readings start higher than standard headers.
        const int gap = i < 4 || screenCatalog()[i].id == ScreenId::Sensor ? 6 : 10;
        for (int x = 0; x < 64; ++x) {
            const Rgb888 c = spacing.displayedRgb(x, gap);
            assert(!c.red && !c.green && !c.blue);
        }
    }
}

static void checkCatalogScreens() {
    // Fixed local fixture drives all scenes without network credentials.
    ScreenViewData fixture;
    fixture.localTime.valid = true;
    fixture.localTime.hour = 9;
    fixture.localTime.minute = 42;
    fixture.localTime.second = 15;
    fixture.localTime.weekday = 3;
    fixture.localTime.day = 20;
    fixture.localTime.month = 12;
    fixture.localTime.year = 2026;
    fixture.sensorValid = true;
    fixture.temperatureC = 21.5f;
    fixture.humidityPercent = 48.0f;
    fixture.weatherValid = true;
    fixture.weatherC = 18.0f;
    fixture.quakeValid = true;
    fixture.quakeFound = true;
    fixture.quakeMagnitude = 4.2f;
    fixture.alertValid = true;
    fixture.alertActive = true;
    std::snprintf(fixture.alertTitle, sizeof(fixture.alertTitle), "%s", "TEST ALERT");
    std::snprintf(fixture.message, sizeof(fixture.message), "%s", "LOCAL TEST");

    setCatalogViewData(fixture);
    Settings all = makeDefaultSettings();
    Widget *byId[kScreenCount]{};
    for (std::size_t i = 0; i < kScreenCount; ++i) {
        const ScreenDescriptor &descriptor = screenCatalog()[i];
        assert(descriptor.factory != nullptr);
        byId[i] = descriptor.factory(all.screens[i]);
        assert(byId[i] != nullptr && byId[i] == descriptor.factory(all.screens[i]));
        all.screens[i].enabled = true;
        all.screens[i].dwellSeconds = 1;
    }
    Screen schedule[kScreenCount]{};
    assert(buildScreenSchedule(all, byId, schedule, kScreenCount));
    for (std::size_t i = 0; i < kScreenCount; ++i) {
        assert(schedule[i].widget == byId[i]);
        assert(schedule[i].durationMs == 1000 && schedule[i].enabled);
    }

    // Render all 27 stable IDs through the same scheduler used by the device.
    Simulator display;
    Scheduler scheduler(display, schedule, kScreenCount);
    for (std::size_t i = 0; i < kScreenCount; ++i) {
        scheduler.tick(static_cast<std::uint32_t>(i * 1000));
        assert(scheduler.activeIndex() == i);
    }
    assert(display.presentations() == kScreenCount && display.outOfBounds() == 0);

    // Also draw missing-device, offline, and invalid-clock states for each ID.
    fixture.localTime.valid = false;
    fixture.sensorValid = false;
    fixture.weatherValid = false;
    fixture.weatherConfigured = true;
    fixture.weatherOffline = true;
    fixture.quakeValid = false;
    fixture.quakeConfigured = true;
    fixture.quakeOffline = true;
    fixture.alertValid = false;
    fixture.alertConfigured = true;
    fixture.alertOffline = true;
    setCatalogViewData(fixture);
    for (std::size_t i = 0; i < kScreenCount; ++i) {
        clear(display);
        byId[i]->render(display, 1000);
        display.present();
    }
    assert(display.outOfBounds() == 0);

    // Reordering moves pointers; it does not change each persistent identity.
    Settings reordered = all;
    reordered.order[0] = ScreenId::Graphics;
    reordered.order[26] = ScreenId::ClockSunrise;
    assert(buildScreenSchedule(reordered, byId, schedule, kScreenCount));
    assert(schedule[0].widget == byId[static_cast<std::size_t>(ScreenId::Graphics)]);
    assert(schedule[26].widget == byId[static_cast<std::size_t>(ScreenId::ClockSunrise)]);
    reordered.screens[static_cast<std::size_t>(ScreenId::Graphics)].dwellSeconds = 0;
    reordered.screens[static_cast<std::size_t>(ScreenId::ClockSunrise)].dwellSeconds = 301;
    assert(buildScreenSchedule(reordered, byId, schedule, kScreenCount));
    assert(schedule[0].durationMs == 1000 && schedule[26].durationMs == 300000);
    reordered.order[1] = reordered.order[0];
    assert(!buildScreenSchedule(reordered, byId, schedule, kScreenCount));

    // An all-disabled catalog presents one clean blank frame, then remains idle.
    Settings disabled = makeDefaultSettings();
    for (auto &screen : disabled.screens) screen.enabled = false;
    assert(buildScreenSchedule(disabled, byId, schedule, kScreenCount));
    Simulator blank;
    Scheduler blankScheduler(blank, schedule, kScreenCount);
    blankScheduler.tick(0);
    blankScheduler.tick(1);
    assert(blankScheduler.activeIndex() == kScreenCount && blank.presentations() == 1);
}

static bool writePreview(Simulator& display, const std::string& prefix, const char* name) {
    std::ofstream out(prefix + name + ".bmp", std::ios::binary);
    return display.writeBmp(out);
}

static bool checkVisuals(const char *prefix) {
    ScreenViewData data;
    Simulator frame, other;
    auto draw = [&](Simulator &display, CatalogWidget &widget, std::uint32_t ms) {
        clear(display);
        const auto interval = widget.render(display, ms);
        display.present();
        assert(interval > 0 && display.outOfBounds() == 0);
    };
    assert(utcToLocal(1798761599, TimeZoneRule{}, data.localTime));
    assert(data.localTime.hour == 23 && data.localTime.minute == 59);
    for (unsigned i = 0; i < 4; ++i) {
        CatalogWidget clock(static_cast<ScreenId>(i), data);
        for (unsigned theme = 0; theme < kThemeCount; ++theme) {
            assert(parseTheme(themeNames[theme], data.theme) && data.theme == theme);
            for (unsigned weather = 0; weather < 3; ++weather) {
                data.clockWeather = weather;
                draw(frame, clock, 4700);
                for (int x = 0; x < 64; ++x)
                    for (int y : {6, 7, 20}) assert(frame.displayed(x, y) == 0);
                if (!weather && !theme) other = frame;
                else assert(!sameFrame(frame, other));
            }
        }
    }
    assert(!parseTheme("unknown", data.theme) && data.theme == kThemeCount - 1);
    assert(weatherEffect(63) == 1 && weatherEffect(82) == 1 && weatherEffect(95) == 2);
    assert(weatherEffect(-1) == 0 && weatherEffect(71) == 0);

    // Midnight and a millis wrap can occur during the same rolling transition.
    ClockRoll roll;
    drawClockScene(frame, data.localTime, ScreenId::ClockNight, 0xffffff00u, 0, roll);
    assert(!roll.rolling);
    assert(utcToLocal(1798761600, TimeZoneRule{}, data.localTime));
    drawClockScene(frame, data.localTime, ScreenId::ClockNight, 0xffffffc0u, 0, roll);
    assert(roll.rolling);
    drawClockScene(frame, data.localTime, ScreenId::ClockNight, 190, 0, roll);
    assert(!roll.rolling);
    data.localTime.minute = 42;
    drawClockScene(frame, data.localTime, ScreenId::ClockNight, 300, 0, roll);
    assert(!roll.rolling);

    data.theme = data.clockWeather = 0;
    data.temperatureC = 23.5f;
    data.humidityPercent = 48;
    data.pressureHpa = 1013;
    for (int i = 0; i < 20; ++i)
        data.history.sample(true, 20 + i / 4.0f, true, 1010 + i % 6, i * 10000u);
    assert(data.history.pressureCount == 16 && data.history.minimumTemperatureC == 20);
    assert(data.history.maximumPressureHpa == 1015);
    CatalogWidget room(ScreenId::Sensor, data);
    draw(frame, room, 500);
    data.pressureValid = true;
    draw(other, room, 500);
    assert(!sameFrame(frame, other));
    data.sensorValid = true;
    draw(frame, room, 500);
    assert(!sameFrame(frame, other));
    draw(other, room, 7500);
    assert(!sameFrame(frame, other));

    data.focusConfigured = data.focusRunning = true;
    data.focusDurationSeconds = 1500;
    data.focusRemainingSeconds = 730;
    data.alertActive = data.alertValid = true;
    std::strcpy(data.alertTitle, "TEST ALERT");
    data.utcTime = data.localTime;
    data.routineConfigured = true;
    data.routineCount = 3;
    data.routineDone = 1;
    std::strcpy(data.routineLabel, "READ 20 MIN");
    std::strcpy(data.message, "OPENRADAR SCROLLING TEST");
    for (const auto id : {ScreenId::Market, ScreenId::Portfolio, ScreenId::GoldFx, ScreenId::Crypto,
                           ScreenId::Cricket, ScreenId::Football, ScreenId::F1, ScreenId::Creator,
                           ScreenId::Music, ScreenId::Flight, ScreenId::PriceAlert, ScreenId::NextRace}) {
        CatalogWidget widget(id, data);
        for (auto ms : {0u, 160u, 1799999u, 1800000u, 0xffffffffu}) draw(frame, widget, ms);
    }
    for (unsigned i = 0; i < kScreenCount; ++i) {
        const auto id = static_cast<ScreenId>(i);
        CatalogWidget widget(id, data);
        widget.enter(0xffffff80u);
        for (unsigned ms = 0; ms <= 300; ms += 20) draw(frame, widget, 0xffffff80u + ms);
        draw(frame, widget, 2300);
        if (prefix && !writePreview(frame, prefix, screenIdName(id))) return false;
    }
    return true;
}

int main(int argc, char** argv) {
    checkHardware();
    checkPhase1Foundation();
    checkCatalogScreens();
    assert(isNight(23, 22, 6) && isNight(5, 22, 6));
    assert(!isNight(6, 22, 6) && !isNight(12, 22, 6));
    assert(isNight(11, 10, 12) && !isNight(12, 10, 12));
    assert(!isNight(12, 12, 12));
    assert(isFresh(true, 7, 0xfffffff0u, 25));
    assert(!isFresh(true, 9, 0xfffffff0u, 25));
    assert(!isFresh(false, 7, 0xfffffff0u, 25));
    checkScheduler();
    checkLocalScreenState();
    checkScreenContentStates();
    if (!checkVisuals(argc == 2 ? argv[1] : nullptr)) return 1;
    Simulator display;
    LocalTime time;
    time.valid = true;
    time.year = 2026;
    time.month = 12;
    time.day = 20;
    time.hour = 18;
    time.minute = 42;
    time.second = 23;
    ClockWidget clock(time);
    CalendarWidget calendar(time);
    NoticeWidget sensor("ROOM SENSOR", "NO DATA", "CHECK SENSOR");
    Screen screens[] = {{&clock, 10000, true}, {&calendar, 10000, true},
                        {&sensor, 10000, true}};
    Scheduler scheduler(display, screens, 3);
    scheduler.tick(0);
    assert(display.width() == 64 && display.height() == 32);
    assert(display.displayed(25, 28) == color::mint);
    assert(display.displayed(26, 28) == color::dim);
    const bool exportPreviews = argc == 2;
    const std::string prefix = exportPreviews ? argv[1] : "";
    if (exportPreviews && !writePreview(display, prefix, "clock")) return 1;
    scheduler.tick(10000);
    assert(scheduler.activeIndex() == 1);
    if (exportPreviews && !writePreview(display, prefix, "calendar")) return 1;
    scheduler.tick(20000);
    assert(scheduler.activeIndex() == 2);
    if (exportPreviews && !writePreview(display, prefix, "sensor-unavailable")) return 1;
    time.valid = false;
    scheduler.tick(30000);
    assert(scheduler.activeIndex() == 0 && display.displayed(2, 28) == color::black);
    if (exportPreviews && !writePreview(display, prefix, "unsynced")) return 1;
    if (exportPreviews) {
        clear(display);
        centerText(display, 4, "ABCDEFGHIJKLM", color::white);
        centerText(display, 14, "NOPQRSTUVWXYZ", color::white);
        centerText(display, 24, "0123456789", color::mint);
        display.present();
        if (!writePreview(display, prefix, "alphabet")) return 1;
    }
    fillRect(display, -5, -5, 12, 12, color::blue);
    drawText(display, 60, 30, "CLIP", color::white, 2);
    assert(display.outOfBounds() == 0);
    std::cout << "OpenRadar native checks passed (64x32).\n";
    return 0;
}
