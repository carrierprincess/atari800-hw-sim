#!/usr/bin/env python3
"""Build the Atari 800 motherboard as a KiCad project from hardware/atari800/circuit.json.

usage: make_atari800_kicad.py sch   hardware/atari800/atari800.kicad_sch
       make_atari800_kicad.py pcb   hardware/atari800/atari800.kicad_pcb   (placed, not routed)
       make_atari800_kicad.py check exported.net      (a netlist exported from the schematic)
       make_atari800_kicad.py dsn   hardware/atari800/atari800.kicad_pcb out.dsn
       make_atari800_kicad.py ses   hardware/atari800/atari800.kicad_pcb in.ses

circuit.json is the transcription of Atari's documents (400/800 PAL Field Service Manual):
every part with its reference designator, value and the net on each pin from the motherboard
schematic (Figure 2-6), and each part's position measured from the component location drawing
(Figure 2-5). hardware/atari800/NOTES.md says where each fact comes from and what is uncertain.

Atari's copper is not reproduced: no artwork of this board is known. The board this script writes
is placed from Atari's drawing and has to be routed anew.

Symbols and footprints come from the KiCad libraries and from the Atari library by binkul
(github.com/binkul/Atari_KiCad_libraries) for the cartridge sockets. The 0.156 inch card edge
sockets have no library footprint; this script writes them to hardware/atari800/atari800.pretty."""
import json, os, re, sys, uuid

SYMS = "/usr/share/kicad/symbols"
FPS = "/usr/share/kicad/footprints"
ATARI_FPS = "/home/user/dev/vendor/Atari_KiCad_libraries/Atari.pretty"
HERE = os.path.dirname(os.path.abspath(__file__))
DIR = os.path.join(HERE, "..", "hardware", "atari800")
CIRCUIT = json.load(open(os.path.join(DIR, "circuit.json")))

TITLE = "Atari 800 motherboard (reproduction)"
COMMENTS = ["Reproduction of the Atari 800 motherboard from Atari's service documentation",
            "Parts, values, designators, nets and placement: 400/800 PAL Field Service Manual, Figures 2-5 and 2-6",
            "The routing is new. Atari's artwork is not known; the copper on this board is not Atari's.",
            "Board outline and hole positions are estimates. See NOTES.md."]

PX_PER_INCH = CIRCUIT["placement"]["scale_px_per_inch"]
EXTENT = CIRCUIT["placement"]["extent_px"]          # x0, y0, x1, y1 of everything drawn in Figure 2-5
MARGIN = 5.0                                         # mm of board beyond the drawn parts: an estimate
ORIGIN = (30.0, 30.0)
EDGE_PITCH = 3.96                                    # 0.156 inch card edge sockets
EDGE_ROWS = 5.08                                     # row spacing of the socket tails: an estimate

# ------------------------------------------------------------------------------------------
# What each part is
# ------------------------------------------------------------------------------------------
ALNUM = "ABCDEFHJKLMNPRSTUVWXYZ"                     # card edge lettering: no G, I, O, Q
def edge_pins(n):
    letters = list(ALNUM[:n]) if n <= 22 else list(ALNUM) + [c + c for c in ALNUM[:n - 22]]
    return [str(i) for i in range(1, n + 1)], letters

DIP = {8: "Package_DIP:DIP-8_W7.62mm_Socket", 14: "Package_DIP:DIP-14_W7.62mm_Socket",
       16: "Package_DIP:DIP-16_W7.62mm_Socket", 40: "Package_DIP:DIP-40_W15.24mm_Socket"}
