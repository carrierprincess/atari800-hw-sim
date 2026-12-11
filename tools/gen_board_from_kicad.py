#!/usr/bin/env python3
"""
gen_board_from_kicad.py - generate a board data table (src/*_board_data.c) from a KiCad board.

The KiCad board file is the master copy of the board: parts, pads, nets, copper and outline are
read from it and nothing is routed or placed here. The file is read directly, so KiCad does not
have to be installed.

A board with parts on both sides is drawn as two panels: the top side as seen from above, and
beside it the bottom side as seen with the board turned over (mirrored left to right). Top copper
is drawn on the first panel, bottom copper on the second; vias and through-hole pads appear on
both.

Usage:
    python3 tools/gen_board_from_kicad.py hardware/vbxe21/vbxe21.kicad_pcb bd_vbxe \
        --title "VIDEOBOARD XE 2.1" --ref-prefix VB_ > src/vbxe_board_data.c
"""
import argparse
import math
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_atari800_board as g  # noqa: E402

PANEL_GAP = 8.0         # between the top panel and the bottom panel (mm)
TOP, BOT = 1, 0

TOKEN = re.compile(r'\(|\)|"(?:[^"\\]|\\.)*"|[^\s()]+')


def parse(text):
    """Parse KiCad's s-expression text into nested lists; quoted strings lose their quotes."""
    root = []
    stack = [root]
    for m in TOKEN.finditer(text):
        t = m.group(0)
        if t == "(":
            node = []
            stack[-1].append(node)
            stack.append(node)
        elif t == ")":
            stack.pop()
        elif t[0] == '"':
            stack[-1].append(t[1:-1].replace('\\"', '"').replace("\\\\", "\\"))
        else:
            stack[-1].append(t)
    return root[0]


def kids(node, name):
    return [c for c in node[1:] if isinstance(c, list) and c and c[0] == name]


def kid(node, name):
    for c in node[1:]:
        if isinstance(c, list) and c and c[0] == name:
            return c
    return None


def net_name(node):
    """A net reference is (net "name") or, in older files, (net number "name")."""
    n = kid(node, "net")
    if n is None:
        return ""
    name = n[-1] if len(n) > 1 and not n[-1].lstrip("-").isdigit() else ""
    return "" if name.startswith("unconnected-") else name      # KiCad's name for a pin left open


def rotate(x, y, deg):
    """KiCad's rotation: positive angles turn counterclockwise on a y-down page."""
    a = math.radians(deg)
    return x * math.cos(a) + y * math.sin(a), -x * math.sin(a) + y * math.cos(a)


def outline_box(board):
    xs, ys = [], []
    for kind in ("gr_rect", "gr_line", "gr_arc", "gr_poly"):
        for item in kids(board, kind):
            layer = kid(item, "layer")
            if layer is None or layer[1] != "Edge.Cuts":
                continue
            for key in ("start", "end", "mid"):
                p = kid(item, key)
                if p is not None:
                    xs.append(float(p[1]))
                    ys.append(float(p[2]))
            pts = kid(item, "pts")
            if pts is not None:
                for p in kids(pts, "xy"):
                    xs.append(float(p[1]))
                    ys.append(float(p[2]))
    if not xs:
        sys.exit("gen_board_from_kicad: the board has no outline on Edge.Cuts")
    return min(xs), min(ys), max(xs), max(ys)


