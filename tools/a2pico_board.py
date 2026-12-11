#!/usr/bin/env python3
"""Writes hardware/a2pico/a2pico.kicad_pcb, the A2Pico v2.6 board as the bench reads it, from the
A2Pico project's own KiCad board (rallepalaveev/a2pico, A2Pico.v2.6/A2Pico.v2.6.kicad_pcb).

    python3 -I tools/a2pico_board.py [SOURCE.kicad_pcb] [OUT.kicad_pcb]

The source is the master copy: parts, pads, copper and outline are kept as they are. Three things
in it are put the way the generator needs them, each from what the file itself holds:

  - The 50 gold fingers are 50 footprints with no reference, one pad each, numbered as the Apple
    II slot numbers its contacts. They become one footprint, J4, the schematic's reference for the
    edge connector (symbol Apple2_edge_connector, value Apple2_slot), its pads where they were.
  - The 10 microSD socket pads are 10 such footprints too; they become J3, the schematic's
    reference for the socket (Micro_SD_Card).
  - Some copper carries no net in the file (net 0) though it joins pads: the INT and DMA daisy
    chains between the fingers (23 to 28, 24 to 27, each through a via), the 2N7000's gate
    with R1 and R2, and LED1 with R5. Each such run of copper gets a net named the way KiCad
    names an unnamed net, Net-(<ref>-Pad<n>), after the first of its pads.

Then the title block is written: the board's name and revision, and where it is from. The
fujibench.com stamp is put on last, by tools/stamp_fujibench.py.
"""
import math
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_board_from_kicad as k  # noqa: E402

SRC = os.path.expanduser("~/dev/vendor/rallepalaveev__a2pico/A2Pico.v2.6/A2Pico.v2.6.kicad_pcb")
OUT = os.path.join(HERE, "..", "hardware", "a2pico", "a2pico.kicad_pcb")
CREDIT = "From the A2Pico project (rallepalaveev/a2pico, v2.6)"


def spans(text, head):
    """(start, end) of every top-level item that begins with `head` (one tab in)."""
    out = []
    for m in re.finditer(r"^\t\(" + re.escape(head) + r"\b", text, re.M):
        i, depth, instr = m.start() + 1, 0, False
        while True:
            c = text[i]
            if instr:
                if c == "\\":
                    i += 1
                elif c == '"':
                    instr = False
            elif c == '"':
                instr = True
            elif c == "(":
                depth += 1
            elif c == ")":
                depth -= 1
                if depth == 0:
                    break
            i += 1
        out.append((m.start(), i + 2 if text[i + 1] == "\n" else i + 1))
    return out


def pad_spans(fp_text):
    """(start, end) of each pad item inside a footprint's text."""
    out = []
    for m in re.finditer(r"^\t\t\(pad ", fp_text, re.M):
        i, depth, instr = m.start() + 2, 0, False
        while True:
            c = fp_text[i]
            if instr:
                if c == "\\":
                    i += 1
                elif c == '"':
                    instr = False
            elif c == '"':
                instr = True
            elif c == "(":
                depth += 1
            elif c == ")":
                depth -= 1
                if depth == 0:
                    break
            i += 1
        out.append((m.start(), i + 2))
    return out


def fp_info(fp):
    props = {p[1]: p[2] for p in k.kids(fp, "property")}
    at = k.kid(fp, "at")
    return props.get("Reference", ""), float(at[1]), float(at[2]), float(at[3]) if len(at) > 3 else 0.0


def pad_geometry(fp, pad):
    """A pad's centre, half sizes, angle (degrees, as on the page) and copper layers."""
    _, fx, fy, frot = fp_info(fp)
    pat = k.kid(pad, "at")
    px, py = k.rotate(float(pat[1]), float(pat[2]), frot)
    ang = float(pat[3]) if len(pat) > 3 else 0.0
    size = k.kid(pad, "size")
    layers = k.kid(pad, "layers")[1:]
    cu = {"F.Cu", "B.Cu"} if any(l.startswith("*.") for l in layers) else {l for l in layers if l.endswith(".Cu")}
    return fx + px, fy + py, float(size[1]) / 2, float(size[2]) / 2, ang, pad[3], cu


def on_pad(geom, x, y, tol=1e-3):
    cx, cy, hw, hh, ang, shape, _ = geom
    dx, dy = x - cx, y - cy
    if shape == "circle":
        return math.hypot(dx, dy) <= hw + tol
    a = math.radians(ang)                          # into the pad's own axes
    u = dx * math.cos(a) - dy * math.sin(a)
    v = dx * math.sin(a) + dy * math.cos(a)
    return abs(u) <= hw + tol and abs(v) <= hh + tol


