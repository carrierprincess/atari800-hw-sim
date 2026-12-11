#!/usr/bin/env python3
"""Build the FujiNet for the Commodore serial bus as a KiCad project, derived from an existing
FujiNet board: the FujiApple DevKit IDC-20 v1.0 (KiCad files in the FujiNet hardware collection,
AppleII/FujiApple-DevKit-IDC-20-Rev1).

usage: make_fujinet_c64.py sch hardware/fujinet-c64/fujinet-c64.kicad_sch
       make_fujinet_c64.py pcb hardware/fujinet-c64/fujinet-c64.kicad_pcb
       make_fujinet_c64.py rotcheck <cache folder>   (each assembled footprint against JLCPCB's, for the placement list)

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
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import jlc_rotcheck                     # beside this script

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
REVALUE = {"D3": "SS14", "R11": "10K", "R13": "10K", "R14": "10K", "R15": "10K", "R16": "200K"}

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
# The test points and ESD diodes sit 4 mm apart, which leaves the corner right of them for the
# fujibench.com stamp and the board's code name.
TP_PITCH = 4.0
for i, line in enumerate(("ATN", "CLK", "DATA", "SRQ", "RESET")):
    NEW.append(("D%d" % (4 + i), "Diode:ESD5Zxx", "ESD5Z5.0T1G", SOD523, {"1": "IEC_" + line, "2": "GND"},
                (140.0 + TP_PITCH * i, 139.0, 90)))
    NEW.append(("TP%d" % (1 + i), "Connector:TestPoint", line, TP, {"1": "IEC_" + line}, (140.0 + TP_PITCH * i, 135.3, 0)))
NEW.append(("TP6", "Connector:TestPoint", "GND", TP, {"1": "GND"}, (140.0 + TP_PITCH * 5, 135.3, 0)))

# Supplier numbers, each read from JLCPCB's public parts search on 2026-12-11 with its stock then.
# (refs, LCSC number, maker part number, status). "assembled" lines go to JLCPCB's BOM and
# placement files; "not assembled" parts are fitted by hand after the board arrives.
STOCK_DATE = "2026-12-11"
PARTS = [
    (["C1"], "C22036", "KYOCERA AVX TAJB476K010RNJ", "assembled; extended; 286060 in stock"),
    (["D3"], "C2480", "MDD SS14", "assembled; basic; 2073341 in stock; 40 V 1 A SMA Schottky in place of B140-E3"),
    (["R1", "R2"], "C17513", "UNI-ROYAL 0805W8F1001T5E", "assembled; basic; 34.4M in stock"),
    (["R3", "R4", "R5", "R6", "R7", "R8", "R9", "R10", "R11", "R12", "R13", "R14", "R15"], "C17414",
     "UNI-ROYAL 0805W8F1002T5E", "assembled; basic; 39.2M in stock"),
    (["R16"], "C17539", "UNI-ROYAL 0805W8F2003T5E", "assembled; basic; 436067 in stock"),
    (["SW1", "SW2"], "C202388", "Alps SKRKAHE020", "assembled; extended; 39633 in stock"),
    (["U1", "U2"], "C202288", "TI LSF0204PWR", "assembled; extended; 16299 in stock"),
    (["J3"], "C158012", "JST B2B-XH-A(LF)(SN)", "assembled; extended; 345913 in stock"),
    (["C3"], "C49678", "YAGEO CC0805KRX7R9BB104", "assembled; basic; 15.6M in stock"),
    (["D4", "D5", "D6", "D7", "D8"], "C82044", "onsemi ESD5Z5.0T1G", "assembled; extended; 160149 in stock"),
    (["D1"], "C2895458", "XINGLIGHT XL-302UWC (3 mm white)",
     "not assembled: LED height is set against the case lid by hand; 40296 in stock"),
    (["D2"], "C52034634", "Gui guang 3A4OUD (3 mm orange)",
     "not assembled: LED height is set against the case lid by hand; 26018 in stock"),
    (["U4"], "C2932678", "Kinghelm KH-2.54FH-1X19P-H8.5, two per board, for an ESP32-DevKitC-VE",
     "not assembled: two 8.5 mm 1x19 sockets, 2787 in stock; the module (C20437001) has none in stock"),
    (["J1", "J2"], "unconfirmed", "6-pin DIN socket, right angle",
     "not assembled: the stocked candidate (Minlenda MLD-DS-6-03-08, C53056242, 242 in stock) has a "
     "different hole pattern from this footprint"),
    (["P1"], "unconfirmed", "SUNTECH ST-TF-003A",
     "not assembled: not stocked at JLCPCB; no stocked socket confirmed to fit this footprint"),
]
LCSC = {ref: (num_, mpn, status) for refs, num_, mpn, status in PARTS for ref in refs}

# The turn (degrees, added to the board's) and the offset (mm, in the footprint's own frame) that take
# each footprint on the board to JLCPCB's footprint for the part, found by "make_fujinet_c64.py
# rotcheck" (tools/jlc_rotcheck.py) on 2026-12-11. The placement list applies them; an assembled
# part with no line here stops the build.
JLC_CORRECTION = {   # supplier number: (turn, dx, dy)
    "C22036": (0, -0.000, -0.000),   # CP_EIA-3528-15_AVX-H_Pad1.50x2.35mm_HandSolder: 2 pads within 0.235 mm
    "C49678": (0, -0.000, -0.000),   # C_0805_2012Metric_Pad1.18x1.45mm_HandSolder: 2 pads within 0.038 mm
    "C2480": (0, -0.000, -0.000),   # D_SMA: 2 pads within 0.040 mm
    "C82044": (0, -0.000, -0.000),   # D_SOD-523: 2 pads within 0.014 mm
    "C158012": (180, 1.250, -0.000),   # JST_XH_B2B-XH-A_1x02_P2.50mm_Vertical: 2 pads within 0.000 mm
    "C17414": (0, -0.000, -0.000),   # R_0805_2012Metric_Pad1.20x1.40mm_HandSolder: 2 pads within 0.000 mm
    "C17513": (0, -0.000, -0.000),   # R_0805_2012Metric_Pad1.20x1.40mm_HandSolder: 2 pads within 0.000 mm
    "C17539": (0, -0.000, -0.000),   # R_0805_2012Metric_Pad1.20x1.40mm_HandSolder: 2 pads within 0.000 mm
    "C202388": (0, -0.000, -0.000),   # SW_Push_SPST_NO_Alps_SKRK: 2 pads within 0.200 mm
    "C202288": (270, -0.000, -0.000),   # TSSOP-14_4.4x5mm_P0.65mm: 14 pads within 0.062 mm
}

POWER_FLAGS = ["GND", "+5V", "+3V3", "CASS_5V", "LSF_BIAS"]

# Net classes: (track width, clearance, via diameter, via drill) in mm. The bus lines leave the box,
# so they get a little more width and clearance than the 3.3 V side.
CLASSES = {"Default": (0.25, 0.2, 0.6, 0.3), "Power": (0.5, 0.2, 0.8, 0.4), "Bus": (0.3, 0.25, 0.6, 0.3)}
CLASS_OF = {"+5V": "Power", "+3V3": "Power", "CASS_5V": "Power",
            "IEC_ATN": "Bus", "IEC_CLK": "Bus", "IEC_DATA": "Bus", "IEC_SRQ": "Bus", "IEC_RESET": "Bus"}

# The new connections are routed by Freerouting (tools/route_fujinet_c64.py, from the placed
# board); its session file is kept beside the board and read back here, so the board is the same
# bytes on every run. The base board's copper stays as it was.
SES = os.path.join(HERE, "..", "hardware", "fujinet-c64", "fujinet-c64.ses")
STITCH = 4.0                                         # ground via pitch (mm)
OUTLINE = (134.286, 75.7102, 182.0, 163.0)           # the base board is 134.286, 75.7102 - 175.26, 132.6371
# The base board's IO21 run from R12 to the module had its corner on a part that is gone; the
# two kept pieces end 0.22 mm apart and are joined here.
JOIN = [("RESET_3V3", "F_Cu", (136.43, 112.209), (136.271, 112.368), 0.2)]
# Ground pins the front pour cannot reach between their neighbors' tracks get their own via to the
# back pour, given to the router as fixed copper: (ref, pad, via position).
FANOUT = [("U1", "7", (158.94, 115.18))]
CREDIT_AT = (157.0, 131.0)                           # the back, between the module and the test points
REF_AT = {"J1": (150.0, 143.0)}                      # reference text moved clear of D7's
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
        lcsc = LCSC.get(ref)
        fitted = not ref.startswith(("#", "H", "TP"))
        inst = ["symbol", ["lib_id", Q(symname)], ["at", num(sx), num(sy), "0"], ["unit", "1"],
                ["exclude_from_sim", "no"], ["in_bom", "yes" if fitted else "no"], ["on_board", "yes"], ["dnp", "no"],
                ["uuid", Q(sym_uuid(ref))],
                ["property", Q("Reference"), Q(ref), ["at", num(sx), num(sy + top - 6.35), "0"], font],
                ["property", Q("Value"), Q(value), ["at", num(sx), num(sy + top - 3.81), "0"], font],
                ["property", Q("Footprint"), Q(fp), ["at", num(sx), num(sy), "0"], hidden]]
        desc = next((str(p[2]) for p in find(sdef, "property") if p[1] == "Description"), "")
        if desc: inst.append(["property", Q("Description"), Q(desc), ["at", num(sx), num(sy), "0"], hidden])
        if fitted:
            inst += [["property", Q("LCSC"), Q(lcsc[0]), ["at", num(sx), num(sy), "0"], hidden],
                     ["property", Q("MPN"), Q(lcsc[1]), ["at", num(sx), num(sy), "0"], hidden],
                     ["property", Q("LCSC status"), Q("%s (JLCPCB, %s)" % (lcsc[2], STOCK_DATE)), ["at", num(sx), num(sy), "0"], hidden]]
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
def set_netclasses(board, pcbnew):
    ns = board.GetDesignSettings().m_NetSettings
    for name, (w, c, vd, vh) in CLASSES.items():
        nc = ns.GetDefaultNetclass() if name == "Default" else pcbnew.NETCLASS(name)
        nc.SetTrackWidth(pcbnew.FromMM(w)); nc.SetClearance(pcbnew.FromMM(c))
        nc.SetViaDiameter(pcbnew.FromMM(vd)); nc.SetViaDrill(pcbnew.FromMM(vh))
        if name != "Default": ns.SetNetclass(name, nc)
    for net, name in sorted(CLASS_OF.items()): ns.SetNetclassPatternAssignment(net, name)
    ns.RecomputeEffectiveNetclasses()
    board.SynchronizeNetsAndNetClasses(True)

def pro_net_settings():
    classes = []
    for i, (name, (w, c, vd, vh)) in enumerate(CLASSES.items()):
        classes.append({"name": name, "track_width": w, "clearance": c, "via_diameter": vd, "via_drill": vh,
                        "microvia_diameter": 0.3, "microvia_drill": 0.1, "diff_pair_gap": 0.25,
                        "diff_pair_via_gap": 0.25, "diff_pair_width": 0.2, "bus_width": 12, "wire_width": 6,
                        "line_style": 0, "pcb_color": "rgba(0, 0, 0, 0.000)",
                        "schematic_color": "rgba(0, 0, 0, 0.000)",
                        "priority": 2147483647 if name == "Default" else i})
    return {"classes": classes, "meta": {"version": 5}, "net_colors": {}, "netclass_assignments": {},
            "netclass_patterns": [{"netclass": c, "pattern": n} for n, c in sorted(CLASS_OF.items())]}

def add_routes(board, pcbnew, netinfo, path, stable_id):
    """The wires and vias of a Freerouting session, added to the board. A wire the board already
    has (the base copper, which the router was given as fixed) is not added twice."""
    ses = parse(open(path).read())
    routes = first(ses, "routes")
    unit = {"um": 1000.0, "mil": 25400.0, "mm": 1e6}[str(first(routes, "resolution")[1])] / float(first(routes, "resolution")[2])
    pt = lambda x, y: pcbnew.VECTOR2I(int(round(float(x) * unit)), int(round(-float(y) * unit)))
    have = set()
    for t in board.GetTracks():
        if t.GetClass() == "PCB_TRACK":
            a, b = (t.GetStart().x, t.GetStart().y), (t.GetEnd().x, t.GetEnd().y)
            have.add((t.GetNetname(), t.GetLayer(), min(a, b), max(a, b)))
    layers = {"F.Cu": pcbnew.F_Cu, "B.Cu": pcbnew.B_Cu}
    added = [0, 0]
    for net in find(first(routes, "network_out"), "net"):
        ni = netinfo[str(net[1])]
        for w in find(net, "wire"):
            path_ = first(w, "path")
            layer, width, xy = layers[str(path_[1])], int(round(float(path_[2]) * unit)), path_[3:]
            pts = [pt(xy[i], xy[i + 1]) for i in range(0, len(xy), 2)]
            for a, b in zip(pts, pts[1:]):
                key = (str(net[1]), layer, min((a.x, a.y), (b.x, b.y)), max((a.x, a.y), (b.x, b.y)))
                if a == b or key in have: continue
                t = pcbnew.PCB_TRACK(board)
                t.SetStart(a); t.SetEnd(b); t.SetWidth(width); t.SetLayer(layer); t.SetNet(ni)
                stable_id(t); board.Add(t); added[0] += 1
        for v in find(net, "via"):
            d, h = re.search(r"_(\d+):(\d+)_um", str(v[1])).groups()
            via = pcbnew.PCB_VIA(board)
            via.SetPosition(pt(v[2], v[3])); via.SetWidth(pcbnew.FromMM(int(d) / 1000.0))
            via.SetDrill(pcbnew.FromMM(int(h) / 1000.0)); via.SetNet(ni)
            stable_id(via); board.Add(via); added[1] += 1
    return added

def trim_dangling(board, pcbnew, rm):
    """Remove base copper left with an end that reaches nothing (it led to a pin that moved). One
    pass only: a stub's other end may be where a routed wire joins it."""
    removed = 0
    if True:
        tracks = [t for t in board.GetTracks() if t.GetClass() == "PCB_TRACK"]
        vias = [t for t in board.GetTracks() if t.GetClass() == "PCB_VIA"]
        pads = [p for fp in board.GetFootprints() for p in fp.Pads()]
        def reached(t, at):
            for o in tracks + vias:
                if o is not t and o.GetNetCode() == t.GetNetCode() and o.IsOnLayer(t.GetLayer()) \
                        and o.GetEffectiveShape(t.GetLayer()).Collide(at, 0):
                    return True
            for p in pads:
                if p.GetNetCode() == t.GetNetCode() and p.IsOnLayer(t.GetLayer()) and p.GetEffectiveShape(t.GetLayer()).Collide(at, 0):
                    return True
            return False
        dead = [t for t in tracks if not (reached(t, t.GetStart()) and reached(t, t.GetEnd()))]
        for t in dead: rm(t); removed += 1
    return removed

