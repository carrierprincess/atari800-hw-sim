#!/usr/bin/env python3
"""Draw the Atari 800XL main board schematic from the board file.

usage: make_atari800xl_schematic.py [--check]

Reads   hardware/atari800xl/atari800xl.kicad_pcb       parts, values, pads and the net on every pad
        tools/atari800xl_schematic_layout.py           hand-written: sheets, positions, chip pin names
Writes  hardware/atari800xl/atari800xl.kicad_sch       root sheet (one box per function sheet)
        hardware/atari800xl/atari800xl_<sheet>.kicad_sch
        hardware/atari800xl/fujibench.kicad_sym        the symbols no library has, and renumbered ones
        hardware/atari800xl/fujibench.kicad_wks        the page frame and title block
        hardware/atari800xl/atari800xl.kicad_pro, sym-lib-table     (only if missing)

The board file is the master copy. Every part and every pad of the board is drawn exactly once, and a
pad's net on the sheet is the pad's net on the board; nothing is added and nothing is left out. A part
that the layout file does not place, or a placed part the board does not have, stops the run. Running
it again writes the same bytes. tools/compare_netlists.py proves the result against the board.

How a sheet is drawn: every pin ends in a short wire that carries the net name; a supply pin ends in
a supply symbol. Parts that the layout puts in a chain, a column or a row are wired to each other or
to a common rail. A net that also appears on another sheet is listed once in the sheet's "to other
sheets" table, where the name is tied to the sheet-crossing flag of the same name.

Standard parts use the KiCad library symbols (/usr/share/kicad/symbols). Where the board's pad names
are letters (A/K, E/B/C, W) the library symbol is copied with its pin numbers renamed to the pads.
--check prints overlaps between drawn things and anything off the page, and writes nothing."""
import copy, importlib.util, json, math, os, re, sys, uuid

SYMS = "/usr/share/kicad/symbols"
HERE = os.path.dirname(os.path.abspath(__file__))
DIR = os.path.normpath(os.path.join(HERE, "..", "hardware", "atari800xl"))
BOARD = os.path.join(DIR, "atari800xl.kicad_pcb")
PROJECT = "atari800xl"
NS = uuid.UUID("6f1d2c1e-8a00-4c61-8520-0000c0618520")
POWER = ["GND", "+5V", "+5A", "+5B", "+5C", "+5D", "+5P"]
PAGES = {"A4": (297.0, 210.0), "A3": (420.0, 297.0), "A2": (594.0, 420.0)}
G = 2.54

spec = importlib.util.spec_from_file_location("layout", os.path.join(HERE, "atari800xl_schematic_layout.py"))
LAYOUT = importlib.util.module_from_spec(spec)
sys.dont_write_bytecode = True
spec.loader.exec_module(LAYOUT)

# ------------------------------------------------------------------------------------------
# s-expressions (same reader and writer as tools/make_atari800_kicad.py)
# ------------------------------------------------------------------------------------------
TOK = re.compile(r'\s*(\(|\)|"(?:\\.|[^"\\])*"|[^\s()]+)')
class Q(str): pass

def parse(text):
    stack = [[]]
    for m in TOK.finditer(text):
        t = m.group(1)
        if t == "(": stack.append([])
        elif t == ")":
            x = stack.pop(); stack[-1].append(x)
        elif t[0] == '"': stack[-1].append(Q(t[1:-1].replace('\\"', '"').replace("\\\\", "\\")))
        else: stack[-1].append(t)
    return stack[0][0]

def dump(x, ind=0):
    if isinstance(x, Q): return '"' + x.replace("\\", "\\\\").replace('"', '\\"') + '"'
    if isinstance(x, str): return x
    flat = "(" + " ".join(dump(y) for y in x) + ")"
    if len(flat) < 110 or not any(isinstance(y, list) for y in x): return flat
    pad = "\n" + "  " * (ind + 1)
    out = "(" + dump(x[0])
    for y in x[1:]:
        out += (pad + dump(y, ind + 1)) if isinstance(y, list) else (" " + dump(y))
    return out + "\n" + "  " * ind + ")"

def find(x, key): return [y for y in x if isinstance(y, list) and y and y[0] == key]
def first(x, key):
    f = find(x, key)
    return f[0] if f else None
def uid(*a): return Q(str(uuid.uuid5(NS, "/".join(str(v) for v in a))))
def num(v):
    s = "%.2f" % v
    s = s.rstrip("0").rstrip(".") if "." in s else s
    return "0" if s == "-0" else s

# ------------------------------------------------------------------------------------------
# The board
# ------------------------------------------------------------------------------------------
def read_board(path):
    """{ref: {"value": str, "pads": {pad name: net name}}} for every footprint of the board."""
    parts = {}
    for fp in find(parse(open(path).read()), "footprint"):
        props = {str(p[1]): str(p[2]) for p in find(fp, "property")}
        pads = {}
        for pad in find(fp, "pad"):
            net = first(pad, "net")
            name = str(pad[1])
            netname = str(net[-1]) if net else None
            if name in pads and pads[name] != netname:
                sys.exit("%s: pad %s is on two nets" % (props["Reference"], name))
            pads[name] = netname
        parts[props["Reference"]] = {"value": props.get("Value", ""), "pads": pads, "footprint": str(fp[1])}
    return parts

def natural(s): return [int(t) if t.isdigit() else t for t in re.split(r"(\d+)", s)]

