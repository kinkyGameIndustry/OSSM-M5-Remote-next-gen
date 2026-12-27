#!/usr/bin/env python3
"""Converts the RGB565 frames from harness.c to PNGs with exact colours: a palette, or
RGB for the few screens with more than 256 colours (the power button's ring)."""
import glob
import os
import struct
import sys
import zlib

W, H = 320, 240


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


def convert(src, dst):
    data = open(src, "rb").read()
    colours, pixels = {}, []
    for i in range(W * H):
        v = data[2 * i] | data[2 * i + 1] << 8
        r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
        c = ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))
        pixels.append(colours.setdefault(c, len(colours)))
    indexed = len(colours) <= 256
    if indexed:
        palette, rows = chunk(b"PLTE", b"".join(bytes(c) for c in colours)), bytes(pixels)
    else:
        table = [bytes(c) for c in colours]
        palette, rows = b"", b"".join(table[p] for p in pixels)
    row = W if indexed else 3 * W
    raw = b"".join(b"\x00" + rows[y * row:(y + 1) * row] for y in range(H))
    with open(dst, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 3 if indexed else 2, 0, 0, 0))
                + palette + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


if __name__ == "__main__":
    frames, out = sys.argv[1], sys.argv[2]
    for src in sorted(glob.glob(os.path.join(frames, "*.rgb565"))):
        dst = os.path.join(out, os.path.basename(src)[:-len(".rgb565")] + ".png")
        convert(src, dst)
        print(dst)
