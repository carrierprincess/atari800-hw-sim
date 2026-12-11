#!/usr/bin/env python3
"""Compare the Atari 800XL schematic with the board file, and the board with an independent drawing.

usage: compare_netlists.py                      export the schematic's netlist and compare it with the board
       compare_netlists.py --net exported.net   compare an already exported netlist (kicadsexpr format)
       compare_netlists.py --independent nets.json [--map]
                                                compare the board with another drawing's net list, given as
                                                {"parts": {ref: {"value": ..}}, "nets": [{"name": .., "pins": ["U8.37", ..]}]}

The first form is the exact proof: every part, its value, every pad, and the net on every pad must be
the same in the schematic and in the board file. Net names are compared too. A net drawn on one sheet
only carries that sheet's path in the exported name; the path is removed before comparing. Exit status
0 means identical.

The second form cannot use names, since the two drawings name nets differently: a net is the set of
pins it joins. Parts are matched by reference designator. It lists parts found in only one drawing,
parts whose values differ, and every pin whose company differs."""
import json, os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
DIR = os.path.normpath(os.path.join(HERE, "..", "hardware", "atari800xl"))
TOK = re.compile(r'\s*(\(|\)|"(?:\\.|[^"\\])*"|[^\s()]+)')

def parse(text):
    stack = [[]]
    for m in TOK.finditer(text):
        t = m.group(1)
        if t == "(": stack.append([])
        elif t == ")":
            x = stack.pop(); stack[-1].append(x)
        elif t[0] == '"': stack[-1].append(t[1:-1].replace('\\"', '"').replace("\\\\", "\\"))
        else: stack[-1].append(t)
    return stack[0][0]

def find(x, key): return [y for y in x if isinstance(y, list) and y and y[0] == key]
def first(x, key):
    f = find(x, key)
    return f[0] if f else None
def natural(s): return [int(t) if t.isdigit() else t for t in re.split(r"(\d+)", s)]

def board(path):
    """({ref: value}, {(ref, pad): net})"""
    values, pads = {}, {}
    for fp in find(parse(open(path).read()), "footprint"):
        props = {p[1]: p[2] for p in find(fp, "property")}
        values[props["Reference"]] = props.get("Value", "")
        for pad in find(fp, "pad"):
            net = first(pad, "net")
            pads[(props["Reference"], pad[1])] = net[-1] if net else None
    return values, pads

def exported(path):
    """({ref: value}, {(ref, pin): net}) from a netlist exported from the schematic."""
    t = parse(open(path).read())
    values = {first(c, "ref")[1]: first(c, "value")[1] for c in find(first(t, "components"), "comp")}
    sheets = sorted((first(s, "name")[1] for s in find(first(t, "design"), "sheet")), key=len, reverse=True)
    pads = {}
    for net in find(first(t, "nets"), "net"):
        name = first(net, "name")[1].replace("{slash}", "/")
        nodes = find(net, "node")
        if name.startswith("unconnected-") and len(nodes) == 1: name = None
        else:
            for s in sheets:
                if s != "/" and name.startswith(s): name = name[len(s):]; break
        for node in nodes: pads[(first(node, "ref")[1], first(node, "pin")[1])] = name
    return values, pads

