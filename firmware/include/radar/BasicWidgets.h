#pragma once
#include "Widget.h"

namespace radar {

// Updated by a time service; widgets only read the cached local time.
struct LocalTime {
    bool valid = false;
    std::uint8_t hour = 0;
    std::uint8_t minute = 0;
    std::uint8_t second = 0;
    std::uint8_t weekday = 0; // Sunday = 0
    std::uint8_t day = 0;
    std::uint8_t month = 0; // January = 1
    std::uint16_t year = 0;
};

class ClockWidget final : public Widget {
public:
    explicit ClockWidget(const LocalTime& time) : time_(time) {}
    std::uint32_t render(Canvas&, std::uint32_t) override;
private:
    const LocalTime& time_;
};

class CalendarWidget final : public Widget {
public:
    explicit CalendarWidget(const LocalTime& time) : time_(time) {}
    std::uint32_t render(Canvas&, std::uint32_t) override;
private:
    const LocalTime& time_;
};

class NoticeWidget final : public Widget {
public:
    NoticeWidget(const char* title, const char* value, const char* detail)
        : title_(title), value_(value), detail_(detail) {}
    std::uint32_t render(Canvas&, std::uint32_t) override;
private:
    const char* title_;
    const char* value_;
    const char* detail_;
};

} // namespace radar
