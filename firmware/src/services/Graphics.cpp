#include "radar/Graphics.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace radar {
namespace {
// Five rows of three-bit masks. Matches the compact LED design font.
const char characters[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ :.-/%!+',";
const char* const masks[] = {
    "75557", "26227", "71747", "71717", "55711", "74717", "74757",
    "71111", "75757", "75717",
    "25755", "65656", "34443", "65556", "74647", "74644", "34553",
    "55755", "72227", "11152", "55655", "44447", "07555", "65555",
    "25552", "65644", "25573", "65655", "34216", "72222", "55557",
    "55552", "55775", "55255", "55222", "71247",
    "00000", "02020", "00002", "00700", "11244", "51245", "22202",
    "02720", "22000", "00024"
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
    canvas.clearPixels();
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

namespace
{
    const Rgb888 kLogoCyan{80, 220, 255};
    const Rgb888 kLogoWhite{248, 251, 255};
    const Rgb888 kLogoDim{24, 86, 112};
    const Rgb888 kLogoAmber{255, 176, 0};
    const Rgb888 kLogoAmberDim{80, 55, 0};

    // Light the pixels of a circle outline, going clockwise from startDegrees
    // (0 is to the right, angles grow counterclockwise) for sweepDegrees.
    void drawArc(Canvas &canvas, int cx, int cy, float radius, float startDegrees,
                 float sweepDegrees, Rgb888 rgb)
    {
        const int reach = static_cast<int>(radius) + 1;
        for (int dy = -reach; dy <= reach; ++dy)
            for (int dx = -reach; dx <= reach; ++dx)
            {
                const float distance = std::sqrt(static_cast<float>(dx * dx + dy * dy));
                if (distance < radius - 0.6f || distance >= radius + 0.6f)
                    continue;
                float turned = startDegrees - std::atan2(static_cast<float>(-dy), static_cast<float>(dx)) * 57.29578f;
                while (turned < 0)
                    turned += 360;
                while (turned >= 360)
                    turned -= 360;
                if (turned <= sweepDegrees)
                    fillRect(canvas, cx + dx, cy + dy, 1, 1, rgb);
            }
    }

    void drawRay(Canvas &canvas, int x0, int y0, int x1, int y1, Rgb888 rgb)
    {
        const int across = std::abs(x1 - x0), down = std::abs(y1 - y0);
        const int steps = across > down ? across : down;
        for (int i = 0; i <= steps; ++i)
        {
            const float part = steps ? static_cast<float>(i) / steps : 0.0f;
            fillRect(canvas, static_cast<int>(std::lround(x0 + (x1 - x0) * part)),
                     static_cast<int>(std::lround(y0 + (y1 - y0) * part)), 1, 1, rgb);
        }
    }

    float fraction(std::uint32_t now, std::uint32_t from, std::uint32_t to)
    {
        if (now <= from)
            return 0.0f;
        return now >= to ? 1.0f : static_cast<float>(now - from) / (to - from);
    }

    // The open ring draws itself, the sweep reaches the gap, then the name appears.
    void drawLogoIntro(Canvas &canvas, std::uint32_t ms)
    {
        if (ms >= 400 && ms < 1300)
            drawArc(canvas, 15, 16, 2 + 9 * fraction(ms, 400, 1300), 0, 360, kLogoDim);
        drawArc(canvas, 15, 16, 12, 20, 310 * fraction(ms, 100, 900), kLogoCyan);
        if (ms >= 400)
            drawArc(canvas, 15, 16, 6, 0, 360, kLogoDim);
        const float ray = fraction(ms, 900, 1300);
        if (ray > 0)
            drawRay(canvas, 15, 16, 15 + static_cast<int>(std::lround(9 * ray)),
                    16 - static_cast<int>(std::lround(9 * ray)), kLogoWhite);
        fillRect(canvas, 14, 15, 3, 3, kLogoWhite);
        if (ms >= 1300)
            fillRect(canvas, 24, 5, 3, 3, kLogoAmber);
        if (ms >= 1400)
            drawText(canvas, 37, 10, "OPEN", kLogoWhite);
        if (ms >= 1550)
            drawText(canvas, 37, 17, "RADAR", kLogoCyan);
    }

    // A smaller open ring with a turning sweep, and the stage name underneath.
    void drawLoading(Canvas &canvas, std::uint32_t ms, const char *stage)
    {
        constexpr std::uint32_t kTurnMs = 1200;
        const float angle = 45.0f - 360.0f * (ms % kTurnMs) / kTurnMs;
        drawArc(canvas, 32, 11, 10, 20, 310, kLogoCyan);
        // Two dimmer rays trail the leading one.
        for (int trail = 2; trail >= 0; --trail)
        {
            const float radians = (angle + trail * 22.0f) * 0.0174533f;
            const Rgb888 rgb = trail == 0 ? kLogoWhite : trail == 1 ? Rgb888{60, 140, 170} : kLogoDim;
            drawRay(canvas, 32, 11, 32 + static_cast<int>(std::lround(8 * std::cos(radians))),
                    11 - static_cast<int>(std::lround(8 * std::sin(radians))), rgb);
        }
        fillRect(canvas, 31, 10, 3, 3, kLogoWhite);
        // The blip lights up for a moment after the sweep passes over it.
        const bool lit = ms % kTurnMs < kTurnMs / 3;
        fillRect(canvas, 39, 2, 3, 3, lit ? kLogoAmber : kLogoAmberDim);
        if (stage)
            centerText(canvas, 25, stage, kLogoWhite, 1);
    }
}

void drawStartup(Canvas &canvas, std::uint32_t elapsedMs, const char *stage)
{
    // Only real stage names are shown; there is no invented percentage.
    clear(canvas);
    if (elapsedMs < kStartupIntroMs)
        drawLogoIntro(canvas, elapsedMs);
    else
        drawLoading(canvas, elapsedMs - kStartupIntroMs, stage);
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
