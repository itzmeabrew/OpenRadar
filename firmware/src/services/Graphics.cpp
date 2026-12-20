#include "radar/Graphics.h"
#include <cstring>

namespace radar {
namespace {
// Five rows of three-bit masks. Matches the compact LED design font.
const char characters[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ :.-/%!";
const char* const masks[] = {
    "75557", "26227", "71747", "71717", "55711", "74717", "74757",
    "71111", "75757", "75717",
    "25755", "65656", "34443", "65556", "74647", "74644", "34553",
    "55755", "72227", "11152", "55655", "44447", "07555", "65555",
    "25552", "65644", "25573", "65655", "34216", "72222", "55557",
    "55552", "55775", "55255", "55222", "71247",
    "00000", "02020", "00002", "00700", "11244", "51245", "22202"
};
static_assert(sizeof(characters) - 1 == sizeof(masks) / sizeof(masks[0]),
              "Every glyph needs a row mask");
}

void fillRect(Canvas& canvas, int x, int y, int width, int height, std::uint16_t rgb) {
    for (int row = y; row < y + height; ++row) {
        if (row < 0 || row >= canvas.height()) continue;
        for (int col = x; col < x + width; ++col) {
            if (col >= 0 && col < canvas.width()) canvas.pixel(col, row, rgb);
        }
    }
}

void clear(Canvas& canvas) {
    fillRect(canvas, 0, 0, canvas.width(), canvas.height(), color::black);
}

int textWidth(const char* text, int scale) {
    if (!*text || scale <= 0) return 0;
    int width = -1;
    for (; *text; ++text) width += (*text == 'M' || *text == 'm') ? 6 : 4;
    return width * scale;
}

void drawText(Canvas& canvas, int x, int y, const char* text, std::uint16_t rgb, int scale) {
    if (scale <= 0) return;
    for (; *text; ++text) {
        char ch = *text;
        if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
        if (ch == 'M') {
            const unsigned rows[] = {17, 27, 21, 17, 17};
            for (int row = 0; row < 5; ++row)
                for (int col = 0; col < 5; ++col)
                    if (rows[row] & (16 >> col))
                        fillRect(canvas, x + col * scale, y + row * scale, scale, scale, rgb);
            x += 6 * scale;
            continue;
        }
        const char* match = std::strchr(characters, ch);
        x += 4 * scale;
        if (!match) continue;
        const char* rows = masks[match - characters];
        for (int row = 0; row < 5; ++row) {
            for (int col = 0; col < 3; ++col) {
                if ((rows[row] - '0') & (4 >> col))
                    fillRect(canvas, x - 4 * scale + col * scale, y + row * scale, scale, scale, rgb);
            }
        }
    }
}

void centerText(Canvas& canvas, int y, const char* text, std::uint16_t rgb, int scale) {
    drawText(canvas, (static_cast<int>(canvas.width()) - textWidth(text, scale)) / 2,
             y, text, rgb, scale);
}

} // namespace radar