def name_netless_copper(board):
    """Groups of pads joined only by net-0 copper: [(name, [(ref, pad number)], [segment index],
    [via index])]."""
    pads = []                                       # (ref, number, geometry) of pads with no net
    for fp in k.kids(board, "footprint"):
        ref = fp_info(fp)[0]
        for pad in k.kids(fp, "pad"):
            if k.kid(pad, "net") is None and pad[1] and ref:
                pads.append((ref, pad[1], pad_geometry(fp, pad)))
    segs = []
    for s in k.kids(board, "segment"):
        n = k.kid(s, "net")
        segs.append(None if n is None or n[1] != "0" else
                    ((float(k.kid(s, "start")[1]), float(k.kid(s, "start")[2])),
                     (float(k.kid(s, "end")[1]), float(k.kid(s, "end")[2])), k.kid(s, "layer")[1]))
    vias = []
    for v in k.kids(board, "via"):
        n = k.kid(v, "net")
        at = k.kid(v, "at")
        vias.append(None if n is None or n[1] != "0" else (float(at[1]), float(at[2]), float(k.kid(v, "size")[1]) / 2))

    # union-find over pads, segments and vias
    nodes = [("p", i) for i in range(len(pads))] + [("s", i) for i, s in enumerate(segs) if s] + \
            [("v", i) for i, v in enumerate(vias) if v]
    parent = {n: n for n in nodes}

    def find(n):
        while parent[n] != n:
            parent[n] = parent[parent[n]]
            n = parent[n]
        return n

    def join(a, b):
        parent[find(a)] = find(b)

    def near(p, q):
        return abs(p[0] - q[0]) < 1e-3 and abs(p[1] - q[1]) < 1e-3

    for i, s in enumerate(segs):
        if not s:
            continue
        for j in range(i + 1, len(segs)):
            t = segs[j]
            if t and s[2] == t[2] and any(near(a, b) for a in s[:2] for b in t[:2]):
                join(("s", i), ("s", j))
        for j, v in enumerate(vias):
            if v and any(math.hypot(e[0] - v[0], e[1] - v[1]) <= v[2] + 1e-3 for e in s[:2]):
                join(("s", i), ("v", j))
        for j, (_, _, g) in enumerate(pads):
            if s[2] in g[6] and any(on_pad(g, *e) for e in s[:2]):
                join(("s", i), ("p", j))
    groups = {}
    for n in nodes:
        groups.setdefault(find(n), []).append(n)
    out = []
    for members in groups.values():
        ps = sorted((pads[i][0], pads[i][1]) for kind, i in members if kind == "p")
        if len(ps) < 2:
            continue                                # a pad on its own, or copper reaching one pad
        ps.sort(key=lambda rp: (re.sub(r"\d+", "", rp[0]), int(re.sub(r"\D", "", rp[0]) or 0), int(rp[1])))
        name = f"Net-({ps[0][0]}-Pad{ps[0][1]})"
        out.append((name, ps, [i for kind, i in members if kind == "s"], [i for kind, i in members if kind == "v"]))
    out.sort()
    return out


