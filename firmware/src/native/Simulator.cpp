#include "Simulator.h"
#include <ostream>

namespace radar {
namespace {
void uintLE(std::ostream& out, std::uint32_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out.put(static_cast<char>((value >> (8 * i)) & 0xff));
    }
}
}

void Simulator::pixel(int x, int y, std::uint16_t rgb) {
    pixelRgb(x, y, fromRgb565(rgb));
}

void Simulator::pixelRgb(int x, int y, Rgb888 rgb) {
    if (x < 0 || y < 0 || x >= width() || y >= height()) {
        ++outOfBounds_;
        return;
    }
    buffer_[y * width() + x] = rgb;
}

void Simulator::present() {
    shown_ = buffer_;
    for (int y = 0; y < height(); ++y)
        for (int x = 0; x < width(); ++x)
            output_[y * width() + x] = corrector_.convert(
                shown_[y * width() + x], static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y));
    ++presentations_;
}

bool Simulator::writeBmp(std::ostream& out) const {
    // Scale the actual pixels by eight for a readable, nearest-neighbour BMP.
    constexpr int scale = 8;
    const unsigned w = width() * scale, h = height() * scale;
    const unsigned stride = (w * 3 + 3) & ~3u;
    out.write("BM", 2);
    uintLE(out, 54 + stride * h, 4);
    uintLE(out, 0, 4);
    uintLE(out, 54, 4);
    uintLE(out, 40, 4);
    uintLE(out, w, 4);
    uintLE(out, h, 4);
    uintLE(out, 1, 2);
    uintLE(out, 24, 2);
    uintLE(out, 0, 4);
    uintLE(out, stride * h, 4);
    for (int i = 0; i < 4; ++i) uintLE(out, 0, 4);
    for (unsigned y = h; y > 0; --y) {
        for (unsigned x = 0; x < w; ++x) {
            const auto code = output_[((y - 1) / scale) * width() + x / scale];
            const auto maxCode = static_cast<unsigned>((1u << corrector_.settings().depthBits) - 1u);
            out.put(static_cast<char>(code.blue * 255u / maxCode * brightness_ / 255u));
            out.put(static_cast<char>(code.green * 255u / maxCode * brightness_ / 255u));
            out.put(static_cast<char>(code.red * 255u / maxCode * brightness_ / 255u));
        }
        for (unsigned x = w * 3; x < stride; ++x) out.put(0);
    }
    return bool(out);
}
}
