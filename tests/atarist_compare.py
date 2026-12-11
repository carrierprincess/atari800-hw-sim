#!/usr/bin/env python3
"""Compares a picture from fujibench's SM124 with Hatari's screenshot of the same field.

    atarist_compare.py OURS.png HATARI.png SIDE_BY_SIDE.png

The SM124's picture is the beam's trace, with the retrace and the borders around the 640 x 400
picture Hatari saves. Both are cut to black and white at half brightness, the 640 x 400 window
of ours that matches Hatari's best is found, and the pixels that still differ are counted.
Prints "DIFF n x y" (n differing pixels, the window's corner in our picture) and writes both
pictures side by side, ours on the left, with the differing pixels marked in the middle."""
import sys

import numpy as np
from PIL import Image


def bw(path):
    return np.asarray(Image.open(path).convert("L"), dtype=np.uint8) >= 128


def main():
    ours, ref = bw(sys.argv[1]), bw(sys.argv[2])
    rh, rw = ref.shape
    best = None
    for y in range(0, max(1, ours.shape[0] - rh + 1)):
        for x in range(0, max(1, ours.shape[1] - rw + 1)):
            win = ours[y:y + rh, x:x + rw]
            if win.shape != ref.shape:
                continue
            n = int(np.count_nonzero(win != ref))
            if best is None or n < best[0]:
                best = (n, x, y)
    if best is None:
        print("DIFF %d -1 -1" % (rw * rh))
        n, x, y = rw * rh, 0, 0
        win = np.zeros_like(ref)
        win[:min(rh, ours.shape[0]), :min(rw, ours.shape[1])] = ours[:rh, :rw]
    else:
        n, x, y = best
        win = ours[y:y + rh, x:x + rw]
        print("DIFF %d %d %d" % best)
    gap = 8
    out = np.zeros((rh, 3 * rw + 2 * gap, 3), dtype=np.uint8)
    out[:, :rw] = (win * 255)[..., None]
    diff = win != ref
    mid = out[:, rw + gap:2 * rw + gap]
    mid[...] = (ref * 128)[..., None]
    mid[diff] = (255, 0, 0)
    out[:, 2 * rw + 2 * gap:] = (ref * 255)[..., None]
    Image.fromarray(out).save(sys.argv[3])


if __name__ == "__main__":
    main()
