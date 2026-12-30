"""Generate the panel preview and pixel data from the same 64 x 32 drawing."""
from pathlib import Path
import struct
import zlib
import math

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
pixels = [[0] * 64 for _ in range(32)]
BLACK, DIM, CYAN, WHITE, GOLD = 0, 16, 60, 63, 11

def pixel(x, y, colour):
    if 0 <= x < 64 and 0 <= y < 32:
        pixels[y][x] = colour

def line(x0, y0, x1, y1, colour):
    steps = max(abs(x1-x0), abs(y1-y0), 1)
    for i in range(steps + 1):
        pixel(x0 + (x1-x0)*i//steps, y0 + (y1-y0)*i//steps, colour)

characters = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ :.-/%!"
masks = ("75557 26227 71747 71717 55711 74717 74757 71111 75757 75717 "
         "25755 65656 34443 65556 74647 74644 34553 55755 72227 11152 "
         "55655 44447 07555 65555 25552 65644 25573 65655 34216 72222 "
         "55557 55552 55775 55255 55222 71247 00000 02020 00002 00700 "
         "11244 51245 22202").split()
def text(message, x, y, colour):
    for character in message:
        rows = (17, 27, 21, 17, 17) if character == "M" else [
            int(row) for row in masks[characters.index(character)]
        ]
        width = 5 if character == "M" else 3
        for row, mask in enumerate(rows):
            for col in range(width):
                if mask & (1 << (width - col - 1)):
                    pixel(x + col, y + row, colour)
        x += width + 1

def draw(page, frame):
    # Fictional values and a looping schematic route.
    headings = [45, 45, 45, 50, 55, 60, 70, 80, 90, 90]
    step = min(frame // 18, 9)
    fraction = (frame % 18) / 18
    next_step = min(step + 1, 9)
    heading = round(headings[step] * (1 - fraction) + headings[next_step] * fraction)
    for row in pixels:
        row[:] = [BLACK] * 64
    text("AIC 250", 1, 1, GOLD)
    if page == 0:
        text("DEL-LHR", 1, 8, WHITE)
        # Simulated values change with the animation, within a plausible range.
        flight_levels = [350, 350, 351, 350, 349, 350, 351, 352, 351, 350]
        speeds = [450, 452, 449, 451, 448, 450, 453, 451, 449, 450]
        text(f"FL {flight_levels[step]}", 1, 15, CYAN)
        text(f"{speeds[step]} KT", 1, 22, WHITE)
    elif page == 1:
        text("B787", 1, 8, WHITE)
        text("DEP 1200", 1, 15, CYAN)
        text("ARR 1730", 1, 22, WHITE)
    else:
        text("REMAIN", 1, 8, WHITE)
        text("02H 15M", 1, 15, CYAN)
        direction = "NE" if heading < 68 else "E"
        text(f"{direction} {heading:03}", 1, 22, WHITE)
    line(36, 0, 36, 28, DIM)
    for x in (43, 50, 57, 63):
        for y in range(2, 27, 4):
            pixel(x, y, DIM)
    for y in (7, 15, 23):
        for x in range(38, 64, 4):
            pixel(x, y, DIM)
    # Dim coastline and land outlines provide context without hiding the route.
    land = 4 | (1 << 2)
    line(38, 6, 42, 5, land)
    line(42, 5, 45, 7, land)
    line(45, 7, 49, 5, land)
    line(49, 5, 53, 7, land)
    line(58, 2, 62, 4, land)
    line(62, 4, 63, 8, land)
    line(37, 20, 39, 18, land)
    line(39, 18, 42, 19, land)
    line(52, 26, 55, 24, land)
    line(55, 24, 59, 25, land)
    line(59, 25, 63, 22, land)
    # The aircraft moves along the route and leaves a short trail.
    plane_x = 41 + (step + fraction) * 2
    route_y = [23, 22, 21, 20, 19, 18, 17, 17, 17, 17]
    plane_y = route_y[step] * (1 - fraction) + route_y[next_step] * fraction
    for previous in range(step + 1):
        pixel(41 + previous * 2, route_y[previous], CYAN)
    # Rotate the map around the aircraft so its heading always points up.
    map_pixels = [row[:] for row in pixels]
    angle = math.radians(heading)
    cosine, sine = math.cos(angle), math.sin(angle)
    for y in range(7, 30):
        for x in range(37, 64):
            pixels[y][x] = BLACK
    for y in range(7, 30):
        for x in range(37, 64):
            colour = map_pixels[y][x]
            if colour == BLACK:
                continue
            dx, dy = x - plane_x, y - plane_y
            screen_x = 50 + round(dx * cosine + dy * sine)
            screen_y = 19 + round(-dx * sine + dy * cosine)
            if 37 <= screen_x < 64 and 7 <= screen_y < 30:
                pixel(screen_x, screen_y, colour)
    plane_x, plane_y = 50, 19
    # A top-down aircraft silhouette, seven pixels wide and nine tall.
    aircraft = (
        "...#...",
        "...#...",
        "...#...",
        "..###..",
        "#######",
        "..###..",
        "...#...",
        "..###..",
        ".......",
    )
    for dy, row in enumerate(aircraft):
        for dx, mark in enumerate(row):
            if mark == "#":
                pixel(plane_x + dx - 3, plane_y + dy - 4, WHITE)
    # Navigation light flashes while the aircraft moves.
    if step % 2 == 0:
        pixel(plane_x + 3, plane_y, GOLD)
    # Scroll the compass beneath a fixed centre marker as the heading changes.
    for y in range(7):
        for x in range(37, 64):
            pixel(x, y, BLACK)
    directions = ("N", "NE", "E", "SE", "S", "SW", "W", "NW", "N")
    for index, label in enumerate(directions):
        centre = 50 + (index * 45 - heading) * 9 // 45
        width = len(label) * 4 - 1
        left = centre - width // 2
        if left >= 37 and left + width <= 64:
            text(label, left, 0, WHITE)
    line(37, 6, 63, 6, DIM)
    pixel(50, 6, GOLD)
    pixel(50, 7, GOLD)
    # Full-width flight progress bar.
    for x in range(64):
        pixel(x, 30, DIM)
        pixel(x, 31, GOLD if x < frame * 64 // 180 else DIM)

# Split static text pages and animated map, so 180 frames fit in flash.
text_frames = []
for page in range(3):
    page_frames = []
    for step in range(10):
        draw(page, step * 18)
        page_frames.append([row[:37] for row in pixels[:30]])
    text_frames.append(page_frames)
map_frames = []
for frame in range(180):
    draw(0, frame)
    map_frames.append([row[37:] for row in pixels[:30]])

header = ["// Generated by generate_preview.py. RGB channels use two bits each.",
          "#pragma once", "#include <stdint.h>",
          "const uint8_t textFrames[3][10][30][37] = {"]
for page_frames in text_frames:
    header.append("  {")
    for frame in page_frames:
        header.append("    {")
        for row in frame:
            header.append("      {" + ",".join(map(str, row)) + "},")
        header.append("    },")
    header.append("  },")
header.append("};")
header.append("const uint8_t mapFrames[180][30][27] = {")
for frame in map_frames:
    header.append("  {")
    for row in frame:
        header.append("    {" + ",".join(map(str, row)) + "},")
    header.append("  },")
header.append("};")
(HERE / "FlightImage.h").write_text("\n".join(header) + "\n")

def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

def save_preview(frame, name):
    scale = 12
    raw = bytearray()
    for row in frame:
        scanline = bytearray([0])
        for value in row:
            scanline.extend(bytes(((value & 3)*85, ((value >> 2) & 3)*85,
                                   ((value >> 4) & 3)*85)) * scale)
        for _ in range(scale):
            raw.extend(scanline)
    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", 64*scale, 32*scale, 8, 2, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
    (HERE / name).write_bytes(png)

for page, frame, name in [
    (0, 72, "flight-preview.png"),
    (1, 126, "flight-details-preview.png"),
    (2, 90, "flight-remaining-preview.png"),
    (0, 36, "flight-compass-ne.png"),
    (0, 144, "flight-compass-e.png"),
]:
    draw(page, frame)
    save_preview(pixels, name)
