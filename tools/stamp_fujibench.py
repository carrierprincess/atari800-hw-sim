#!/usr/bin/env python3
"""Puts "fujibench.com" on a board's front silkscreen, in the clearest spot it has, and for one of
our own boards its code name beside it.

    python3 tools/stamp_fujibench.py [--move] hardware/vbxe21/vbxe21.kicad_pcb [...]

A spot is inside the board outline and away from every part on the front, every pad and hole,
every via and the silkscreen already there. Of the spots the text fits, the one farthest from all
of those wins, and the text is made as large as it can be while keeping CLEAR around it. KiCad's
own library measures the board and the text; the text is then added to the file as gr_text items,
so nothing else in the file changes.

The code name comes from data/board-codenames.json, by the board's folder under hardware/
(reproductions of other people's boards are not listed and get only fujibench.com). It is set in
the same font and size as fujibench.com, on the line below it or after it on the same line,
whichever lets the pair be larger and clearer.

A board that already has fujibench.com on its silkscreen keeps it where it is unless --move is
given, which places it (and the code name) again. If such a board lacks its code name, the name
goes just under, over or beside the stamp when there is room there; otherwise both are placed again.
"""
import json
import os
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
NEAR = 0.5                                      # least room for a code name added beside a stamp that stays put (mm)
CELL = 0.25                                     # search grid (mm)
GAP = 0.8                                       # space between fujibench.com and the name on one line, in text heights
PITCH = 1.15                                    # line pitch of the two lines, as a share of the text box height
CODENAMES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data", "board-codenames.json")


def item_re(text):
    return re.compile(r'\t\(gr_text "' + re.escape(text) + r'"\n\t\t\(at [^\n]*\n\t\t\(layer "F\.SilkS"\)\n(?:\t\t.*\n)*?\t\)\n')


ITEM = item_re(TEXT)
AT = re.compile(r'\(at ([-\d.]+) ([-\d.]+)')
SIZE = re.compile(r'\(size ([\d.]+) ([\d.]+)\)')


def codename(path):
    """The board's code name, or None for a board that has none (a reproduction)."""
    folder = os.path.basename(os.path.dirname(os.path.abspath(path)))
    return json.load(open(CODENAMES, encoding="utf-8"))["boards"].get(folder)


def mm(v):
    return pcbnew.ToMM(v)


def text_box(board, text, h):
    """Width and height (mm) of the silkscreen text as KiCad draws it, centered on its position."""
    t = pcbnew.PCB_TEXT(board)
    t.SetText(text)
    t.SetLayer(pcbnew.F_SilkS)
    t.SetTextSize(pcbnew.VECTOR2I(pcbnew.FromMM(h), pcbnew.FromMM(h)))
    t.SetTextThickness(pcbnew.FromMM(h * 0.15))
    t.SetPosition(pcbnew.VECTOR2I(0, 0))
    b = t.GetBoundingBox()
    return mm(b.GetWidth()), mm(b.GetHeight())


class Room:
    """The board's front as a grid: each cell holds its distance (mm) to the nearest thing the
    text must keep off (the edge, front parts, pads, holes, vias, silkscreen and mask drawings).
    Texts in `skip` are not counted as obstacles (the stamp's own items when they are placed again).
    With `over_vias`, vias tented on the front (under solder mask, as tracks are) are not obstacles
    either: the fallback for a board whose stitching vias leave no gap the text fits in."""

    def __init__(self, path, skip=(), over_vias=False):
        self.board = board = pcbnew.LoadBoard(path)
        outline = pcbnew.SHAPE_POLY_SET()
        if not board.GetBoardPolygonOutlines(outline, True):
            raise SystemExit(f"{path}: the board outline is not closed")
        bb = board.GetBoardEdgesBoundingBox()
        self.x0, self.y0 = x0, y0 = mm(bb.GetLeft()), mm(bb.GetTop())
        self.nx = int(mm(bb.GetWidth()) / CELL) + 2
        self.ny = int(mm(bb.GetHeight()) / CELL) + 2

        def cell(x, y):
            return ((x - x0) / CELL, (y - y0) / CELL)

        img = Image.new("1", (self.nx, self.ny), 0)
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
            if t.Type() == pcbnew.PCB_VIA_T and not (over_vias and t.IsTented(pcbnew.F_Mask)):
                block(t.GetBoundingBox())
        for d in board.GetDrawings():
            if d.GetLayer() not in (pcbnew.F_SilkS, pcbnew.F_Mask) or d.Type() == pcbnew.PCB_ZONE_T:
                continue
            if d.Type() == pcbnew.PCB_TEXT_T and d.GetText() in skip:
                continue
            block(d.GetBoundingBox())
        free = np.pad(np.array(img, dtype=bool), 1)         # the outside of the picture is not board
        self.dist = ndimage.distance_transform_edt(free)[1:-1, 1:-1] * CELL

    def rect(self, cx, cy, w, h):
        """Least room (mm) over a w x h box centered on (cx, cy); 0 where it leaves the board."""
        c0, c1 = int(np.floor((cx - w / 2 - self.x0) / CELL)), int(np.ceil((cx + w / 2 - self.x0) / CELL))
        r0, r1 = int(np.floor((cy - h / 2 - self.y0) / CELL)), int(np.ceil((cy + h / 2 - self.y0) / CELL))
        if c0 < 0 or r0 < 0 or c1 >= self.nx or r1 >= self.ny:
            return 0.0
        return float(self.dist[r0:r1 + 1, c0:c1 + 1].min())

    def best(self, w, h):
        """The center (mm) of the w x h box with the most room around it, and that room."""
        tw, th = int(np.ceil(w / CELL)) | 1, int(np.ceil(h / CELL)) | 1
        if tw >= self.nx or th >= self.ny:
            return None
        room = ndimage.minimum_filter(self.dist, size=(th, tw), mode="constant", cval=0.0)
        top = room.max()
        if top <= 0:
            return None
        rows, cols = np.nonzero(room >= top - 1e-6)
        k = rows.argmax()                                   # of equals, the lowest on the board
        return self.x0 + cols[k] * CELL, self.y0 + rows[k] * CELL, float(top)


