#pragma once
#include <cstdint>

namespace radar {
    // Return whether local hour falls inside a night window, including windows
    // crossing midnight.
    constexpr bool isNight(unsigned hour, unsigned start, unsigned end) {
        // For a daytime-ending range, both bounds are on the same day.
        // // For an overnight range, night is after the start or before the end.
        return start < end ? hour >= start && hour < end : start > end && (hour >= start || hour < end);
    }

    // Check freshness with unsigned subtraction, which remains safe when millis()
    // wraps around.
    constexpr bool isFresh(bool valid, uint32_t now, uint32_t received,uint32_t maxAge) {
        // Reject missing values, then compare elapsed time with the allowed age.
        return valid && now - received < maxAge;
    }
} // namespace radar
