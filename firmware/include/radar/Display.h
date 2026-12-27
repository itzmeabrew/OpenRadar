#pragma once
#include <cstdint>

namespace radar
{
    // OpenRadar drawing interfaces. The device firmware connects these to
    // the external HUB75 driver library.
    struct Canvas
    {
        // A virtual destructor allows safe deletion through a Canvas pointer.
        virtual ~Canvas() = default;
        // '= 0' declares pure virtual methods. A concrete subclass implements them.
        virtual std::uint16_t width() const = 0;
        virtual std::uint16_t height() const = 0;
        virtual void pixel(int x, int y, std::uint16_t rgb565) = 0;
    };

    // Display inherits the Canvas interface and adds display-specific methods.
    struct Display : Canvas
    {
        virtual void setBrightness(std::uint8_t level) = 0;
        virtual void present() = 0;
    };

} // namespace radar
