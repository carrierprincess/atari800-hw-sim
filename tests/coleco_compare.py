#!/usr/bin/env python3
"""coleco_compare.py - compare ColecoVision frames from the bench with MAME's, pixel for pixel.

    coleco_compare.py OURS MAME FIRST LAST SHIFT [SHOTS NAME]

OURS_<n>.idx are frames from tests/blocks/colecovision_test.c: "342 262\\n" and a byte per pixel
clock, the VDP's color number (column 0 the first clock after horizontal sync, row 0 the first
line after vertical sync). MAME_<m>.idx are MAME's coleco screens written by tests/coleco_mame.lua:
"W H\\n" and a byte per pixel, the TMS9928A color number MAME's own palette gives that pixel (255
where none does). Our frame n is compared with MAME's frame n - SHIFT, for n from FIRST to LAST:
the bench counts frames from power on, and its console waits for its reset network (about two
frames) where MAME starts at once.

MAME's screen is a window of the VDP's whole frame (border included). Where the window sits is
found once, on the last pair, as the place with the fewest differences; every pixel of every pair
is then compared there. Colors 0 (transparent) and 1 (black) are one color on the screen, as they
are in MAME's palette. With SHOTS, the last pair is drawn side by side (ours left) in
SHOTS/NAME.png with MAME's palette, for looking at only.
"""
import sys


def load(path):
    d = open(path, "rb").read()
    nl = d.index(b"\n")
    w, h = map(int, d[:nl].split())
    return w, h, d[nl + 1:nl + 1 + w * h]


def norm(c):
    c &= 0xFF
    return 1 if c == 0 else c


def count(b, bw, m, mw, mh, ox, oy, step=1):
    diff, first = 0, None
    for y in range(0, mh, step):
        row = (oy + y) * bw + ox
        for x in range(0, mw, step):
            if norm(b[row + x] & 15) != norm(m[y * mw + x]):
                diff += 1
                if first is None:
                    first = (x, y)
    return diff, first


def main():
    ours, mame, first, last, shift = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5])
    bw, bh, b = load("%s_%05d.idx" % (ours, last))
    mw, mh, m = load("%s_%05d.idx" % (mame, last - shift))
    best = None
    for oy in range(0, bh - mh + 1):
        for ox in range(0, bw - mw + 1):
            d, _ = count(b, bw, m, mw, mh, ox, oy, 4)
            if best is None or d < best[0]:
                best = (d, ox, oy)
    _, ox, oy = best
    total, bad = 0, 0
    for n in range(first, last + 1):
        bw, bh, b = load("%s_%05d.idx" % (ours, n))
        mw, mh, m = load("%s_%05d.idx" % (mame, n - shift))
        d, at = count(b, bw, m, mw, mh, ox, oy)
        total += 1
        if d:
            bad += 1
            print("frame %d (MAME %d): %d pixels differ, first at %d,%d" % (n, n - shift, d, at[0], at[1]))
    print("%d frames compared at column %d line %d of the VDP's frame: %d differ" % (total, ox, oy, bad))
    if len(sys.argv) > 7:
        try:
            from PIL import Image
        except ImportError:
            Image = None
        if Image:
            pal = [(0, 0, 0)] * 256
            from_mame = {}
            for line in open("%s.palette" % mame):
                i, rgb = line.split()
                from_mame[int(i)] = tuple(int(rgb[k:k + 2], 16) for k in (0, 2, 4))
            for i, c in from_mame.items():
                pal[i] = c
            pal[255] = (255, 0, 255)
            bw, bh, b = load("%s_%05d.idx" % (ours, last))
            mw, mh, m = load("%s_%05d.idx" % (mame, last - shift))
            im = Image.new("RGB", (mw * 2 + 8, mh))
            im.putdata([pal[b[(oy + y) * bw + ox + x] & 15] if x < mw else
                        (0, 0, 0) if x < mw + 8 else pal[m[y * mw + x - mw - 8]]
                        for y in range(mh) for x in range(mw * 2 + 8)])
            im.resize((im.width * 2, mh * 2), Image.NEAREST).save("%s/%s.png" % (sys.argv[6], sys.argv[7]))
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
