#!/usr/bin/env python3
"""Build the schematic of Princess, our telephone line and modem module, as a KiCad project of
generated sheets.

usage: make_princess.py sch hardware/princess/princess.kicad_sch
       make_princess.py render <outdir>     one dark SVG and PNG per sheet

Three sheets under a root sheet, joined by global labels:

  Line side      everything at telephone network voltage: the jack, fuses, the surge protector, the
                 relay contacts that give the line to path A or path B, and path A's own line circuit
                 (ring detector input, rectifier, hook switch output, DC holding circuit, the line
                 winding of the transformer).
  ISOmodem       path B, drawn but not fitted: a Skyworks Si24xx modem with its Si3018 line-side
                 device, copied from figure 19 and the bill of materials of Skyworks AN93 rev 1.41.
  Board side     the 3.3 V side: the transformer's second winding, the hybrid, the audio codec for a
                 soft modem run by the host, caller ID, the ID memory, the relay and hook drivers, the
                 serial port buffer, the lights and the host header.

Every part is marked line side or board side (SIDE below). The generator refuses to write a
schematic in which a net touches both sides: the only parts allowed to have pins on both are the
transformer, the two optocouplers, the relay and the ISOmodem's four isolation capacitors.

Symbols are KiCad's where it has one; the modem chips, the relay and the caller ID chip are drawn
here as plain rectangles (hardware/princess/princess.kicad_sym). The board, routing and fabrication
outputs are not part of this stage. Every output is the same bytes on every run."""
import json, os, re, shutil, subprocess, sys, uuid

SYMS = "/usr/share/kicad/symbols"
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
NS = uuid.UUID("5e7a1850-0000-4000-8000-7072696e6365")
NAME = "princess"
HW = os.path.join(ROOT, "hardware", NAME)
TITLE = "Princess: telephone line and modem module"
REV = "0.1"

# ------------------------------------------------------------------------------------------
# KiCad s-expressions (as tools/make_fujimesh.py)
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
def num(v):
    s = "%.4f" % v
    return s.rstrip("0").rstrip(".") if "." in s else s

_libs = {}
def library_symbol(lib, name):
    """The symbol as a schematic stores it: named LIB:NAME, with a derived symbol flattened."""
    if lib not in _libs:
        _libs[lib] = parse(open("%s/%s.kicad_sym" % (SYMS, lib)).read())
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

# ------------------------------------------------------------------------------------------
# Our own symbols: a rectangle with the part's real pin names
# ------------------------------------------------------------------------------------------
BOX = {}        # name -> the symbol, as the library file stores it
FONT = ["effects", ["font", ["size", "1.27", "1.27"]]]

def box_symbol(name, pins, ref="U", rows="dip"):
    """A rectangular symbol. pins: [(number, name)] in package order. rows "dip": the first half
    down the left side and the rest up the right, as a DIP is numbered; "pairs": odd entries on the
    left and even ones on the right, as a two-row connector is numbered."""
    if rows == "dip":
        half = (len(pins) + 1) // 2
        left, right = pins[:half], pins[half:][::-1]
    else:
        left, right = pins[0::2], pins[1::2]
    n = max(len(left), len(right))
    longest = max(len(p[1]) for p in pins)
    w = max(7.62, math_ceil((longest * 1.1 + 2.0) / 2.54) * 2.54)
    top = 2.54 * (n // 2)
    body = ["symbol", Q(name + "_0_1"),
            ["rectangle", ["start", num(-w), num(top + 2.54)], ["end", num(w), num(top - 2.54 * n)],
             ["stroke", ["width", "0.254"], ["type", "default"]], ["fill", ["type", "background"]]]]
    unit = ["symbol", Q(name + "_1_1")]
    for side, x, ang in ((left, -(w + 2.54), "0"), (right, w + 2.54, "180")):
        for i, (number, pname) in enumerate(side):
            unit.append(["pin", "passive", "line", ["at", num(x), num(top - 2.54 * i), ang], ["length", "2.54"],
                         ["name", Q(pname), FONT], ["number", Q(str(number)), FONT]])
    hidden = ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]
    BOX[name] = ["symbol", Q(name), ["pin_names", ["offset", "1.016"]], ["exclude_from_sim", "no"],
                 ["in_bom", "yes"], ["on_board", "yes"],
                 ["property", Q("Reference"), Q(ref), ["at", "0", num(top + 5.08), "0"], FONT],
                 ["property", Q("Value"), Q(name), ["at", "0", num(top - 2.54 * n - 2.54), "0"], FONT],
                 ["property", Q("Footprint"), Q(""), ["at", "0", "0", "0"], hidden],
                 ["property", Q("Datasheet"), Q(""), ["at", "0", "0", "0"], hidden],
                 body, unit]
    return NAME + ":" + name

def math_ceil(v):
    return int(v) + (1 if v > int(v) else 0)

_defs = {}
def symbol_def(symname):
    if symname not in _defs:
        lib, name = symname.split(":")
        _defs[symname] = (["symbol", Q(symname)] + BOX[name][2:]) if lib == NAME else library_symbol(lib, name)
    return _defs[symname]

def body_top(sdef):
    """The highest y of the symbol's drawn outline (rectangles and polylines), in symbol units."""
    ys = []
    def walk(x):
        for y in x:
            if isinstance(y, list) and y:
                if y[0] in ("start", "end", "xy") and len(y) >= 3: ys.append(float(y[2]))
                elif y[0] != "pin": walk(y)
    walk(sdef)
    return max(ys) if ys else 0.0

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
    """pin number -> net (None = not connected), from a table keyed by pin name or number."""
    out, used = {}, set()
    for unit, number, name, *_ in symbol_pins(sdef):
        if number in pins: out[number] = pins[number]; used.add(number)
        elif name in pins: out[number] = pins[name]; used.add(name)
        else: sys.exit("%s: pin %s (%s) has no net" % (ref, number, name))
    extra = set(pins) - used
    if extra: sys.exit("%s: no such pins: %s" % (ref, sorted(extra)))
    return out

# ------------------------------------------------------------------------------------------
# Supplier numbers, as a search of JLCPCB's parts list showed on 2026-12-11 (stock is that day's)
# ------------------------------------------------------------------------------------------
LCSC = {
    "P3100SC": ("C5364055", 4225), "G6K-2F-Y 5V": ("C47190", 70107), "TLP627": ("C30336", 9939),
    "H11AA1": ("C416004", 3894), "HT9032D": ("C22397227", 434), "ES8388": ("C365736", 30615),
    "TLV9062": ("C398355", 176276), "MB6S": ("C114014", 201622), "DF04S": ("C155531", 2906),
    "MMBTA42": ("C20069138", 250086), "MMBTA92": ("C20069146", 401623), "MMBTA06": ("C22458940", 64591),
    "BCP56-16": ("C22751462", 63949), "BZT52C18": ("C19077414", 649227), "BZT52C3V3": ("C19077396", 626484),
    "2N7002": ("C8545", 5125658), "1N4148WS": ("C2128", 4910075), "3.579545 MHz": ("C2195", 11494),
    "BLM18AG601SN1": ("C19330", 306315), "33pF Y2": ("C48937409", 2916), "74LVC125A": ("C6059", 51149),
    "AMS1117-3.3": ("C6067465", 135143), "RJ11 6P2C": ("C7205186", 113), "43V zener": ("C235770", 5),
}
HAND = "hand-fitted: not in JLCPCB's list"
UNCONFIRMED = {
    "TY-145P": HAND + "; Triad Magnetics TY-145P, 600:600 ohm, 1500 V, through hole",
    "Si2434-D-FT": HAND + "; any Si2493/57/34/15/04 revision D in TSSOP-24 fits",
    "Si3018-F-FS": HAND,
    "1.25 A telecom fuse": HAND + "; a 1.25 A fuse or PTC rated for telephone lines, type not chosen",
    "680pF Y2": "not looked up",
    "4.9152 MHz": "not looked up",
    "M24C02": "not looked up; the search found no 2 kbit I2C memory under the names tried",
    "generic": "ordinary value, not looked up",
    "high voltage": "ordinary value at 250 V, not looked up",
    "half watt": "ordinary value at 1/2 W, not looked up",
    "header": "2 x 13 pin header, 2.54 mm, not looked up",
    "LED": "0603 light, color not chosen (the bench's themes decide), not looked up",
}