def stitch(board, pcbnew, netinfo, stable_id, x0, y0, x1, y1):
    """Ground vias on a grid wherever one fits clear of all other copper, holes, the outline and
    the silkscreen, so the two ground pours are tied together across the board."""
    d, h, gap = 0.6, 0.3, 0.3
    obstacles = []
    for fp in board.GetFootprints():
        for p in fp.Pads():
            for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
                if p.IsOnLayer(layer): obstacles.append(p.GetEffectiveShape(layer))
            if p.GetDrillSizeX() > 0: obstacles.append(p.GetEffectiveHoleShape())
        for g in list(fp.GraphicalItems()) + list(fp.GetFields()):
            if g.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS) and (g.GetClass() != "PCB_FIELD" or g.IsVisible()):
                obstacles.append(g.GetEffectiveShape(g.GetLayer()))
    for t in board.GetTracks(): obstacles.append(t.GetEffectiveShape(t.GetLayer() if t.GetClass() == "PCB_TRACK" else pcbnew.F_Cu))
    for g in board.GetDrawings():
        if g.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS): obstacles.append(g.GetEffectiveShape(g.GetLayer()))
    clear = pcbnew.FromMM(d / 2 + gap)
    n = []
    y = y0 + 1.5
    while y < y1 - 1.0:
        x = x0 + 1.5
        while x < x1 - 1.0:
            at = pcbnew.VECTOR2I(pcbnew.FromMM(x), pcbnew.FromMM(y))
            if not any(o.Collide(at, clear) for o in obstacles):
                via = pcbnew.PCB_VIA(board)
                via.SetPosition(at); via.SetWidth(pcbnew.FromMM(d)); via.SetDrill(pcbnew.FromMM(h))
                via.SetNet(netinfo["GND"]); stable_id(via); board.Add(via); n.append(via)
                obstacles.append(via.GetEffectiveShape(pcbnew.F_Cu))
            x += STITCH
        y += STITCH
    return n