def exact(netfile):
    bv, bp = board(os.path.join(DIR, "atari800xl.kicad_pcb"))
    sv, sp = exported(netfile)
    bad = 0
    def say(s):
        nonlocal bad
        bad += 1
        if bad <= 60: print("  " + s)
    for r in sorted(set(bv) | set(sv), key=natural):
        if r not in sv: say("part %s is on the board, not in the schematic" % r)
        elif r not in bv: say("part %s is in the schematic, not on the board" % r)
        elif bv[r] != sv[r]: say("part %s: value %r on the board, %r in the schematic" % (r, bv[r], sv[r]))
    for k in sorted(set(bp) | set(sp), key=lambda k: (natural(k[0]), natural(k[1]))):
        if k not in sp: say("pad %s.%s is on the board, not in the schematic" % k)
        elif k not in bp: say("pin %s.%s is in the schematic, not on the board" % k)
    group = lambda pads: {frozenset(k for k in pads if pads[k] == n) for n in set(pads.values()) if n is not None}
    bg, sg = group(bp), group(sp)
    for g in sorted(bg - sg, key=lambda g: sorted(g)): say("board net %s joins %s; the schematic does not" % (bp[next(iter(g))], " ".join("%s.%s" % k for k in sorted(g))[:200]))
    for g in sorted(sg - bg, key=lambda g: sorted(g)): say("schematic net %s joins %s; the board does not" % (sp[next(iter(g))], " ".join("%s.%s" % k for k in sorted(g))[:200]))
    names = 0
    for k in sorted(set(bp) & set(sp)):
        if bp[k] != sp[k] and frozenset(x for x in bp if bp[x] == bp[k]) in sg:
            names += 1
            if names <= 20: print("  name: %s.%s is %r on the board, %r in the schematic" % (k[0], k[1], bp[k], sp[k]))
    nets = len({n for n in bp.values() if n is not None})
    print("board: %d parts, %d pads, %d nets" % (len(bv), len(bp), nets))
    print("schematic: %d parts, %d pins, %d nets" % (len(sv), len(sp), len({n for n in sp.values() if n is not None})))
    print("differences in parts, values, pads and connections: %d" % bad)
    print("pads whose net has the same pins but another name: %d" % names)
    print("IDENTICAL" if bad == 0 and names == 0 else "DIFFERENT")
    return 0 if bad == 0 and names == 0 else 1

def independent(path, refmap):
    bv, bp = board(os.path.join(DIR, "atari800xl.kicad_pcb"))
    other = json.load(open(path))
    ov = {refmap.get(r, r): p.get("value", "") for r, p in other["parts"].items()}
    op, oname = {}, {}
    for i, net in enumerate(other["nets"]):
        for pin in net["pins"]:
            r, _, n = pin.partition(".")
            op[(refmap.get(r, r), n)] = i; oname[i] = net.get("name") or "(unnamed)"
    for pin in other.get("unconnected", []):
        r, _, n = pin.partition(".")
        op[(refmap.get(r, r), n)] = None
    # the other drawing numbers some pins where our board letters them
    op = {(r, alias(r, n)): v for (r, n), v in op.items()}
    # a resistor, capacitor or inductor may be drawn either way round: turn theirs to agree with ours where it can
    two = [r for r in set(bv) & set(ov) if re.match(r"(R|C|L|W|Y)\d", r) and {n for (x, n) in bp if x == r} == {"1", "2"} == {n for (x, n) in op if x == r}]
    turned = 0
    for rnd in range(4):
        anchors = {k for k in set(bp) & set(op) if rnd or k[0] not in two}
        bn, on = {}, {}
        for k in anchors:
            bn.setdefault(bp[k], set()).add(k); on.setdefault(op[k], set()).add(k)
        for r in two:
            sc = lambda x, y: len((bn.get(bp[(r, x)], set()) - {(r, "1"), (r, "2")}) & (on.get(op[(r, y)], set()) - {(r, "1"), (r, "2")})) if op[(r, y)] is not None else 0
            if sc("1", "2") + sc("2", "1") > sc("1", "1") + sc("2", "2"):
                op[(r, "1")], op[(r, "2")] = op[(r, "2")], op[(r, "1")]; turned += 1
    print("two-pin parts drawn the other way round in the other drawing (turned, not counted): %d" % turned)
    only_b = sorted(set(bv) - set(ov), key=natural); only_o = sorted(set(ov) - set(bv), key=natural)
    print("parts only on our board (%d): %s" % (len(only_b), " ".join(only_b)))
    print("parts only in the other drawing (%d): %s" % (len(only_o), " ".join("%s=%s" % (r, ov[r]) for r in only_o)))
    print("values (ours / theirs) for parts in both, as written:")
    for r in sorted(set(bv) & set(ov), key=natural):
        if norm(bv[r]) != norm(ov[r]): print("  %s: %s / %s" % (r, bv[r], ov[r]))
    common = set(bv) & set(ov)
    pins_b = {k for k in bp if k[0] in common}; pins_o = {k for k in op if k[0] in common}
    for k in sorted(pins_b ^ pins_o, key=lambda k: (natural(k[0]), natural(k[1]))):
        print("  pin %s.%s exists only %s" % (k[0], k[1], "on our board" if k in pins_b else "in the other drawing"))
    both = pins_b & pins_o
    mates = lambda pads, k: frozenset(x for x in both if pads[x] is not None and pads[x] == pads[k]) or frozenset([k])
    bm, om, diff = {}, {}, []
    bybn, byon = {}, {}
    for k in both:
        bybn.setdefault(bp[k], set()).add(k); byon.setdefault(op[k], set()).add(k)
    for k in sorted(both, key=lambda k: (natural(k[0]), natural(k[1]))):
        a = frozenset(bybn[bp[k]]) if bp[k] is not None else frozenset([k])
        b = frozenset(byon[op[k]]) if op[k] is not None else frozenset([k])
        if a != b: diff.append((k, a, b))
    seen = set()
    fmt = lambda g: " ".join("%s.%s" % x for x in sorted(g, key=lambda k: (natural(k[0]), natural(k[1]))))
    n = 0
    for k, a, b in diff:
        key = (a, b)
        if key in seen: continue
        seen.add(key); n += 1
        print("  %s.%s: ours %s, theirs %s" % (k[0], k[1], bp[k], oname.get(op[k], "not connected")))
        if len(a) < 25 and len(b) < 25:
            print("      ours joins:   %s" % fmt(a)); print("      theirs joins: %s" % fmt(b))
        else:
            print("      only ours:   %s" % fmt(a - b)); print("      only theirs: %s" % fmt(b - a))
    print("pins compared: %d; pins whose company differs: %d, in %d groups" % (len(both), len(diff), n))

