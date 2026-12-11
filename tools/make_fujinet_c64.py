#!/usr/bin/env python3
"""Build the FujiNet for the Commodore serial bus as a KiCad project, derived from an existing
FujiNet board: the FujiApple DevKit IDC-20 v1.0 (KiCad files in the FujiNet hardware collection,
AppleII/FujiApple-DevKit-IDC-20-Rev1).

usage: make_fujinet_c64.py sch hardware/fujinet-c64/fujinet-c64.kicad_sch
       make_fujinet_c64.py pcb hardware/fujinet-c64/fujinet-c64.kicad_pcb

Why that board: the firmware's Commodore build has a target for the FujiApple hardware
(include/pinmap/fujiapple-iec.h, build env fujinet-iec-fujiapple, 8 MB module), so the module,
its pin use, the SD socket, the buttons and the LEDs are already what that build expects, and the
board's LSF0204 translators are pass-gate parts that keep a 5 V open-collector bus open-collector.

What is carried over unchanged (parts, footprints, positions, and the copper of every net whose
pins did not change): the ESP32-DevKitC-VE carrier (its own USB bridge, auto-reset pair and 3.3 V
regulator), the micro SD socket and its pull-ups, button A, the safe-reset button, the WiFi and bus
LEDs, the 5 V input diode and two of the three LSF0204 translators.

What is replaced: the Apple disk connector, the third translator, the drive-2 optocoupler and
their resistors go. The two remaining translators carry ATN, CLK, DATA, SRQ and RESET to two
DIN-6 sockets wired in parallel (computer and daisy chain), each bus line with a test point and a
5 V ESD diode. The translator bias follows the part's data sheet (EN tied to VREF_B, 200k to 5 V).
The safe-reset button moves from IO4 to IO14, where the Commodore build reads it. The serial bus
carries no 5 V, so a two-pin header takes it from the cassette port through the board's diode.

The pin map this board must match (fujiapple-iec.h, iec-common.h, common.h):
  IO22 ATN   IO33 CLK (in and out)   IO32 DATA (in and out)   IO26 SRQ   IO21 RESET (read only)
  IO5 SD CS  IO18 SD SCK  IO19 SD MISO  IO23 SD MOSI  IO15 SD card detect
  IO0 button A   IO14 safe reset   IO2 WiFi LED (low = on)   IO12 bus LED (high = on)

The base board's nets are read from its board file, renamed and rewired by the tables below, and
written out with labels on every pin. The board is the base board with the same changes applied:
kept parts stay where they were, the outline grows down and to the right for the sockets.
Both outputs are the same bytes on every run."""
import json, re, subprocess, sys, uuid, os

SYMS = "/usr/share/kicad/symbols"
FPS = "/usr/share/kicad/footprints"
BASE = "/home/user/dev/vendor/fujinet/fujinet-hardware/AppleII/FujiApple-DevKit-IDC-20-Rev1/FujiApple-DevKit-IDC-20"
C64_FPS = "/home/user/dev/vendor/commodore/C64C-250469-KiCAD-Replica/c64c-library.pretty"
HERE = os.path.dirname(os.path.abspath(__file__))
NS = uuid.UUID("6f0b6c64-0000-4000-8000-66756a696e65")
NC = None

# ------------------------------------------------------------------------------------------
# The changes to the base circuit
# ------------------------------------------------------------------------------------------
DROP = {"J1", "J2", "U3", "U5", "C2"}

# base net -> net here; a base net not named here is gone, and its remaining pins are unconnected
RENAME = {
    "GND": "GND", "+3.3V": "+3V3", "+5V": "+5V", "/A2_5V": "CASS_5V",
    "/IO0": "BUTTON_A", "/IO2/WIFI_LED": "WIFI_LED", "/IO12/BUS_LED": "BUS_LED",
    "/IO4/SAFE_RESET": "SAFE_RESET",
    "/IO5/SPI_CS": "SD_CS", "/IO15/CD": "SD_CD", "/IO18/SPI_CLK": "SD_SCK",
    "/IO19/SPI_MISO": "SD_MISO", "/IO23/SPI_MOSI": "SD_MOSI",
    "Net-(P1-DAT1)": "SD_DAT1", "Net-(P1-DAT2)": "SD_DAT2",
    "Net-(D1-K)": "WIFI_LED_K", "Net-(D2-K)": "BUS_LED_K",
    "/IO32/PH0/REQ": "DATA_3V3", "/IO33/PH1": "CLK_3V3", "/IO26/WREQ": "SRQ_3V3",
    "/IO22/WRDATA": "ATN_3V3", "/IO21/DRV2": "RESET_3V3",
}

