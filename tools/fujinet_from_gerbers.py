#!/usr/bin/env python3
"""
fujinet_from_gerbers.py - build a KiCad board of the FujiNet from its published manufacturing files.

The FujiNet's own design files are DipTrace (.dip/.dch), which KiCad cannot open. Its Gerbers,
drill file and pick-and-place list are published beside them, and they hold the real board: every
track, pad, via, hole and part position. This reads those and writes hardware/fujinet/fujinet.kicad_pcb.
Nothing is placed or routed here.

Nets are worked out from the copper itself: copper that touches is one net, and a plated hole joins
the two sides.

    python3 tools/fujinet_from_gerbers.py GERBER_DIR --preview out.png      look at what was read
    python3 tools/fujinet_from_gerbers.py GERBER_DIR --out hardware/fujinet/fujinet.kicad_pcb
"""
import argparse
import csv
import math
import os
import re
import sys

IN = 25.4


def read_gerber(path):
    """Returns (apertures, draws, flashes). Lengths in mm, y as in the file (up)."""
    aps, func = {}, ""
    macros, macro = {}, None            # aperture macros: an outline polygon each (turned pads)
    draws, flashes = [], []
    x = y = 0.0
    cur = None
    interp = 1
    for raw in open(path, encoding="latin-1").read().replace("\r", "").split("*"):
        t = raw.strip("% \t\n")
        if not t:
            continue
        if macro is not None:           # the body of %AMname: 4,exposure,n,x0,y0,...,xn,yn,rotation
            v = [float(q) for q in t.replace("\n", "").split(",") if q.strip()]
            if v and v[0] == 4:
                n = int(v[2])
                macros[macro] = [(v[3 + 2 * i] * IN, v[4 + 2 * i] * IN) for i in range(n)]
            macro = None
            continue
        if t.startswith("AM"):
            macro = t[2:]
            continue
        m = re.fullmatch(r"ADD(\d+)([A-Za-z_]\w*)", t)
        if m and m.group(2) in macros:
            pts = macros[m.group(2)]
            aps[int(m.group(1))] = {"shape": "P", "pts": pts, "func": func,
                                    "w": max(q[0] for q in pts) - min(q[0] for q in pts),
                                    "h": max(q[1] for q in pts) - min(q[1] for q in pts)}
            continue
        m = re.match(r"G04 #@! TA\.AperFunction,(\w+)", t)
        if m:
            func = m.group(1)
            continue
        m = re.match(r"ADD(\d+)([CRO]),([\d.]+)(?:X([\d.]+))?", t)
        if m:
            w = float(m.group(3)) * IN
            h = float(m.group(4)) * IN if m.group(4) else w
            aps[int(m.group(1))] = {"shape": m.group(2), "w": w, "h": h, "func": func}
            continue
        if t.startswith("G04") or t[:2] in ("MO", "FS", "LP", "TF", "TA", "TD", "TO"):
            continue
        m = re.match(r"G0?([123])(.*)", t)
        if m:
            interp = int(m.group(1))
            t = m.group(2)
            if not t:
                continue
        m = re.fullmatch(r"D(\d+)", t)
        if m and int(m.group(1)) >= 10:
            cur = int(m.group(1))
            continue
        m = re.fullmatch(r"(?:X(-?\d+))?(?:Y(-?\d+))?(?:I(-?\d+))?(?:J(-?\d+))?D0?([123])", t)
        if not m:
            continue
        nx = int(m.group(1)) / 1e6 * IN if m.group(1) else x
        ny = int(m.group(2)) / 1e6 * IN if m.group(2) else y
        op = int(m.group(5))
        if op == 1:
            arc = None
            if interp in (2, 3):
                arc = (x + (int(m.group(3) or 0)) / 1e6 * IN, y + (int(m.group(4) or 0)) / 1e6 * IN, interp)
            draws.append((x, y, nx, ny, cur, arc))
        elif op == 3:
            flashes.append((nx, ny, cur))
        x, y = nx, ny
    return aps, draws, flashes


def read_drill(path):
    tools, holes, cur = {}, [], None
    for line in open(path, encoding="latin-1"):
        line = line.strip()
        m = re.fullmatch(r"T(\d+)C([\d.]+)", line)
        if m:
            tools[int(m.group(1))] = float(m.group(2)) * IN
            continue
        m = re.fullmatch(r"T(\d+)", line)
        if m:
            cur = int(m.group(1))
            continue
        m = re.fullmatch(r"X([+-]\d+)Y([+-]\d+)", line)
        if m and cur is not None:
            holes.append((int(m.group(1)) / 1e4 * IN, int(m.group(2)) / 1e4 * IN, tools[cur]))
    return holes