# ------------------------------------------------------------------------------------------
# Symbols
# ------------------------------------------------------------------------------------------
_libs = {}
def library_symbol(lib, name):
    """The symbol as a schematic stores it: named LIB:NAME, with a derived symbol flattened."""
    if lib not in _libs: _libs[lib] = parse(open("%s/%s.kicad_sym" % (SYMS, lib)).read())
    sym = next(s for s in find(_libs[lib], "symbol") if s[1] == name)
    ext = first(sym, "extends")
    if ext:
        parent = next(s for s in find(_libs[lib], "symbol") if s[1] == ext[1])
        own = {p[1]: p for p in find(sym, "property")}
        out = ["symbol", Q("%s:%s" % (lib, name))]
        for item in parent[2:]:
            if item[0] == "property": out.append(own.pop(item[1], item))
            elif item[0] == "symbol": out.append(["symbol", Q(name + item[1][len(parent[1]):])] + item[2:])
            else: out.append(item)
        return out
    return ["symbol", Q("%s:%s" % (lib, name))] + sym[2:]

def renamed(sdef, newname, numbers=None, value=None):
    """A copy of a library symbol under fujibench:<newname>, with pin numbers renamed to the board's pads."""
    old = sdef[1].split(":")[1]
    out = copy.deepcopy(sdef)
    out[1] = Q("fujibench:" + newname)
    for sub in find(out, "symbol"):
        sub[1] = Q(newname + sub[1][len(old):])
        for p in find(sub, "pin"):
            n = first(p, "number")
            if numbers: n[1] = Q(numbers[str(n[1])])
            if value is not None: first(p, "name")[1] = Q(value)
    if value is not None:
        for p in find(out, "property"):
            if p[1] == "Value": p[2] = Q(value)
    return out

def font(size=1.27, hide=False, justify=None):
    e = ["effects", ["font", ["size", num(size), num(size)]]]
    if justify: e.append(["justify"] + justify.split())
    if hide: e.append(["hide", "yes"])
    return e

def box_symbol(name, prefix, left, right, names):
    """A plain box. left/right: pad names top to bottom, None for a gap. names: pad -> pin name."""
    rows = max(len(left), len(right))
    wl = max([len(names.get(p, p)) for p in left if p] + [1])
    wr = max([len(names.get(p, p)) for p in right if p] + [1])
    half = math.ceil(((wl + wr) * 1.15 + 5.0) / 2 / G) * G
    top = G * math.ceil((rows + 1) / 2)
    sym = ["symbol", Q("fujibench:" + name), ["exclude_from_sim", "no"], ["in_bom", "yes"], ["on_board", "yes"],
           ["property", Q("Reference"), Q(prefix), ["at", "0", num(top + G), "0"], font()],
           ["property", Q("Value"), Q(name), ["at", "0", num(-top - G), "0"], font()],
           ["property", Q("Footprint"), Q(""), ["at", "0", "0", "0"], font(hide=True)],
           ["property", Q("Datasheet"), Q(""), ["at", "0", "0", "0"], font(hide=True)],
           ["property", Q("Description"), Q(name.replace("_", " ")), ["at", "0", "0", "0"], font(hide=True)]]
    body = ["symbol", Q(name + "_0_1"),
            ["rectangle", ["start", num(-half), num(top)], ["end", num(half), num(-top)],
             ["stroke", ["width", "0.254"], ["type", "default"]], ["fill", ["type", "background"]]]]
    pins = ["symbol", Q(name + "_1_1")]
    for side, col in ((0, left), (1, right)):
        for i, pad in enumerate(col):
            if pad is None: continue
            y = top - G * (i + 1)
            pins.append(["pin", "passive", "line", ["at", num(-half - G if side == 0 else half + G), num(y),
                                                   "0" if side == 0 else "180"], ["length", "2.54"],
                         ["name", Q(names.get(pad, pad)), font()], ["number", Q(pad), font()]])
    return sym + [body, pins]

def symbol_pins(sdef):
    """[(unit, number, name, x, y, angle)] for the normal body style; unit 0 belongs to every unit."""
    out = []
    for sub in find(sdef, "symbol"):
        unit, style = sub[1].rsplit("_", 2)[1:]
        if style == "2": continue
        for p in find(sub, "pin"):
            at = first(p, "at")
            out.append((int(unit), str(first(p, "number")[1]), str(first(p, "name")[1]),
                        float(at[1]), float(at[2]), int(float(at[3])) if len(at) > 3 else 0))
    return out

def body_box(sdef, unit):
    """Rough extent of a unit's body in symbol coordinates (y up): x0, y0, x1, y1."""
    xs, ys = [], []
    for sub in find(sdef, "symbol"):
        u, style = sub[1].rsplit("_", 2)[1:]
        if style == "2" or int(u) not in (0, unit): continue
        for r in find(sub, "rectangle"):
            for k in ("start", "end"):
                xs.append(float(first(r, k)[1])); ys.append(float(first(r, k)[2]))
        for p in find(sub, "polyline") + find(sub, "arc") + find(sub, "circle"):
            for pts in find(p, "pts"):
                for xy in find(pts, "xy"):
                    xs.append(float(xy[1])); ys.append(float(xy[2]))
            for k in ("start", "mid", "end", "center"):
                if first(p, k): xs.append(float(first(p, k)[1])); ys.append(float(first(p, k)[2]))
        for p in find(sub, "pin"):
            at = first(p, "at"); ln = float(first(p, "length")[1]); a = math.radians(float(at[3]) if len(at) > 3 else 0)
            xs.append(float(at[1]) + ln * round(math.cos(a))); ys.append(float(at[2]) + ln * round(math.sin(a)))
    return min(xs), min(ys), max(xs), max(ys)

TWO_PIN = {"Device:R", "Device:C", "Device:C_Polarized", "Device:L", "Device:FerriteBead", "fujibench:D",
           "Device:Crystal", "Jumper:Jumper_2_Bridged"}