def merged_footprint(items, ref, value, lib, uuid_from):
    """One footprint holding the pads of `items` (each the text of a one-pad footprint), with its
    origin at the first pad and every pad where it was."""
    pads = []
    for fp_text in items:
        fp = k.parse(fp_text)
        _, fx, fy, frot = fp_info(fp)
        (s, e), = pad_spans(fp_text)
        ptxt = fp_text[s:e]
        pad = k.parse(ptxt)
        pat = k.kid(pad, "at")
        px, py = k.rotate(float(pat[1]), float(pat[2]), frot)
        pads.append((fx + px, fy + py, pad[1], ptxt, pat))
    pads.sort(key=lambda p: int(p[2]))
    ox, oy = pads[0][0], pads[0][1]
    body = []
    for x, y, num, ptxt, pat in pads:
        ang = f" {pat[3]}" if len(pat) > 3 else ""
        body.append(re.sub(r"\(at [^)]*\)", f"(at {x - ox:.4f} {y - oy:.4f}{ang})", ptxt, count=1))
    return (f'\t(footprint "{lib}"\n\t\t(layer "F.Cu")\n\t\t(uuid "{uuid_from}")\n\t\t(at {ox:.4f} {oy:.4f})\n'
            f'\t\t(property "Reference" "{ref}"\n\t\t\t(at 0 -4.5 0)\n\t\t\t(layer "F.Fab")\n\t\t\t(hide yes)\n'
            f'\t\t\t(effects\n\t\t\t\t(font\n\t\t\t\t\t(size 1 1)\n\t\t\t\t\t(thickness 0.15)\n\t\t\t\t)\n\t\t\t)\n\t\t)\n'
            f'\t\t(property "Value" "{value}"\n\t\t\t(at 0 4.5 0)\n\t\t\t(layer "F.Fab")\n\t\t\t(hide yes)\n'
            f'\t\t\t(effects\n\t\t\t\t(font\n\t\t\t\t\t(size 1 1)\n\t\t\t\t\t(thickness 0.15)\n\t\t\t\t)\n\t\t\t)\n\t\t)\n'
            + "".join(body) + "\t)\n")


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else SRC
    out = sys.argv[2] if len(sys.argv) > 2 else OUT
    text = open(src, encoding="utf-8").read()
    board = k.parse(text)

    # 1. the fingers and the socket pads, each set made one part
    edge, sd, pieces, pos = [], [], [], 0
    for s, e in spans(text, "footprint"):
        fp_text = text[s:e]
        fp = k.parse(fp_text)
        pads = k.kids(fp, "pad")
        if not fp_info(fp)[0] and len(pads) == 1 and pads[0][2] in ("connect", "smd"):
            pieces.append(text[pos:s])
            pos = e
            (edge if pads[0][2] == "connect" else sd).append(fp_text)
    pieces.append(text[pos:])
    if len(edge) != 50 or len(sd) != 10:
        sys.exit(f"a2pico_board: found {len(edge)} finger pads and {len(sd)} socket pads, not 50 and 10")
    text = "".join(pieces)
    first_fp = spans(text, "footprint")[0][0]           # the merged parts go before the others
    uid = lambda t: re.search(r'\(uuid "([^"]+)"\)', t).group(1)
    j4 = merged_footprint(edge, "J4", "Apple2_slot", "AppleII:Connector Apple II", uid(edge[0]))
    j3 = merged_footprint(sd, "J3", "Micro_SD_Card", "Micro SD Socket", uid(sd[0]))
    text = text[:first_fp] + j4 + j3 + text[first_fp:]

    # 2. the copper with no net, named
    named = name_netless_copper(k.parse(text))
    nums = [int(m) for m in re.findall(r'^\t\(net (\d+) "', text, re.M)]
    first = max(nums) + 1
    net_of_pad, net_of_seg, net_of_via = {}, {}, {}
    table = ""
    for i, (name, ps, ss, vs) in enumerate(named):
        n = first + i
        table += f'\t(net {n} "{name}")\n'
        for rp in ps:
            net_of_pad[rp] = (n, name)
        for s in ss:
            net_of_seg[s] = n
        for v in vs:
            net_of_via[v] = n
    last_net = list(re.finditer(r'^\t\(net \d+ "[^"\n]*"\)\n', text, re.M))[-1]
    text = text[:last_net.end()] + table + text[last_net.end():]

    def renumber(kind, mapping, t):
        pieces, pos = [], 0
        for i, (s, e) in enumerate(spans(t, kind)):
            item = t[s:e]
            if i in mapping:
                item = item.replace("(net 0)", f"(net {mapping[i]})", 1)
            pieces += [t[pos:s], item]
            pos = e
        return "".join(pieces) + t[pos:]

    text = renumber("segment", net_of_seg, text)
    text = renumber("via", net_of_via, text)
    pieces, pos = [], 0
    for s, e in spans(text, "footprint"):
        fp_text = text[s:e]
        ref = fp_info(k.parse(fp_text))[0]
        for ps_s, ps_e in reversed(pad_spans(fp_text)):
            pad = k.parse(fp_text[ps_s:ps_e])
            if (ref, pad[1]) in net_of_pad and k.kid(pad, "net") is None:
                n, name = net_of_pad[(ref, pad[1])]
                ptxt = re.sub(r'(\n\t\t\t\(uuid )', f'\n\t\t\t(net {n} "{name}")\\1', fp_text[ps_s:ps_e], count=1)
                fp_text = fp_text[:ps_s] + ptxt + fp_text[ps_e:]
        pieces += [text[pos:s], fp_text]
        pos = e
    body = "".join(pieces) + text[pos:]

    # 3. the title block
    tb = (f'\t(title_block\n\t\t(title "A2Pico v2.6")\n\t\t(rev "2.6")\n'
          f'\t\t(comment 1 "{CREDIT}")\n'
          f'\t\t(comment 2 "Board design by Ralle Palaveev; A2Pico concept by Oliver Schmidt; MIT License")\n\t)\n')
    body = re.sub(r'^\t\(title_block\n(?:\t\t.*\n)*?\t\)\n', "", body, flags=re.M)
    body = re.sub(r'(^\t\(paper "[^"]*"\)\n)', lambda m: m.group(1) + tb, body, count=1, flags=re.M)

    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    open(out, "w", encoding="utf-8").write(body)
    for name, ps, ss, vs in named:
        sys.stderr.write(f"{name}: {' '.join(f'{r}.{p}' for r, p in ps)} ({len(ss)} traces, {len(vs)} vias)\n")
    sys.stderr.write(f"J4: 50 finger pads; J3: 10 socket pads; written {out}\n")
    # fujibench.com on the front silkscreen (needs KiCad's Python module)
    subprocess.run([sys.executable, os.path.join(HERE, "stamp_fujibench.py"), out], check=True)


if __name__ == "__main__":
    main()
