#!/usr/bin/env python3
"""Raw RGBA8 -> PNG, stdlib only (zlib + struct), for eyeballing a render.

Alpha is forced opaque on purpose: a viewer showing white-on-transparent makes
a perfectly correct render look empty, which has cost real debugging time in
this repo before.

    topng.py <in.raw> <width> <height> <out.png>
"""
import struct
import sys
import zlib


def write_png(path, width, height, rgba):
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # filter type 0 (None)
        o = y * width * 4
        for x in range(width):
            p = o + x * 4
            raw += bytes((rgba[p], rgba[p + 1], rgba[p + 2], 255))

    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data
                + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


if __name__ == "__main__":
    in_path, width, height, out_path = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
    with open(in_path, "rb") as f:
        write_png(out_path, width, height, f.read())
    print("%s  %dx%d" % (out_path, width, height))
