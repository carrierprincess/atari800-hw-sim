"""Finds the part of a set's picture that shows the same dots as Stella's frame.

    python view_check.py TV.png STELLA.png

Both pictures are of the same game at about the same moment. It tries crops of the set's picture,
resizes each to Stella's frame size, and keeps the one whose luminance correlates best with
Stella's. Prints the crop as (x0, y0, x1, y1) for env.VIEW, and the correlation.
"""
import sys

import cv2
import numpy as np


def gray(path):
    return cv2.cvtColor(cv2.imread(path), cv2.COLOR_BGR2GRAY).astype(np.float32)


def score(tv, ref, x0, y0, x1, y1):
    c = cv2.resize(tv[y0:y1, x0:x1], (ref.shape[1], ref.shape[0]), interpolation=cv2.INTER_AREA)
    a, b = c - c.mean(), ref - ref.mean()
    return float((a * b).sum() / (np.sqrt((a * a).sum() * (b * b).sum()) + 1e-9))


def main():
    tv, ref = gray(sys.argv[1]), gray(sys.argv[2])
    tv = tv[:240]
    H, W = ref.shape
    best = (-1, None)
    for sx in np.arange(3.80, 4.21, 0.02):
        for sy in np.arange(0.90, 1.11, 0.01):
            w, h = int(round(W * sx)), int(round(H * sy))
            for x0 in range(0, tv.shape[1] - w + 1, 4):
                for y0 in range(-40, tv.shape[0] - h + 1, 2):
                    if y0 < 0:
                        continue
                    s = score(tv, ref, x0, y0, x0 + w, y0 + h)
                    if s > best[0]:
                        best = (s, (x0, y0, x0 + w, y0 + h))
    s, (x0, y0, x1, y1) = best
    # refine by single pixels
    for _ in range(3):
        for dx0 in (-2, -1, 0, 1, 2):
            for dy0 in (-1, 0, 1):
                for dx1 in (-2, -1, 0, 1, 2):
                    for dy1 in (-1, 0, 1):
                        c = (x0 + dx0, y0 + dy0, x1 + dx1, y1 + dy1)
                        if c[0] < 0 or c[1] < 0 or c[2] > tv.shape[1] or c[3] > tv.shape[0]:
                            continue
                        v = score(tv, ref, *c)
                        if v > s:
                            s, (x0, y0, x1, y1) = v, c
    print(f"view ({x0}, {y0}, {x1}, {y1})  correlation {s:.3f}")


if __name__ == "__main__":
    main()
