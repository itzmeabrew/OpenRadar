#pragma once
#include <cstdint>

namespace radar {

struct Canvas {
    virtual ~Canvas() = default;
    virtual std::uint16_t width() const = 0;
    virtual std::uint16_t height() const = 0;
    virtual void pixel(int x, int y, std::uint16_t rgb565) = 0;
};

struct Display : Canvas {
    virtual void setBrightness(std::uint8_t level) = 0;
    virtual void present() = 0;
};

} // namespace radar