def choose_symbol(ref, part):
    """(symbol name, symbol definition) for a board part. The definition's pin numbers are the pad names."""
    value, pads = part["value"], part["pads"]
    lib = lambda n: (n, library_symbol(*n.split(":")))
    if ref in LAYOUT.BOXES:
        b = LAYOUT.BOXES[ref]
        return "fujibench:" + b["name"], box_symbol(b["name"], re.match(r"[A-Z]+", ref).group(0), b["left"], b["right"], b.get("names", {}))
    if ref in LAYOUT.EXTRA_PINS:
        # the library symbol leaves out pads the board has (unused package pins): a copy with them added
        l, n = LAYOUT.LIBRARY[ref].split(":")
        sdef = renamed(library_symbol(l, n), n)
        e = LAYOUT.EXTRA_PINS[ref]
        sub = next(s for s in find(sdef, "symbol") if s[1] == "%s_%d_1" % (n, e["unit"]))
        for pad, pname, x, y in e["pins"]:
            sub.append(["pin", "passive", "line", ["at", num(x), num(y), "0" if x < 0 else "180"], ["length", "2.54"],
                        ["name", Q(pname), font()], ["number", Q(pad), font()]])
        return "fujibench:" + n, sdef
    if ref in LAYOUT.LIBRARY: return lib(LAYOUT.LIBRARY[ref])
    kind = re.match(r"[A-Z]+", ref).group(0)
    if kind == "R":
        if set(pads) == {"1", "2", "W"}:
            return "fujibench:R_Potentiometer", renamed(library_symbol("Device", "R_Potentiometer"), "R_Potentiometer", {"1": "1", "2": "W", "3": "2"})
        return lib("Device:R")
    if kind == "RN": return lib("Device:R_Pack04_SIP")
    if kind == "C":
        m = re.match(r"([\d.]+)\s*(uF)?", value)
        big = m and float(m.group(1)) >= 4.7
        return lib("Device:C_Polarized" if big and pads.get("2") == "GND" else "Device:C")
    if kind == "L": return lib("Device:FerriteBead" if "ferrite" in value.lower() else "Device:L")
    if kind == "CR": return "fujibench:D", renamed(library_symbol("Device", "D"), "D", {"1": "K", "2": "A"})
    if kind == "Q":
        base = "Q_PNP_EBC" if re.search(r"3906|PNP|MPSA55", value) else "Q_NPN_EBC"
        return "fujibench:" + base[:5], renamed(library_symbol("Transistor_BJT", base), base[:5], {"1": "E", "2": "B", "3": "C"})
    if kind == "Y": return lib("Device:Crystal")
    if kind == "W": return lib("Jumper:Jumper_2_Bridged")
    sys.exit("%s (%s): no symbol rule" % (ref, value))

def power_symbol(net):
    if net == "GND": return "power:GND", library_symbol("power", "GND")
    if net == "+5V": return "power:+5V", library_symbol("power", "+5V")
    return "fujibench:" + net, renamed(library_symbol("power", "+5V"), net, value=net)

