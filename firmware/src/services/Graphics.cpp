#include "radar/Graphics.h"
#include <cstring>
#include <cstdio>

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

// Each digit uses the same 5-by-7 cell so the clock never changes digit size.
constexpr std::uint8_t largeDigits[10][7] = {
    {14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14},
    {14, 17, 1, 2, 4, 8, 31}, {30, 1, 1, 14, 1, 1, 30},
    {2, 6, 10, 18, 31, 2, 2}, {31, 16, 16, 30, 1, 1, 30},
    {14, 16, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8},
    {14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 1, 14}};

void drawLargeDigit(Canvas &canvas, int x, int y, unsigned digit, Rgb888 rgb)
{
    if (digit > 9)
        return;
    for (int row = 0; row < 7; ++row)
        for (int column = 0; column < 5; ++column)
            if (largeDigits[digit][row] & (16u >> column))
                fillRect(canvas, x + column * 2, y + row * 2, 2, 2, rgb);
}

template <typename Color>
void drawLetter(Canvas &canvas, int x, int y, const std::uint8_t *rows,
                int rowCount, Color rgb, int scale)
{
    for (int row = 0; row < rowCount; ++row)
        for (int column = 0; column < 5; ++column)
            if (rows[row] & (16u >> column))
                fillRect(canvas, x + column * scale, y + row * scale, scale, scale, rgb);
}
}

void fillRect(Canvas& canvas, int x, int y, int width, int height, std::uint16_t rgb) {
    for (int row = y; row < y + height; ++row) {
        if (row < 0 || row >= canvas.height()) continue;
        for (int col = x; col < x + width; ++col) {
            if (col >= 0 && col < canvas.width()) canvas.pixel(col, row, rgb);
        }
    }
}

void fillRect(Canvas &canvas, int x, int y, int width, int height, Rgb888 rgb)
{
    // Clip each edge before writing so negative rectangles cannot wrap around.
    const int left = x < 0 ? 0 : x;
    const int top = y < 0 ? 0 : y;
    const int right = x + width > canvas.width() ? canvas.width() : x + width;
    const int bottom = y + height > canvas.height() ? canvas.height() : y + height;
    for (int row = top; row < bottom; ++row)
        for (int column = left; column < right; ++column)
            canvas.pixelRgb(column, row, rgb);
}

void clear(Canvas& canvas) {
    fillRect(canvas, 0, 0, canvas.width(), canvas.height(), color::black);
}

int textWidth(const char* text, int scale) {
    if (!*text || scale <= 0) return 0;
    int width = -1;
    for (; *text; ++text)
        width += (*text == 'M' || *text == 'm' || *text == 'N' || *text == 'n' ||
                  *text == 'H' || *text == 'h' || *text == 'W' || *text == 'w') ? 6 : 4;
    return width * scale;
}

void drawText(Canvas& canvas, int x, int y, const char* text, std::uint16_t rgb, int scale) {
    if (scale <= 0) return;
    for (; *text; ++text) {
        char ch = *text;
        if (ch == 'm') {
            const std::uint8_t rows[] = {0, 31, 21, 21, 21, 21};
            drawLetter(canvas, x, y, rows, 6, rgb, scale);
            x += 6 * scale;
            continue;
        }
        if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
        if (ch == 'M' || ch == 'N' || ch == 'H' || ch == 'W') {
            const std::uint8_t mRows[] = {17, 27, 21, 17, 17};
            const std::uint8_t nRows[] = {17, 25, 21, 19, 17};
            const std::uint8_t hRows[] = {17, 17, 17, 31, 17};
            const std::uint8_t wRows[] = {17, 17, 17, 21, 21};
            const std::uint8_t *rows = ch == 'M' ? mRows : ch == 'N' ? nRows : ch == 'H' ? hRows : wRows;
            drawLetter(canvas, x, y, rows, 5, rgb, scale);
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

void drawText(Canvas &canvas, int x, int y, const char *text, Rgb888 rgb, int scale)
{
    if (scale <= 0)
        return;
    for (; *text; ++text)
    {
        char ch = *text;
        if (ch == 'm')
        {
            const std::uint8_t rows[] = {0, 31, 21, 21, 21, 21};
            drawLetter(canvas, x, y, rows, 6, rgb, scale);
            x += 6 * scale;
            continue;
        }
        if (ch >= 'a' && ch <= 'z')
            ch -= 'a' - 'A';
        if (ch == 'M' || ch == 'N' || ch == 'H' || ch == 'W')
        {
            const std::uint8_t mRows[] = {17, 27, 21, 17, 17};
            const std::uint8_t nRows[] = {17, 25, 21, 19, 17};
            const std::uint8_t hRows[] = {17, 17, 17, 31, 17};
            const std::uint8_t wRows[] = {17, 17, 17, 21, 21};
            const std::uint8_t *rows = ch == 'M' ? mRows : ch == 'N' ? nRows : ch == 'H' ? hRows : wRows;
            drawLetter(canvas, x, y, rows, 5, rgb, scale);
            x += 6 * scale;
            continue;
        }
        const char *match = std::strchr(characters, ch);
        const int glyphX = x;
        x += 4 * scale;
        if (!match)
            continue;
        const char *rows = masks[match - characters];
        for (int row = 0; row < 5; ++row)
            for (int column = 0; column < 3; ++column)
                if ((rows[row] - '0') & (4 >> column))
                    fillRect(canvas, glyphX + column * scale, y + row * scale,
                             scale, scale, rgb);
    }
}

void drawClockTime(Canvas &canvas, int x, int y, std::uint8_t hour,
                   std::uint8_t minute, Rgb888 rgb)
{
    // Bound values to valid two-digit clock fields before indexing the glyph table.
    hour %= 24;
    minute %= 60;
    drawLargeDigit(canvas, x, y, hour / 10, rgb);
    drawLargeDigit(canvas, x + 12, y, hour % 10, rgb);
    fillRect(canvas, x + 25, y + 4, 2, 2, rgb);
    fillRect(canvas, x + 25, y + 10, 2, 2, rgb);
    drawLargeDigit(canvas, x + 30, y, minute / 10, rgb);
    drawLargeDigit(canvas, x + 42, y, minute % 10, rgb);
}

void drawBootScreen(Canvas &canvas, const char *stage)
{
    // This screen uses real stage text and contains no invented percent progress.
    clear(canvas);
    const Rgb888 cyan{80, 220, 255};
    const Rgb888 white{248, 251, 255};
    fillRect(canvas, 2, 2, canvas.width() - 4, 1, cyan);
    fillRect(canvas, 2, canvas.height() - 3, canvas.width() - 4, 1, cyan);
    centerText(canvas, 8, "OPENRADAR", cyan, 1);
    centerText(canvas, 20, stage ? stage : "STARTING", white, 1);
}

void centerText(Canvas& canvas, int y, const char* text, std::uint16_t rgb, int scale) {
    drawText(canvas, (static_cast<int>(canvas.width()) - textWidth(text, scale)) / 2,
             y, text, rgb, scale);
}

void centerText(Canvas &canvas, int y, const char *text, Rgb888 rgb, int scale)
{
    drawText(canvas, (static_cast<int>(canvas.width()) - textWidth(text, scale)) / 2,
             y, text, rgb, scale);
}

} // namespace radar
