#!/usr/bin/env python3
"""Reads a VICE screenshot (PNG, taken with an external .vpl palette and no video filter) and
writes it as VIC-II color numbers, one byte a pixel, after a "width height" line. A pixel whose
color is not exactly one of the palette's sixteen is an error: the screenshot was not taken the
way this needs.

usage: vice_shot_to_dots.py shot.png palette.vpl out.dots"""
import struct
import sys
import zlib


def read_png(path):
    d = open(path, 'rb').read()
    if d[:8] != b'\x89PNG\r\n\x1a\n':
        raise SystemExit('not a PNG: ' + path)
    p, idat, w, h, ct = 8, b'', 0, 0, 0
    while p < len(d):
        n, = struct.unpack('>I', d[p:p + 4])
        t = d[p + 4:p + 8]
        if t == b'IHDR':
            w, h, bd, ct = struct.unpack('>IIBB', d[p + 8:p + 18])
            if bd != 8 or ct not in (2, 6):
                raise SystemExit('PNG must be 8-bit RGB or RGBA')
        elif t == b'IDAT':
            idat += d[p + 8:p + 8 + n]
        p += 12 + n
    bpp = 4 if ct == 6 else 3
    raw, st, i = zlib.decompress(idat), w * bpp, 0
    prev, rows = bytearray(st), []
    for _ in range(h):
        f = raw[i]
        line = bytearray(raw[i + 1:i + 1 + st])
        i += 1 + st
        for x in range(st):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                pp = a + b - c
                pa, pb, pc = abs(pp - a), abs(pp - b), abs(pp - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append([tuple(line[k:k + 3]) for k in range(0, st, bpp)])
        prev = line
    return w, h, rows


def read_vpl(path):
    pal = []
    for line in open(path):
        line = line.split('#')[0].split()
        if len(line) >= 3:
            pal.append(tuple(int(v, 16) for v in line[:3]))
    if len(pal) < 16:
        raise SystemExit('palette has fewer than 16 colors')
    return {c: i for i, c in enumerate(pal[:16])}


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    w, h, rows = read_png(sys.argv[1])
    pal = read_vpl(sys.argv[2])
    out = bytearray()
    for y, row in enumerate(rows):
        for x, c in enumerate(row):
            if c not in pal:
                raise SystemExit('pixel %d,%d is %02x%02x%02x, not a palette color' % (x, y, *c))
            out.append(pal[c])
    with open(sys.argv[3], 'wb') as f:
        f.write(b'%d %d\n' % (w, h))
        f.write(out)


main()
