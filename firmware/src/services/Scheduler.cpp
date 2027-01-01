#include "radar/Scheduler.h"
#include "radar/Graphics.h"

namespace radar {

Scheduler::Scheduler(Display& display, Screen* screens, std::size_t count)
    : display_(display), screens_(screens), count_(count), active_(count) {}

bool Scheduler::select(std::size_t start, std::uint32_t nowMs) {
    for (std::size_t offset = 0; offset < count_; ++offset) {
        const auto index = (start + offset) % count_;
        const auto& screen = screens_[index];
        if (!screen.enabled || !screen.widget || !screen.durationMs) continue;
        if (index != active_) screen.widget->enter(nowMs);
        active_ = index;
        started_ = nowMs;
        needsDraw_ = true;
        blank_ = false;
        return true;
    }
    active_ = count_;
    needsDraw_ = false;
    if (!blank_) {
        clear(display_);
        display_.present();
        blank_ = true;
    }
    return false;
}

bool Scheduler::show(std::size_t index, std::uint32_t nowMs) {
    if (index >= count_ || !screens_[index].enabled || !screens_[index].widget ||
        !screens_[index].durationMs) return false;
    return select(index, nowMs);
}

void Scheduler::next(std::uint32_t nowMs) {
    select(active_ == count_ ? 0 : active_ + 1, nowMs);
}

void Scheduler::previous(std::uint32_t nowMs) {
    for (std::size_t offset = 1; offset <= count_; ++offset) {
        const std::size_t start = active_ == count_ ? 0 : active_;
        const std::size_t index = (start + count_ - offset) % count_;
        const auto& screen = screens_[index];
        if (screen.enabled && screen.widget && screen.durationMs) {
            select(index, nowMs);
            return;
        }
    }
    select(0, nowMs);
}

void Scheduler::tick(std::uint32_t nowMs) {
    if (active_ == count_) {
        if (!select(0, nowMs)) return;
    } else {
        const auto& screen = screens_[active_];
        if (!screen.enabled || !screen.widget || (!paused_ && nowMs - started_ >= screen.durationMs)) {
            if (!select(active_ + 1, nowMs)) return;
        }
    }
    if (needsDraw_ || nowMs - lastDraw_ >= redrawMs_) {
        clear(display_);
        redrawMs_ = screens_[active_].widget->render(display_, nowMs);
        if (!redrawMs_) redrawMs_ = 1;
        display_.present();
        lastDraw_ = nowMs;
        needsDraw_ = false;
    }
}

} // namespace radar
