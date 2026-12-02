#!/usr/bin/env python3
"""Generate the synthetic test image for the ColorGrade harness.

Writes raw RGBA8, PREMULTIPLIED, which is what an FFGL host feeds a plugin.
Stdlib only -- there is no numpy on this machine, and a few hundred test pixels
do not need one.

Layout: one test sample per pixel, packed row-major into a WIDTH-wide image.
`labels()` returns the same list in the same order so a failure can be named
rather than pointed at by index.
"""
import struct
import sys

WIDTH = 32

# The 24 ColorChecker patches as 8-bit sRGB (the standard published values).
COLORCHECKER = [
    (115, 82, 68), (194, 150, 130), (98, 122, 157), (87, 108, 67),
    (133, 128, 177), (103, 189, 170), (214, 126, 44), (80, 91, 166),
    (193, 90, 99), (94, 60, 108), (157, 188, 64), (224, 163, 46),
    (56, 61, 150), (70, 148, 73), (175, 54, 60), (231, 199, 31),
    (187, 86, 149), (8, 133, 161), (243, 243, 242), (200, 200, 200),
    (160, 160, 160), (122, 122, 121), (85, 85, 85), (52, 52, 52),
]

PRIMARIES = [
    (255, 0, 0), (0, 255, 0), (0, 0, 255),
    (0, 255, 255), (255, 0, 255), (255, 255, 0),
    (255, 255, 255), (0, 0, 0),
    (128, 0, 0), (0, 128, 0), (0, 0, 128),
    (0, 128, 128), (128, 0, 128), (128, 128, 0),
    (200, 60, 30), (30, 60, 200),
]


def samples():
    """(r, g, b, a, label) with STRAIGHT (un-premultiplied) colour."""
    out = []
    # Grey ramp: every one of the 256 levels, so banding and monotonicity are
    # measurable rather than eyeballed.
    for i in range(256):
        out.append((i, i, i, 255, "grey%d" % i))
    for i, (r, g, b) in enumerate(COLORCHECKER):
        out.append((r, g, b, 255, "checker%02d" % i))
    for i, (r, g, b) in enumerate(PRIMARIES):
        out.append((r, g, b, 255, "primary%02d" % i))
    # Partially transparent samples. These are the ones that catch a missing
    # un-premultiply: without it they shift colour as soon as Exposure moves,
    # which on screen reads as a coloured fringe around every keyed edge.
    for a in (128, 64, 16):
        for (r, g, b) in [(255, 255, 255), (255, 0, 0), (0, 128, 255), (180, 180, 180), (20, 20, 20)]:
            out.append((r, g, b, a, "alpha%d_%d_%d_%d" % (a, r, g, b)))
    return out


def labels():
    return [s[4] for s in samples()]


def dimensions():
    n = len(samples())
    return WIDTH, (n + WIDTH - 1) // WIDTH


def build():
    s = samples()
    w, h = dimensions()
    buf = bytearray(w * h * 4)
    for idx, (r, g, b, a, _label) in enumerate(s):
        # Premultiply the way a host does, with 8-bit rounding, so the harness
        # sees exactly the quantisation the plugin sees.
        f = a / 255.0
        buf[idx * 4 + 0] = int(r * f + 0.5)
        buf[idx * 4 + 1] = int(g * f + 0.5)
        buf[idx * 4 + 2] = int(b * f + 0.5)
        buf[idx * 4 + 3] = a
    return bytes(buf), w, h


if __name__ == "__main__":
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/cg_patches.raw"
    data, w, h = build()
    with open(path, "wb") as f:
        f.write(data)
    print("%s  %dx%d  %d samples" % (path, w, h, len(samples())))