SHEETS = [("line", "Line side"), ("iso", "ISOmodem footprint"), ("board", "Board side")]
PARTS = []      # (sheet, ref, symbol, value, footprint, {pin name or number: net}, bom key)
SIDE = {}       # ref -> "line", "board" or {pin number: side} for a part that bridges the two
DNF = set()     # refs drawn but not fitted
SOURCE = {}     # ref -> where its place in the circuit and its value come from
_src = [""]

def part(sheet, ref, sym, value, fp, pins, bom=None, side=None, fit=True):
    PARTS.append((sheet, ref, sym, value, fp, pins, bom if bom is not None else value))
    SIDE[ref] = side if side is not None else ("board" if sheet == "board" else "line")
    SOURCE[ref] = _src[0]
    if not fit: DNF.add(ref)

R0603 = "Resistor_SMD:R_0603_1608Metric"
R1206 = "Resistor_SMD:R_1206_3216Metric"
R2010 = "Resistor_SMD:R_2010_5025Metric"
C0603 = "Capacitor_SMD:C_0603_1608Metric"
C0805 = "Capacitor_SMD:C_0805_2012Metric"
C1206 = "Capacitor_SMD:C_1206_3216Metric"
C1812 = "Capacitor_SMD:C_1812_4532Metric"
C1808 = "Capacitor_SMD:C_1808_4520Metric"
SOD123 = "Diode_SMD:D_SOD-123"
SOD323 = "Diode_SMD:D_SOD-323"
SOT23 = "Package_TO_SOT_SMD:SOT-23"
SOT223 = "Package_TO_SOT_SMD:SOT-223-3_TabPin2"
SOIC8 = "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm"
SOIC16 = "Package_SO:SOIC-16_3.9x9.9mm_P1.27mm"
TSSOP14 = "Package_SO:TSSOP-14_4.4x5mm_P0.65mm"
TSSOP24 = "Package_SO:TSSOP-24_4.4x7.8mm_P0.65mm"
LED0603 = "LED_SMD:LED_0603_1608Metric"
OWN = NAME + ":"

def R(sheet, ref, value, a, b, fp=R0603, bom="generic", **kw):
    part(sheet, ref, "Device:R", value, fp, {"1": a, "2": b}, bom, **kw)
def C(sheet, ref, value, a, b, fp=C0603, bom="generic", **kw):
    part(sheet, ref, "Device:C", value, fp, {"1": a, "2": b}, bom, **kw)
def CP(sheet, ref, value, plus, minus, fp=C1206, bom="generic", **kw):
    part(sheet, ref, "Device:C_Polarized", value, fp, {"1": plus, "2": minus}, bom, **kw)
def NPN(sheet, ref, kind, b, c, e, **kw):
    part(sheet, ref, "Transistor_BJT:" + kind, kind, SOT23, {"B": b, "C": c, "E": e}, **kw)
def FET(sheet, ref, g, d, s):
    part(sheet, ref, "Transistor_FET:2N7002", "2N7002", SOT23, {"G": g, "D": d, "S": s})

# The Skyworks chips, from AN93 rev 1.41 figure 19 (pin numbers as printed on the two symbols)
SI24XX = [(1, "CLKIN/XTALI"), (2, "XTALO"), (3, "CLKOUT/EECS"), (4, "alt_RI/TXCLK"), (5, "VD3.3"), (6, "GND"),
          (7, "VDA"), (8, "RTS"), (9, "RXD"), (10, "TXD"), (11, "CTS"), (12, "RESET"),
          (13, "C2A"), (14, "C1A"), (15, "AOUT/INT"), (16, "INT"), (17, "RI"), (18, "EESD"),
          (19, "VDB"), (20, "GND"), (21, "VD3.3"), (22, "ESC"), (23, "DCD"), (24, "EECLK/RXCLK")]
SI3018 = [(1, "QE"), (2, "DCT"), (3, "RX"), (4, "IB"), (5, "C1B"), (6, "C2B"), (7, "VREG"), (8, "RNG1"),
          (9, "RNG2"), (10, "VREG2"), (11, "SC"), (12, "QE2"), (13, "QB"), (14, "DCT3"), (15, "IGND"), (16, "DCT2")]
# From memory, not from a data sheet (see the README): the relay's terminals and the caller ID chip's pins
G6K = [(1, "COIL+"), (2, "NC1"), (3, "COM1"), (4, "NO1"), (5, "NO2"), (6, "COM2"), (7, "NC2"), (8, "COIL-")]
HT9032 = [(1, "TIP"), (2, "RING"), (3, "PDWN"), (4, "VSS"), (5, "X2"), (6, "X1"), (7, "DOUT"), (8, "VDD")]

HEADER = ["+5V", "+5V", "GND", "GND", "UART_TXD", "UART_RXD", "UART_RTS_N", "UART_CTS_N", "UART_DTR_N", "UART_DCD_N",
          "UART_RI_N", "MODEM_RESET_N", "PATH_SEL", "OFFHOOK", "RING_DET_N", "CID_DATA", "CID_PDWN", "I2C_SDA",
          "I2C_SCL", "I2S_MCLK", "I2S_BCLK", "I2S_LRCK", "I2S_SDIN", "I2S_SDOUT", "+3V3", "GND"]
HEADER_NOTE = {
    "UART_TXD": "serial data from the host to the modem", "UART_RXD": "serial data from the modem to the host",
    "UART_RTS_N": "host ready (flow control)", "UART_CTS_N": "modem ready (flow control)",
    "UART_DTR_N": "host present; reaches the ISOmodem's ESC pin only if R60 is fitted",
    "UART_DCD_N": "carrier detected", "UART_RI_N": "ringing",
    "MODEM_RESET_N": "resets the ISOmodem; pulled up", "PATH_SEL": "low or open: path A (our circuit); high: path B (ISOmodem)",
    "OFFHOOK": "path A: high takes the line", "RING_DET_N": "path A: low while the line rings",
    "CID_DATA": "path A: caller ID data, 1200 baud", "CID_PDWN": "path A: high powers the caller ID chip down",
    "I2C_SDA": "codec control and the ID memory", "I2C_SCL": "codec control and the ID memory",
    "I2S_MCLK": "codec master clock from the host", "I2S_BCLK": "codec bit clock", "I2S_LRCK": "codec sample clock",
    "I2S_SDIN": "samples from the host to the line", "I2S_SDOUT": "samples from the line to the host",
    "+5V": "power in", "+3V3": "the module's own 3.3 V, out, for reference only", "GND": "ground",
}