R_AXIAL = "Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P10.16mm_Horizontal"
C_AXIAL = "Capacitor_THT:C_Axial_L3.8mm_D2.6mm_P10.00mm_Horizontal"
SPECIAL = {
    "A101": ("fujibench:POKEY", DIP[40]), "A102": ("fujibench:PIA_6520", DIP[40]),
    "A103": ("4xxx:4050", DIP[16]), "A104": ("fujibench:Transistor_Array_14", DIP[14]),
    "Z101": ("74xx:74LS42", DIP[16]), "Z102": ("74xx:74LS32", DIP[14]),
    "Z103": ("4xxx:4051", DIP[16]), "Z104": ("4xxx:4051", DIP[16]),
    "Z105": ("74xx:74LS243", DIP[14]), "Z106": ("74xx:74LS243", DIP[14]),
    "R129": ("Device:R_Network09", "Resistor_THT:R_Array_SIP10"),
    "R158": ("Device:R_Network09", "Resistor_THT:R_Array_SIP10"),
    "J101": ("fujibench:Card_Edge_28_56", "atari800:CardEdge_Socket_2x28_P3.96mm"),
    "J102": ("fujibench:Card_Edge_22_44", "atari800:CardEdge_Socket_2x22_P3.96mm"),
    "J103": ("fujibench:Card_Edge_22_44", "atari800:CardEdge_Socket_2x22_P3.96mm"),
    "J104": ("fujibench:Card_Edge_22_44", "atari800:CardEdge_Socket_2x22_P3.96mm"),
    "J107": ("fujibench:Card_Edge_22_44", "atari800:CardEdge_Socket_2x22_P3.96mm"),
    "J108": ("fujibench:Card_Edge_15_30", "Atari:Cartridge_Slot"),
    "J109": ("fujibench:Card_Edge_15_30", "Atari:Cartridge_Slot"),
    "J105": ("Connector_Generic:Conn_01x02", "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Horizontal"),
    "J106": ("Connector_Generic:Conn_01x18", "Connector_PinHeader_2.54mm:PinHeader_1x18_P2.54mm_Vertical"),
    "J115": ("Connector_Generic:Conn_01x22", "Connector_PinHeader_2.54mm:PinHeader_1x22_P2.54mm_Vertical"),
    "X101": ("Device:Crystal", "Crystal:Crystal_HC18-U_Horizontal"),
    "C199": ("Device:C_Polarized", "Capacitor_THT:CP_Axial_L10.0mm_D4.5mm_P15.00mm_Horizontal"),
    "C179": ("Device:C_Polarized", "Capacitor_THT:CP_Radial_D5.0mm_P2.50mm"),
    "L101": ("Device:L", "Inductor_THT:L_Radial_D7.5mm_P5.00mm_Fastron_07P"),
    "L102": ("Device:L", "Inductor_THT:L_Axial_L7.0mm_D3.3mm_P10.16mm_Horizontal_Fastron_MICC"),
}
for _j in ("J110", "J111", "J112", "J113"):
    SPECIAL[_j] = ("Connector:DE9_Pins",
                   "Connector_Dsub:DSUB-9_Pins_Horizontal_P2.77x2.84mm_EdgePinOffset9.40mm")
PNP = {"Q102", "Q103", "Q107"}                       # 2N3906; the others are 2N3904 and one 2N3563

def kind(ref, npins):
    """(schematic symbol, footprint) for a part."""
    if ref in SPECIAL: return SPECIAL[ref]
    if ref == "J114":
        return ("Connector_Generic:Conn_01x%02d" % npins,
                "Connector_PinHeader_2.54mm:PinHeader_1x%02d_P2.54mm_Vertical" % npins)
    if ref.startswith("CR"): return ("Device:D", "Diode_THT:D_DO-35_SOD27_P10.16mm_Horizontal")
    if ref.startswith("R"): return ("Device:R", R_AXIAL)
    if ref.startswith("C"): return ("Device:C", C_AXIAL)
    if ref.startswith("L"):
        return ("Device:FerriteBead", "Inductor_THT:L_Axial_L5.3mm_D2.2mm_P10.16mm_Horizontal_Vishay_IM-1")
    if ref.startswith("Q"):
        return ("Transistor_BJT:2N3906" if ref in PNP else "Transistor_BJT:2N3904",
                "Package_TO_SOT_THT:TO-92_Inline")
    sys.exit("%s: no symbol or footprint is known for this part" % ref)

