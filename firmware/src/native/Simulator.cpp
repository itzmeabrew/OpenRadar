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
    if (x < 0 || y < 0 || x >= width() || y >= height()) {
        ++outOfBounds_;
        return;
    }
    buffer_[y * width() + x] = rgb;
}

void Simulator::present() {
    shown_ = buffer_;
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
            auto pixel = shown_[((y - 1) / scale) * width() + x / scale];
            out.put(static_cast<char>((pixel & 31) * brightness_ / 31));
            out.put(static_cast<char>(((pixel >> 5) & 63) * brightness_ / 63));
            out.put(static_cast<char>(((pixel >> 11) & 31) * brightness_ / 31));
        }
        for (unsigned x = w * 3; x < stride; ++x) out.put(0);
    }
    return bool(out);
}
}