def line():
    k = "line"
    _src[0] = "ours; the 1.25 A fuse and the 275 V protector are what AN93 section 10.4.2 and its bill of materials ask for"
    part(k, "J1", "Connector:6P2C", "RJ11", "Connector_RJ:RJ12_Amphenol_54601-x06_Horizontal", {"1": "TIP_J", "2": "RING_J"}, "RJ11 6P2C")
    part(k, "F1", "Device:Fuse", "1.25A", OWN + "Fuse_Telecom", {"1": "TIP_J", "2": "TIP_F"}, "1.25 A telecom fuse")
    part(k, "F2", "Device:Fuse", "1.25A", OWN + "Fuse_Telecom", {"1": "RING_J", "2": "RING_F"}, "1.25 A telecom fuse")
    part(k, "RV1", "Device:D_TVS", "P3100SC", "Diode_SMD:D_SMB", {"1": "TIP_F", "2": "RING_F"}, "P3100SC")
    _src[0] = "ours; terminal numbers from memory"
    part(k, "K1", box_symbol("G6K-2F-Y", G6K, ref="K"), "G6K-2F-Y 5V", OWN + "Relay_Omron_G6K-2F-Y",
         {"COIL+": "+5V", "COIL-": "K1_COIL", "COM1": "TIP_F", "COM2": "RING_F",
          "NC1": "A_TIP", "NC2": "A_RING", "NO1": "B_TIP", "NO2": "B_RING"},
         side={"1": "board", "8": "board", "2": "line", "3": "line", "4": "line", "5": "line", "6": "line", "7": "line"})
    # Path A: ring detector. The capacitor blocks the line's DC; the optocoupler's two LEDs take both half cycles.
    _src[0] = "ours, a common transformer line circuit; values estimated"
    C(k, "C100", "470nF 250V", "A_TIP", "A_RD1", C1812, "high voltage")
    R(k, "R100", "22k 1/2W", "A_RD1", "A_RD2", R2010, "half watt")
    part(k, "U10", "Isolator:H11AA1", "H11AA1", "Package_DIP:SMDIP-6_W9.53mm",
         {"1": "A_RD2", "2": "A_RING", "3": None, "4": "GND", "5": "RING_DET_N", "6": None}, "H11AA1",
         side={"1": "line", "2": "line", "3": "board", "4": "board", "5": "board", "6": "board"})
    # Rectifier, so the hook switch and the holding circuit see one polarity whichever way the line is wired
    part(k, "D10", "Device:D_Bridge_+-AA", "MB6S", "Package_TO_SOT_SMD:TO-269AA",
         {"1": "A_LINE+", "2": "A_LINE-", "3": "A_TIP", "4": "A_RING"}, "MB6S")
    # Hook switch: the optocoupler's transistor (300 V, 150 mA) closes the loop
    part(k, "U11", "Isolator:TLP627", "TLP627", "Package_DIP:SMDIP-4_W9.53mm",
         {"1": "HOOK_A", "2": "HOOK_K", "3": "A_HOOK", "4": "A_LINE+"}, "TLP627",
         side={"1": "board", "2": "board", "3": "line", "4": "line"})
    # DC holding circuit: draws the loop current while looking like a high impedance to the modem's tones
    R(k, "R101", "33k", "A_HOOK", "A_GYB")
    R(k, "R102", "18k", "A_GYB", "A_LINE-")
    CP(k, "C101", "10uF 25V", "A_GYB", "A_LINE-")
    NPN(k, "Q10", "MMBTA42", "A_GYB", "A_HOOK", "A_GYD")
    part(k, "Q11", "Transistor_BJT:BCP56", "BCP56-16", SOT223, {"1": "A_GYD", "2": "A_HOOK", "3": "A_GYE", "4": "A_HOOK"}, "BCP56-16")
    R(k, "R103", "22R 1/2W", "A_GYE", "A_LINE-", R2010, "half watt")
    part(k, "D11", "Device:D_Zener", "BZT52C18", SOD123, {"K": "A_HOOK", "A": "A_LINE-"}, "BZT52C18")
    # Line winding of the transformer, with the DC kept out of it
    C(k, "C102", "2.2uF 50V", "A_HOOK", "A_TP1", C1206)
    part(k, "T1", "Device:Transformer_1P_1S", "TY-145P 600:600", OWN + "Transformer_Triad_TY-145P",
         {"1": "A_TP1", "2": "A_LINE-", "3": "SEC_A", "4": "SEC_B"}, "TY-145P",
         side={"1": "line", "2": "line", "3": "board", "4": "board"})
    # A small path round the open hook switch and rectifier, so caller ID tones reach the winding while on hook
    C(k, "C103", "4.7nF 250V", "A_TIP", "A_TP1", C1206, "high voltage")
    C(k, "C104", "4.7nF 250V", "A_RING", "A_LINE-", C1206, "high voltage")