def read_places(path):
    out = []
    for row in csv.DictReader(open(path, encoding="latin-1")):
        out.append({"ref": row["Designator"], "name": row["Name"], "fp": row["Footprint"],
                    "x": float(row["Mid X"]), "y": float(row["Mid Y"]), "side": row["Layer"],
                    "rot": float(row["Rotation"]), "value": row["Value"]})
    return out


def arc_points(x0, y0, x1, y1, arc, step=5.0):
    cx, cy, d = arc
    r = math.hypot(x0 - cx, y0 - cy)
    a0, a1 = math.atan2(y0 - cy, x0 - cx), math.atan2(y1 - cy, x1 - cx)
    if d == 3 and a1 <= a0:
        a1 += 2 * math.pi
    if d == 2 and a1 >= a0:
        a1 -= 2 * math.pi
    n = max(2, int(abs(a1 - a0) / math.radians(step)) + 1)
    return [(cx + r * math.cos(a0 + (a1 - a0) * i / n), cy + r * math.sin(a0 + (a1 - a0) * i / n)) for i in range(n + 1)]


def outline(path):
    _, draws, _ = read_gerber(path)
    pts = []
    for x0, y0, x1, y1, _, arc in draws:
        pts.append(arc_points(x0, y0, x1, y1, arc) if arc else [(x0, y0), (x1, y1)])
    return pts


def load(gdir):
    b = {"top": read_gerber(os.path.join(gdir, "Top.gbr")), "bottom": read_gerber(os.path.join(gdir, "Bottom.gbr")),
         "holes": read_drill(os.path.join(gdir, "Through.drl")), "places": read_places(os.path.join(gdir, "Pick-and-Place.csv")),
         "outline": outline(os.path.join(gdir, "BoardOutline.gbr"))}
    xs = [p[0] for seg in b["outline"] for p in seg]
    ys = [p[1] for seg in b["outline"] for p in seg]
    b["box"] = (min(xs), min(ys), max(xs), max(ys))
    return b


def preview(b, path, scale=40.0):
    from PIL import Image, ImageDraw
    x0, y0, x1, y1 = b["box"]
    m = 16.0
    W, H = int((x1 - x0 + 2 * m) * scale), int((y1 - y0 + 2 * m) * scale)
    img = Image.new("RGB", (W, H), (16, 18, 22))
    d = ImageDraw.Draw(img, "RGBA")
    P = lambda x, y: ((x - x0 + m) * scale, (y1 - y + m) * scale)
    for side, col in (("bottom", (70, 120, 255, 150)), ("top", (255, 80, 70, 150))):
        aps, draws, flashes = b[side]
        for ax, ay, bx, by, ap, arc in draws:
            d.line([P(ax, ay), P(bx, by)], fill=col, width=max(1, int(aps[ap]["w"] * scale)))
        for fx, fy, ap in flashes:
            a = aps[ap]
            cx, cy = P(fx, fy)
            box = [cx - a["w"] / 2 * scale, cy - a["h"] / 2 * scale, cx + a["w"] / 2 * scale, cy + a["h"] / 2 * scale]
            if a["shape"] == "P":
                d.polygon([P(fx + qx, fy + qy) for qx, qy in a["pts"]], fill=col)
            elif a["shape"] == "C" or (a["shape"] == "O" and abs(a["w"] - a["h"]) < 1e-6):
                d.ellipse(box, fill=col)
            elif a["shape"] == "O":
                d.rounded_rectangle(box, radius=min(a["w"], a["h"]) / 2 * scale, fill=col)
            else:
                d.rectangle(box, fill=col)
    for hx, hy, dia in b["holes"]:
        cx, cy = P(hx, hy)
        d.ellipse([cx - dia / 2 * scale, cy - dia / 2 * scale, cx + dia / 2 * scale, cy + dia / 2 * scale], fill=(0, 0, 0, 255))
    for seg in b["outline"]:
        d.line([P(*p) for p in seg], fill=(255, 220, 90, 255), width=2)
    ox, oy = b["origin"]
    for p in b["places"]:
        cx, cy = P(ox + p["x"], oy + p["y"])
        col = (120, 255, 120, 255) if p["side"] == "Top" else (255, 255, 255, 255)
        d.line([cx - 6, cy, cx + 6, cy], fill=col)
        d.line([cx, cy - 6, cx, cy + 6], fill=col)
        d.text((cx + 5, cy + 3), p["ref"], fill=col)
    img.save(path)

