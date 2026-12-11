#!/usr/bin/env python3
"""Finds how far the mouse pointer moved between two pictures from fujibench's SM124.

    atarist_pointer.py BEFORE.png AFTER.png

Between the two pictures only the mouse rolled, so the pixels that changed are the pointer's
old place (where the desktop came back) and its new place. The desktop behind the pointer is a
pattern that repeats every two pixels, so of the changed places the pointer's in BEFORE is the
one where BEFORE breaks that pattern most. Its changed pixels as BEFORE shows them are the
pointer, which is then looked for in AFTER. Prints
"MOVED dx dy from x0,y0 to x1,y1" (screen pixels, right and down positive), or "NOT MOVED"
when nothing changed or the pointer is not found."""
import sys

import numpy as np
from PIL import Image


def bw(path):
    return np.asarray(Image.open(path).convert("L"), dtype=np.uint8) >= 128


def clusters(mask):
    """Connected groups of changed pixels (8-neighbors, joined across gaps of up to 4)."""
    ys, xs = np.nonzero(mask)
    pts = list(zip(ys.tolist(), xs.tolist()))
    seen, groups = set(), []
    pset = set(pts)
    for p in pts:
        if p in seen:
            continue
        stack, group = [p], []
        seen.add(p)
        while stack:
            y, x = stack.pop()
            group.append((y, x))
            for dy in range(-4, 5):
                for dx in range(-4, 5):
                    q = (y + dy, x + dx)
                    if q in pset and q not in seen:
                        seen.add(q)
                        stack.append(q)
        groups.append(group)
    return groups


def main():
    a, b = bw(sys.argv[1]), bw(sys.argv[2])
    h, w = min(a.shape[0], b.shape[0]), min(a.shape[1], b.shape[1])
    a, b = a[:h, :w], b[:h, :w]
    groups = clusters(a != b)
    if len(groups) < 2:
        print("NOT MOVED (%d changed areas)" % len(groups))
        return
    # the pointer in BEFORE: try each changed area as its old place and look for the same
    # pixels in AFTER
    def breaks(img, group):
        return sum(1 for y, x in group if x + 2 < w and img[y, x] != img[y, x + 2])
    for old in sorted(groups, key=lambda g: breaks(a, g), reverse=True):
        ys = np.array([p[0] for p in old])
        xs = np.array([p[1] for p in old])
        y0, x0 = int(ys.min()), int(xs.min())
        offs = list(zip((ys - y0).tolist(), (xs - x0).tolist()))
        vals = [bool(a[y, x]) for y, x in old]
        for new in groups:
            if new is old:
                continue
            ny0 = min(p[0] for p in new)
            nx0 = min(p[1] for p in new)
            for ty in range(ny0 - 16, ny0 + 17):
                for tx in range(nx0 - 16, nx0 + 17):
                    if ty < 0 or tx < 0:
                        continue
                    ok = True
                    for (oy, ox), v in zip(offs, vals):
                        y, x = ty + oy, tx + ox
                        if y >= h or x >= w or bool(b[y, x]) != v:
                            ok = False
                            break
                    if ok:
                        print("MOVED %d %d from %d,%d to %d,%d" % (tx - x0, ty - y0, x0, y0, tx, ty))
                        return
    print("NOT MOVED (the pointer was not found again)")


if __name__ == "__main__":
    main()