def iso():
    k = "iso"
    _src[0] = "AN93 rev 1.41, figure 19 and section 4.3"
    def r(ref, value, a, b, fp=R0603, bom="generic", side="line"): R(k, ref, value, a, b, fp, bom, side=side, fit=False)
    def c(ref, value, a, b, fp=C0603, bom="generic", side="line"): C(k, ref, value, a, b, fp, bom, side=side, fit=False)
    def q(ref, kind, b, cc, e): NPN(k, ref, kind, b, cc, e, fit=False)
    # Line side. AN93's RV1 is this board's RV1 on the first sheet, and its fuse is F1/F2.
    r("R15", "0R", "B_TIP", "B_T1"); r("R16", "0R", "B_RING", "B_R1")
    c("C8", "680pF Y2", "GND", "B_T1", C1808, "680pF Y2", side={"1": "board", "2": "line"})
    c("C9", "680pF Y2", "GND", "B_R1", C1808, "680pF Y2", side={"1": "board", "2": "line"})
    for ref, a, b in (("FB1", "B_T1", "B_AC1"), ("FB2", "B_R1", "B_AC2")):
        part(k, ref, "Device:FerriteBead", "BLM18AG601SN1", "Inductor_SMD:L_0603_1608Metric", {"1": a, "2": b}, "BLM18AG601SN1", fit=False)
    part(k, "D1", "Device:D_Bridge_+-AA", "DF04S", "Diode_SMD:Diode_Bridge_Vishay_DFS",
         {"1": "B_VP", "2": "IGND", "3": "B_AC1", "4": "B_AC2"}, "DF04S", fit=False)
    c("C3", "10nF 250V", "B_VP", "IGND", C1206, "high voltage")
    r("R7", "20M", "B_AC1", "B_RNG1"); r("R8", "20M", "B_AC2", "B_RNG2")
    r("R6", "100k", "B_VP", "B_Q2B"); c("C10", "10nF 16V", "B_VP", "B_Q2B")
    q("Q1", "MMBTA42", "B_Q1B", "B_VP", "B_N1")
    q("Q2", "MMBTA92", "B_Q2B", "B_Q1B", "B_VP")
    q("Q3", "MMBTA42", "B_DCT2", "B_Q2B", "B_QE")
    part(k, "Z1", "Device:D_Zener", "43V 1/2W", SOD123, {"K": "B_Q1B", "A": "B_QE"}, "43V zener", fit=False)
    r("R5", "100k", "B_N1", "B_Q1B"); r("R3", "3k65 1/2W", "B_Q1B", "B_DCT2", R2010, "half watt")
    r("R4", "2k49 1/2W", "B_QB", "B_Q1B", R2010, "half watt")
    q("Q4", "MMBTA06", "B_QB", "B_N1", "B_QE2")
    r("R11", "73R2 1/2W", "B_Q5C", "B_N1", R2010, "half watt")
    q("Q5", "MMBTA06", "B_Q5B", "B_Q5C", "B_DCT3")
    r("R2", "150R", "B_Q5B", "B_DCT2")
    r("R10", "536R 1/4W", "B_NA", "B_N1", R1206)
    r("R1", "1k07 1/2W", "B_DCT", "B_NA", R2010, "half watt")
    part(k, "C4", "Device:C_Polarized", "1uF 50V", C1206, {"1": "B_NA", "2": "B_RX"}, "generic", fit=False); SIDE["C4"] = "line"
    c("C7", "2.7nF 50V", "B_NA", "IGND")
    r("R9", "1M", "B_IB", "IGND"); c("C5", "100nF 16V", "B_VREG", "IGND"); c("C6", "100nF 16V", "B_VREG2", "IGND")
    part(k, "U2", box_symbol("Si3018", SI3018), "Si3018-F-FS", SOIC16,
         {"QE": "B_QE", "DCT": "B_DCT", "RX": "B_RX", "IB": "B_IB", "C1B": "B_C1B", "C2B": "B_C2B", "VREG": "B_VREG",
          "RNG1": "B_RNG1", "RNG2": "B_RNG2", "VREG2": "B_VREG2", "SC": "IGND", "QE2": "B_QE2", "QB": "B_QB",
          "DCT3": "B_DCT3", "IGND": "IGND", "DCT2": "B_DCT2"}, "Si3018-F-FS", fit=False)
    # The isolation barrier: two 33 pF safety capacitors carry data and power to the line-side chip
    c("C1", "33pF Y2", "M_C1", "B_C1B", C1808, "33pF Y2", side={"1": "board", "2": "line"})
    c("C2", "33pF Y2", "M_C2", "B_C2B", C1808, "33pF Y2", side={"1": "board", "2": "line"})
    # Board side
    r("R12", "56R", "M_C1A", "M_C1", side="board"); r("R13", "56R", "M_C2A", "M_C2", side="board")
    part(k, "U3", box_symbol("Si24xx", SI24XX), "Si2434-D-FT", TSSOP24,
         {"1": "M_XI", "2": "M_XO", "3": None, "4": None, "5": "+3V3", "6": "GND", "7": "M_VDA", "8": "UART_RTS_N",
          "9": "M_RXD", "10": "UART_TXD", "11": "M_CTS_N", "12": "MODEM_RESET_N", "13": "M_C2A", "14": "M_C1A",
          "15": None, "16": None, "17": "M_RI_N", "18": None, "19": "M_VDB", "20": "GND", "21": "+3V3",
          "22": "M_ESC", "23": "M_DCD_N", "24": None}, "Si2434-D-FT", side="board", fit=False)
    part(k, "Y1", "Device:Crystal", "4.9152MHz", "Crystal:Crystal_SMD_HC49-SD", {"1": "M_XI", "2": "M_XO"}, "4.9152 MHz",
         side="board", fit=False)
    c("C40", "33pF", "M_XI", "GND", side="board"); c("C41", "33pF", "M_XO", "GND", side="board")
    c("C50", "100nF", "+3V3", "GND", side="board"); c("C52", "100nF", "+3V3", "GND", side="board")
    c("C51", "220nF", "M_VDA", "GND", side="board"); c("C53", "220nF", "M_VDB", "GND", side="board")
    _src[0] = "ours"
    r("R60", "0R", "UART_DTR_N", "M_ESC", side="board"); r("R61", "10k", "M_ESC", "GND", side="board")

