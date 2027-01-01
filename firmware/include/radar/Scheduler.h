#pragma once
#include <cstddef>
#include "Widget.h"

namespace radar
{
    // OpenRadar-owned screen scheduling types. They control when widgets render.
    struct Screen
    {
        // A pointer holds an address; the scheduler does not own the widget.
        Widget *widget;
        std::uint32_t durationMs;
        bool enabled;
    };

    // Screen storage and widget instances must outlive the scheduler.
    class Scheduler
    {
        public:
        Scheduler(Display &display, Screen *screens, std::size_t count);
        void tick(std::uint32_t nowMs);
        void next(std::uint32_t nowMs);
        void previous(std::uint32_t nowMs);
        bool show(std::size_t index, std::uint32_t nowMs);
        void pauseRotation(bool pause, std::uint32_t nowMs) { paused_ = pause; started_ = nowMs; }
        // const means this accessor does not modify the scheduler's members.
        std::size_t activeIndex() const { return active_; }

        private:
        bool select(std::size_t start, std::uint32_t nowMs);
        Display &display_;
        Screen *screens_;
        std::size_t count_;
        std::size_t active_;
        std::uint32_t started_ = 0;
        std::uint32_t lastDraw_ = 0;
        std::uint32_t redrawMs_ = 0;
        bool needsDraw_ = false;
        bool blank_ = false;
        bool paused_ = false;
    };

} // namespace radar
