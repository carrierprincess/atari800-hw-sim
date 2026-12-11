#!/usr/bin/env python3
"""Puts "fujibench.com" on a board's front silkscreen, in the clearest spot it has.

    python3 tools/stamp_fujibench.py [--move] hardware/vbxe21/vbxe21.kicad_pcb [...]

A spot is inside the board outline and away from every part on the front, every pad and hole,
every via and the silkscreen already there. Of the spots the text fits, the one farthest from all
of those wins, and the text is made as large as it can be while keeping CLEAR around it. KiCad's
own library measures the board; the text is then added to the file as one gr_text item, so
nothing else in the file changes. A board that already has the text on its silkscreen is left
alone unless --move is given, which places it again.
"""
import re
import sys
import uuid

import numpy as np
import pcbnew
from PIL import Image, ImageDraw
from scipy import ndimage

TEXT = "fujibench.com"
SIZES = (3.0, 2.5, 2.0, 1.5, 1.2, 1.0, 0.8)    # text height (mm)
CLEAR = 1.5                                     # wanted around the text (mm); less is taken only if nothing has it
CELL = 0.25                                     # search grid (mm)
ADVANCE = 0.86                                  # mean glyph advance of this text, as a share of its height
ITEM = re.compile(r'\t\(gr_text "fujibench\.com"\n\t\t\(at [^\n]*\n\t\t\(layer "F\.SilkS"\)\n(?:\t\t.*\n)*?\t\)\n')


def mm(v):
    return pcbnew.ToMM(v)


def find_spot(path):
    board = pcbnew.LoadBoard(path)
    outline = pcbnew.SHAPE_POLY_SET()
    if not board.GetBoardPolygonOutlines(outline, True):
        raise SystemExit(f"{path}: the board outline is not closed")
    bb = board.GetBoardEdgesBoundingBox()
    x0, y0 = mm(bb.GetLeft()), mm(bb.GetTop())
    nx, ny = int(mm(bb.GetWidth()) / CELL) + 2, int(mm(bb.GetHeight()) / CELL) + 2

    def cell(x, y):
        return ((x - x0) / CELL, (y - y0) / CELL)

    img = Image.new("1", (nx, ny), 0)
    draw = ImageDraw.Draw(img)
    for o in range(outline.OutlineCount()):
        ring = outline.Outline(o)
        draw.polygon([cell(mm(ring.CPoint(i).x), mm(ring.CPoint(i).y)) for i in range(ring.PointCount())], fill=1)
        for h in range(outline.HoleCount(o)):
            ring = outline.Hole(o, h)
            draw.polygon([cell(mm(ring.CPoint(i).x), mm(ring.CPoint(i).y)) for i in range(ring.PointCount())], fill=0)

    def block(b):
        draw.rectangle([cell(mm(b.GetLeft()), mm(b.GetTop())), cell(mm(b.GetRight()), mm(b.GetBottom()))], fill=0)

    for fp in board.GetFootprints():
        if fp.GetLayer() == pcbnew.F_Cu:
            block(fp.GetBoundingBox(True))
        for pad in fp.Pads():
            if pad.HasHole() or pad.IsOnLayer(pcbnew.F_Cu):
                block(pad.GetBoundingBox())
    for t in board.GetTracks():
        if t.Type() == pcbnew.PCB_VIA_T:
            block(t.GetBoundingBox())
    for d in board.GetDrawings():
        if d.GetLayer() in (pcbnew.F_SilkS, pcbnew.F_Mask) and d.Type() != pcbnew.PCB_ZONE_T:
            block(d.GetBoundingBox())
    free = np.pad(np.array(img, dtype=bool), 1)             # the outside of the picture is not board
    dist = ndimage.distance_transform_edt(free)[1:-1, 1:-1] * CELL

    fits = []
    for h in SIZES:
        tw, th = int(len(TEXT) * ADVANCE * h / CELL) | 1, int(h * 1.35 / CELL) | 1     # the j's tail hangs below
        if tw >= nx or th >= ny:
            continue
        room = ndimage.minimum_filter(dist, size=(th, tw), mode="constant", cval=0.0)
        best = room.max()
        if best <= 0:
            continue
        rows, cols = np.nonzero(room >= best - 1e-6)
        k = rows.argmax()                                   # of equals, the lowest on the board
        cx, cy = x0 + cols[k] * CELL, y0 + rows[k] * CELL - h * 0.175
        fits.append((h, best, cx, cy))
        if best >= CLEAR:
            return cx, cy, h
    if not fits:
        raise SystemExit(f"{path}: no clear place on the front silkscreen")
    h, best, cx, cy = max(fits, key=lambda f: f[1])
    return cx, cy, h


def stamp(path, move=False):
    s = open(path, encoding="utf-8").read()
    if ITEM.search(s):
        if not move:
            print(f"{path}: already on the silkscreen")
            return
        s = ITEM.sub("", s)
        open(path, "w", encoding="utf-8").write(s)
    x, y, h = find_spot(path)
    item = (f'\t(gr_text "{TEXT}"\n\t\t(at {x:.3f} {y:.3f} 0)\n\t\t(layer "F.SilkS")\n\t\t(uuid "{uuid.uuid4()}")\n'
            f'\t\t(effects\n\t\t\t(font\n\t\t\t\t(size {h:g} {h:g})\n\t\t\t\t(thickness {h * 0.15:.3g})\n\t\t\t)\n\t\t)\n\t)\n')
    i = s.rindex("\n)") + 1
    open(path, "w", encoding="utf-8").write(s[:i] + item + s[i:])
    print(f"{path}: {TEXT} at {x:.2f}, {y:.2f} mm, {h:g} mm high")


if __name__ == "__main__":
    args = sys.argv[1:]
    for p in [a for a in args if a != "--move"]:
        stamp(p, "--move" in args)