def board():
    k = "board"
    _src[0] = "ours; values estimated"
    part(k, "J2", "Connector_Generic:Conn_02x13_Odd_Even", "Host", "Connector_PinHeader_2.54mm:PinHeader_2x13_P2.54mm_Vertical",
         {str(i + 1): net for i, net in enumerate(HEADER)}, "header")
    part(k, "U24", "Regulator_Linear:AMS1117-3.3", "AMS1117-3.3", SOT223, {"VI": "+5V", "VO": "+3V3", "GND": "GND"}, "AMS1117-3.3")
    C(k, "C240", "10uF", "+5V", "GND", C0805); C(k, "C241", "22uF", "+3V3", "GND", C0805)
    # Ring detector output: low on each half cycle of ringing, held by the capacitor
    R(k, "R200", "100k", "+3V3", "RING_DET_N"); C(k, "C200", "1uF", "RING_DET_N", "GND")
    # Hook switch drive
    R(k, "R201", "330R", "+3V3", "HOOK_A")
    FET(k, "Q20", "OFFHOOK", "HOOK_K", "GND"); R(k, "R202", "100k", "OFFHOOK", "GND")
    # Relay drive: PATH_SEL low or open leaves the relay at rest, on path A
    FET(k, "Q21", "PATH_SEL", "K1_COIL", "GND"); R(k, "R203", "100k", "PATH_SEL", "GND")
    part(k, "D20", "Device:D", "1N4148WS", SOD323, {"K": "+5V", "A": "K1_COIL"}, "1N4148WS")
    # Hybrid: U20A drives the winding through 604 ohms; U20B takes the winding minus half the drive, which is the far end
    part(k, "D21", "Device:D_Zener", "BZT52C3V3", SOD123, {"K": "SEC_A", "A": "SEC_CL"}, "BZT52C3V3")
    part(k, "D22", "Device:D_Zener", "BZT52C3V3", SOD123, {"K": "SEC_B", "A": "SEC_CL"}, "BZT52C3V3")
    C(k, "C201", "10uF", "SEC_B", "GND", C0805)
    part(k, "U20", "Amplifier_Operational:TLV9062", "TLV9062", SOIC8,
         {"1": "TX_DRV", "2": "TX_DRV", "3": "TX_IN", "4": "GND", "5": "RX_P", "6": "RX_N", "7": "RX_OUT", "8": "+3V3"}, "TLV9062")
    C(k, "C202", "100nF", "+3V3", "GND")
    R(k, "R204", "604R", "TX_DRV", "SEC_A"); R(k, "R205", "10k", "SEC_A", "RX_P")
    R(k, "R206", "20k", "TX_DRV", "RX_N"); R(k, "R207", "20k", "RX_N", "RX_OUT")
    R(k, "R208", "100k", "+3V3", "VB"); R(k, "R209", "100k", "VB", "GND"); C(k, "C203", "10uF", "VB", "GND", C0805)
    R(k, "R210", "100k", "VB", "TX_IN"); C(k, "C204", "1uF", "CODEC_LOUT", "TX_IN")
    C(k, "C205", "1uF", "RX_OUT", "CODEC_LIN")
    # Audio codec for the soft modem. The host is the clock master and runs the modem.
    part(k, "U21", "Audio:ES8388", "ES8388", "Package_DFN_QFN:QFN-28-1EP_4x4mm_P0.45mm_EP2.6x2.6mm",
         {"MCLK": "I2S_MCLK", "SCLK": "I2S_BCLK", "LRCK": "I2S_LRCK", "DSDIN": "I2S_SDIN", "ASDOUT": "I2S_SDOUT",
          "CE": "GND", "CDATA": "I2C_SDA", "CCLK": "I2C_SCL", "DVDD": "+3V3", "PVDD": "+3V3", "AVDD": "+3V3", "HPVDD": "+3V3",
          "DGND": "GND", "AGND": "GND", "HPGND": "GND", "EPAD": "GND", "VREF": "CODEC_VREF", "ADCVREF": "CODEC_ADCVREF",
          "VMID": "CODEC_VMID", "LOUT1": "CODEC_LOUT", "ROUT1": None, "LOUT2": None, "ROUT2": None,
          "LIN1": "CODEC_LIN", "RIN1": None, "LIN2": None, "RIN2": None, "9": None, "25": None}, "ES8388")
    C(k, "C210", "10uF", "CODEC_VREF", "GND", C0805); C(k, "C211", "10uF", "CODEC_ADCVREF", "GND", C0805)
    C(k, "C212", "10uF", "CODEC_VMID", "GND", C0805)
    for i in range(4): C(k, "C%d" % (213 + i), "100nF", "+3V3", "GND")
    R(k, "R211", "4k7", "+3V3", "I2C_SDA"); R(k, "R212", "4k7", "+3V3", "I2C_SCL")
    # Caller ID, fed from the receive amplifier so it stays on the board side. Pin order from memory.
    _src[0] = "ours; the chip's pin order and input network are from memory"
    part(k, "U22", box_symbol("HT9032D", HT9032), "HT9032D", SOIC8,
         {"TIP": "CID_T", "RING": "CID_R", "PDWN": "CID_PDWN", "VSS": "GND", "X1": "CID_X1", "X2": "CID_X2",
          "DOUT": "CID_DOUT5", "VDD": "+5V"}, "HT9032D")
    C(k, "C220", "10nF", "RX_OUT", "CID_TC"); R(k, "R220", "200k", "CID_TC", "CID_T")
    C(k, "C221", "10nF", "VB", "CID_RC"); R(k, "R221", "200k", "CID_RC", "CID_R")
    part(k, "Y20", "Device:Crystal", "3.579545MHz", "Crystal:Crystal_HC49-4H_Vertical", {"1": "CID_X1", "2": "CID_X2"}, "3.579545 MHz")
    R(k, "R222", "10M", "CID_X1", "CID_X2"); C(k, "C222", "100nF", "+5V", "GND")
    R(k, "R223", "10k", "CID_DOUT5", "CID_DATA"); R(k, "R224", "20k", "CID_DATA", "GND"); R(k, "R225", "100k", "CID_PDWN", "+5V")
    _src[0] = "ours; values estimated"
    # ID memory, as on the personality plugs
    part(k, "U23", "Memory_EEPROM:24LC02", "M24C02", SOIC8,
         {"A0": "GND", "A1": "GND", "A2": "GND", "GND": "GND", "SDA": "I2C_SDA", "SCL": "I2C_SCL", "WP": "GND", "VCC": "+3V3"}, "M24C02")
    C(k, "C230", "100nF", "+3V3", "GND")
    # The ISOmodem's four outputs reach the host header only while path B is selected
    FET(k, "Q22", "PATH_SEL", "PATH_B_N", "GND"); R(k, "R230", "10k", "+3V3", "PATH_B_N")
    part(k, "U25", "74xx:74LVC125", "74LVC125A", TSSOP14,
         {"1": "PATH_B_N", "2": "M_RXD", "3": "UART_RXD", "4": "PATH_B_N", "5": "M_CTS_N", "6": "UART_CTS_N",
          "10": "PATH_B_N", "9": "M_DCD_N", "8": "UART_DCD_N", "13": "PATH_B_N", "12": "M_RI_N", "11": "UART_RI_N",
          "7": "GND", "14": "+3V3"}, "74LVC125A")
    C(k, "C231", "100nF", "+3V3", "GND")
    for i, net in enumerate(("M_RXD", "M_CTS_N", "M_DCD_N", "M_RI_N")): R(k, "R%d" % (231 + i), "100k", "+3V3", net)
    R(k, "R235", "10k", "+3V3", "MODEM_RESET_N")
    for i, net in enumerate(("UART_RXD", "UART_CTS_N", "UART_DCD_N", "UART_RI_N")): R(k, "R%d" % (236 + i), "100k", "+3V3", net)
    # Lights
    for ref, name, a, kk, rr in (("D30", "OFF HOOK", "OFFHOOK", "GND", "R240"), ("D31", "RING", "+3V3", "RING_DET_N", "R241"),
                                 ("D32", "CARRIER", "+3V3", "UART_DCD_N", "R242"), ("D33", "PATH B", "PATH_SEL", "GND", "R243")):
        mid = "LED_%s" % ref
        R(k, rr, "1k", a, mid)
        part(k, ref, "Device:LED", name, LED0603, {"A": mid, "K": kk}, "LED")

BARRIER = ["T1", "U10", "U11", "K1", "C1", "C2", "C8", "C9"]
POWER_FLAGS = [("board", "GND"), ("board", "+5V")]

def netlist():
    """{net: {(ref, pin number)}} for the whole circuit, and each part's resolved pins."""
    nets, resolved = {}, {}
    for sheet, ref, sym, value, fp, pins, bom in PARTS:
        if ref in resolved: sys.exit("two parts called %s" % ref)
        r = resolve(ref, symbol_def(sym), pins)
        resolved[ref] = r
        for number, net in r.items():
            if net is not None: nets.setdefault(net, set()).add((ref, number))
    return nets, resolved

def sides(nets):
    """{net: side}. Stops if a net has pins on both sides, or a part other than the barrier parts bridges them."""
    for ref, s in SIDE.items():
        if isinstance(s, dict) and ref not in BARRIER: sys.exit("%s bridges the isolation boundary and is not a barrier part" % ref)
    out = {}
    for net, pins in sorted(nets.items()):
        found = {(SIDE[ref][number] if isinstance(SIDE[ref], dict) else SIDE[ref]) for ref, number in pins}
        if len(found) != 1:
            sys.exit("net %s crosses the isolation boundary: %s" % (net, sorted(pins)))
        out[net] = found.pop()
    return out

def supplier(key):
    if key in LCSC: return LCSC[key][0], "JLCPCB part, %d in stock on 2026-12-11" % LCSC[key][1]
    if key in UNCONFIRMED: return "unconfirmed", UNCONFIRMED[key]
    return "unconfirmed", "not looked up"

# ------------------------------------------------------------------------------------------
# Schematic
# ------------------------------------------------------------------------------------------
def title_block(page_title):
    return ["title_block", ["title", Q(TITLE)], ["rev", Q(REV)], ["company", Q("fujibench.com")],
            ["comment", "1", Q(page_title)],
            ["comment", "2", Q("Princess, first schematic; see hardware/princess/README.md")],
            ["comment", "3", Q("Generated by tools/make_princess.py")]]