def read_parts(board, ref_prefix):
    parts = []
    for fp in kids(board, "footprint"):
        at = kid(fp, "at")
        fx, fy = float(at[1]), float(at[2])
        frot = float(at[3]) if len(at) > 3 else 0.0
        side = "bottom" if kid(fp, "layer")[1] == "B.Cu" else "top"
        props = {p[1]: p[2] for p in kids(fp, "property")}
        pads = []
        for pad in kids(fp, "pad"):
            layers = kid(pad, "layers")[1:]
            if not any(l.endswith(".Cu") for l in layers) or not pad[1]:
                continue                    # no copper, or an unnumbered mounting lug
            pat = kid(pad, "at")
            px, py = rotate(float(pat[1]), float(pat[2]), frot)
            prot = float(pat[3]) if len(pat) > 3 else 0.0      # includes the footprint's angle
            size = kid(pad, "size")
            w, h = float(size[1]), float(size[2])
            if round(prot) % 180 == 90:
                w, h = h, w
            pads.append({"pin": pad[1], "x": fx + px, "y": fy + py, "w": w, "h": h,
                         "through": pad[2] in ("thru_hole", "np_thru_hole"), "net": net_name(pad)})
        if not pads:
            continue                        # mounting holes and artwork
        attr = kid(fp, "attr")
        if attr is not None and "dnp" in attr[1:]:
            for q in pads:                  # a part that is not fitted connects nothing
                q["net"] = ""
        parts.append({"ref": ref_prefix + props.get("Reference", "?"), "value": props.get("Value", ""),
                      "footprint": fp[1].split(":")[-1], "side": side, "pads": pads})
    return parts


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("board", help="KiCad board file (.kicad_pcb)")
    ap.add_argument("symbol", help="name of the generated board_data_t, e.g. bd_vbxe")
    ap.add_argument("--title", required=True, help="panel title")
    ap.add_argument("--ref-prefix", default="", help="prefix added to every reference designator")
    ap.add_argument("--net-prefix", default="", help="prefix added to every net name")
    ap.add_argument("--no-net-ref", action="append", default=[],
                    help="a part whose pads are drawn but not connected (empty footprints)")
    ap.add_argument("--y0", type=float, default=0.0, help="y of the board's top edge on the bench (mm)")
    ap.add_argument("--top-margin", type=float, default=10.0, help="bench space above the board (mm)")
    args = ap.parse_args()

    board = parse(open(args.board, encoding="utf-8").read())
    ox, oy, x1, y1 = outline_box(board)
    W, H = x1 - ox, y1 - oy
    parts = read_parts(board, args.ref_prefix)
    two_sided = any(p["side"] == "bottom" for p in parts)

    B = g.BoardBuilder()
    x_bot = W + PANEL_GAP
    z_top = B.add_zone(args.title + (" - TOP" if two_sided else ""), 0.0, args.y0, W, args.y0 + H, net_prefix=args.net_prefix)
    if two_sided:
        B.add_zone(args.title + " - BOTTOM", x_bot, args.y0, x_bot + W, args.y0 + H, net_prefix=args.net_prefix)
    B.cur_zone = z_top
    top_xy = lambda x, y: (x - ox, y - oy + args.y0)
    bot_xy = (lambda x, y: (x_bot + (W - (x - ox)), y - oy + args.y0)) if two_sided else top_xy

    for p in parts:
        xy = top_xy if p["side"] == "top" else bot_xy
        open_part = p["ref"] in args.no_net_ref
        pads = [(q["pin"], *xy(q["x"], q["y"]), q["w"], q["h"], -1 if open_part else B.net(q["net"]))
                for q in p["pads"]]
        B.comps.append((p["ref"], p["value"], p["footprint"], z_top, pads))

    nseg = 0
    for kind in ("segment", "arc"):         # an arc is drawn as its chord
        for s in kids(board, kind):
            layer = kid(s, "layer")[1]
            if layer not in ("F.Cu", "B.Cu"):
                continue                    # inner layers are not drawn
            L, xy = (TOP, top_xy) if layer == "F.Cu" else (BOT, bot_xy)
            a, b = kid(s, "start"), kid(s, "end")
            # every piece of copper on the board is kept, short stubs and unconnected copper included
            B.traces.append((*xy(float(a[1]), float(a[2])), *xy(float(b[1]), float(b[2])), B.net(net_name(s)), L))
            nseg += 1
    nvia = 0
    for v in kids(board, "via"):
        at = kid(v, "at")
        n = B.net(net_name(v))
        B.vias.append((*top_xy(float(at[1]), float(at[2])), n))
        if two_sided:
            B.vias.append((*bot_xy(float(at[1]), float(at[2])), n))
        nvia += 1
    if two_sided:                           # through-hole pads seen from below
        for p in parts:
            other = bot_xy if p["side"] == "top" else top_xy
            for q in p["pads"]:
                if q["through"]:
                    B.add_via(*other(q["x"], q["y"]), B.net(q["net"]))

    sys.stderr.write(f"{args.symbol}: {len(B.comps)} parts, {sum(len(c[4]) for c in B.comps)} pads, "
                     f"{len(B.net_names)} nets, {nseg} traces, {nvia} vias\n")
    rel = os.path.relpath(args.board, os.path.join(HERE, "..")).replace(os.sep, "/")
    g.emit_board(B, args.symbol,
                 f"/* GENERATED by tools/gen_board_from_kicad.py from {rel}.\n"
                 " * Parts, pads, nets and copper are the KiCad board's; edit the board, not this file. */\n",
                 top_margin=args.top_margin, prec=3)


if __name__ == "__main__":
    main()