FAB_LAYERS = "F.Cu,B.Cu,F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts"
DATED = [(re.compile(r"^%TF\.CreationDate,.*\n", re.M), ""), (re.compile(r"^; #@! TF\.CreationDate,.*\n", re.M), ""),
         (re.compile(r"(G04 Created by KiCad \(PCBNEW [^)]*\)) date [^*]*"), r"\1"),
         (re.compile(r"(; DRILL file KiCad \S+) date \S+"), r"\1"),
         (re.compile(r'\n\s*"CreationDate": "[^"]*",?'), "")]

def module_courtyard(fp, pcbnew, mm, gone, stable_id):
    """The DevKitC module stands on two 8.5 mm 1x19 sockets, above the parts under it (as on the
    base board), so on the board itself it takes only the two socket rows. Its courtyard becomes a
    rectangle round each row: the socket body (2.54 mm wide, 1.27 mm past the end pins) and 0.25 mm.
    The module's outline stays on the silkscreen and fabrication layers."""
    for g in list(fp.GraphicalItems()):
        if g.GetLayer() == pcbnew.F_CrtYd:
            fp.Remove(g); gone.append(g)
    rows = {}
    for p in fp.Pads():
        rows.setdefault(p.GetPosition().x, []).append(p.GetPosition().y)
    edge = mm(1.27 + 0.25)
    for x, ys in sorted(rows.items()):
        s = pcbnew.PCB_SHAPE(fp)
        s.SetShape(pcbnew.SHAPE_T_RECT)
        s.SetLayer(pcbnew.F_CrtYd)
        s.SetWidth(mm(0.05))
        s.SetStart(pcbnew.VECTOR2I(x - edge, min(ys) - edge))
        s.SetEnd(pcbnew.VECTOR2I(x + edge, max(ys) + edge))
        stable_id(s)
        fp.Add(s)