# ------------------------------------------------------------------------------------------
# From the copper to a KiCad board
# ------------------------------------------------------------------------------------------
LIBS = "/usr/share/kicad/footprints"
# The placement list's package names, and the KiCad library footprint with the same land pattern.
# The library footprint is used for one thing only: the number of each pad. Pad positions, shapes
# and sizes are the board's own, from the Gerbers.
NUMBERING = {
    "RES_0402": ("Resistor_SMD", "R_0402_1005Metric"), "CAP_0402": ("Capacitor_SMD", "C_0402_1005Metric"),
    "DIO_0402": ("Diode_SMD", "D_0402_1005Metric"), "RES_0805": ("Resistor_SMD", "R_0805_2012Metric"),
    "SOD-523": ("Diode_SMD", "D_SOD-523"), "SOD-123F": ("Diode_SMD", "D_SOD-123F"),
    "SOT23": ("Package_TO_SOT_SMD", "SOT-23"), "SOT23-5": ("Package_TO_SOT_SMD", "SOT-23-5"),
    "SOT363": ("Package_TO_SOT_SMD", "SOT-363_SC-70-6"), "SOIC-14/150mil": ("Package_SO", "SOIC-14_3.9x8.7mm_P1.27mm"),
    "QFN-24/4x4x0.5": ("Package_DFN_QFN", "QFN-24-1EP_4x4mm_P0.5mm_EP2.6x2.6mm"),
    "Tantalum 7343": ("Capacitor_Tantalum_SMD", "CP_EIA-7343-31_Kemet-D"),
    "DM3D": ("Connector_Card", "microSD_HC_Hirose_DM3D-SF"),
}


def capsule(x, y, w, h, pts=None):
    """A pad as a fat line: its long axis and half its short side."""
    if pts:                                 # a turned rectangle: use its own edges
        e = sorted(((math.hypot(pts[i][0] - pts[i - 1][0], pts[i][1] - pts[i - 1][1]), i) for i in range(len(pts))))
        L, i = e[-1]
        S = e[0][0] if len(pts) == 4 else min(w, h)
        ux, uy = (pts[i][0] - pts[i - 1][0]) / L, (pts[i][1] - pts[i - 1][1]) / L
        cx, cy = sum(q[0] for q in pts) / len(pts), sum(q[1] for q in pts) / len(pts)
        d = max(0.0, (L - S) / 2)
        return (x + cx - ux * d, y + cy - uy * d, x + cx + ux * d, y + cy + uy * d, S / 2)
    if w >= h:
        return (x - (w - h) / 2, y, x + (w - h) / 2, y, h / 2)
    return (x, y - (h - w) / 2, x, y + (h - w) / 2, w / 2)


def seg_dist(a, b):
    """Distance between two segments (x0, y0, x1, y1, ...)."""
    def pt(px, py, s):
        dx, dy = s[2] - s[0], s[3] - s[1]
        L = dx * dx + dy * dy
        t = 0.0 if L == 0 else max(0.0, min(1.0, ((px - s[0]) * dx + (py - s[1]) * dy) / L))
        return math.hypot(px - s[0] - t * dx, py - s[1] - t * dy)
    def side(p, q, r):
        return (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])
    A, B, C, D = (a[0], a[1]), (a[2], a[3]), (b[0], b[1]), (b[2], b[3])
    if side(A, B, C) * side(A, B, D) < 0 and side(C, D, A) * side(C, D, B) < 0:
        return 0.0
    return min(pt(*A, b), pt(*B, b), pt(*C, a), pt(*D, a))


def copper(b):
    """Every piece of copper as (layer, kind, capsule, aperture, source); layer 0 top, 1 bottom."""
    items = []
    for layer, side in enumerate(("top", "bottom")):
        aps, draws, flashes = b[side]
        for x0, y0, x1, y1, a, arc in draws:
            pts = arc_points(x0, y0, x1, y1, arc) if arc else [(x0, y0), (x1, y1)]
            kind = "pour" if aps[a]["func"] == "CopperBalancing" else "track"
            for p, q in zip(pts, pts[1:]):
                items.append((layer, kind, (p[0], p[1], q[0], q[1], aps[a]["w"] / 2), aps[a]))
        for x, y, a in flashes:
            ap = aps[a]
            # every flash is a pad: these files tag the small parts' pads with the function of the
            # aperture defined before them (CopperBalancing), so the tag is trusted only for vias
            kind = "via" if ap["func"] == "ViaPad" and ap["shape"] == "C" else "pad"
            items.append((layer, kind, capsule(x, y, ap["w"], ap["h"], ap.get("pts")), ap, (x, y)))
    return items