# Names printed in Atari's symbols, for the parts drawn here as plain boxes.
POKEY_PINS = {1: "VSS", 2: "D3", 3: "D4", 4: "D5", 5: "D6", 6: "D7", 7: "PHI2", 8: "P6", 9: "P7", 10: "P4",
              11: "P5", 12: "P2", 13: "P3", 14: "P0", 15: "P1", 16: "KR2", 17: "VCC", 18: "K5", 19: "K4",
              20: "K3", 21: "K2", 22: "K1", 23: "K0", 24: "SID", 25: "KR1", 26: "BCLK", 27: "OCLK", 28: "SOD",
              29: "IRQ", 30: "CS0", 31: "CS1", 32: "R/W", 33: "A3", 34: "A2", 35: "A1", 36: "A0", 37: "AUD",
              38: "D0", 39: "D1", 40: "D2"}
PIA_PINS = {1: "VSS", 2: "PA0", 3: "PA1", 4: "PA2", 5: "PA3", 6: "PA4", 7: "PA5", 8: "PA6", 9: "PA7",
            10: "PB0", 11: "PB1", 12: "PB2", 13: "PB3", 14: "PB4", 15: "PB5", 16: "PB6", 17: "PB7", 18: "CB1",
            19: "CB2", 20: "VCC", 21: "R/W", 22: "CS0", 23: "CS2", 24: "CS1", 25: "ENABLE", 26: "D7", 27: "D6",
            28: "D5", 29: "D4", 30: "D3", 31: "D2", 32: "D1", 33: "D0", 34: "RESET", 35: "RS0", 36: "RS1",
            37: "IRQB", 38: "IRQA", 39: "CA2", 40: "CA1"}