# pins of kept parts that move
REWIRE = {
    ("U4", "26"): NC, ("U4", "12"): "SAFE_RESET",           # safe reset: IO4 -> IO14
    ("U1", "4"): "ATN_3V3", ("U1", "5"): "RESET_3V3",       # U1 A3, A4 (A1 = DATA, A2 = CLK as before)
    ("U1", "13"): "IEC_DATA", ("U1", "12"): "IEC_CLK", ("U1", "11"): "IEC_ATN", ("U1", "10"): "IEC_RESET",
    ("U2", "12"): "IEC_SRQ",                                # U2 A2 = SRQ as before
    ("U2", "13"): NC, ("U2", "10"): NC,
    ("U1", "8"): "LSF_BIAS", ("U1", "14"): "LSF_BIAS", ("U2", "8"): "LSF_BIAS", ("U2", "14"): "LSF_BIAS",
    # resistors that stay on the board in a new job: 3.3 V side pull-ups, and the translator bias
    ("R11", "1"): "ATN_3V3", ("R11", "2"): "+3V3",
    ("R13", "1"): "CLK_3V3", ("R13", "2"): "+3V3",
    ("R14", "1"): "DATA_3V3", ("R14", "2"): "+3V3",
    ("R15", "1"): "SRQ_3V3", ("R15", "2"): "+3V3",
    ("R16", "1"): "LSF_BIAS", ("R16", "2"): "+5V",
}
REVALUE = {"R11": "10K", "R13": "10K", "R14": "10K", "R15": "10K", "R16": "200K"}

# The serial bus socket as the computer numbers it (the footprint's shell pads are also numbered 2).
DIN = {"1": "IEC_SRQ", "2": "GND", "3": "IEC_ATN", "4": "IEC_CLK", "5": "IEC_DATA", "6": "IEC_RESET"}
R0805 = "Resistor_SMD:R_0805_2012Metric_Pad1.20x1.40mm_HandSolder"
C0805 = "Capacitor_SMD:C_0805_2012Metric_Pad1.18x1.45mm_HandSolder"
SOD523 = "Diode_SMD:D_SOD-523"
TP = "TestPoint:TestPoint_Pad_D1.5mm"

# new parts: (ref, symbol, value, footprint, pins, (x, y, rotation) in the base board's coordinates)
NEW = [
    ("J1", "Connector:DIN-6", "Serial bus (computer)", "c64c-library:SERIAL_CON_DIN6", DIN, (146.5, 149.0, 180)),
    ("J2", "Connector:DIN-6", "Serial bus (next device)", "c64c-library:SERIAL_CON_DIN6", DIN, (169.0, 149.0, 180)),
    ("J3", "Connector_Generic:Conn_01x02", "5V from cassette port", "Connector_JST:JST_XH_B2B-XH-A_1x02_P2.50mm_Vertical",
     {"1": "CASS_5V", "2": "GND"}, (178.2, 111.5, 90)),
    ("C3", "Device:C", "100nF", C0805, {"1": "LSF_BIAS", "2": "GND"}, (172.0, 114.5, 90)),
]
for i, line in enumerate(("ATN", "CLK", "DATA", "SRQ", "RESET")):
    NEW.append(("D%d" % (4 + i), "Diode:ESD5Zxx", "ESD5Z5.0T1G", SOD523, {"1": "IEC_" + line, "2": "GND"},
                (140.0 + 5.5 * i, 139.0, 90)))
    NEW.append(("TP%d" % (1 + i), "Connector:TestPoint", line, TP, {"1": "IEC_" + line}, (140.0 + 5.5 * i, 135.3, 0)))
