#pragma once
#include "Display.h"

namespace radar
{
    // Base interface owned by OpenRadar. Each screen widget implements render().
    struct Widget
    {
        virtual ~Widget() = default;
        // The scheduler calls this once per visit, before the first frame.
        virtual void enter(std::uint32_t) {}
        // Canvas & passes the existing canvas by reference, without copying it.
        // virtual lets the scheduler call the specific widget's implementation.
        // Draw from cached state only. Return milliseconds until the next redraw.
        virtual std::uint32_t render(Canvas &canvas, std::uint32_t nowMs) = 0;
    };

} // namespace radar
