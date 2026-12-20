#pragma once
#include "Display.h"

namespace radar {

struct Widget {
    virtual ~Widget() = default;
    // Draw from cached state only. Return milliseconds until the next redraw.
    virtual std::uint32_t render(Canvas& canvas, std::uint32_t nowMs) = 0;
};

} // namespace radar