def make_sheet(out, key, page_title, root, sheet_uuid, resolved):
    count = [0]
    def uid():
        count[0] += 1
        return Q(str(uuid.uuid5(NS, "%s sch %d" % (key, count[0]))))
    lib_symbols, items, seen = ["lib_symbols"], [], set()
    pos = {"x": 30.0, "y": 40.0, "shelf": 0.0}
    hidden = ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]
    LABEL = {0: (180, "right"), 180: (0, "left"), 90: (270, "right"), 270: (90, "left")}
    WIDTH = 620.0
    path = "/%s/%s" % (root, sheet_uuid)

    def place(ref, symname, value, fp, table, bom, flag_net=None):
        sdef = symbol_def(symname)
        if symname not in seen:
            seen.add(symname); lib_symbols.append(sdef)
        sp = symbol_pins(sdef)
        units = sorted({u for u, *_ in sp if u != 0}) or [1]
        for unit in units:
            mine = [p for p in sp if p[0] in (0, unit)]
            horiz = any(p[5] in (0, 180) for p in mine)
            vert = any(p[5] in (90, 270) for p in mine)
            mx, my = (26.0 if horiz else 6.0), (26.0 if vert else 9.0)
            x0, x1 = min(p[3] for p in mine) - mx, max(p[3] for p in mine) + mx
            y0, y1 = min(-p[4] for p in mine) - my, max(-p[4] for p in mine) + my
            w, h = x1 - x0, y1 - y0
            if not horiz: w += max(0.0, len(value) * 1.1 - 5.0)           # room for the value beside a two-pin part
            if pos["x"] + w > WIDTH: pos["x"], pos["y"], pos["shelf"] = 30.0, pos["y"] + pos["shelf"] + 6.0, 0.0
            sx = round((pos["x"] - x0) / 2.54) * 2.54
            sy = round((pos["y"] - y0) / 2.54) * 2.54
            pos["x"] += w + 4.0
            pos["shelf"] = max(pos["shelf"], h)
            top = min(-p[4] for p in mine)
            if horiz:
                up = 22.86 if any(p[5] == 270 for p in mine) else 0.0     # clear of the labels on pins along the top
                over = -body_top(sdef) - top                              # a body drawn well above its top pin
                if over < -5.0: up = max(up, -over)
                ref_at = (["at", num(sx), num(sy + top - 6.35 - up), "0"], ["at", num(sx), num(sy + top - 3.81 - up), "0"])
                ref_font = FONT
            else:
                ref_at = (["at", num(sx + 2.54), num(sy - 1.27), "0"], ["at", num(sx + 2.54), num(sy + 1.27), "0"])
                ref_font = ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "left"]]
            real = not ref.startswith("#")
            fitted = real and ref not in DNF
            shown = value                             # a part not fitted is crossed out by its dnp flag
            inst = ["symbol", ["lib_id", Q(symname)], ["at", num(sx), num(sy), "0"], ["unit", str(unit)],
                    ["exclude_from_sim", "no"], ["in_bom", "yes" if fitted else "no"], ["on_board", "yes"],
                    ["dnp", "yes" if (real and not fitted) else "no"],
                    ["uuid", Q(str(uuid.uuid5(NS, "symbol %s unit %d" % (ref, unit))))],
                    ["property", Q("Reference"), Q(ref), ref_at[0], ref_font],
                    ["property", Q("Value"), Q(shown), ref_at[1], ref_font],
                    ["property", Q("Footprint"), Q(fp), ["at", num(sx), num(sy), "0"], hidden]]
            if real:
                lcsc = supplier(bom)
                side = SIDE[ref]
                inst += [["property", Q("LCSC"), Q(lcsc[0]), ["at", num(sx), num(sy), "0"], hidden],
                         ["property", Q("LCSC status"), Q(lcsc[1]), ["at", num(sx), num(sy), "0"], hidden],
                         ["property", Q("Side"), Q("barrier" if isinstance(side, dict) else side), ["at", num(sx), num(sy), "0"], hidden]]
            inst.append(["instances", ["project", Q(NAME), ["path", Q(path), ["reference", Q(ref)], ["unit", str(unit)]]]])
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
                    items.append(["global_label", Q(net), ["shape", "passive"], ["at", num(wx), num(wy), str(la)],
                                  ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", just]], ["uuid", uid()],
                                  ["property", Q("Intersheetrefs"), Q("${INTERSHEET_REFS}"), ["at", num(wx), num(wy), "0"],
                                   ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]]])

    n = 0
    for sheet, ref, sym, value, fp, pins, bom in PARTS:
        if sheet == key:
            place(ref, sym, value, fp, resolved[ref], bom); n += 1
    for i, (sheet, net) in enumerate(POWER_FLAGS):
        if sheet == key: place("#FLG%02d" % (i + 1), "power:PWR_FLAG", "PWR_FLAG", "", None, "", flag_net=net)
    note = {"line": "LINE SIDE. Every net on this sheet is at telephone network voltage, except K1's coil, U10's "
                    "output, U11's input and T1's second winding (SEC_A, SEC_B).",
            "iso": "NOT FITTED. Path B, from Skyworks AN93 rev 1.41 figure 19. Line side: every net named B_... and IGND. "
                   "Board side: U3, Y1, R12, R13, R60, R61 and the nets named M_... The barrier is C1, C2, C8 and C9.",
            "board": "BOARD SIDE. 3.3 V and 5 V logic and audio only. Nothing on this sheet touches the telephone line."}[key]
    items.append(["text", Q(note), ["exclude_from_sim", "no"], ["at", "30", "22", "0"],
                  ["effects", ["font", ["size", "2.54", "2.54"]], ["justify", "left", "bottom"]], ["uuid", uid()]])
    paper = ["paper", Q("User"), num(WIDTH + 30.0), num(pos["y"] + pos["shelf"] + 40.0)]
    sch = ["kicad_sch", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")],
           ["uuid", Q(sheet_uuid)], paper, title_block(page_title), lib_symbols] + items
    open(out, "w").write(dump(sch) + "\n")
    return n