def box_pins(symname):
    """(left column, right column) of (number, name) for a symbol this script draws."""
    name = symname.split(":")[1]
    if name == "POKEY": t = POKEY_PINS
    elif name == "PIA_6520": t = PIA_PINS
    elif name == "Transistor_Array_14": t = {i: str(i) for i in range(1, 15)}
    else:
        n = int(name.split("_")[2])
        nums, letters = edge_pins(n)
        return [(p, p) for p in letters], [(p, p) for p in nums]
    n = len(t)
    return ([(str(i), t[i]) for i in range(1, n // 2 + 1)],
            [(str(i), t[i]) for i in range(n, n // 2, -1)])

# ------------------------------------------------------------------------------------------
# The circuit
# ------------------------------------------------------------------------------------------
PARTS = []      # (ref, symbol, value, footprint, {pin number: net or None})
def _order(ref):
    m = re.match(r"([A-Z]+)(\d+)", ref)
    return (m.group(1), int(m.group(2)))
for _ref in sorted(CIRCUIT["parts"], key=_order):
    _p = CIRCUIT["parts"][_ref]
    _sym, _fp = kind(_ref, len(_p["pins"]))
    PARTS.append((_ref, _sym, _p["value"], _fp, dict(_p["pins"])))
POWER_FLAGS = CIRCUIT["power_nets"]
POWER_NETS = CIRCUIT["power_nets"]

# ------------------------------------------------------------------------------------------
# KiCad s-expressions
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
            if item[0] == "property":
                out.append(own.pop(item[1], item))
            elif item[0] == "symbol":
                out.append(["symbol", Q(name + item[1][len(parent[1]):])] + item[2:])
            else:
                out.append(item)
        return out
    return ["symbol", Q("%s:%s" % (lib, name))] + sym[2:]

def box_symbol(symname):
    """A plain box: one column of pins down each side, named as Atari's drawing names them."""
    name = symname.split(":")[1]
    left, right = box_pins(symname)
    rows = max(len(left), len(right))
    top = 2.54 * (rows + 1) / 2
    f = lambda hide: ["effects", ["font", ["size", "1.27", "1.27"]]] + ([["hide", "yes"]] if hide else [])
    sym = ["symbol", Q(symname), ["exclude_from_sim", "no"], ["in_bom", "yes"], ["on_board", "yes"],
           ["property", Q("Reference"), Q("J" if name.startswith("Card") else "A"), ["at", "0", "%.2f" % (top + 2.54), "0"], f(0)],
           ["property", Q("Value"), Q(name), ["at", "0", "%.2f" % (-top - 2.54), "0"], f(0)],
           ["property", Q("Footprint"), Q(""), ["at", "0", "0", "0"], f(1)],
           ["property", Q("Datasheet"), Q(""), ["at", "0", "0", "0"], f(1)],
           ["property", Q("Description"), Q(name.replace("_", " ")), ["at", "0", "0", "0"], f(1)]]
    body = ["symbol", Q(name + "_0_1"),
            ["rectangle", ["start", "-10.16", "%.2f" % top], ["end", "10.16", "%.2f" % -top],
             ["stroke", ["width", "0.254"], ["type", "default"]], ["fill", ["type", "background"]]]]
    pins = ["symbol", Q(name + "_1_1")]
    for side, col in ((0, left), (1, right)):
        for i, (number, pname) in enumerate(col):
            y = top - 2.54 * (i + 1)
            pins.append(["pin", "passive", "line", ["at", "%.2f" % (-12.7 if side == 0 else 12.7), "%.2f" % y,
                                                   "0" if side == 0 else "180"], ["length", "2.54"],
                         ["name", Q(pname), f(0)], ["number", Q(number), f(0)]])
    return sym + [body, pins]

def symbol_def(symname):
    lib, name = symname.split(":")
    return box_symbol(symname) if lib == "fujibench" else library_symbol(lib, name)

def symbol_pins(sdef):
    """[(unit, number, name, x, y, angle)] for the normal body style."""
    out = []
    for sub in find(sdef, "symbol"):
        unit, style = sub[1].rsplit("_", 2)[1:]
        if style == "2": continue
        for p in find(sub, "pin"):
            at = first(p, "at")
            out.append((int(unit), str(first(p, "number")[1]), str(first(p, "name")[1]),
                        float(at[1]), float(at[2]), int(float(at[3])) if len(at) > 3 else 0))
    return out

def resolve(ref, sdef, pins):
    """pin number -> net (None = not connected). Every pin of the symbol must be in the table."""
    out, used = {}, set()
    for unit, num, name, *_ in symbol_pins(sdef):
        if num in pins: out[num] = pins[num]; used.add(num)
        else: sys.exit("%s: pin %s (%s) is not in circuit.json" % (ref, num, name))
    extra = {p for p in set(pins) - used if pins[p] is not None}     # a pin with no net that the symbol omits is fine
    if extra: sys.exit("%s: circuit.json has pins the symbol does not: %s" % (ref, sorted(extra)))
    return out

_defs = {}
def netlist():
    """{net: {(ref, pin number)}} for the whole circuit, and each part's resolved pins."""
    nets, resolved = {}, {}
    for ref, sym, value, fp, pins in PARTS:
        if sym not in _defs: _defs[sym] = symbol_def(sym)
        r = resolve(ref, _defs[sym], pins)
        resolved[ref] = r
        for num, net in r.items():
            if net is not None: nets.setdefault(net, set()).add((ref, num))
    return nets, resolved

# ------------------------------------------------------------------------------------------
# Schematic
# ------------------------------------------------------------------------------------------
def uid(): return Q(str(uuid.uuid4()))
def num(v):
    s = "%.2f" % v
    return s.rstrip("0").rstrip(".") if "." in s else s

def title_block():
    return ["title_block", ["title", Q(TITLE)], ["rev", Q("0.1")], ["company", Q("fujibench.com")]] + \
           [["comment", str(i + 1), Q(c)] for i, c in enumerate(COMMENTS)]

def make_schematic(out):
    root = str(uuid.uuid4())
    nets, resolved = netlist()
    single = {n for n, pins in nets.items() if len(pins) < 2}
    lib_symbols, items, seen = ["lib_symbols"], [], {}
    x, y, shelf = 30.0, 40.0, 0.0
    font = ["effects", ["font", ["size", "1.27", "1.27"]]]
    LABEL = {0: (180, "right"), 180: (0, "left"), 90: (270, "right"), 270: (90, "left")}

    def place(ref, symname, value, fp, table, flag_net=None):
        nonlocal x, y, shelf
        if symname not in seen:
            seen[symname] = _defs.get(symname) or symbol_def(symname)
            lib_symbols.append(seen[symname])
        sdef = seen[symname]
        sp = symbol_pins(sdef)
        units = sorted({u for u, *_ in sp if u != 0}) or [1]
        for unit in units:
            mine = [p for p in sp if p[0] in (0, unit)]
            horiz = any(p[5] in (0, 180) for p in mine)
            vert = any(p[5] in (90, 270) for p in mine)
            mx, my = (30.0 if horiz else 6.0), (30.0 if vert else 9.0)
            x0, x1 = min(p[3] for p in mine) - mx, max(p[3] for p in mine) + mx
            y0, y1 = min(-p[4] for p in mine) - my, max(-p[4] for p in mine) + my
            w, h = x1 - x0, y1 - y0
            if x + w > 1150.0: x, y, shelf = 30.0, y + shelf + 6.0, 0.0
            sx = round((x - x0) / 2.54) * 2.54
            sy = round((y - y0) / 2.54) * 2.54
            x += w + 4.0
            shelf = max(shelf, h)
            top = min(-p[4] for p in mine)
            inst = ["symbol", ["lib_id", Q(symname)], ["at", num(sx), num(sy), "0"], ["unit", str(unit)],
                    ["exclude_from_sim", "no"], ["in_bom", "yes"], ["on_board", "yes"], ["dnp", "no"], ["uuid", uid()],
                    ["property", Q("Reference"), Q(ref), ["at", num(sx), num(sy + top - 6.35), "0"], font],
                    ["property", Q("Value"), Q(value), ["at", num(sx), num(sy + top - 3.81), "0"], font],
                    ["property", Q("Footprint"), Q(fp), ["at", num(sx), num(sy), "0"],
                     ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]],
                    ["instances", ["project", Q("atari800"), ["path", Q("/" + root), ["reference", Q(ref)], ["unit", str(unit)]]]]]
            items.append(inst)
            done = set()
            for u, pnum, name, px, py, ang in mine:
                net = flag_net if flag_net else table[pnum]
                wx, wy = sx + px, sy - py
                if (wx, wy) in done: continue           # stacked pins share one label
                done.add((wx, wy))
                if net is None:
                    items.append(["no_connect", ["at", num(wx), num(wy)], ["uuid", uid()]])
                else:
                    la, just = LABEL[ang]
                    items.append(["label", Q(net), ["at", num(wx), num(wy), str(la)],
                                  ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", just, "bottom"]], ["uuid", uid()]])

    for ref, sym, value, fp, pins in PARTS:
        place(ref, sym, value, fp, resolved[ref])
    for i, net in enumerate(POWER_FLAGS):
        place("#FLG%02d" % (i + 1), "power:PWR_FLAG", "PWR_FLAG", "", None, flag_net=net)

    sch = ["kicad_sch", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")],
           ["uuid", Q(root)], ["paper", Q("A0")], title_block(),
           lib_symbols] + items + [["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    open(out, "w").write(dump(sch) + "\n")
    print("%s: %d parts, %d nets (%d with one pin only)" % (out, len(PARTS), len(nets), len(single)))

def check(netfile):
    """Compare a netlist exported from the schematic with the circuit in circuit.json."""
    want, _ = netlist()
    want = {k: v for k, v in want.items() if len(v) > 1}
    t = parse(open(netfile).read())
    got = {}
    for net in find(first(t, "nets"), "net"):
        name = str(first(net, "name")[1])
        name = name[1:] if name.startswith("/") and name[1:] in want else name
        nodes = {(str(first(n, "ref")[1]), str(first(n, "pin")[1])) for n in find(net, "node")}
        nodes = {n for n in nodes if not n[0].startswith("#")}
        if len(nodes) > 1: got[name] = nodes
    bad = 0
    for name in sorted(set(want) | set(got)):
        if want.get(name) != got.get(name):
            bad += 1
            print("DIFFERENT %s: only in circuit.json %s, only in schematic %s" % (
                name, sorted(want.get(name, set()) - got.get(name, set())),
                sorted(got.get(name, set()) - want.get(name, set()))))
    print("schematic netlist: %d nets, %d pins, %d different from circuit.json" % (
        len(got), sum(len(v) for v in got.values()), bad))
    sys.exit(1 if bad else 0)

# ------------------------------------------------------------------------------------------
# Board
# ------------------------------------------------------------------------------------------
def edge_socket_footprint(n):
    """A 0.156 inch dual-row card edge socket: letters in one row, numbers in the other."""
    nums, letters = edge_pins(n)
    name = "CardEdge_Socket_2x%02d_P3.96mm" % n
    half = (n - 1) * EDGE_PITCH / 2
    L = ['(footprint "%s" (version 20240108) (generator "fujibench") (layer "F.Cu")' % name,
         '  (descr "Card edge socket, 2x%d contacts, 3.96 mm (0.156 inch) pitch; tail row spacing is an estimate")' % n,
         '  (property "Reference" "REF**" (at 0 %.2f 0) (layer "F.SilkS") (effects (font (size 1 1) (thickness 0.15))))' % (-half - 6),
         '  (property "Value" "%s" (at 0 %.2f 0) (layer "F.Fab") (effects (font (size 1 1) (thickness 0.15))))' % (name, half + 6),
         '  (attr through_hole)']
    w, h = EDGE_ROWS / 2 + 2.2, half + 4.0
    for layer, grow, width in (("F.SilkS", 0.0, 0.12), ("F.Fab", -0.1, 0.1), ("F.CrtYd", 0.25, 0.05)):
        L.append('  (fp_rect (start %.2f %.2f) (end %.2f %.2f) (stroke (width %.2f) (type solid)) (fill none) (layer "%s"))'
                 % (-w - grow, -h - grow, w + grow, h + grow, width, layer))
    for i in range(n):                                   # contact 1 / A at the bottom, as Figure 2-5 marks them
        y = half - i * EDGE_PITCH
        for x, pin in ((-EDGE_ROWS / 2, letters[i]), (EDGE_ROWS / 2, nums[i])):
            shape = "rect" if pin == "1" else "oval"
            L.append('  (pad "%s" thru_hole %s (at %.3f %.3f) (size 2.6 1.9) (drill 1.2) (layers "*.Cu" "*.Mask"))'
                     % (pin, shape, x, y))
    L.append(")")
    os.makedirs(os.path.join(DIR, "atari800.pretty"), exist_ok=True)
    open(os.path.join(DIR, "atari800.pretty", name + ".kicad_mod"), "w").write("\n".join(L) + "\n")

def mm_of(px_x, px_y):
    k = 25.4 / PX_PER_INCH
    return (MARGIN + (px_x - EXTENT[0]) * k, MARGIN + (px_y - EXTENT[1]) * k)

def make_board(out):
    import pcbnew
    mm = lambda v: pcbnew.FromMM(float(v))
    P = lambda x, y: pcbnew.VECTOR2I(mm(ORIGIN[0] + x), mm(ORIGIN[1] + y))
    nets, resolved = netlist()
    for n in (22, 28): edge_socket_footprint(n)
    board = pcbnew.BOARD()
    board.SetCopperLayerCount(2)
    netinfo = {}
    for name in sorted(nets):
        n = pcbnew.NETINFO_ITEM(board, name)
        board.Add(n)
        netinfo[name] = n

    W, H = mm_of(EXTENT[2], EXTENT[3])
    W, H = W + MARGIN, H + MARGIN
    outline = [(0, 0), (W, 0), (W, H), (0, H)]
    for a, b in zip(outline, outline[1:] + outline[:1]):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(P(*a)); s.SetEnd(P(*b))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        board.Add(s)

    def load(ref, value, fpname, table):
        lib, name = fpname.split(":")
        path = {"Atari": ATARI_FPS, "atari800": os.path.join(DIR, "atari800.pretty")}.get(lib, "%s/%s.pretty" % (FPS, lib))
        fp = pcbnew.FootprintLoad(path, name)
        if fp is None: sys.exit("%s: footprint %s not found" % (ref, fpname))
        fp.SetReference(ref); fp.SetValue(value)
        fp.SetFPID(pcbnew.LIB_ID(lib, name))
        numbers = {p.GetNumber() for p in fp.Pads()}
        for pnum in table:
            if pnum not in numbers: sys.exit("%s: footprint %s has no pad %s" % (ref, fpname, pnum))
        for p in fp.Pads():
            net = table.get(p.GetNumber())
            if net is not None: p.SetNet(netinfo[net])
        board.Add(fp)
        return fp

    def pads_box(fp):
        xs = [p.GetPosition().x for p in fp.Pads() if p.GetNumber()]
        ys = [p.GetPosition().y for p in fp.Pads() if p.GetNumber()]
        return min(xs), min(ys), max(xs), max(ys)
    def body_center(fp):
        fp.BuildCourtyardCaches()
        c = fp.GetCourtyard(pcbnew.F_CrtYd).BBox()
        if c.GetWidth() <= 0: c = fp.GetBoundingBox(False)
        return c.GetCenter().x, c.GetCenter().y

    WANT = {"top": (0, -1), "bottom": (0, 1), "left": (-1, 0), "right": (1, 0)}
    placed, loose = 0, []
    for ref, sym, value, fpname, pins in PARTS:
        fp = load(ref, value, fpname, resolved[ref])
        at = CIRCUIT["parts"][ref].get("at")
        if not at:
            loose.append(fp)
            continue
        orient, pin1 = at.get("orient", "H"), at.get("pin1", "unknown")
        best = None
        for rot in (0, 90, 180, 270):
            fp.SetPosition(pcbnew.VECTOR2I(0, 0))
            fp.SetOrientationDegrees(rot)
            x0, y0, x1, y1 = pads_box(fp)
            score = 0.0
            if ref in ("J110", "J111", "J112", "J113"):      # mating face at the left board edge
                score = (x0 + x1) / 2 - body_center(fp)[0]
            else:
                if ((y1 - y0) >= (x1 - x0)) != (orient == "V") and (x1 - x0) != (y1 - y0): score -= 1e12
                if pin1 in WANT:
                    first_pad = next(p for p in fp.Pads() if p.GetNumber() in ("1", "A"))
                    dx, dy = WANT[pin1]
                    score += dx * (first_pad.GetPosition().x - (x0 + x1) / 2) + dy * (first_pad.GetPosition().y - (y0 + y1) / 2)
                else:
                    score -= rot                             # no mark on the drawing: the lowest rotation
            if best is None or score > best[0]: best = (score, rot)
        fp.SetPosition(pcbnew.VECTOR2I(0, 0))
        fp.SetOrientationDegrees(best[1])
        if fpname.split(":")[1].startswith(("DSUB", "Crystal", "PinHeader_1x02")):
            cx, cy = body_center(fp)                         # the drawing shows the body, which the pads are not under
        else:
            x0, y0, x1, y1 = pads_box(fp)
            cx, cy = (x0 + x1) // 2, (y0 + y1) // 2
        x, y = mm_of(at["x"], at["y"])
        t = P(x, y)
        fp.SetPosition(pcbnew.VECTOR2I(t.x - cx, t.y - cy))
        if fpname.split(":")[1].startswith("DSUB") and "w" in at:
            # The solder tails are inside the drawn outline; how far is not known. 2 mm is an estimate
            # that keeps them clear of the parts drawn beside the jacks.
            right = P(mm_of(at["x"] + at["w"] / 2, at["y"])[0] - 2.0, y).x
            fp.SetX(fp.GetX() + right - pads_box(fp)[2])
        placed += 1
    for i, fp in enumerate(loose):                           # not found on the drawing: parked below the board
        fp.SetPosition(P(10 + 14 * (i % 18), H + 15 + 12 * (i // 18)))
    if loose:
        t = pcbnew.PCB_TEXT(board)
        t.SetText("Not located on Figure 2-5: %s" % " ".join(f.GetReference() for f in loose))
        t.SetLayer(pcbnew.Cmts_User)
        t.SetTextSize(pcbnew.VECTOR2I(mm(2), mm(2)))
        t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_LEFT)
        t.SetPosition(P(0, H + 6))
        board.Add(t)

    for fp in board.GetFootprints():
        fp.Reference().SetTextSize(pcbnew.VECTOR2I(mm(1.0), mm(1.0)))
        fp.Reference().SetTextThickness(mm(0.15))
        fp.Value().SetLayer(pcbnew.F_Fab)

    tb = board.GetTitleBlock()
    tb.SetTitle(TITLE); tb.SetCompany("fujibench.com"); tb.SetRevision("0.1")
    for i, c in enumerate(COMMENTS): tb.SetComment(i, c)
    for layer in (pcbnew.F_Cu, pcbnew.B_Cu):                 # ground pours, both sides
        z = pcbnew.ZONE(board)
        z.SetLayer(layer)
        z.SetNet(netinfo["GND"])
        z.SetZoneName("GND")
        o = z.Outline(); o.NewOutline()
        for a in outline: o.Append(mm(ORIGIN[0] + a[0]), mm(ORIGIN[1] + a[1]))
        board.Add(z)
    pcbnew.SaveBoard(out, board)

    wide = {"clearance": 0.2, "track_width": 1.0, "via_diameter": 1.6, "via_drill": 0.8}
    thin = {"clearance": 0.2, "track_width": 0.4, "via_diameter": 1.4, "via_drill": 0.7}
    rest = {"microvia_diameter": 0.3, "microvia_drill": 0.1, "diff_pair_width": 0.2, "diff_pair_gap": 0.25,
            "diff_pair_via_gap": 0.25, "wire_width": 6, "bus_width": 12, "line_style": 0,
            "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)"}
    classes = [dict(name="Default", priority=2147483647, **thin, **rest), dict(name="Power", priority=0, **wide, **rest)]
    pro = {"board": {"design_settings": {"rules": {"min_clearance": 0.2, "min_track_width": 0.3,
                                                    "min_via_diameter": 1.2, "min_through_hole_diameter": 0.6,
                                                    "min_via_annular_width": 0.15, "min_copper_edge_clearance": 0.5,
                                                    "min_hole_clearance": 0.25, "min_hole_to_hole": 0.25}}},
           "net_settings": {"classes": classes, "meta": {"version": 4},
                            "netclass_patterns": [{"netclass": "Power", "pattern": n} for n in POWER_NETS]},
           "meta": {"filename": os.path.basename(out).replace(".kicad_pcb", ".kicad_pro"), "version": 3}}
    open(out.replace(".kicad_pcb", ".kicad_pro"), "w").write(json.dumps(pro, indent=2) + "\n")
    table = '(fp_lib_table\n  (version 7)\n  (lib (name "atari800")(type "KiCad")(uri "${KIPRJMOD}/atari800.pretty")(options "")(descr "Card edge sockets"))\n)\n'
    open(os.path.join(os.path.dirname(out), "fp-lib-table"), "w").write(table)
    print("%s: %d footprints (%d placed from Figure 2-5, %d not located and parked below the board), %d nets, board %.1f x %.1f mm"
          % (out, len(board.GetFootprints()), placed, len(loose), len(nets), W, H))

def export_dsn(pcb, dsn):
    import pcbnew
    board = pcbnew.LoadBoard(pcb)
    bottom = board.GetBoardEdgesBoundingBox().GetBottom()
    for fp in list(board.GetFootprints()):                   # parked parts are not routed
        if fp.GetY() > bottom:
            for p in fp.Pads(): p.SetNetCode(0)
    for z in list(board.Zones()): board.Remove(z)            # the router works without the pours
    if not pcbnew.ExportSpecctraDSN(board, dsn): sys.exit("could not write %s" % dsn)
    print("wrote %s" % dsn)

def import_ses(pcb, ses):
    import pcbnew
    board = pcbnew.LoadBoard(pcb)
    if not pcbnew.ImportSpecctraSES(board, ses): sys.exit("could not read %s" % ses)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    pcbnew.SaveBoard(pcb, board)
    tracks = [t for t in board.GetTracks()]
    vias = sum(1 for t in tracks if t.Type() == pcbnew.PCB_VIA_T)
    print("%s: %d track segments, %d vias" % (pcb, len(tracks) - vias, vias))

if __name__ == "__main__":
    cmds = {"sch": (make_schematic, 1), "pcb": (make_board, 1), "check": (check, 1), "dsn": (export_dsn, 2), "ses": (import_ses, 2)}
    if len(sys.argv) < 2 or sys.argv[1] not in cmds or len(sys.argv) != 2 + cmds[sys.argv[1]][1]: sys.exit(__doc__)
    cmds[sys.argv[1]][0](*sys.argv[2:])