ALIAS = {"CR": {"1": "K", "2": "A"}, "Q": {"1": "E", "2": "B", "3": "C"},
         "J4": dict(zip([str(i) for i in range(16, 31)], "ABCDEFHJKLMNPRS")), "R38": {"2": "W", "3": "2"}, "J3": {"5": "GND"}}
def alias(ref, pin):
    """Our pad name for the other drawing's pin number (their symbols number what our pads letter)."""
    return ALIAS.get(ref, ALIAS.get(re.match(r"[A-Z]+", ref).group(0), {})).get(pin, pin)

def norm(v):
    """A value reduced far enough that 0.1uF = 100n = .1, 4.7K = 4K7, 100 = 100R."""
    s = v.strip().lower().replace("µ", "u").replace("ohm", "").replace(" ", "")
    m = re.fullmatch(r"(\d*)([.kmrunp])(\d+)(u?f|h)?", s) if not re.fullmatch(r"[\d.]+", s) else None
    if m and m.group(2) != ".": s = "%s.%s%s" % (m.group(1) or "0", m.group(3), m.group(2))
    m = re.fullmatch(r"([\d.]+)(k|m|r|u|n|p)?(f|h)?", s)
    if not m: return s
    x = float(m.group(1)) * {"k": 1e3, "m": 1e6, "r": 1, None: 1, "u": 1e-6, "n": 1e-9, "p": 1e-12}[m.group(2)]
    return "%.4g" % x

def main():
    a = sys.argv[1:]
    if "--independent" in a:
        refmap = json.load(open(a[a.index("--map") + 1])) if "--map" in a else {}
        return independent(a[a.index("--independent") + 1], refmap)
    if "--net" in a: return exact(a[a.index("--net") + 1])
    with tempfile.TemporaryDirectory() as tmp:
        out = os.path.join(tmp, "atari800xl.net")
        r = subprocess.run(["kicad-cli", "sch", "export", "netlist", "--format", "kicadsexpr", "-o", out,
                            os.path.join(DIR, "atari800xl.kicad_sch")], capture_output=True, text=True)
        if not os.path.exists(out): sys.exit("netlist export failed: " + r.stdout + r.stderr)
        return exact(out)

if __name__ == "__main__":
    sys.exit(main())