NEW.append(("TP6", "Connector:TestPoint", "GND", TP, {"1": "GND"}, (167.5, 135.3, 0)))

# Supplier numbers. Only a number read from a published FujiNet parts list is given; the rest are
# to be looked up, and none has had its stock checked.
LCSC = {"ESD5Z5.0T1G": ("C2879719", "from the FN32ROV 1.7.1 parts list; stock not checked")}
LCSC_NONE = ("unconfirmed", "not looked up")

POWER_FLAGS = ["GND", "+5V", "+3V3", "CASS_5V", "LSF_BIAS"]
OUTLINE = (134.286, 75.7102, 182.0, 163.0)           # the base board is 134.286, 75.7102 - 175.26, 132.6371
TITLE = "FujiNet for the Commodore serial bus"
REV = "0.1"
CREDIT = ("fujinet-c64 rev 0.1\nderived from FujiApple DevKit IDC-20 v1.0\n"
          "PCB by Chris Tersteeg, original design by mozzwald")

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
    if isinstance(x, Q): return '"' + x.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'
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
    """The symbol as a schematic stores it: named LIB:NAME, with a derived symbol flattened.
    None if the KiCad libraries have no such symbol."""
    if lib not in _libs:
        path = "%s/%s.kicad_sym" % (SYMS, lib)
        _libs[lib] = parse(open(path).read()) if os.path.exists(path) else []
    sym = next((s for s in find(_libs[lib], "symbol") if s[1] == name), None)
    if sym is None: return None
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

# ------------------------------------------------------------------------------------------
# The base design, and this one worked out from it
# ------------------------------------------------------------------------------------------
def base_design():
    """From the base files: {ref: (symbol, value, footprint)}, {(ref, pad): net}, and the
    symbols the base schematic carries."""
    sch = parse(open(BASE + ".kicad_sch").read())
    carried = {str(s[1]): s for s in find(first(sch, "lib_symbols"), "symbol")}
    parts = {}
    for s in find(sch, "symbol"):
        props = {str(p[1]): str(p[2]) for p in find(s, "property")}
        if props["Reference"].startswith("#"): continue
        parts[props["Reference"]] = (str(first(s, "lib_id")[1]), props["Value"], props["Footprint"])
    pcb = parse(open(BASE + ".kicad_pcb").read())
    pads = {}
    for fp in find(pcb, "footprint"):
        ref = next(str(t[2]) for t in find(fp, "fp_text") if t[1] == "reference")
        for p in find(fp, "pad"):
            net = first(p, "net")
            if str(p[1]): pads[(ref, str(p[1]))] = str(net[2]).replace("{slash}", "/") if net else None
    return parts, pads, carried

def design():
    """[(ref, symbol, value, footprint, {pad: net}, position or None)], kept parts first."""
    parts, pads, carried = base_design()
    out = []
    key = lambda r: (re.match(r"[A-Z]+", r).group(), int(re.search(r"\d+", r).group()))
    for ref in sorted(parts, key=key):
        if ref in DROP: continue
        sym, value, fp = parts[ref]
        table = {}
        for (r, pad), net in sorted(pads.items()):
            if r != ref: continue
            table[pad] = REWIRE[(r, pad)] if (r, pad) in REWIRE else RENAME.get(net)
        out.append((ref, sym, REVALUE.get(ref, value), fp, table, None))
    missing = [k for k in REWIRE if k[0] not in parts or k[0] in DROP]
    if missing: sys.exit("rewired pins of parts the base does not have: %s" % missing)
    out += [(ref, sym, value, fp, dict(pins), at) for ref, sym, value, fp, pins, at in NEW]
    return out, carried

def nets_of(parts):
    nets = {}
    for ref, sym, value, fp, table, at in parts:
        for pad, net in table.items():
            if net is not None: nets.setdefault(net, set()).add((ref, pad))
    return nets

def sym_uuid(ref): return str(uuid.uuid5(NS, "symbol " + ref))

# ------------------------------------------------------------------------------------------
# Schematic
# ------------------------------------------------------------------------------------------
def num(v):
    s = "%.2f" % v
    return s.rstrip("0").rstrip(".") if "." in s else s

