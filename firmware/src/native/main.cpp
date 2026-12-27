#include "radar/Hardware.h"
#include "radar/BasicWidgets.h"
#include "radar/DashboardPolicy.h"
#include "radar/Graphics.h"
#include "radar/Scheduler.h"
#include "Simulator.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <string>

using namespace radar;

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
    assert(display.outOfBounds() == 0);
}

static bool writePreview(Simulator& display, const std::string& prefix, const char* name) {
    std::ofstream out(prefix + name + ".bmp", std::ios::binary);
    return display.writeBmp(out);
}

int main(int argc, char** argv) {
    checkHardware();
    assert(isNight(23, 22, 6) && isNight(5, 22, 6));
    assert(!isNight(6, 22, 6) && !isNight(12, 22, 6));
    assert(isNight(11, 10, 12) && !isNight(12, 10, 12));
    assert(!isNight(12, 12, 12));
    assert(isFresh(true, 7, 0xfffffff0u, 25));
    assert(!isFresh(true, 9, 0xfffffff0u, 25));
    assert(!isFresh(false, 7, 0xfffffff0u, 25));
    checkScheduler();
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