def layouts(board, h, name):
    """The ways to set the stamp at height h: (block width, block height, [(text, dx, dy)]) with
    dx, dy from the block's center. With a code name: the name on the line under fujibench.com,
    or on the same line after it."""
    sw, sh = text_box(board, TEXT, h)
    if not name:
        return [(sw, sh, [(TEXT, 0.0, 0.0)])]
    nw, nh = text_box(board, name, h)
    pitch = max(sh, nh) * PITCH
    gap = GAP * h
    row = sw + gap + nw
    return [(max(sw, nw), pitch + max(sh, nh), [(TEXT, 0.0, -pitch / 2), (name, 0.0, pitch / 2)]),
            (row, max(sh, nh), [(TEXT, (sw - row) / 2, 0.0), (name, (row - nw) / 2, 0.0)])]


def find_spot(path, name=None):
    """Where the stamp (and the code name with it) goes: [(text, x, y, height)]. Spots clear of
    the vias are tried first; over tented vias only when that gives more room."""
    clear, placed = spot(path, name, False)
    if clear < CLEAR:
        alt = spot(path, name, True)
        if alt[0] > clear:
            clear, placed = alt
    if placed is None:
        raise SystemExit(f"{path}: no clear place on the front silkscreen")
    return placed


def spot(path, name, over_vias):
    room = Room(path, skip=(TEXT, name), over_vias=over_vias)
    fits = []
    for h in SIZES:
        here = []
        for w, bh, ls in layouts(room.board, h, name):
            spot = room.best(w, bh)
            if spot is not None:
                cx, cy, clear = spot
                here.append((clear, [(t, cx + dx, cy + dy, h) for t, dx, dy in ls]))
        if not here:
            continue
        clear, placed = max(here, key=lambda f: f[0])
        fits.append((clear, placed))
        if clear >= CLEAR:
            return clear, placed
    if not fits:
        return 0.0, None
    return max(fits, key=lambda f: f[0])


def beside(path, s, name):
    """A place for the code name just under or over the stamp already on the board, or None."""
    m = ITEM.search(s)
    at, size = AT.search(m.group(0)), SIZE.search(m.group(0))
    x, y, h = float(at.group(1)), float(at.group(2)), float(size.group(2))
    for over_vias in (False, True):
        room = Room(path, skip=(TEXT, name), over_vias=over_vias)
        sw, sh = text_box(room.board, TEXT, h)
        w, nh = text_box(room.board, name, h)
        pitch = max(sh, nh) * PITCH
        side = (sw + w) / 2 + GAP * h
        for nx, ny in ((x, y + pitch), (x, y - pitch), (x + side, y), (x - side, y)):
            if room.rect(nx, ny, w, nh) >= NEAR:
                return (name, nx, ny, h)
    return None


def item(text, x, y, h):
    return (f'\t(gr_text "{text}"\n\t\t(at {x:.3f} {y:.3f} 0)\n\t\t(layer "F.SilkS")\n\t\t(uuid "{uuid.uuid4()}")\n'
            f'\t\t(effects\n\t\t\t(font\n\t\t\t\t(size {h:g} {h:g})\n\t\t\t\t(thickness {h * 0.15:.3g})\n\t\t\t)\n\t\t)\n\t)\n')


def stamp(path, move=False):
    name = codename(path)
    s = open(path, encoding="utf-8").read()
    has = bool(ITEM.search(s))
    named = not name or bool(item_re(name).search(s))
    if has and named and not move:
        print(f"{path}: already on the silkscreen")
        return
    add = None
    if has and not move:
        add = beside(path, s, name)
    if add:
        placed = [add]
    else:
        whole = s
        for t in (TEXT, name):
            if t:
                s = item_re(t).sub("", s)
        open(path, "w", encoding="utf-8").write(s)
        try:
            placed = find_spot(path, name)
        except BaseException:
            open(path, "w", encoding="utf-8").write(whole)     # a board that gets no stamp keeps the one it had
            raise
    i = s.rindex("\n)") + 1
    open(path, "w", encoding="utf-8").write(s[:i] + "".join(item(*p) for p in placed) + s[i:])
    for t, x, y, h in placed:
        print(f"{path}: {t} at {x:.2f}, {y:.2f} mm, {h:g} mm high")


if __name__ == "__main__":
    args = sys.argv[1:]
    for p in [a for a in args if a != "--move"]:
        stamp(p, "--move" in args)
