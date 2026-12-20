#include "radar/BasicWidgets.h"
#include "radar/Graphics.h"
#include <cstdio>

namespace radar {
namespace {
const char* const days[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
const char* const months[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                              "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

bool validDate(const LocalTime& t) {
    if (!t.valid || t.month < 1 || t.month > 12 || t.weekday > 6 ||
        t.year < 1 || t.year > 9999 || t.hour > 23 || t.minute > 59 ||
        t.second > 59) return false;
    const unsigned daysPerMonth[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = t.year % 4 == 0 && (t.year % 100 != 0 || t.year % 400 == 0);
    const unsigned maxDay = daysPerMonth[t.month - 1] + (t.month == 2 && leap);
    return t.day >= 1 && t.day <= maxDay;
}

void noTime(Canvas& canvas) {
    centerText(canvas, 2, "CLOCK", color::amber);
    centerText(canvas, 11, "--:--", color::white, 3);
    centerText(canvas, 26, "WAIT FOR TIME", color::amber);
}
}

std::uint32_t ClockWidget::render(Canvas& canvas, std::uint32_t) {
    if (!validDate(time_)) {
        noTime(canvas);
        return 1000;
    }
    char date[16];
    char clock[6];
    std::snprintf(date, sizeof(date), "%s %02u %s", days[time_.weekday],
                  unsigned(time_.day), months[time_.month - 1]);
    std::snprintf(clock, sizeof(clock), "%02u:%02u",
                  unsigned(time_.hour), unsigned(time_.minute));
    centerText(canvas, 1, date, color::mint);
    centerText(canvas, 9, clock, color::white, 3);
    fillRect(canvas, 2, 28, 60, 1, color::dim);
    fillRect(canvas, 2, 28, time_.second + 1, 1, color::mint);
    return 1000;
}

std::uint32_t CalendarWidget::render(Canvas& canvas, std::uint32_t) {
    if (!validDate(time_)) {
        noTime(canvas);
        return 1000;
    }
    char day[3];
    char month[9];
    std::snprintf(day, sizeof(day), "%02u", unsigned(time_.day));
    std::snprintf(month, sizeof(month), "%s %04u", months[time_.month - 1],
                  unsigned(time_.year));
    fillRect(canvas, 2, 5, 24, 24, color::white);
    fillRect(canvas, 2, 5, 24, 6, color::amber);
    fillRect(canvas, 6, 2, 2, 5, color::white);
    fillRect(canvas, 20, 2, 2, 5, color::white);
    drawText(canvas, 7, 15, day, color::black, 2);
    drawText(canvas, 33, 4, days[time_.weekday], color::mint, 2);
    drawText(canvas, 30, 20, month, color::white);
    return 1000;
}

std::uint32_t NoticeWidget::render(Canvas& canvas, std::uint32_t) {
    centerText(canvas, 2, title_, color::amber);
    centerText(canvas, 11, value_, color::white, 2);
    centerText(canvas, 25, detail_, color::amber);
    return 1000;
}
} // namespace radar