def make_schematic(out):
    line(); iso(); board()
    nets, resolved = netlist()
    net_side = sides(nets)
    d = os.path.dirname(os.path.abspath(out))
    root = str(uuid.uuid5(NS, "root"))
    shown = ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "left", "bottom"]]
    sheets, counts = [], []
    for i, (key, page_title) in enumerate(SHEETS):
        su = str(uuid.uuid5(NS, "sheet " + key))
        fname = "%s-%s.kicad_sch" % (NAME, key)
        n = make_sheet(os.path.join(d, fname), key, page_title, root, su, resolved)
        refs = {p[1] for p in PARTS if p[0] == key}
        used = {net for net, pins in nets.items() if any(ref in refs for ref, _ in pins)}
        counts.append((page_title, fname, n, len(used)))
        x, y = 40.0, 40.0 + 30.0 * i
        sheets.append(["sheet", ["at", num(x), num(y)], ["size", "70", "20"],
                       ["stroke", ["width", "0.1524"], ["type", "solid"]], ["fill", ["color", "0", "0", "0", "0.0000"]],
                       ["uuid", Q(su)],
                       ["property", Q("Sheetname"), Q(page_title), ["at", num(x), num(y - 0.7), "0"], shown],
                       ["property", Q("Sheetfile"), Q(fname), ["at", num(x), num(y + 20.6), "0"],
                        ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "left", "top"], ["hide", "yes"]]],
                       ["instances", ["project", Q(NAME), ["path", Q("/" + root), ["page", Q(str(i + 2))]]]]])
    sch = ["kicad_sch", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")],
           ["uuid", Q(root)], ["paper", Q("A4")], title_block("Sheets"), ["lib_symbols"]] + sheets + [
           ["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    open(out, "w").write(dump(sch) + "\n")
    lib = ["kicad_symbol_lib", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")]] + [
        BOX[k] for k in sorted(BOX)]
    open(os.path.join(d, NAME + ".kicad_sym"), "w").write(dump(lib) + "\n")
    open(os.path.join(d, "sym-lib-table"), "w").write(
        '(sym_lib_table\n  (version 7)\n  (lib (name "%s")(type "KiCad")(uri "${KIPRJMOD}/%s.kicad_sym")'
        '(options "")(descr "Chips and the relay drawn by tools/make_princess.py"))\n)\n' % (NAME, NAME))
    open(os.path.join(d, NAME + ".kicad_pro"), "w").write(
        json.dumps({"meta": {"filename": NAME + ".kicad_pro", "version": 3},
                    "schematic": {"page_layout_descr_file": "fujibench.kicad_wks"}}, indent=2) + "\n")
    shutil.copyfile(os.path.join(ROOT, "hardware", "atari800xl", "fujibench.kicad_wks"), os.path.join(d, "fujibench.kicad_wks"))
    write_readme(os.path.join(d, "README.md"), counts, nets, net_side)
    for page_title, fname, n, m in counts: print("%s (%s): %d parts, %d nets" % (page_title, fname, n, m))
    print("%s: %d parts (%d not fitted), %d nets (%d line side, %d board side)" % (
        out, len(PARTS), len(DNF), len(nets), sum(1 for s in net_side.values() if s == "line"),
        sum(1 for s in net_side.values() if s == "board")))

ESTIMATED = [
    "Ring detector: C100 470 nF and R100 22 k. Not calculated against a ringer load limit.",
    "DC holding circuit: R101 33 k, R102 18 k, C101 10 uF, R103 22 ohms, with Q10 and Q11 as a pair. By hand "
    "arithmetic it holds about 5 V at 20 mA and about 10 V at 100 mA, before the rectifier and hook switch add about 2.5 V. "
    "Not simulated and not checked against any country's DC mask.",
    "D11 18 V clamp across the holding circuit, and the 3.3 V clamp pair D21/D22 across the second winding.",
    "C102 2.2 uF in series with the line winding.",
    "On-hook path for caller ID: C103 and C104, 4.7 nF each. The tones arrive about 36 dB down by hand arithmetic; "
    "whether the caller ID chip still decodes them is not known. The receive amplifier has a gain of two and no more.",
    "Hybrid: R204 604 ohms, R205 10 k, R206 and R207 20 k, the bias divider and the coupling capacitors. "
    "The balance assumes the line looks like 600 ohms; it has no compromise network for a real line.",
    "Codec: the three reference capacitors (10 uF) and the decoupling. The ES8388 data sheet was not read; "
    "the pins are KiCad's symbol.",
    "Caller ID input network (10 nF and 200 k on each input), the 10 M across the crystal and the 10 k / 20 k "
    "divider that brings its 5 V output down to 3.3 V.",
    "U11's 330 ohm input resistor (about 6.5 mA), the pull-ups and pull-downs, and the 1 k light resistors.",
]
UNVERIFIED = [
    "Approval. Connecting to the public telephone network needs the line interface approved (FCC part 68 / "
    "TIA-968 in the United States, and others elsewhere). Path A is our own circuit and has no approval of any kind. "
    "Path B copies Skyworks' reference circuit, which their note says complies with FCC, ETSI and JATE requirements; "
    "that does not carry over to this board without testing.",
    "Creepage and clearance. No distance is specified here because no board is laid out. AN93 asks for 5 mm "
    "between the line-side parts and everything else; path A needs the same or more, and its figure is not worked out.",
    "The transformer. Triad's TY-145P is 600:600 ohms, 1500 V, 100 mW, 200 Hz to 15 kHz (figures from distributor "
    "listings and a search summary of Triad's sheet; the sheet itself was not read). Its pin numbers are not known "
    "here, so T1 uses KiCad's four-pin symbol and its center taps are not drawn. Whether it meets a line-balance or "
    "surge requirement is not known. It carries no DC: the holding circuit does.",
    "The relay's terminal numbers (K1) are from memory of Omron's G6K-2F: coil 1 and 8, common 3 and 6, "
    "rest contacts 2 and 7, working contacts 4 and 5. The relay's contact rating against ringing voltage and "
    "surges was not checked.",
    "The caller ID chip's pin order (U22, HT9032D) is from memory; Holtek's data sheet could not be fetched. "
    "Whether it runs its inputs correctly from a single-ended signal on the board side, and whether PDWN accepts "
    "a 3.3 V high with a 5 V supply, are not checked.",
    "The surge protector: P3100SC is listed as a 275 V part, which is the rating AN93's bill of materials names "
    "for RV1. Its data sheet was not read. The two 1.25 A fuses have no part chosen.",
    "U11 (TLP627) and D10 (MB6S) ratings against the line: 300 V and 600 V by their listings; ringing plus "
    "battery is about 175 V peak by hand arithmetic. Lightning-level surges rely on RV1 and the fuses.",
    "ISOmodem pin numbers are those printed in AN93 figure 19. AN93's table 13 gives pin 2 as FSYNC while the "
    "figure shows XTALO on pin 2 and the strap table puts FSYNC on pin 4; the figure was followed.",
    "ISOmodem reset straps: AN93 table 6 wants pins 4, 11, 15, 16, 17, 18 and 23 high at reset for a 4.9152 MHz "
    "crystal with autobaud. They are left to the chip's own pull-ups, which the Si24xx data sheet (not read) must confirm; "
    "U25's inputs have 100 k pull-ups, which agrees.",
    "AN93's rectifier D1/D2 is two dual diodes (MMBT3004S); its note 2 allows a single DF04S, which is drawn.",
    "The 43 V zener (Z1) shows 5 in stock; the two Skyworks chips, the transformer and the fuses are not at JLCPCB.",
    "The 33 pF safety capacitor found in stock (C48937409) is not confirmed to be the Y2, X7R, 20 % part AN93 asks for.",
    "The 2 kbit ID memory has no supplier number; the bench's block for it is the M24C02.",
    "Footprints named `princess:...` (relay, transformer, fuse) are still to be drawn; the others are KiCad's "
    "nearest and have not been matched to the chosen parts.",
    "The soft modem itself does not exist. Path A gives the host samples and control lines only.",
]

def write_readme(path, counts, nets, net_side):
    w = []
    w.append("# Princess\n")
    w.append("Telephone line and modem module: it dials out, answers, and carries a call, for running a BBS from a\n"
             "fujibench machine. This is the first schematic. There is no board, and nothing here has been built or tested.\n")
    w.append("Generated by `tools/make_princess.py`; do not edit the files in this folder by hand.\n")
    w.append("    python3 tools/make_princess.py sch hardware/princess/princess.kicad_sch")
    w.append("    python3 tools/make_princess.py render <outdir>\n")
    w.append("## Two paths to one jack\n")
    w.append("The jack, two fuses and a surge protector are shared. Relay K1 then gives the line to one of two circuits,\n"
             "so the two never load the line together. At rest (no power, or `PATH_SEL` low or open) the line goes to path A.\n")
    w.append("| Path | What it is | Fitted |")
    w.append("| --- | --- | --- |")
    w.append("| A | Our own line circuit: ring detector, rectifier, hook switch, DC holding circuit, a 600 ohm transformer, "
             "a hybrid and an audio codec. The modem is software on the host. | Yes |")
    w.append("| B | A Skyworks ISOmodem (Si2493/57/34/15/04 revision D in TSSOP-24) with its Si3018 line-side device: "
             "a complete modem with Hayes commands on a serial port. | No: every part of it is drawn and marked not fitted |\n")
    w.append("The controller that runs path A's soft modem is on the host side for now: the module gives the host the\n"
             "codec's sample stream (I2S), the codec's control bus (I2C) and three plain lines (`OFFHOOK`, `RING_DET_N`,\n"
             "`CID_DATA`). The host answers Hayes commands itself in path A. In path B the ISOmodem answers them, and its\n"
             "four outputs (`RXD`, `CTS`, `DCD`, `RI`) are put on the header by U25 only while `PATH_SEL` is high, so the\n"
             "host sees one serial port either way.\n")
    w.append("## Sheets\n")
    w.append("| Sheet | File | Parts | Nets |")
    w.append("| --- | --- | --- | --- |")
    for page_title, fname, n, m in counts: w.append("| %s | `%s` | %d | %d |" % (page_title, fname, n, m))
    w.append("| Total | | %d (%d not fitted) | %d |\n" % (len(PARTS), len(DNF), len(nets)))
    w.append("## The isolation boundary\n")
    nl = sum(1 for s in net_side.values() if s == "line"); nb = len(net_side) - nl
    w.append("Every part is marked line side or board side, and the generator stops if any net has a pin on both.\n"
             "%d nets are line side and %d are board side. The only parts with pins on both sides:\n" % (nl, nb))
    w.append("| Part | What crosses | Line-side pins | Board-side pins |")
    w.append("| --- | --- | --- | --- |")
    what = {"T1": "audio, through the transformer", "U10": "ringing, by light", "U11": "the hook switch, by light",
            "K1": "nothing: the coil only moves the contacts", "C1": "ISOmodem data and power, 33 pF safety capacitor",
            "C2": "ISOmodem data and power, 33 pF safety capacitor", "C8": "line to ground, 680 pF safety capacitor (ISOmodem)",
            "C9": "line to ground, 680 pF safety capacitor (ISOmodem)"}
    for ref in BARRIER:
        s = SIDE[ref]
        w.append("| %s | %s | %s | %s |" % (ref, what[ref], ", ".join(sorted((p for p in s if s[p] == "line"), key=int)),
                                            ", ".join(sorted((p for p in s if s[p] == "board"), key=int))))
    w.append("\nC8 and C9 belong to path B and are not fitted; with them absent nothing but K1, T1, U10 and U11 spans the boundary.\n")
    w.append("## Host header J2\n")
    w.append("3.3 V logic. 26 pins, two rows.\n")
    w.append("| Pin | Signal | Use |")
    w.append("| --- | --- | --- |")
    for i, net in enumerate(HEADER): w.append("| %d | `%s` | %s |" % (i + 1, net, HEADER_NOTE[net]))
    w.append("\nThe codec is an ES8388 (C365736), chosen from the audio parts already checked for Jezebel because it is the\n"
             "one with deep stock (30,615), a ready symbol, and plain I2S with I2C control; a modem needs one channel each way\n"
             "at 8 to 48 kHz and nothing more. Its I2C address select is tied low. The ID memory is at the usual 0x50.\n")
    w.append("## Parts\n")
    w.append("Supplier numbers and stock are from a search of JLCPCB's list on 2026-12-11 through a third-party mirror.\n")
    w.append("| Ref | Value | Sheet | Side | Fitted | Supplier | Source of the circuit |")
    w.append("| --- | --- | --- | --- | --- | --- | --- |")
    names = dict(SHEETS)
    def order(p):
        m = re.match(r"([A-Z]+)(\d+)", p[1]); return (p[0] != "line", p[0] != "iso", m.group(1), int(m.group(2)))
    for sheet, ref, sym, value, fp, pins, bom in sorted(PARTS, key=order):
        s = SIDE[ref]; lc = supplier(bom)
        w.append("| %s | %s | %s | %s | %s | %s | %s |" % (
            ref, value, names[sheet].split(" (")[0], "barrier" if isinstance(s, dict) else s, "no" if ref in DNF else "yes",
            ("%s (%s)" % (lc[0], lc[1].replace("JLCPCB part, ", ""))) if lc[0] != "unconfirmed" else lc[1], SOURCE[ref]))
    w.append("\n## Estimated values\n")
    w.append("Path A is a common kind of circuit drawn from general practice, not from a data sheet or a reference design.\n"
             "Every value in it is an estimate:\n")
    for e in ESTIMATED: w.append("- " + e)
    w.append("\nPath B's values are Skyworks' own, from AN93 rev 1.41 section 4.3.\n")
    w.append("## Not verified\n")
    for e in UNVERIFIED: w.append("- " + e)
    w.append("")
    open(path, "w").write("\n".join(w))

def render(outdir):
    """One picture per sheet in the bench's dark schematic look (the theme and page frame the other boards
    use), as SVG and PNG, named 1-sheets, 2-line and so on."""
    sys.path.insert(0, HERE)
    import tempfile
    from render_atari800xl_schematic import theme, STYLES
    hw = os.path.join(ROOT, "hardware", NAME)
    os.makedirs(outdir, exist_ok=True)
    names = {NAME: "1-sheets"}
    names.update({"%s-%s" % (NAME, title): "%d-%s" % (i + 2, key) for i, (key, title) in enumerate(SHEETS)})
    with tempfile.TemporaryDirectory() as cfg:
        colors = os.path.join(cfg, "kicad", "10.0", "colors"); os.makedirs(colors)
        json.dump(theme("dark"), open(os.path.join(colors, "fujibench-dark.json"), "w"), indent=1)
        env = dict(os.environ, KICAD_CONFIG_HOME=os.path.join(cfg, "kicad"), XDG_CONFIG_HOME=cfg)
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(["kicad-cli", "sch", "export", "svg", "--theme", "fujibench-dark", "-o", tmp,
                            os.path.join(hw, NAME + ".kicad_sch")], env=env, check=True, capture_output=True)
            for f in sorted(os.listdir(tmp)):
                stem = names[f[:-4]]
                shutil.copyfile(os.path.join(tmp, f), os.path.join(outdir, stem + ".svg"))
                subprocess.run(["rsvg-convert", "-w", "5000", "-b", STYLES["dark"][0], "-o", os.path.join(outdir, stem + ".png"),
                                os.path.join(tmp, f)], check=True)
                print(os.path.join(outdir, stem + ".png"))

if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "sch": make_schematic(sys.argv[2])
    elif len(sys.argv) == 3 and sys.argv[1] == "render": render(sys.argv[2])
    else: sys.exit(__doc__)