# ------------------------------------------------------------------------------------------
# Drawing
# ------------------------------------------------------------------------------------------
def rot(v, r):
    x, y = v
    for _ in range((r // 90) % 4): x, y = y, -x
    return x, y

def stub_len(name): return max(2 * G, math.ceil((len(name) * 1.12 + 1.2) / G) * G)

# a label at the outer end of a pin's wire, its text lying back along the wire; a flag pointing away from it
LABEL = {(-1, 0): ("0", "left bottom"), (1, 0): ("180", "right bottom"), (0, -1): ("270", "right bottom"), (0, 1): ("90", "left bottom")}
FLAG = {(-1, 0): ("180", "right"), (1, 0): ("0", "left"), (0, -1): ("90", "left"), (0, 1): ("270", "right")}
SHARED = set()      # nets drawn on more than one sheet: their flags are pointed at both ends
JOINT = set()       # nets that only join neighbors in a chain: named by a label on the wire

class Sheet:
    def __init__(self, key, title, paper, path):
        self.key, self.title, self.paper, self.path = key, title, paper, path
        self.items, self.symbols, self.rects, self.nets, self.npwr = [], {}, [], set(), 0
        self.junctions, self.text = set(), []

    def rect(self, owner, x0, y0, x1, y1):
        self.rects.append((owner, min(x0, x1), min(y0, y1), max(x0, x1), max(y0, y1)))

    def wire(self, x0, y0, x1, y1):
        if (x0, y0) == (x1, y1): return
        self.items.append(["wire", ["pts", ["xy", num(x0), num(y0)], ["xy", num(x1), num(y1)]],
                           ["stroke", ["width", "0"], ["type", "default"]], ["uuid", uid(self.key, "w", len(self.items))]])

    def junction(self, x, y):
        if (round(x, 2), round(y, 2)) in self.junctions: return
        self.junctions.add((round(x, 2), round(y, 2)))
        self.items.append(["junction", ["at", num(x), num(y)], ["diameter", "0"], ["color", "0", "0", "0", "0"],
                           ["uuid", uid(self.key, "j", len(self.items))]])

    def label(self, net, x, y, d, owner):
        """A net name at (x, y), the outer end of a wire that runs in direction d; the text lies back along the wire."""
        a, j = LABEL[d]
        self.items.append(["label", Q(net), ["at", num(x), num(y), a], font(1.27, justify=j), ["uuid", uid(self.key, "l", len(self.items))]])
        self.nets.add(net)
        L = len(net) * 1.12 + 0.6
        if d[0]: self.rect(owner, x, y - 2.0, x - d[0] * L, y - 0.1)
        else: self.rect(owner, x - 2.0, y, x - 0.1, y - d[1] * L)

    def flag(self, net, x, y, d, owner):
        """A net flag at (x, y), pointing in direction d: pointed when the net continues on another sheet."""
        a, j = FLAG[d]
        self.items.append(["global_label", Q(net), ["shape", "bidirectional" if net in SHARED else "passive"], ["at", num(x), num(y), a],
                           font(1.27, justify=j), ["uuid", uid(self.key, "g", len(self.items))],
                           ["property", Q("Intersheetrefs"), Q("${INTERSHEET_REFS}"), ["at", num(x), num(y), "0"], font(hide=True)]])
        self.nets.add(net)
        L = len(net) * 1.12 + 3.6
        if d[0]: self.rect(owner, x, y - 1.2, x + d[0] * L, y + 1.2)
        else: self.rect(owner, x - 1.2, y, x + 1.2, y + d[1] * L)

    def note(self, text, x, y, size=1.8, bold=False):
        f = ["font", ["size", num(size), num(size)]] + ([["bold", "yes"]] if bold else [])
        self.items.append(["text", Q(text), ["exclude_from_sim", "no"], ["at", num(x), num(y), "0"],
                           ["effects", f, ["justify", "left", "bottom"]], ["uuid", uid(self.key, "t", len(self.items))]])
        self.rect("note " + text, x, y - size * 1.3, x + len(text) * size * 0.95, y)

    def symbol(self, symname, sdef, ref, value, x, y, r=0, unit=1, fields=None, footprint="", hide_value=False):
        self.symbols[symname] = sdef
        fields = fields or {}
        rx, ry, rj, ra = fields.get("ref", (x, y - 5, "left", 0))
        vx, vy, vj, va = fields.get("value", (x, y + 5, "left", 0))
        size = fields.get("size", 1.27)
        power = ref.startswith("#")
        if r in (90, 180):           # a field is stored in the symbol's own frame: turned this far, left and right change places
            rj, vj = ({"left": "right", "right": "left"}[j] for j in (rj, vj))
        inst = ["symbol", ["lib_id", Q(symname)], ["at", num(x), num(y), str(r)], ["unit", str(unit)],
                ["exclude_from_sim", "no"], ["in_bom", "no" if power else "yes"], ["on_board", "no" if power else "yes"], ["dnp", "no"],
                ["uuid", uid(self.key, ref, unit)],
                ["property", Q("Reference"), Q(ref), ["at", num(rx), num(ry), str(ra)], font(size, hide=power, justify=rj)],
                ["property", Q("Value"), Q(value), ["at", num(vx), num(vy), str(va)], font(size, hide=hide_value, justify=vj)],
                ["property", Q("Footprint"), Q(footprint), ["at", num(x), num(y), "0"], font(hide=True)],
                ["instances", ["project", Q(PROJECT), ["path", Q(self.path), ["reference", Q(ref)], ["unit", str(unit)]]]]]
        self.items.append(inst)
        if r in (90, 180): rj, vj = ({"left": "right", "right": "left"}[j] for j in (rj, vj))
        if not power:
            if not fields.get("ref_hidden"): self.rect("text " + ref, rx - (len(ref) * size if rj == "right" else 0), ry - size * 0.7, rx + (0 if rj == "right" else len(ref) * size), ry + size * 0.7)
            if not hide_value: self.rect("text " + ref, vx - (len(value) * size * 0.95 if vj == "right" else 0), vy - size * 0.7, vx + (0 if vj == "right" else len(value) * size * 0.95), vy + size * 0.7)

    def power(self, net, x, y, d):
        """A supply symbol at (x, y) drawn in direction d."""
        symname, sdef = power_symbol(net)
        base = (0, 1) if net == "GND" else (0, -1)
        r = next(a for a in (0, 90, 180, 270) if rot(base, a) == d)
        self.npwr += 1
        ref = "#PWR_%s%03d" % (self.key.upper(), self.npwr)
        tx, ty = x + d[0] * (2.6 if net == "GND" else 3.4), y
        j = "left" if d[0] > 0 else "right" if d[0] < 0 else "left"
        if d[0] == 0: tx, ty = x + (1.9 if net == "GND" else 0.9), y + d[1] * (1.6 if net == "GND" else 3.0)
        # a field of a turned symbol is stored turned with it: keep the text reading left to right
        va = 90 if r in (90, 270) else 0
        self.symbol(symname, sdef, ref, net, x, y, r, fields={"value": (tx, ty, j, va), "ref": (x, y, "left", 0), "size": 1.0, "ref_hidden": True})
        if d[0]: self.rect("power", x, y - 1.0, x + d[0] * (3.6 + len(net) * 1.0), y + 1.0)
        else: self.rect("power", x - 1.5, y, x + 1.9 + len(net) * 1.0, y + d[1] * 3.6)

class Drawing:
    def __init__(self, parts):
        self.parts = parts
        self.sheets = {}
        self.sym = {ref: choose_symbol(ref, p) for ref, p in parts.items()}
        for ref, (name, sdef) in self.sym.items():
            have = {n for _, n, *_ in symbol_pins(sdef)}
            if have != set(parts[ref]["pads"]):
                sys.exit("%s: symbol %s has pins %s, the board has pads %s" % (ref, name, sorted(have - set(parts[ref]["pads"])),
                                                                               sorted(set(parts[ref]["pads"]) - have)))
        self.joints, self.second = set(), False
        self.placed = set()          # (ref, unit)
        self.done = set()            # (ref, pad) pins already wired by a group

    # where a pin of a placed symbol ends, and which way it points out of the symbol
    def pins_at(self, ref, unit, x, y, r):
        out = {}
        for u, n, name, px, py, a in symbol_pins(self.sym[ref][1]):
            if u not in (0, unit): continue
            dx, dy = rot((px, -py), r)
            ox, oy = rot((-round(math.cos(math.radians(a))), round(math.sin(math.radians(a)))), r)
            out[n] = (round(x + dx, 2), round(y + dy, 2), (ox, oy))
        return out

    def units(self, ref): return sorted({u for u, *_ in symbol_pins(self.sym[ref][1]) if u}) or [1]

    def finish_pin(self, sh, ref, pad, x, y, d):
        """The default end of a pin: a supply symbol, or a short wire carrying the net name."""
        if (ref, pad) in self.done: return
        self.done.add((ref, pad))
        net = self.parts[ref]["pads"][pad]
        if net in POWER:
            if d[0]:
                sh.wire(x, y, x + d[0] * G, y); x += d[0] * G
            sh.power(net, x, y, d)
        elif net not in JOINT:
            sh.wire(x, y, x + d[0] * G, y + d[1] * G)
            sh.flag(net, x + d[0] * G, y + d[1] * G, d, "%s.%s" % (ref, pad))
        else:
            L = stub_len(net)
            sh.wire(x, y, x + d[0] * L, y + d[1] * L)
            sh.label(net, x + d[0] * L, y + d[1] * L, d, "%s.%s" % (ref, pad))

    def place(self, sh, ref, unit, x, y, r=0, fields=None, finish=True):
        if ref not in self.parts: sys.exit("layout places %s, which the board does not have" % ref)
        if (ref, unit) in self.placed: sys.exit("layout places %s unit %d twice" % (ref, unit))
        self.placed.add((ref, unit))
        name, sdef = self.sym[ref]
        x0, y0, x1, y1 = body_box(sdef, unit)
        c = [rot((x0, -y0), r), rot((x1, -y1), r)]
        bx0, bx1 = sorted((x + c[0][0], x + c[1][0])); by0, by1 = sorted((y + c[0][1], y + c[1][1]))
        sh.rect("body " + ref, bx0, by0, bx1, by1)
        value = self.parts[ref]["value"]
        if fields is None:
            fields = {"ref": (bx0, by0 - 1.6, "left", 0), "value": (bx0, by1 + 1.8, "left", 0)}
            if any(a in (90, 270) for *_, a in symbol_pins(sdef)) and r == 0:      # supply pins leave through the middle: keep clear of them
                fields = {"ref": (bx0, by0 - 1.6, "left", 0), "value": (x + 1.6, by1 + 1.6, "left", 0)}
            if name == "Device:R_Pack04_SIP":
                fields = {"ref": (bx0, by0 - 1.4, "left", 0), "value": (bx0 + 6.0, by0 - 1.4, "left", 0), "size": 1.0}
            if name == "fujibench:R_Potentiometer":
                fields = {"ref": (bx0 - 1.0, y - 1.0, "right", 0), "value": (bx0 - 1.0, y + 1.0, "right", 0), "size": 1.0}
            if len(symbol_pins(sdef)) <= 3 or name in ("74xx:74LS08", "74xx:74LS14", "4xxx:4050", "Amplifier_Operational:LM358"):
                fields = {"ref": (bx0 + 1.0, by0 - 0.6, "left", 0), "value": (bx0 + 1.0, by1 + 1.0, "left", 0), "size": 1.0}
            if name.startswith("fujibench:Q_"):
                fields = {"ref": (bx1 + 1.6, y - 1.0, "left", 0), "value": (bx1 + 1.6, y + 1.0, "left", 0), "size": 1.0}
        sh.symbol(name, sdef, ref, value, x, y, r, unit, fields, self.parts[ref]["footprint"])
        pins = self.pins_at(ref, unit, x, y, r)
        if finish:
            for pad, (px, py, d) in sorted(pins.items(), key=lambda kv: natural(kv[0])):
                self.finish_pin(sh, ref, pad, px, py, d)
        return pins

    def two_pin(self, sh, ref, x, y, first_dir, first_pad):
        """Place a two-pin part centered at (x, y) so that first_pad points in first_dir. Returns its pins."""
        if self.sym[ref][0] not in TWO_PIN: sys.exit("%s is not a two-pin part; place it by position" % ref)
        for r in (0, 90, 180, 270):
            pins = self.pins_at(ref, 1, x, y, r)
            if pins[first_pad][2] == first_dir: break
        horiz = first_dir[0] != 0
        low = 3.5 if self.sym[ref][0] == "Device:Crystal" else 2.4
        if horiz: f = {"ref": (x - 0.4, y + low, "right", 90 if r in (90, 270) else 0), "value": (x + 0.4, y + low, "left", 90 if r in (90, 270) else 0), "size": 1.0}
        else: f = {"ref": (x + 1.9, y - 0.9, "left", 90 if r in (90, 270) else 0), "value": (x + 1.9, y + 0.9, "left", 90 if r in (90, 270) else 0), "size": 1.0}
        return self.place(sh, ref, 1, x, y, r, f, finish=False)

    def order(self, ref, prefer_power):
        """(pad a, pad b) of a two-pin part: b is the supply side when it has one."""
        pads = self.parts[ref]["pads"]
        a, b = sorted(pads, key=natural)
        if ref.endswith("~"): a, b = b, a
        pa, pb = pads[a] in POWER, pads[b] in POWER
        if pa and not pb: a, b = b, a
        elif pa and pb and pads[a] == "GND": a, b = b, a
        return a, b

    def column(self, sh, x, y, refs, pitch=3 * G):
        """Two-pin parts lying across the page, one under another; supply ends share a rail on the right."""
        rail_x = x + 3.81 + 2 * G
        runs, prev = [], None
        for i, ref in enumerate(refs):
            flip = ref.endswith("~"); ref = ref.rstrip("~")
            a, b = self.order(ref, True)
            if flip and self.parts[ref]["pads"][b] not in POWER: a, b = b, a
            yy = y + i * pitch
            pins = self.two_pin(sh, ref, x, yy, (-1, 0), a)
            self.finish_pin(sh, ref, a, *pins[a])
            net = self.parts[ref]["pads"][b]
            if net in POWER:
                self.done.add((ref, b))
                sh.wire(pins[b][0], yy, rail_x + (2 * G if net == "GND" else 0), yy)
                if prev and prev[0] == net and prev[2] == i - 1: prev[1].append(yy); prev[2] = i
                else:
                    prev = [net, [yy], i]; runs.append(prev)
            else:
                self.finish_pin(sh, ref, b, *pins[b]); prev = None
        for net, ys, _ in runs:
            up = net != "GND"            # the ground rail runs one step to the right of the supply rail
            rx = rail_x if up else rail_x + 2 * G
            end = ys[0] - G if up else ys[-1] + G
            sh.wire(rx, min(ys[0], end), rx, max(ys[-1], end))
            for yy in (ys if up else ys[:-1])[1 if up else 0:] + ([] if up else ys[-1:]): sh.junction(rx, yy)
            if up: sh.junction(rx, ys[0])
            sh.power(net, rx, end, (0, -1) if up else (0, 1))

    def row(self, sh, x, y, refs, pitch=5 * G):
        """Two-pin parts standing up, side by side; supply ends share a rail above and below."""
        top_y, bot_y = y - 3.81 - G, y + 3.81 + G
        runs = {0: [], 1: []}; prev = {0: None, 1: None}
        for i, ref in enumerate(refs):
            flip = ref.endswith("~"); ref = ref.rstrip("~")
            pads = self.parts[ref]["pads"]
            a, b = sorted(pads, key=natural)                  # a on top
            if pads[a] == "GND" or (pads[b] in POWER and pads[b] != "GND") or flip: a, b = b, a
            xx = x + i * pitch
            pins = self.two_pin(sh, ref, xx, y, (0, -1), a)
            for side, pad, ry in ((0, a, top_y), (1, b, bot_y)):
                net = pads[pad]
                if net in POWER and (net == "GND") == (side == 1):
                    self.done.add((ref, pad))
                    sh.wire(xx, pins[pad][1], xx, ry)
                    p = prev[side]
                    if p and p[0] == net and p[2] == i - 1: p[1].append(xx); p[2] = i
                    else:
                        prev[side] = [net, [xx], i]; runs[side].append(prev[side])
                else:
                    self.finish_pin(sh, ref, pad, *pins[pad]); prev[side] = None
        for side in (0, 1):
            ry = top_y if side == 0 else bot_y
            for net, xs, _ in runs[side]:
                sh.wire(xs[0] - G, ry, xs[-1], ry)
                for xx in xs[:-1]: sh.junction(xx, ry)
                sh.power(net, xs[0] - G, ry, (0, -1) if side == 0 else (0, 1))

    def chain(self, sh, x, y, refs):
        """Two-pin parts in a line, left to right; neighbors that share a net are wired together."""
        cx, prev = x, None       # prev: (pad position of the open right end, net)
        for i, ref in enumerate(refs):
            ref = ref.rstrip("~")
            pads = self.parts[ref]["pads"]
            a, b = sorted(pads, key=natural)
            nxt = refs[i + 1].rstrip("~") if i + 1 < len(refs) else None
            if prev and pads[b] == prev[1] and pads[a] != prev[1]: a, b = b, a
            elif not prev and nxt and pads[a] in self.parts[nxt]["pads"].values() and pads[b] not in self.parts[nxt]["pads"].values(): a, b = b, a
            elif not prev and refs[i].endswith("~"): a, b = b, a
            if prev and pads[a] != prev[1]: sys.exit("chain: %s does not continue net %s" % (ref, prev[1]))
            if not prev and i: cx += 3.81 * 2 + 2 * (G + 12 * 1.12 + 3.6)       # the chain is broken by a net that leaves the sheet
            if prev:
                L = stub_len(prev[1]); cx = prev[0] + L + 3.81
            pins = self.two_pin(sh, ref, cx, y, (-1, 0), a)
            if prev:
                sh.wire(prev[0], y, pins[a][0], y); sh.label(prev[1], pins[a][0], y, (1, 0), ref + "." + a)
                self.done.add((ref, a))
            else: self.finish_pin(sh, ref, a, *pins[a])
            if nxt and pads[b] in self.parts[nxt]["pads"].values() and pads[b] not in POWER and (pads[b] in JOINT or not self.second):
                self.joints.add(pads[b])
                prev = (pins[b][0], pads[b]); self.done.add((ref, b))
            else:
                self.finish_pin(sh, ref, b, *pins[b]); prev = None

    def flags(self, sh, x, y):
        sdef = library_symbol("power", "PWR_FLAG")
        for i, net in enumerate(POWER):
            xx = x + i * 6 * G
            sh.symbols["power:PWR_FLAG"] = sdef
            sh.items.append(["symbol", ["lib_id", Q("power:PWR_FLAG")], ["at", num(xx), num(y), "0"], ["unit", "1"],
                             ["exclude_from_sim", "no"], ["in_bom", "no"], ["on_board", "no"], ["dnp", "no"], ["uuid", uid(sh.key, "flag", net)],
                             ["property", Q("Reference"), Q("#FLG%02d" % (i + 1)), ["at", num(xx), num(y), "0"], font(hide=True)],
                             ["property", Q("Value"), Q("PWR_FLAG"), ["at", num(xx), num(y), "0"], font(hide=True)],
                             ["property", Q("Footprint"), Q(""), ["at", num(xx), num(y), "0"], font(hide=True)],
                             ["instances", ["project", Q(PROJECT), ["path", Q(sh.path), ["reference", Q("#FLG%02d" % (i + 1))], ["unit", "1"]]]]])
            sh.wire(xx, y, xx + 2 * G, y)
            sh.power(net, xx + 2 * G, y, (0, 1) if net == "GND" else (0, -1))

def title_block(sheet_title):
    v = LAYOUT.VERIFICATION
    return ["title_block", ["title", Q(LAYOUT.TITLE)], ["rev", Q(LAYOUT.REVISION)], ["company", Q("fujibench.com")],
            ["comment", "1", Q(sheet_title)], ["comment", "2", Q(v[0])], ["comment", "3", Q(v[1])],
            ["comment", "4", Q(LAYOUT.SOURCE)]]

def drawing_sheet():
    t = lambda text, x, y, size, bold=False, just=None: ["tbtext", Q(text), ["name", Q("")], ["pos", num(x), num(y)],
        ["font", ["size", num(size), num(size)]] + (["bold"] if bold else [])] + ([["justify", just]] if just else [])
    return ["kicad_wks", ["version", "20220228"], ["generator", Q("fujibench")],
            ["setup", ["textsize", "1.5", "1.5"], ["linewidth", "0.15"], ["textlinewidth", "0.15"],
             ["left_margin", "8"], ["right_margin", "8"], ["top_margin", "8"], ["bottom_margin", "8"]],
            ["rect", ["name", Q("")], ["start", "0", "0", "ltcorner"], ["end", "0", "0"], ["linewidth", "0.3"]],
            ["rect", ["name", Q("")], ["start", "170", "30"], ["end", "0", "0"], ["linewidth", "0.3"]],
            ["line", ["name", Q("")], ["start", "170", "20"], ["end", "0", "20"]],
            ["line", ["name", Q("")], ["start", "170", "9"], ["end", "0", "9"]],
            ["line", ["name", Q("")], ["start", "38", "30"], ["end", "38", "20"]],
            t("${TITLE}", 167, 26, 2.6, True), t("fujibench.com", 35, 25, 2.2, True),
            t("${COMMENT1}", 167, 14.5, 2.2, True), t("Rev ${REVISION}", 35, 14.5, 1.6), t("Sheet ${#} of ${##}", 17, 14.5, 1.3),
            t("${COMMENT2}", 167, 6.2, 1.3), t("${COMMENT3}", 167, 3.0, 1.3), t("${COMMENT4}", 167, 21.7, 1.1)]

def build():
    """Two passes: the first finds which nets are drawn on more than one sheet, the second draws."""
    SHARED.clear(); JOINT.clear()
    _, sheets, joints = build_once(False)
    count = {}
    for sh, _ in sheets:
        for n in sh.nets: count[n] = count.get(n, 0) + 1
    SHARED.update(n for n, c in count.items() if c > 1)
    JOINT.update(joints - SHARED)
    return build_once(True)[:2]

def build_once(second):
    parts = read_board(BOARD)
    dr = Drawing(parts)
    dr.second = second
    root_uuid = uid("root")
    sheets = []
    for n, spec in enumerate(LAYOUT.SHEETS):
        sh = Sheet(spec["key"], spec["title"], spec.get("paper", "A3"), "/%s/%s" % (root_uuid, uid("sheet", spec["key"])))
        sheets.append((sh, spec))
        for item in spec["items"]:
            op = item[0]
            if op == "place":
                _, what, x, y, *rest = item
                ref, _, unit = what.partition(":")
                units = [int(unit)] if unit else dr.units(ref)
                step = rest[1] if len(rest) > 1 else 0
                for k, u in enumerate(units): dr.place(sh, ref, u, x * G, (y + k * step) * G, rest[0] if rest else 0)
            elif op == "col": dr.column(sh, item[1] * G, item[2] * G, item[3].split(), *( [item[4] * G] if len(item) > 4 else []))
            elif op == "row": dr.row(sh, item[1] * G, item[2] * G, item[3].split(), *( [item[4] * G] if len(item) > 4 else []))
            elif op == "chain": dr.chain(sh, item[1] * G, item[2] * G, item[3].split())
            elif op == "decoupling":
                # every capacitor from a supply rail to ground that nothing else placed, one row per rail
                listed = {r.rstrip("~").partition(":")[0] for s in LAYOUT.SHEETS for it in s["items"] if it[0] != "decoupling" and it[0] != "note"
                          for r in (it[3].split() if it[0] in ("col", "row", "chain") else [it[1]] if it[0] == "place" else [])}
                yy = item[2]
                for rail in POWER[1:]:
                    caps = sorted((r for r, p in parts.items() if r.startswith("C") and r[1].isdigit() and r not in listed and
                                   set(p["pads"].values()) == {rail, "GND"}), key=natural)
                    per = item[3]
                    for k in range(0, len(caps), per):
                        dr.row(sh, item[1] * G, yy * G, caps[k:k + per]); yy += item[4]
            elif op == "note": sh.note(item[3], item[1] * G, item[2] * G, *item[4:])
            elif op == "flags": dr.flags(sh, item[1] * G, item[2] * G)
            else: sys.exit("layout: unknown item %r" % (op,))
    missing = sorted(((r, u) for r in parts for u in dr.units(r) if (r, u) not in dr.placed), key=lambda t: natural(t[0]))
    if missing: sys.exit("the layout does not place: " + " ".join("%s:%d" % m for m in missing))
    undone = [(r, p) for r in parts for p in parts[r]["pads"] if (r, p) not in dr.done]
    if undone: sys.exit("pins not drawn: %r" % undone[:20])
    return root_uuid, sheets, dr.joints

def sheet_file(sh, sheet_uuid):
    lib = ["lib_symbols"] + [sh.symbols[k] for k in sorted(sh.symbols)]
    return ["kicad_sch", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")],
            ["uuid", sheet_uuid], ["paper", Q(sh.paper)], title_block(sh.title), lib] + sh.items

def check(sheets):
    bad = 0
    for sh, _ in sheets:
        W, H = PAGES[sh.paper]
        rs = sh.rects
        for o, x0, y0, x1, y1 in rs:
            if x0 < 10 or y0 < 10 or x1 > W - 10 or y1 > H - 10 or (x1 > W - 180 and y1 > H - 40):
                print("%s: off the page or in the title block: %s (%.0f,%.0f)-(%.0f,%.0f)" % (sh.key, o, x0, y0, x1, y1)); bad += 1
        for i in range(len(rs)):
            for j in range(i + 1, len(rs)):
                a, b = rs[i], rs[j]
                if a[0].split()[-1].split(".")[0] == b[0].split()[-1].split(".")[0]: continue
                if a[1] < b[3] - 0.05 and b[1] < a[3] - 0.05 and a[2] < b[4] - 0.05 and b[2] < a[4] - 0.05:
                    print("%s: overlap %s (%.0f,%.0f) / %s (%.0f,%.0f)" % (sh.key, a[0], a[1], a[2], b[0], b[1], b[2])); bad += 1
    print("%d layout findings" % bad)

def main():
    root_uuid, sheets = build()
    if "--check" in sys.argv: return check(sheets)
    custom = {}
    files = {}
    root = ["kicad_sch", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")],
            ["uuid", root_uuid], ["paper", Q("A4")], title_block("SHEET INDEX"), ["lib_symbols"]]
    for i, (sh, spec) in enumerate(sheets):
        su = uid("sheet", sh.key)
        fname = "%s_%s.kicad_sch" % (PROJECT, sh.key)
        files[fname] = dump(sheet_file(sh, uid("file", sh.key))) + "\n"
        for k, v in sh.symbols.items():
            if k.startswith("fujibench:"): custom[k] = v
        x, y = 30 + (i % 4) * 62, 45 + (i // 4) * 60
        root.append(["sheet", ["at", num(x), num(y)], ["size", "50", "36"], ["fields_autoplaced", "yes"],
                     ["stroke", ["width", "0.2"], ["type", "solid"]], ["fill", ["color", "0", "0", "0", "0.0000"]], ["uuid", su],
                     ["property", Q("Sheetname"), Q(sh.title), ["at", num(x), num(y - 1), "0"], font(1.27, justify="left bottom")],
                     ["property", Q("Sheetfile"), Q(fname), ["at", num(x), num(y + 37.5), "0"], font(1.0, hide=True, justify="left top")],
                     ["instances", ["project", Q(PROJECT), ["path", Q("/" + root_uuid), ["page", Q(str(i + 2))]]]]])
        ty = y + 6
        for line in spec.get("summary", []):
            root.append(["text", Q(line), ["exclude_from_sim", "no"], ["at", num(x + 2.5), num(ty), "0"],
                         ["effects", ["font", ["size", "1.1", "1.1"]], ["justify", "left", "bottom"]], ["uuid", uid("rt", sh.key, line)]])
            ty += 2.4
    root.append(["sheet_instances", ["path", Q("/"), ["page", Q("1")]]])
    files[PROJECT + ".kicad_sch"] = dump(root) + "\n"
    symlib = ["kicad_symbol_lib", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")]]
    for k in sorted(custom):
        s = copy.deepcopy(custom[k]); s[1] = Q(k.split(":")[1]); symlib.append(s)
    files["fujibench.kicad_sym"] = dump(symlib) + "\n"
    files["fujibench.kicad_wks"] = dump(drawing_sheet()) + "\n"
    once = {"sym-lib-table": '(sym_lib_table\n  (version 7)\n  (lib (name "fujibench")(type "KiCad")(uri "${KIPRJMOD}/fujibench.kicad_sym")(options "")(descr "Atari chips and renumbered parts"))\n)\n',
            PROJECT + ".kicad_pro": json.dumps({"meta": {"filename": PROJECT + ".kicad_pro", "version": 1},
                                                "schematic": {"page_layout_descr_file": "fujibench.kicad_wks", "legacy_lib_dir": "", "legacy_lib_list": []},
                                                "sheets": [], "text_variables": {}}, indent=2) + "\n"}
    for name, text in once.items():
        if not os.path.exists(os.path.join(DIR, name)): files[name] = text
    for name, text in files.items():
        open(os.path.join(DIR, name), "w").write(text)
    nets = {n for p in dr_parts(sheets).values() for n in p["pads"].values()}
    print("%d parts, %d nets, %d sheets written to %s" % (len(dr_parts(sheets)), len(nets), len(sheets), DIR))

_parts = None
def dr_parts(_):
    global _parts
    if _parts is None: _parts = read_board(BOARD)
    return _parts

if __name__ == "__main__":
    main()