def rotcheck(cache):
    """Each assembled footprint on the board against JLCPCB's for its part number
    (tools/jlc_rotcheck.py): prints the lines JLC_CORRECTION holds, and any part it could not check."""
    items, board = jlc_rotcheck.board_parts(os.path.join(HERE, "..", "hardware", "fujinet-c64", "fujinet-c64.kicad_pcb"),
                                            {ref: v[0] for ref, v in LCSC.items() if v[2].startswith("assembled")})
    jlc_rotcheck.check(items, cache)
    sys.stdout.flush()
    os._exit(0)

def write_fab(out):
    """JLCPCB's files, in fab/ beside the board: Gerbers and drill file from kicad-cli with their
    dates taken out (so they are the same bytes on every run), and the BOM and placement lists
    of the parts JLCPCB fits, in its column names. Parts fitted by hand are listed apart."""
    fab = os.path.join(os.path.dirname(os.path.abspath(out)), "fab")
    os.makedirs(fab, exist_ok=True)
    name = os.path.basename(out)[:-len(".kicad_pcb")]
    run = lambda *a: subprocess.run(["kicad-cli", "pcb"] + list(a), check=True,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    run("export", "gerbers", "-l", FAB_LAYERS, "--no-protel-ext", "-o", fab + "/", out)
    run("export", "drill", "--format", "excellon", "--excellon-units", "mm", "-o", fab + "/", out)
    pos = os.path.join(fab, "pos.tmp.csv")
    run("export", "pos", "--format", "csv", "--units", "mm", "--side", "both", "-o", pos, out)
    for f in sorted(os.listdir(fab)):
        if f.endswith((".gbr", ".gbrjob", ".drl")):
            text = open(os.path.join(fab, f)).read()
            for rx, rep in DATED: text = rx.sub(rep, text)
            open(os.path.join(fab, f), "w").write(text)
    import csv
    rows = list(csv.DictReader(open(pos)))
    os.remove(pos)
    values, packages = {}, {}
    for r in rows: values[r["Ref"]], packages[r["Ref"]] = r["Val"], r["Package"]
    key = lambda r: (re.match(r"[A-Z]+", r).group(), int(re.search(r"\d+", r).group()))
    fitted = [refs for refs, num_, mpn, status in PARTS if status.startswith("assembled")]
    with open(os.path.join(fab, name + "-bom.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for refs, num_, mpn, status in PARTS:
            if not status.startswith("assembled"): continue
            refs = sorted(refs, key=key)
            w.writerow([mpn, ",".join(refs), packages[refs[0]], num_])
    with open(os.path.join(fab, name + "-cpl.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        wanted = {r for refs in fitted for r in refs}
        for r in sorted(rows, key=lambda r: key(r["Ref"])):
            if r["Ref"] not in wanted: continue
            if r["Side"] != "top": sys.exit("%s: on the back; the JLCPCB corrections are worked out for the front" % r["Ref"])
            c = LCSC[r["Ref"]][0]
            if c not in JLC_CORRECTION: sys.exit("%s: part %s has no JLCPCB rotation check (run rotcheck)" % (r["Ref"], c))
            mx, my, rot = jlc_rotcheck.placement(float(r["PosX"]), float(r["PosY"]), float(r["Rot"]), JLC_CORRECTION[c])
            w.writerow([r["Ref"], "%.3fmm" % mx, "%.3fmm" % my, "Top", "%g" % rot])
    with open(os.path.join(fab, name + "-hand-assembled.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Designator", "Part", "LCSC Part #", "Why"])
        for refs, num_, mpn, status in PARTS:
            if status.startswith("assembled"): continue
            w.writerow([",".join(sorted(refs, key=key)), mpn, num_, status])

def make_board(out, routed=True):
    import pcbnew
    mm = lambda v: pcbnew.FromMM(float(v))
    parts, carried = design()
    nets = nets_of(parts)
    def pin_names(sym):
        lib, name = sym.split(":")
        sdef = library_symbol(lib, name) or carried.get(sym)
        desc = next((str(p[2]) for p in find(sdef, "property") if p[1] == "Description"), "")
        return {pnum: pname for u, pnum, pname, x, y, a in symbol_pins(sdef)}, desc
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
    set_netclasses(board, pcbnew)
    for net, layer, a, b, w in JOIN:                 # base copper whose join went with a removed part
        t = pcbnew.PCB_TRACK(board)
        t.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1]))); t.SetEnd(pcbnew.VECTOR2I(mm(b[0]), mm(b[1])))
        t.SetWidth(mm(w)); t.SetLayer(getattr(pcbnew, layer)); t.SetNet(netinfo[net])
        stable_id(t); board.Add(t)
    fanout = FANOUT

    def wire(fp, ref, value, table, symbol):
        pin_names, desc = symbol
        fp.SetReference(ref); fp.SetValue(value)
        fp.SetField("Description", desc)              # as the schematic's symbol has it
        if ref.startswith("H"): fp.SetExcludedFromBOM(True)
        if not ref.startswith(("H", "TP")):
            lcsc = LCSC[ref]
            for name, text in (("LCSC", lcsc[0]), ("MPN", lcsc[1]), ("LCSC status", "%s (JLCPCB, %s)" % (lcsc[2], STOCK_DATE))):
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
            if net is None and p.GetNumber() in pin_names:   # a pin marked no-connect: named as KiCad names it
                net = "unconnected-(%s-%s-Pad%s)" % (ref, pin_names[p.GetNumber()], p.GetNumber())
                if net not in netinfo:
                    netinfo[net] = pcbnew.NETINFO_ITEM(board, net); board.Add(netinfo[net])
            if net is None: p.SetNetCode(0)
            else: p.SetNet(netinfo[net])

    on_board = {fp.GetReference(): fp for fp in board.GetFootprints()}
    for ref, sym, value, fpname, table, at in parts:
        if at is None:
            wire(on_board[ref], ref, value, table, pin_names(sym))
            continue
        lib, name = fpname.split(":")
        fp = pcbnew.FootprintLoad(C64_FPS if lib == "c64c-library" else "%s/%s.pretty" % (FPS, lib), name)
        if fp is None: sys.exit("%s: footprint %s not found" % (ref, fpname))
        fp.SetFPID(pcbnew.LIB_ID(lib, name))
        stable_id(fp)
        for item in list(fp.Pads()) + list(fp.GraphicalItems()) + list(fp.GetFields()): stable_id(item)
        board.Add(fp)
        wire(fp, ref, value, table, pin_names(sym))
        fp.SetOrientationDegrees(at[2])
        fp.SetPosition(pcbnew.VECTOR2I(mm(at[0]), mm(at[1])))
        fp.Reference().SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8)))
        fp.Reference().SetTextThickness(mm(0.15))
        fp.Value().SetLayer(pcbnew.F_Fab)

    for fp in board.GetFootprints():              # silkscreen of the module's USB end that falls off the board
        if fp.GetReference() == "U4":
            for g in list(fp.GraphicalItems()):
                if g.GetLayer() == pcbnew.F_SilkS and min(g.GetStart().y, g.GetEnd().y) < mm(OUTLINE[1]):
                    fp.Remove(g); gone.append(g)
            module_courtyard(fp, pcbnew, mm, gone, stable_id)
        if fp.GetReference() in REF_AT:
            fp.Reference().SetPosition(pcbnew.VECTOR2I(mm(REF_AT[fp.GetReference()][0]), mm(REF_AT[fp.GetReference()][1])))

    for ref, num_, (vx, vy) in fanout:                # a ground pin's own via, before the router runs
        pad = next(p for p in board.FindFootprintByReference(ref).Pads() if p.GetNumber() == num_)
        at = pcbnew.VECTOR2I(mm(vx), mm(vy))
        t = pcbnew.PCB_TRACK(board)
        t.SetStart(pad.GetPosition()); t.SetEnd(at); t.SetWidth(mm(CLASSES["Default"][0]))
        t.SetLayer(pcbnew.F_Cu); t.SetNet(netinfo["GND"]); stable_id(t); board.Add(t)
        via = pcbnew.PCB_VIA(board)
        via.SetPosition(at); via.SetWidth(mm(CLASSES["Default"][2])); via.SetDrill(mm(CLASSES["Default"][3]))
        via.SetNet(netinfo["GND"]); stable_id(via); board.Add(via)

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
    t.SetPosition(pcbnew.VECTOR2I(mm(CREDIT_AT[0]), mm(CREDIT_AT[1])))
    stable_id(t)
    board.Add(t)

    routing = ""
    if routed:
        if not os.path.exists(SES): sys.exit("%s: no routing session; run tools/route_fujinet_c64.py" % SES)
        wires, vias = add_routes(board, pcbnew, netinfo, SES, stable_id)
        trimmed = trim_dangling(board, pcbnew, rm)
        stitched = stitch(board, pcbnew, netinfo, stable_id, x0, y0, x1, y1)
        routing = "; routed: %d segments and %d vias added, %d dangling base segments removed, %d ground vias" % (
            wires, vias, trimmed, len(stitched))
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
    if routed:
        # a ground via that lands in a piece of pour too small to keep, on either side, ties nothing
        zones = {z.GetLayer(): z for z in board.Zones()}
        lone = [v for v in stitched if not all(zones[l].HitTestFilledArea(l, v.GetPosition()) for l in zones)]
        for v in lone: rm(v)
        if lone:
            pcbnew.ZONE_FILLER(board).Fill(board.Zones())
            routing += " (%d dropped where the pour does not reach both sides)" % len(lone)
    pcbnew.SaveBoard(out, board)

    rules = {"min_clearance": 0.15, "min_track_width": 0.15, "min_via_diameter": 0.5,
             "min_through_hole_diameter": 0.3, "min_via_annular_width": 0.1, "min_copper_edge_clearance": 0.3,
             "min_hole_clearance": 0.25, "min_hole_to_hole": 0.25}
    pro = {"board": {"design_settings": {"rules": rules}}, "net_settings": pro_net_settings(),
           "meta": {"filename": os.path.basename(out).replace(".kicad_pcb", ".kicad_pro"), "version": 3}}
    open(out.replace(".kicad_pcb", ".kicad_pro"), "w").write(json.dumps(pro, indent=2) + "\n")

    subprocess.run([sys.executable, os.path.join(HERE, "stamp_fujibench.py"), "--move", out], check=True)
    count = [0]
    def stable(m):
        count[0] += 1
        return '(uuid "%s")' % uuid.uuid5(NS, "pcb %d" % count[0])
    text = re.sub(r'\(uuid "[0-9a-f-]+"\)', stable, open(out).read())
    open(out, "w").write(text)
    if routed: write_fab(out)
    print("%s: %d footprints, %d nets; base copper kept on %d nets (%d segments and vias), removed %d%s" % (
        out, len(board.GetFootprints()), len(nets), len(set(keep_copper.values())), kept, removed, routing))
    sys.stdout.flush()
    os._exit(0)                                 # skip the library's teardown of the removed items

if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in ("sch", "pcb", "placed", "rotcheck"): sys.exit(__doc__)
    if sys.argv[1] == "sch": make_schematic(sys.argv[2])
    elif sys.argv[1] == "rotcheck": rotcheck(sys.argv[2])
    else: make_board(sys.argv[2], routed=sys.argv[1] == "pcb")
