#pragma once
#include "radar/Display.h"
#include "radar/Hardware.h"
#include <array>
#include <iosfwd>

namespace radar {
class Simulator final : public Display {
public:
    std::uint16_t width() const override { return targetPanel.widthPixels; }
    std::uint16_t height() const override { return targetPanel.heightPixels; }
    void pixel(int x, int y, std::uint16_t rgb) override;
    void pixelRgb(int x, int y, Rgb888 rgb) override;
    void clearPixels() override { buffer_.fill(Rgb888{}); }
    void setBrightness(std::uint8_t level) override { brightness_ = level; }
    bool setColorCalibration(const ColorCalibration &settings) override { return corrector_.configure(settings); }
    void present() override;
    bool writeBmp(std::ostream& output) const;
    std::size_t presentations() const { return presentations_; }
    std::size_t outOfBounds() const { return outOfBounds_; }
    std::uint16_t displayed(int x, int y) const { return toRgb565(shown_[y * width() + x]); }
    Rgb888 displayedRgb(int x, int y) const { return shown_[y * width() + x]; }
    Rgb888 displayedDriverCode(int x, int y) const { return output_[y * width() + x]; }

private:
    using Pixels = std::array<Rgb888, targetPanel.widthPixels * targetPanel.heightPixels>;
    Pixels buffer_{};
    Pixels shown_{};
    Pixels output_{};
    ColorCorrector corrector_{};
    std::size_t presentations_ = 0;
    std::size_t outOfBounds_ = 0;
    std::uint8_t brightness_ = 255;
};
}