def make_schematic(out):
    parts, carried = design()
    nets = nets_of(parts)
    root = str(uuid.uuid5(NS, "root"))
    count = [0]
    def uid():
        count[0] += 1
        return Q(str(uuid.uuid5(NS, "sch %d" % count[0])))
    lib_symbols, items, seen = ["lib_symbols"], [], {}
    pos = {"x": 30.0, "y": 40.0, "shelf": 0.0}
    font = ["effects", ["font", ["size", "1.27", "1.27"]]]
    hidden = ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]
    LABEL = {0: (180, "right"), 180: (0, "left"), 90: (270, "right"), 270: (90, "left")}

    def place(ref, symname, value, fp, table, flag_net=None):
        if symname not in seen:
            lib, name = symname.split(":")
            sdef = library_symbol(lib, name) or carried.get(symname)     # KiCad's own; else the base's
            if sdef is None: sys.exit("%s: no symbol %s" % (ref, symname))
            seen[symname] = sdef
            lib_symbols.append(sdef)
        sdef = seen[symname]
        mine = symbol_pins(sdef)
        if not mine:                                 # a mounting hole
            mine_box = [(0.0, 0.0)]
        else:
            mine_box = [(p[3], -p[4]) for p in mine]
        horiz = any(p[5] in (0, 180) for p in mine)
        vert = any(p[5] in (90, 270) for p in mine)
        mx, my = (30.0 if horiz else 8.0), (30.0 if vert else 9.0)
        x0, x1 = min(p[0] for p in mine_box) - mx, max(p[0] for p in mine_box) + mx
        y0, y1 = min(p[1] for p in mine_box) - my, max(p[1] for p in mine_box) + my
        w, h = x1 - x0, y1 - y0
        if pos["x"] + w > 810.0: pos["x"], pos["y"], pos["shelf"] = 30.0, pos["y"] + pos["shelf"] + 6.0, 0.0
        sx = round((pos["x"] - x0) / 2.54) * 2.54
        sy = round((pos["y"] - y0) / 2.54) * 2.54
        pos["x"] += w + 4.0
        pos["shelf"] = max(pos["shelf"], h)
        top = min(p[1] for p in mine_box)
        lcsc = LCSC.get(value, LCSC_NONE)
        fitted = not ref.startswith(("#", "H", "TP"))
        inst = ["symbol", ["lib_id", Q(symname)], ["at", num(sx), num(sy), "0"], ["unit", "1"],
                ["exclude_from_sim", "no"], ["in_bom", "yes" if fitted else "no"], ["on_board", "yes"], ["dnp", "no"],
                ["uuid", Q(sym_uuid(ref))],
                ["property", Q("Reference"), Q(ref), ["at", num(sx), num(sy + top - 6.35), "0"], font],
                ["property", Q("Value"), Q(value), ["at", num(sx), num(sy + top - 3.81), "0"], font],
                ["property", Q("Footprint"), Q(fp), ["at", num(sx), num(sy), "0"], hidden]]
        if fitted:
            inst += [["property", Q("LCSC"), Q(lcsc[0]), ["at", num(sx), num(sy), "0"], hidden],
                     ["property", Q("LCSC status"), Q(lcsc[1]), ["at", num(sx), num(sy), "0"], hidden]]
        inst.append(["instances", ["project", Q("fujinet-c64"),
                                   ["path", Q("/" + root), ["reference", Q(ref)], ["unit", "1"]]]])
        items.append(inst)
        done = set()
        for u, pnum, name, px, py, ang in mine:
            if flag_net: net = flag_net
            elif pnum in table: net = table[pnum]
            else: sys.exit("%s: pin %s (%s) has no pad on the board" % (ref, pnum, name))
            wx, wy = sx + px, sy - py
            if (wx, wy) in done: continue           # stacked pins share one label
            done.add((wx, wy))
            if net is None:
                items.append(["no_connect", ["at", num(wx), num(wy)], ["uuid", uid()]])
            else:
                la, just = LABEL[ang]
                items.append(["global_label", Q(net), ["shape", "passive"], ["at", num(wx), num(wy), str(la)],
                              ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", just]],
                              ["uuid", uid()]])

    for ref, sym, value, fp, table, at in parts:
        place(ref, sym, value, fp, table)
    for i, net in enumerate(POWER_FLAGS):
        place("#FLG%02d" % (i + 1), "power:PWR_FLAG", "PWR_FLAG", "", None, flag_net=net)

    sch = ["kicad_sch", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")],
           ["uuid", Q(root)], ["paper", Q("A1")],
           ["title_block", ["title", Q(TITLE)], ["rev", Q(REV)], ["company", Q("fujibench.com")],
            ["comment", "1", Q("Derived from the FujiApple DevKit IDC-20 v1.0; runs the firmware's fujinet-iec-fujiapple build")],
            ["comment", "2", Q("IO22 ATN, IO33 CLK, IO32 DATA, IO26 SRQ, IO21 RESET; LSF0204 translators to the 5 V bus")]],
           lib_symbols] + items + [["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    open(out, "w").write(dump(sch) + "\n")
    print("%s: %d parts, %d nets" % (out, len(parts), len(nets)))

# ------------------------------------------------------------------------------------------
# Board
# ------------------------------------------------------------------------------------------
def make_board(out):
    import pcbnew
    mm = lambda v: pcbnew.FromMM(float(v))
    parts, _ = design()
    nets = nets_of(parts)
    want = {(ref, pad): net for ref, sym, value, fp, table, at in parts for pad, net in table.items()}
    board = pcbnew.LoadBoard(BASE + ".kicad_pcb")
    gone = []                                   # removed items are kept until the end: the library still refers to them
    def rm(item):
        board.Remove(item)
        gone.append(item)

    # which base nets keep their copper: every pad still on the board is still on that net
    keep_copper = {}
    base_pads = {}
    for fp in board.GetFootprints():
        for p in fp.Pads():
            if p.GetNumber(): base_pads.setdefault(p.GetNetname().replace("{slash}", "/"), []).append((fp.GetReference(), p.GetNumber()))
    for name, pads in base_pads.items():
        new = RENAME.get(name)
        if new and all(want.get(rp) == new for rp in pads if rp[0] not in DROP): keep_copper[name] = new

    for fp in list(board.GetFootprints()):
        if fp.GetReference() in DROP: rm(fp)
    for z in list(board.Zones()): rm(z)
    for d in list(board.GetDrawings()):
        cls, layer = d.GetClass(), d.GetLayer()
        if layer == pcbnew.Edge_Cuts or cls.startswith("PCB_DIM") or layer == pcbnew.B_SilkS: rm(d)
        elif cls == "PCB_TEXT" and d.GetText() == "+" and pcbnew.ToMM(d.GetPosition().x) > 170: rm(d)

    netinfo = {}
    for name in sorted(nets):
        n = pcbnew.NETINFO_ITEM(board, name)
        board.Add(n)
        netinfo[name] = n
    kept = removed = 0
    for t in list(board.GetTracks()):
        new = keep_copper.get(t.GetNetname().replace("{slash}", "/"))
        if new: t.SetNet(netinfo[new]); kept += 1
        else: rm(t); removed += 1

    ids = [0]
    def stable_id(item):
        ids[0] += 1
        item.SetUuid(pcbnew.KIID(str(uuid.uuid5(NS, "board %d" % ids[0]))))
    def wire(fp, ref, value, table):
        fp.SetReference(ref); fp.SetValue(value)
        if not ref.startswith(("H", "TP")):
            lcsc = LCSC.get(value, LCSC_NONE)
            for name, text in (("LCSC", lcsc[0]), ("LCSC status", lcsc[1])):
                fp.SetField(name, text)
                field = next(f for f in fp.GetFields() if f.GetName() == name)
                field.SetVisible(False)
                stable_id(field)
        fp.SetPath(pcbnew.KIID_PATH("/" + sym_uuid(ref)))
        numbers = {p.GetNumber() for p in fp.Pads()}
        for pad in table:
            if pad not in numbers: sys.exit("%s: footprint has no pad %s" % (ref, pad))
        for p in fp.Pads():
            net = table.get(p.GetNumber())
            if net is None: p.SetNetCode(0)
            else: p.SetNet(netinfo[net])

    on_board = {fp.GetReference(): fp for fp in board.GetFootprints()}
    for ref, sym, value, fpname, table, at in parts:
        if at is None:
            wire(on_board[ref], ref, value, table)
            continue
        lib, name = fpname.split(":")
        fp = pcbnew.FootprintLoad(C64_FPS if lib == "c64c-library" else "%s/%s.pretty" % (FPS, lib), name)
        if fp is None: sys.exit("%s: footprint %s not found" % (ref, fpname))
        fp.SetFPID(pcbnew.LIB_ID(lib, name))
        stable_id(fp)
        for item in list(fp.Pads()) + list(fp.GraphicalItems()) + list(fp.GetFields()): stable_id(item)
        board.Add(fp)
        wire(fp, ref, value, table)
        fp.SetOrientationDegrees(at[2])
        fp.SetPosition(pcbnew.VECTOR2I(mm(at[0]), mm(at[1])))
        fp.Reference().SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8)))
        fp.Reference().SetTextThickness(mm(0.15))
        fp.Value().SetLayer(pcbnew.F_Fab)

    x0, y0, x1, y1 = OUTLINE
    corners = [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]
    for a, b in zip(corners, corners[1:] + corners[:1]):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1]))); s.SetEnd(pcbnew.VECTOR2I(mm(b[0]), mm(b[1])))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        stable_id(s)
        board.Add(s)

    t = pcbnew.PCB_TEXT(board)                     # where the board came from, on the back
    t.SetText(CREDIT)
    t.SetLayer(pcbnew.B_SilkS)
    t.SetMirrored(True)
    t.SetTextSize(pcbnew.VECTOR2I(mm(1.0), mm(1.0)))
    t.SetTextThickness(mm(0.15))
    t.SetPosition(pcbnew.VECTOR2I(mm(155.0), mm(109.0)))
    stable_id(t)
    board.Add(t)

    for layer in (pcbnew.F_Cu, pcbnew.B_Cu):       # ground on both sides, as the base board has
        z = pcbnew.ZONE(board)
        z.SetLayer(layer)
        z.SetNet(netinfo["GND"])
        z.SetZoneName("GND")
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
        stable_id(z)
        o = z.Outline(); o.NewOutline()
        for a in corners: o.Append(mm(a[0]), mm(a[1]))
        board.Add(z)
    tb = board.GetTitleBlock()
    tb.SetTitle(TITLE); tb.SetCompany("fujibench.com"); tb.SetRevision(REV); tb.SetDate("")
    for i in range(4): tb.SetComment(i, "")
    try: board.RemoveUnusedNets(None)
    except Exception: pass
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    pcbnew.SaveBoard(out, board)

    rules = {"min_clearance": 0.15, "min_track_width": 0.15, "min_via_diameter": 0.5,
             "min_through_hole_diameter": 0.3, "min_via_annular_width": 0.1, "min_copper_edge_clearance": 0.3,
             "min_hole_clearance": 0.25, "min_hole_to_hole": 0.25}
    pro = {"board": {"design_settings": {"rules": rules}},
           "meta": {"filename": os.path.basename(out).replace(".kicad_pcb", ".kicad_pro"), "version": 3}}
    open(out.replace(".kicad_pcb", ".kicad_pro"), "w").write(json.dumps(pro, indent=2) + "\n")

    subprocess.run([sys.executable, os.path.join(HERE, "stamp_fujibench.py"), "--move", out], check=True)
    count = [0]
    def stable(m):
        count[0] += 1
        return '(uuid "%s")' % uuid.uuid5(NS, "pcb %d" % count[0])
    text = re.sub(r'\(uuid "[0-9a-f-]+"\)', stable, open(out).read())
    open(out, "w").write(text)
    print("%s: %d footprints, %d nets; base copper kept on %d nets (%d segments and vias), removed %d" % (
        out, len(board.GetFootprints()), len(nets), len(set(keep_copper.values())), kept, removed))
    sys.stdout.flush()
    os._exit(0)                                 # skip the library's teardown of the removed items

if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in ("sch", "pcb"): sys.exit(__doc__)
    {"sch": make_schematic, "pcb": make_board}[sys.argv[1]](sys.argv[2])
