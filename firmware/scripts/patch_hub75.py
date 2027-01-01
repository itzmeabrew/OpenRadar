# Fixes a bug in ESP32-HUB75-MatrixPanel-DMA 3.0.12 before every ESP32 build.
# With -DNO_CIE1931 the library tests each bit plane against the plane NUMBER
# ("mask = colour_depth_idx") instead of its bit ("1 << colour_depth_idx"),
# which shows wrong colours. No MASK_OFFSET: ColorCorrector already sends
# low-aligned codes. Safe to run again; stops the build if the source changed.
import os
import re

Import("env")  # noqa: F821 (provided by PlatformIO)

source = os.path.join(env.subst("$PROJECT_LIBDEPS_DIR"), env.subst("$PIOENV"),  # noqa: F821
                      "ESP32 HUB75 LED MATRIX PANEL DMA Display", "src",
                      "ESP32-HUB75-MatrixPanel-I2S-DMA.cpp")
broken = re.compile(rb"uint16_t mask = colour_depth_idx;")
fixed = b"uint16_t mask = 1 << colour_depth_idx; // OpenRadar patch"
expected = 2  # drawPixel and the full-panel fill


def stop(reason):
    print("\nHUB75 patch failed: %s\nFile: %s\nCheck scripts/patch_hub75.py against the library version.\n" % (reason, source))
    env.Exit(1)  # noqa: F821


if not os.path.isfile(source):
    stop("library source not found")

with open(source, "rb") as handle:
    text = handle.read()

found, done = len(broken.findall(text)), text.count(fixed)
if found == 0 and done == expected:
    print("HUB75 patch: already applied")
elif found == expected and done == 0:
    with open(source, "wb") as handle:
        handle.write(broken.sub(fixed, text))
    print("HUB75 patch: applied")
else:
    stop("expected %d lines to fix, found %d unpatched and %d patched" % (expected, found, done))