def connect(items, holes):
    """Net number for every item: copper that touches is one net; a plated hole joins the sides."""
    parent = list(range(len(items)))
    def find(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i
    CELL = 1.0
    grid = {}
    for i, it in enumerate(items):
        c = it[2]
        r = c[4]
        for gx in range(int((min(c[0], c[2]) - r) // CELL), int((max(c[0], c[2]) + r) // CELL) + 1):
            for gy in range(int((min(c[1], c[3]) - r) // CELL), int((max(c[1], c[3]) + r) // CELL) + 1):
                grid.setdefault((it[0], gx, gy), []).append(i)
    for cell in grid.values():
        for u in range(len(cell)):
            i = cell[u]
            ci = items[i][2]
            for v in range(u + 1, len(cell)):
                j = cell[v]
                ri, rj = find(i), find(j)
                if ri == rj:
                    continue
                cj = items[j][2]
                if seg_dist(ci, cj) <= ci[4] + cj[4] - 0.004:
                    parent[ri] = rj
    for hx, hy, hd in holes:                # a hole joins whatever copper surrounds it on each side
        hit = []
        for layer in (0, 1):
            for i in grid.get((layer, int(hx // CELL), int(hy // CELL)), []):
                c = items[i][2]
                if items[i][1] in ("via", "pad") and seg_dist(c, (hx, hy, hx, hy)) <= c[4]:
                    hit.append(i)
        for i in hit[1:]:
            parent[find(i)] = find(hit[0])
    return [find(i) for i in range(len(items))]


def write_kicad(b, out):
    import pcbnew
    mm = pcbnew.FromMM
    x0, y0, x1, y1 = b["box"]
    PX, PY = 30.0, 30.0
    V = lambda x, y: pcbnew.VECTOR2I(mm(x - x0 + PX), mm(y1 - y + PY))        # Gerber y is up, KiCad's is down
    items = copper(b)
    root = connect(items, b["holes"])
    # name the nets: the pour's net, then the others by how much copper they have
    weight, pour = {}, {}
    for it, r in zip(items, root):
        weight[r] = weight.get(r, 0) + 1
        if it[1] == "pour":
            pour[r] = pour.get(r, 0) + 1
    real = {r for it, r in zip(items, root) if it[1] != "pour"}
    order = sorted(real, key=lambda r: -weight[r])
    pours = sorted(pour, key=lambda r: -pour[r])
    names = {}
    for k, r in enumerate(pours[:2]):
        names[r] = "POUR%d" % (k + 1)
    k = 0
    for r in order:
        if r not in names:
            k += 1
            names[r] = "N%03d" % k
    board = pcbnew.BOARD()
    info = {}
    def net(r):
        if r not in names:
            return None
        if r not in info:
            info[r] = pcbnew.NETINFO_ITEM(board, names[r])
            board.Add(info[r])
        return info[r]

    for seg in b["outline"]:
        for p, q in zip(seg, seg[1:]):
            s = pcbnew.PCB_SHAPE(board)
            s.SetShape(pcbnew.SHAPE_T_SEGMENT)
            s.SetStart(V(*p)); s.SetEnd(V(*q))
            s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
            board.Add(s)

    LAYER = (pcbnew.F_Cu, pcbnew.B_Cu)
    ntrack = 0
    for it, r in zip(items, root):
        if it[1] != "track":
            continue
        c = it[2]
        t = pcbnew.PCB_TRACK(board)
        t.SetStart(V(c[0], c[1])); t.SetEnd(V(c[2], c[3]))
        t.SetWidth(mm(c[4] * 2)); t.SetLayer(LAYER[it[0]])
        if net(r): t.SetNet(net(r))
        board.Add(t)
        ntrack += 1

    # holes: a hole under via pads is a via; under component pads it is that pad's hole
    class Holes(dict):                      # the hole at a point, to within a quarter of a millimeter
        def get(self, key, default=None):
            x, y = key
            d, hd = min(((math.hypot(hx - x, hy - y), hd) for hx, hy, hd in b["holes"]), default=(9.0, None))
            return hd if d <= 0.25 else default
        def __contains__(self, key): return self.get(key) is not None
        def __getitem__(self, key): return self.get(key)
    hole_at = Holes()
    nvia, used_holes = 0, set()
    seen = set()
    for it, r in zip(items, root):
        if it[1] != "via":
            continue
        key = (round(it[4][0], 2), round(it[4][1], 2))
        if key in seen or key not in hole_at:
            continue
        seen.add(key)
        v = pcbnew.PCB_VIA(board)
        v.SetPosition(V(*it[4]))
        v.SetWidth(pcbnew.F_Cu, mm(it[3]["w"])) if hasattr(v, "SetFrontWidth") or True else None
        v.SetDrill(mm(hole_at[key]))
        v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
        if net(r): v.SetNet(net(r))
        board.Add(v)
        nvia += 1

    # parts: where the placement list's coordinates are on the board is found by trying the
    # possibilities and keeping the one that puts the most parts on top of pads
    pads = [(i, it) for i, it in enumerate(items) if it[1] == "pad"]
    def pads_near(x, y, layer, rad):
        return [(i, it) for i, it in pads if (layer is None or it[0] == layer) and math.hypot(it[4][0] - x, it[4][1] - y) <= rad]
    # two-pad parts sit midway between their pads: every such midpoint votes for where the list's
    # 0,0 would have to be, and the place with the most votes is it
    two = [pl for pl in b["places"] if pl["fp"] in ("RES_0402", "CAP_0402", "DIO_0402", "SOD-523", "SOD-123F", "RES_0805")]
    best = None
    for mirror in (False, True):
        votes = {}
        for layer in (0, 1):
            lp = [it[4] for i, it in pads if it[0] == layer]
            mids = [((p[0] + q[0]) / 2, (p[1] + q[1]) / 2) for k, p in enumerate(lp) for q in lp[k + 1:]
                    if 0.5 < math.hypot(p[0] - q[0], p[1] - q[1]) < 3.2]
            for pl in two:
                if (0 if pl["side"].lower().startswith("t") else 1) != layer:
                    continue
                sx = -pl["x"] if (mirror and layer == 1) else pl["x"]
                for m in mids:
                    key = (round((m[0] - sx) * 10), round((m[1] - pl["y"]) * 10))
                    votes[key] = votes.get(key, 0) + 1
        key = max(votes, key=votes.get)
        if not best or votes[key] > best[0]:
            best = (votes[key], key[0] / 10.0, key[1] / 10.0, mirror)
    score, ox, oy, mirror = best
    # refine to the mean of the agreeing parts
    print(f"placement list 0,0 is at ({ox - x0:.1f}, {oy - y0:.1f}) mm from the board's lower left corner"
          f"{', bottom side mirrored' if mirror else ''}: {score} of {len(two)} two-pad parts agree")

    claimed, report = set(), []
    fps = []
    for pl in sorted(b["places"], key=lambda p: p["fp"] not in NUMBERING):
        layer = 0 if pl["side"].lower().startswith("t") else 1
        px = ox + (-pl["x"] if (mirror and layer == 1) else pl["x"])
        py = oy + pl["y"]
        mine, numbered = [], False
        if pl["fp"] in NUMBERING:
            lib, name = NUMBERING[pl["fp"]]
            ref = pcbnew.FootprintLoad(f"{LIBS}/{lib}.pretty", name)
            cand = [(i, it) for i, it in pads_near(px, py, layer, 14.0) if i not in claimed]
            fit = None
            for ang in [(pl["rot"] * sgn + k * 90) % 360 for k in range(4) for sgn in (1, -1)]:
                ref.SetPosition(pcbnew.VECTOR2I(0, 0))
                ref.SetOrientationDegrees(ang)
                lp = [(p.GetNumber(), pcbnew.ToMM(p.GetPosition().x), -pcbnew.ToMM(p.GetPosition().y))
                      for p in ref.Pads() if p.GetNumber() and p.IsOnCopperLayer()]
                if layer == 1:
                    lp = [(n, -x, y) for n, x, y in lp]         # seen through the board
                pairs, res = [], 0.0
                for n, lx, ly in lp:
                    d, i = min(((math.hypot(it[4][0] - px - lx, it[4][1] - py - ly), i) for i, it in cand), default=(9.0, -1))
                    pairs.append((n, i))
                    res += d
                res /= max(1, len(lp))
                gap = min((math.hypot(a[1] - c[1], a[2] - c[2]) for k, a in enumerate(lp) for c in lp[k + 1:]), default=1.0)
                owner = {}
                for n, i in pairs:
                    owner.setdefault(i, set()).add(n)
                if any(len(v) > 1 for v in owner.values()):
                    res = 9.0                                   # two differently numbered pads landed on one real pad
                if not fit or res < fit[0]:
                    fit = (res, pairs, gap)
            # the pattern only has to say which pad is which: a miss well under the pad spacing is enough
            if fit and fit[0] < 0.3 * fit[2]:
                mine = [(n, i) for n, i in fit[1] if i >= 0]
                numbered = True
            report.append((pl["ref"], pl["fp"], name, fit[0] if fit else 9.0, numbered))
        fps.append((pl, layer, px, py, mine, numbered))
        claimed.update(i for _, i in mine)
    # pads no library pattern claimed go to the nearest part that has none yet, numbered in reading order
    loose = {}
    open_parts = [f for f in fps if not f[5]]
    for i, it in pads:
        if i in claimed:
            continue
        cands = [(math.hypot(it[4][0] - f[2], it[4][1] - f[3]), k) for k, f in enumerate(open_parts)]
        if cands:
            loose.setdefault(min(cands)[1], []).append(i)
    unnumbered = 0
    for k, f in enumerate(open_parts):
        seenxy = {}
        for i in sorted(loose.get(k, []), key=lambda i: (-round(items[i][4][1], 1), items[i][4][0])):
            key = (round(items[i][4][0], 2), round(items[i][4][1], 2))
            seenxy.setdefault(key, "P%d" % (len(seenxy) + 1))        # both sides of a through pad share a name
            f[4].append((seenxy[key], i))
        unnumbered += len(seenxy)

    npad = 0
    for pl, layer, px, py, mine, numbered in fps:
        fp = pcbnew.FOOTPRINT(board)
        fp.SetReference(pl["ref"]); fp.SetValue(pl["value"] or pl["name"])
        fp.SetFPID(pcbnew.LIB_ID("fujinet", pl["fp"].replace("/", "_").replace(" ", "_")))
        fp.SetPosition(V(px, py))
        fp.SetLayer(LAYER[layer])
        fp.Reference().SetLayer(pcbnew.F_Fab if layer == 0 else pcbnew.B_Fab)
        fp.Value().SetLayer(pcbnew.F_Fab if layer == 0 else pcbnew.B_Fab)
        done = set()
        for number, i in mine:
            it = items[i]
            x, y = it[4]
            key = (number, round(x, 2), round(y, 2))
            if key in done:
                continue
            done.add(key)
            ap = it[3]
            hd = hole_at.get((round(x, 2), round(y, 2)))
            pad = pcbnew.PAD(fp)
            pad.SetNumber(number)
            c = it[2]
            long, short = math.hypot(c[2] - c[0], c[3] - c[1]) + 2 * c[4], 2 * c[4]
            if ap["shape"] == "C":
                pad.SetShape(pcbnew.PAD_SHAPE_CIRCLE)
            elif ap["shape"] == "O":
                pad.SetShape(pcbnew.PAD_SHAPE_OVAL)
            else:
                pad.SetShape(pcbnew.PAD_SHAPE_RECT)
            pad.SetSize(pcbnew.VECTOR2I(mm(long), mm(short)))
            ang = math.degrees(math.atan2(c[3] - c[1], c[2] - c[0])) if long > short + 1e-6 else 0.0
            pad.SetOrientationDegrees(ang)                           # y flips, and so does the turn
            pad.SetPosition(V((c[0] + c[2]) / 2, (c[1] + c[3]) / 2))
            if hd:
                pad.SetAttribute(pcbnew.PAD_ATTRIB_PTH)
                pad.SetDrillSize(pcbnew.VECTOR2I(mm(hd), mm(hd)))
                pad.SetLayerSet(pcbnew.PAD.PTHMask())
            else:
                pad.SetAttribute(pcbnew.PAD_ATTRIB_SMD)
                ls = pcbnew.LSET()
                for l in ((pcbnew.F_Cu, pcbnew.F_Mask, pcbnew.F_Paste) if it[0] == 0 else (pcbnew.B_Cu, pcbnew.B_Mask, pcbnew.B_Paste)):
                    ls.AddLayer(l)
                pad.SetLayerSet(ls)
            if net(root[i]): pad.SetNet(net(root[i]))
            fp.Add(pad)
            npad += 1
        board.Add(fp)

    for k, r in enumerate(pours[:2]):       # the poured copper, as a zone on the side it is on
        sides = {it[0] for it, rr in zip(items, root) if rr == r and it[1] == "pour"}
        for layer in sorted(sides):
            z = pcbnew.ZONE(board)
            z.SetLayer(LAYER[layer]); z.SetNet(net(r)); z.SetZoneName(names[r])
            o = z.Outline(); o.NewOutline()
            for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)):
                p = V(x, y); o.Append(p.x, p.y)
            z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
            board.Add(z)
    tb = board.GetTitleBlock()
    tb.SetTitle("FujiNet for Atari (FN32ROV 1.7.1)")
    tb.SetComment(0, "Design: the FujiNet project (github.com/FujiNetWIFI/fujinet-hardware); copper, pads, holes and placement read from its published Gerbers")
    tb.SetComment(1, "KiCad conversion: fujibench.com")
    board.BuildListOfNets()
    apply_schematic(board)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    pcbnew.SaveBoard(out, board)
    nets = len(info)
    print(f"{out}: {len(fps)} parts, {npad} pads ({unnumbered} with no pin number from a library pattern), "
          f"{ntrack} tracks, {nvia} vias, {nets} nets")
    for ref, fpn, lib, res, ok in sorted(report, key=lambda r: -r[3]):
        if not ok:
            print(f"   {ref} ({fpn}): the library pattern {lib} does not fit the board's pads (mean miss {res:.2f} mm); pads left unnumbered")

# ------------------------------------------------------------------------------------------
# Names and pin numbers, from the FujiNet schematic (FN32ROV-1.7.1-Schematic_20240218.jpg)
# ------------------------------------------------------------------------------------------
# Transcribed from the schematic: part -> pin -> net. A wire the schematic leaves unnamed is named
# after the module pin it starts at. Pins the schematic leaves open are not listed.
_SIO = {"1": "SIO_CKIN", "2": "SIO_CKOUT", "3": "SIO_DATAIN", "4": "GND", "5": "SIO_DATAOUT", "6": "GND", "7": "SIO_CMD",
        "8": "SIO_MCTL", "9": "SIO_PROC", "10": "SIO_5V", "11": "SIO_AUDIOIN", "12": "SIO_12V", "13": "SIO_INT"}
SCHEMATIC = {
    "U1": {"1": "GND", "2": "3V3", "3": "EN", "4": "IO36/MCTRL", "5": "IO39/CMD", "6": "Net-(U1-6)", "7": "Net-(U1-7)",
           "8": "IO32/CKOUT", "9": "IO33/DATOUT", "10": "Net-(U1-10)", "11": "IO26/INT", "12": "IO27/CKIN", "13": "IO14/TMS",
           "14": "IO12/TDI", "15": "GND", "16": "IO13/LED3/TCK", "23": "IO15/TDO", "24": "IO2/LED1", "25": "IO0",
           "26": "IO4/LED2", "29": "IO5/SPI_CS", "30": "IO18/SPI_CLK", "31": "IO19/SPI_MISO", "33": "IO21/DATIN",
           "34": "USB_TXO", "35": "USB_RXI", "36": "IO22/PROC", "37": "IO23/SPI_MOSI", "38": "GND", "39": "GND"},
    "J1": _SIO, "J3": _SIO,
    "U3": {"1": "SIO_CMD", "2": "IO39/CMD", "3": "SIO_MCTL", "4": "IO36/MCTRL", "5": "IO22/PROC", "6": "SIO_PROC", "7": "GND",
           "8": "SIO_INT", "9": "IO26/INT", "11": "GND", "13": "GND", "14": "VCC_BUF"},
    "U4": {"1": "IO27/CKIN", "2": "SIO_CKIN", "3": "SIO_CKOUT", "4": "IO32/CKOUT", "5": "IO21/DATIN", "6": "SIO_DATAIN",
           "7": "GND", "8": "IO33/DATOUT", "9": "SIO_DATAOUT", "11": "GND", "13": "GND", "14": "VCC_BUF"},
}


def apply_schematic(board):
    """Give nets their schematic names and unnumbered pads their pin numbers, where the copper and
    the schematic leave only one answer. Everything left over is reported, not guessed."""
    fps = {f.GetReference(): f for f in board.GetFootprints()}
    name = {}                               # board net code -> schematic name
    notes = []
    def agree(sch, pin_net):
        """How well a numbering fits: pins the schematic joins share copper, pins it separates do not."""
        pins = [p for p in sch if p in pin_net]
        ok = sum(1 for i, a in enumerate(pins) for c in pins[i + 1:] if (sch[a] == sch[c]) == (pin_net[a] == pin_net[c]))
        return ok, len(pins) * (len(pins) - 1) // 2
    # a symmetric land pattern fits two ways round: keep the way the schematic's nets agree with
    for ref, sch in SCHEMATIC.items():
        f = fps.get(ref)
        if f is None: continue
        pads = [p for p in f.Pads()]
        nums = {p.GetNumber() for p in pads}
        if not all(n.isdigit() for n in nums) or len(nums) < 4:
            continue
        n = max(int(x) for x in nums)
        best = None
        for turn in (0, n // 2):
            renum = [str((int(p.GetNumber()) - 1 + turn) % n + 1) for p in pads]
            got, of = agree(sch, {r: p.GetNetCode() for r, p in zip(renum, pads)})
            if not best or got > best[0]: best = (got, of, turn, renum)
        got, of, turn, renum = best
        if got < of:
            notes.append(f"{ref}: copper disagrees with the schematic on {of - got} of {of} pin pairs; left as it was")
            continue
        for r, p in zip(renum, pads): p.SetNumber(r)
        notes.append(f"{ref}: pattern {'turned half way round' if turn else 'as fitted'}; all {of} pin pairs agree with the schematic")
    def learn():
        changed = False
        for ref, sch in SCHEMATIC.items():
            f = fps.get(ref)
            if f is None: continue
            for p in f.Pads():
                want = sch.get(p.GetNumber())
                if want and p.GetNetCode() > 0:
                    have = name.get(p.GetNetCode())
                    if have is None:
                        name[p.GetNetCode()] = want; changed = True
                    elif have != want:
                        notes.append(f"{ref} pin {p.GetNumber()}: schematic says {want}, the copper there is already {have}")
        return changed
    for _ in range(6):
        learn()
        progress = False
        for ref, sch in SCHEMATIC.items():       # pads with no number: the pin whose net this copper is
            f = fps.get(ref)
            if f is None: continue
            by_net = {}
            for pin, net in sch.items(): by_net.setdefault(net, []).append(pin)
            taken = {p.GetNumber() for p in f.Pads()}
            for p in f.Pads():
                if not p.GetNumber().startswith("P"): continue
                pins = [q for q in by_net.get(name.get(p.GetNetCode()), []) if q not in taken]
                if len(by_net.get(name.get(p.GetNetCode()), [])) == 1 and pins:
                    p.SetNumber(pins[0]); taken.add(pins[0]); progress = True
        if not progress and not learn(): break
    used = set()
    for code, nm in sorted(name.items()):
        ni = board.FindNet(code)
        if ni is not None and nm not in used:
            ni.SetNetname(nm); used.add(nm)
        elif nm in used:
            notes.append(f"{nm}: on more than one piece of copper (net {ni.GetNetname()}) - not joined on the board as read")
    left = {ref: sorted(p.GetNumber() for p in fps[ref].Pads() if p.GetNumber().startswith("P")) for ref in SCHEMATIC if ref in fps}
    print(f"schematic: {len(used)} nets named")
    for ref, l in left.items():
        if l: print(f"   {ref}: {len(l)} pads still without a pin number (their copper could be more than one pin)")
    for nline in notes: print("   " + nline)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("gerbers")
    ap.add_argument("--preview")
    ap.add_argument("--out", help="write the KiCad board here")
    ap.add_argument("--origin", default="center", help="where the placement list's 0,0 is: center, or X,Y in mm")
    args = ap.parse_args()
    b = load(args.gerbers)
    x0, y0, x1, y1 = b["box"]
    b["origin"] = ((x0 + x1) / 2, (y0 + y1) / 2) if args.origin == "center" else tuple(float(v) for v in args.origin.split(","))
    for side in ("top", "bottom"):
        aps, draws, flashes = b[side]
        by = {}
        for *_, a in flashes:
            by[aps[a]["func"]] = by.get(aps[a]["func"], 0) + 1
        dby = {}
        for *_, a, _ in draws:
            dby[aps[a]["func"]] = dby.get(aps[a]["func"], 0) + 1
        print(f"{side}: {len(draws)} draws {dby}, {len(flashes)} flashes {by}")
    print(f"holes: {len(b['holes'])}, parts: {len(b['places'])}, board {x1 - x0:.2f} x {y1 - y0:.2f} mm at ({x0:.2f}, {y0:.2f})")
    if args.preview:
        preview(b, args.preview)
    if args.out:
        write_kicad(b, args.out)


if __name__ == "__main__":
    main()
