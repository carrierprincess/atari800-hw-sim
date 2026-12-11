#!/usr/bin/env python3
"""Build the schematic of Jezebel, our 130XE-compatible main board with sockets for the five large
chips and a plug-in FPGA module, as a KiCad project of generated sheets.

usage: make_jezebel.py sch hardware/jezebel/jezebel.kicad_sch

This is stage 1 of the schematic: three sheets under a root sheet, joined by global labels.

  Atari core     the SALLY, ANTIC, GTIA, POKEY and PIA sockets and the parts of the Atari 130XE main
                 board (C070067) that stay: video, keyboard, joystick, SIO, cartridge and ECI circuits
                 and the reset timer. Every pin's net is read from data/atari130xe_board.json when
                 this runs, so the sockets carry the 130XE's own wiring.
  Venus module   the two 120-pin connectors that take an ALINX AC7Z020 module (Zynq-7020), named
                 from the module's pin table (SOM_PINS below). No module pin is given a job yet.
  Bus bridge     the level shifters between the 5 V Atari bus and 3.3 V logic. The 3.3 V side ends
                 in named labels (VA0, VD0 and so on): the part that owns the bus is not chosen.

The 3.3 V logic takes the place of the 130XE's sixteen 4164 RAMs, FREDDIE, the MMU and EMMU, the two ROMs,
the address decoder and both oscillators: it is to serve memory on the bus and drive the clocks and chip
selects those parts made. The RF modulator is replaced by a header with its five signals. The parts
kept and dropped, the module pins used and the open points are written to hardware/jezebel/README.md.

Symbols are KiCad's where it has one; the sockets, the Atari connectors and the module connectors are
drawn here as plain rectangles with the real pin names (hardware/jezebel/jezebel.kicad_sym). The
board, routing and fabrication outputs are not part of this stage. Every output is the same bytes on
every run."""
import json, os, re, sys, uuid

SYMS = "/usr/share/kicad/symbols"
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
NS = uuid.UUID("5e7a1850-0000-4000-8000-6a657a6562ff")
NAME = "jezebel"
HW = os.path.join(ROOT, "hardware", NAME)
DATA = os.path.join(ROOT, "data", "atari130xe_board.json")
TITLE = "Jezebel: 130XE-compatible main board with chip sockets"
REV = "0.1"

# ------------------------------------------------------------------------------------------
# Supplier numbers, as a search of JLCPCB's parts list showed on 2026-12-11 (stock is that day's)
# ------------------------------------------------------------------------------------------
LCSC = {
    "AXK6A2337YG":       ("C2843222", 3298),
    "SN74LVC245APWR":    ("C7848",    47133),
    "SN74LVC8T245PWR":   ("C27643",   50660),
    "SN74AHCT245PWR":    ("C10910",   3879),
    "SN74LVC07APWR":     ("C7809",    5724),
    "CD4051BM96":        ("C21379",   98622),
    "CD4050BDR":         ("C352821",  4203),
    "LM358DR2G":         ("C7950",    187291),
    "NE555DR":           ("C7593",    174420),
    "MMBT3904":          ("C7420353", 6889880),
    "MMBTA56LT1G":       ("C85394",   115499),
    "1N4148WS":          ("C2128",    4910075),
}
UNCONFIRMED = {
    "74HCT08": "no 74HCT08 found in the search; any SOIC-14 74HCT08 fits",
    "DIP-40 socket": "not looked up",
}

# ------------------------------------------------------------------------------------------
# The module's connectors: the ALINX AC7Z020's J29 and J30 (Panasonic AXK5A2137YG on the module,
# AXK6A2337YG on this board), pins 1 to 120 in order, as SIGNAL or SIGNAL/BALL. The table is the
# one checked ball by ball for the owner's radio carrier board. It brings out 120 FPGA pins (bank
# 13: 24, bank 34: 48, bank 35: 48), 50 MIO pins, JTAG and PS_POR_B; the module takes 5 V on J29
# pins 1-8, and the carrier supplies banks 34 and 35 (3.3 V at most, after the 5 V is up).
# ------------------------------------------------------------------------------------------
SOM_PINS = {
    "J29": """VCC5V VCC5V VCC5V VCC5V VCC5V VCC5V VCC5V VCC5V GND GND VCCIO_34 VCCIO_35 VCCIO_34 VCCIO_35 VCCIO_34 VCCIO_35 VCCIO_34 VCCIO_35 GND GND IO34_L10P/V15 IO34_L7P/Y16 IO34_L10N/W15 IO34_L7N/Y17 IO34_L15N/U20 IO34_L17P/Y18 IO34_L15P/T20 IO34_L17N/Y19 GND GND IO34_L9N/U17 IO34_L8P/W14 IO34_L9P/T16 IO34_L8N/Y14 IO34_L12N/U19 IO34_L3P/U13 IO34_L12P/U18 IO34_L3N/V13 GND GND IO34_L14N/P20 IO34_L21N/V18 IO34_L14P/N20 IO34_L21P/V17 IO34_L16N/W20 IO34_L18P/V16 IO34_L16P/V20 IO34_L18N/W16 GND GND IO34_L22N/W19 IO34_L23P/N17 IO34_L22P/W18 IO34_L23N/P18 IO34_L20N/R18 IO34_L13N/P19 IO34_L20P/T17 IO34_L13P/N18 GND GND IO34_L19N/R17 IO34_L11N/U15 IO34_L19P/R16 IO34_L11P/U14 IO34_L24P/P15 IO34_L5N/T15 IO34_L24N/P16 IO34_L5P/T14 GND GND IO34_L4P/V12 IO34_L2N/U12 IO34_L4N/W13 IO34_L2P/T12 IO34_L1P/T11 IO34_L6N/R14 IO34_L1N/T10 IO34_L6P/P14 GND GND IO13_L13P/Y7 IO13_L21P/V11 IO13_L13N/Y6 IO13_L21N/V10 IO13_L11N/V7 IO13_L14N/Y8 IO13_L11P/U7 IO13_L14P/Y9 GND GND IO13_L19N/U5 IO13_L22N/W6 IO13_L19P/T5 IO13_L22P/V6 IO13_L16P/W10 IO13_L15P/V8 IO13_L16N/W9 IO13_L15N/W8 GND GND IO13_L17P/U9 IO13_L20P/Y12 IO13_L17N/U8 IO13_L20N/Y13 IO13_L18P/W11 IO13_L12N/U10 IO13_L18N/Y11 IO13_L12P/T9 GND GND FPGA_TCK/F9 VP/K9 FPGA_TMS/J6 VN/L10 FPGA_TDO/F6 PS_POR_B/C7 FPGA_TDI/G6 FPGA_DONE/R11 NC NC""".split(),
    "J30": """IO35_L1P/C20 IO35_L15N/F20 IO35_L1N/B20 IO35_L15P/F19 IO35_L18N/G20 IO35_L5P/E18 IO35_L18P/G19 IO35_L5N/E19 GND GND IO35_L10N/J19 IO35_L3N/D18 IO35_L10P/K19 IO35_L3P/E17 IO35_L2N/A20 IO35_L4P/D19 IO35_L2P/B19 IO35_L4N/D20 GND GND IO35_L8P/M17 IO35_L9N/L20 IO35_L8N/M18 IO35_L9P/L19 IO35_L7P/M19 IO35_L6P/F16 IO35_L7N/M20 IO35_L6N/F17 GND GND IO35_L17N/H20 IO35_L16N/G18 IO35_L17P/J20 IO35_L16P/G17 IO35_L19N/G15 IO35_L13N/H17 IO35_L19P/H15 IO35_L13P/H16 GND GND IO35_L12N/K18 IO35_L14N/H18 IO35_L12P/K17 IO35_L14P/J18 IO35_L24N/J16 IO35_L20P/K14 IO35_L24P/K16 IO35_L20N/J14 GND GND IO35_L21N/N16 IO35_L11P/L16 IO35_L21P/N15 IO35_L11N/L17 IO35_L22N/L15 IO35_L23P/M14 IO35_L22P/L14 IO35_L23N/M15 GND GND PS_MIO22/B17 PS_MIO50/B13 PS_MIO27/D13 PS_MIO45/B15 PS_MIO23/D11 PS_MIO46/D16 PS_MIO24/A16 PS_MIO41/C17 GND GND PS_MIO25/F15 PS_MIO7/D8 PS_MIO26/A15 PS_MIO12/D9 PS_MIO21/F14 PS_MIO10/E9 PS_MIO16/A19 PS_MIO11/C6 GND GND PS_MIO20/A17 PS_MIO9/B5 PS_MIO19/D10 PS_MIO14/C5 PS_MIO18/B18 PS_MIO8/D5 PS_MIO17/E14 PS_MIO0/E6 GND GND PS_MIO39/C18 PS_MIO13/E8 PS_MIO38/E13 PS_MIO47/B14 PS_MIO37/A10 PS_MIO48/B12 PS_MIO28/C16 PS_MIO49/C12 GND GND PS_MIO35/F12 PS_MIO52/C10 PS_MIO34/A12 PS_MIO51/B9 PS_MIO33/D15 PS_MIO40/D14 PS_MIO32/A14 PS_MIO44/F13 GND GND PS_MIO31/E16 PS_MIO15/C8 PS_MIO36/A11 PS_MIO42/E12 PS_MIO29/C13 PS_MIO43/A9 PS_MIO30/C15 PS_MIO53/C11 QSPI_D3_PS_MIO5/A6 QSPI_D2_PS_MIO4/B7""".split(),
}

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
# The circuit
# ------------------------------------------------------------------------------------------
SHEETS = [("core", "Atari core"), ("venus", "Venus module"), ("bridge", "Bus bridge")]
PARTS = []      # (sheet, ref, symbol, value, footprint, {pin name or number: net}, bom key)
NOTES = {"kept": [], "dropped": [], "orphans": [], "bridge": []}

def part(sheet, ref, sym, value, fp, pins, bom=None):
    PARTS.append((sheet, ref, sym, value, fp, pins, bom if bom is not None else value))

R0603 = "Resistor_SMD:R_0603_1608Metric"
C0603 = "Capacitor_SMD:C_0603_1608Metric"
C0805 = "Capacitor_SMD:C_0805_2012Metric"
CELEC = "Capacitor_SMD:CP_Elec_6.3x5.4"
L0805 = "Inductor_SMD:L_0805_2012Metric"
L1210 = "Inductor_SMD:L_1210_3225Metric"
SOD323 = "Diode_SMD:D_SOD-323"
SOT23 = "Package_TO_SOT_SMD:SOT-23"
SOIC8 = "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm"
SOIC14 = "Package_SO:SOIC-14_3.9x8.7mm_P1.27mm"
SOIC16 = "Package_SO:SOIC-16_3.9x9.9mm_P1.27mm"
TSSOP14 = "Package_SO:TSSOP-14_4.4x5mm_P0.65mm"
TSSOP20 = "Package_SO:TSSOP-20_4.4x6.5mm_P0.65mm"
TSSOP24 = "Package_SO:TSSOP-24_4.4x7.8mm_P0.65mm"
DIP40 = "Package_DIP:DIP-40_W15.24mm_Socket"
DSUB9 = "Connector_Dsub:DSUB-9_Pins_Horizontal_P2.77x2.84mm_EdgePinOffset9.90mm_Housed_MountingHolesOffset11.32mm"
# Footprints still to be drawn for the board stage are named in this project's own library.
OWN = NAME + ":"

# --- The five sockets: each chip's pin names, 1 to 40 ---
def _bus(prefix, first_bit, last_bit):
    step = 1 if last_bit >= first_bit else -1
    return ["%s%d" % (prefix, i) for i in range(first_bit, last_bit + step, step)]

CHIP_PINS = {
    # 6502C "SALLY" (C014806). Pins 5 and 34 are not connected on the 130XE; 38 is grounded there.
    "U8": ("SALLY", ["VSS", "RDY", "PHI1", "~{IRQ}", "NC", "~{NMI}", "SYNC", "VCC"] + _bus("A", 0, 11) + ["VSS"]
           + _bus("A", 12, 15) + _bus("D", 7, 0) + ["NC", "~{HALT}", "R/~{W}", "PHI0", "SO", "PHI2", "~{RES}"]),
    # ANTIC (C021697 NTSC, C021698 PAL)
    "U7": ("ANTIC", ["VSS", "AN0", "AN1", "~{LP}", "AN2", "~{RNMI}", "~{NMI}", "~{REF}", "~{HALT}", "A3", "A2", "A1", "A0",
                     "R/~{W}", "RDY", "A10", "A12", "A13", "A14", "A15", "VCC", "A11", "A9", "A8", "A7", "A6", "A5", "A4",
                     "PHI2", "D0", "D1", "D2", "D3", "PHI0", "FPHI0", "~{RST}", "D7", "D6", "D5", "D4"]),
    # GTIA (C014805 NTSC, C014889 PAL). Pin 16 is the PAL color clock on the PAL chip.
    "U17": ("GTIA", ["A1", "A0", "VSS", "D3", "D2", "D1", "D0", "T0", "T1", "T2", "T3", "S0", "S1", "S2", "S3", "PAL",
                     "DEL", "AN0", "AN1", "AN2", "COL", "L1", "L2", "L3", "CSYNC", "~{HALT}", "VCC", "OSC", "FPHI0",
                     "PHI2", "L0", "~{CS}", "R/~{W}", "D7", "D6", "D5", "D4", "A4", "A3", "A2"]),
    # POKEY (C012294)
    "U22": ("POKEY", ["VSS", "D3", "D4", "D5", "D6", "D7", "PHI2", "P6", "P7", "P4", "P5", "P2", "P3", "P0", "P1",
                      "~{KR2}", "VCC", "~{K5}", "~{K4}", "~{K3}", "~{K2}", "~{K1}", "~{K0}", "SID", "~{KR1}", "BCLK", "OCLK",
                      "SOD", "~{IRQ}", "~{CS0}", "CS1", "R/~{W}", "A3", "A2", "A1", "A0", "AUD", "D0", "D1", "D2"]),
    # PIA 6520 (C014795)
    "U23": ("PIA", ["VSS"] + _bus("PA", 0, 7) + _bus("PB", 0, 7) + ["CB1", "CB2", "VCC", "R/~{W}", "CS0", "~{CS2}", "CS1",
                    "E"] + _bus("D", 7, 0) + ["~{RES}", "RS1", "RS0", "~{IRQB}", "~{IRQA}", "CA2", "CA1"]),
}

# --- 130XE parts that Jezebel leaves out, and why ---
DROPPED = {}
def _drop(why, refs):
    for r in refs.split(): DROPPED[r] = why
_drop("RAM: served on the bus by the 3.3 V logic", " ".join("U%d" % i for i in list(range(9, 17)) + list(range(26, 34))))
_drop("RAM decoupling", " ".join("C%d" % i for i in list(range(34, 42)) + list(range(113, 121))))
_drop("FREDDIE and its supply filter", "U6 C29 L103")
_drop("MMU and EMMU (address decoding and bank select move to the 3.3 V logic)", "U3 U34 R110 R111")
_drop("OS and BASIC ROM sockets (ROMs load from files)", "U5 U4")
_drop("address decoder (chip selects come from the 3.3 V logic)", "U2 R12")
_drop("HALT delay for the EMMU", "U35")
_drop("main oscillator and its +5B supply (clocks come from the 3.3 V logic)", "YA1 YB1 Q4 Q5 R18 R26 R27 R28 R29 C32 C33 L37 L2 C9 C12 C14 C105")
_drop("PAL color oscillator (the color clock comes from the 3.3 V logic)", "U21 Y2 Q6 R69 R70 R71 R72 R73 C59 C60 C61 C111 C206 L8 W2")
_drop("RF modulator (replaced by header J9 with its five signals)", "A1")
_drop("power jack and switch (power input is a later sheet)", "J7 SW1")

RENAME = {"SW1_B": "+5V"}                       # the switched 5 V input becomes the board's 5 V rail
# Nets whose 130XE driver is dropped and that the 3.3 V logic drives through the bus bridge:
DRIVEN = ["COLOR_OSC", "PAL", "GTIAsel", "/POKEYCS", "/PIACS", "/CCTL", "D1xx", "S4", "S5"]
# Nets the 3.3 V logic reads through the bus bridge:
READ = (["A%d" % i for i in range(16)] + ["R//W", "PHI2", "HALT", "/REF", "/RST", "/IRQ", "/NMI", "RDY"]
        + ["PB0", "PB1", "PB2", "PB3", "PB4", "PB5", "PB7", "RD4", "RD5", "/MPD", "/EXTSEL"])
# Wired-OR nets the 3.3 V logic may pull low:
PULLED = ["/IRQ", "/NMI", "RDY"]
SKIP_PINS = {"U20": {"13", "16"}}               # the 4050's two unconnected pins (16 is tied to +5A on the 130XE)

def clean(value):
    return value.replace("^{*}", "").replace("K", "k") if value else value

def core():
    d = json.load(open(DATA))
    def order(p):
        m = re.match(r"([A-Z]+)(\d+)", p["ref"])
        return (m.group(1), int(m.group(2)))
    parts = sorted(d["parts"], key=order)
    table = {}
    for p in parts:
        pins = {}
        for q in p["pads"]:
            net = RENAME.get(q["net"], q["net"]) or None
            if q["pin"] in pins and pins[q["pin"]] != net: sys.exit("%s pin %s: two nets" % (p["ref"], q["pin"]))
            pins[q["pin"]] = net
        table[p["ref"]] = (p, pins)
    unknown = set(DROPPED) - set(table)
    if unknown: sys.exit("no such 130XE parts: %s" % sorted(unknown))
    kept = [r for r in table if r not in DROPPED]
    # a net left with one pin, and not handed to the bridge, is cut loose
    count = {}
    for r in kept:
        for net in table[r][1].values():
            if net: count[net] = count.get(net, 0) + 1
    count["A1_1"] = count.get("A1_1", 0) + 1                # J9 takes the modulator's pins
    for n in ("Q3_E", "A1_3", "A1_Vcc", "A1_5"): count[n] = count.get(n, 0) + 1
    bridged = set(DRIVEN) | set(READ)
    for r in kept:
        p, pins = table[r]
        for pin, net in list(pins.items()):
            if net and count[net] == 1 and net not in bridged:
                NOTES["orphans"].append((r, pin, net)); pins[pin] = None
    for r in kept:
        p, pins = table[r]
        value, n = clean(p["value"]), len(pins)
        fp0 = p.get("footprint") or ""
        if r in CHIP_PINS:
            cname, names = CHIP_PINS[r]
            for i, nm in enumerate(names):          # the names against the 130XE's own nets, where one says it all
                net = pins[str(i + 1)]
                if re.fullmatch(r"[AD]\d+", nm) and net != nm: sys.exit("%s pin %d: %s on net %s" % (r, i + 1, nm, net))
                if nm == "VSS" and net != "GND": sys.exit("%s pin %d: VSS on net %s" % (r, i + 1, net))
            sym = box_symbol(cname, [(i + 1, nm) for i, nm in enumerate(names)])
            part("core", r, sym, value, DIP40, pins, bom="DIP-40 socket")
        elif r[0] == "R" and n == 2: part("core", r, "Device:R", value, R0603, pins, bom="R " + value)
        elif r == "R38": part("core", r, "Device:R_Potentiometer", value, "Potentiometer_SMD:Potentiometer_Bourns_3314G_Vertical", pins, bom="trimmer " + value)
        elif r[0] == "C" and r[1] != "R":
            if fp0.startswith("CP_"): part("core", r, "Device:C_Polarized", value, CELEC, pins, bom="CP " + value)
            else: part("core", r, "Device:C", value, C0805 if "u" in value else C0603, pins, bom="C " + value)
        elif r.startswith("CR"): part("core", r, "Device:D", "1N4148WS", SOD323, pins, bom="1N4148WS")
        elif r[0] == "L":
            if value.startswith("FB"): part("core", r, "Device:FerriteBead", "FB", L0805, pins, bom="ferrite bead")
            else: part("core", r, "Device:L", value, L1210, pins, bom="L " + value)
        elif r[0] == "Q":                           # TO-92 E-B-C on the 130XE; SOT-23 here
            ebc = {"E": pins["1"], "B": pins["2"], "C": pins["3"]}
            if value == "2N3904": part("core", r, "Transistor_BJT:MMBT3904", "MMBT3904", SOT23, ebc)
            else: part("core", r, "Transistor_BJT:MMBT3906", "MMBTA56LT1G", SOT23, ebc)     # for the MPSA55
        elif r[0] == "W": part("core", r, "Device:R", "0R", R0603, pins, bom="R 0R")       # the closed wire link
        elif r == "U1": part("core", r, "Amplifier_Operational:LM358", "LM358", SOIC8, pins, bom="LM358DR2G")
        elif r == "U18": part("core", r, "74xx:74LS08", "74HCT08", SOIC14, pins, bom="74HCT08")
        elif r == "U19": part("core", r, "Timer:NE555D", "NE555", SOIC8, pins, bom="NE555DR")
        elif r == "U20": part("core", r, "4xxx:4050", "CD4050B", SOIC16, {k: v for k, v in pins.items() if k not in SKIP_PINS[r]}, bom="CD4050BDR")
        elif r in ("U24", "U25"): part("core", r, "4xxx:4051", "CD4051B", SOIC16, pins, bom="CD4051BM96")
        elif r in ("J5", "J6"): part("core", r, "Connector:DE9_Pins", "Controller", DSUB9, pins, bom="DE-9 plug")
        elif r == "J8": part("core", r, "Connector_Generic:Conn_01x24", "Keyboard", OWN + "Keyboard_1x24", pins, bom="keyboard connector")
        elif r == "J1":
            names = ["CLOCK_IN", "CLOCK_OUT", "DATA_IN", "GND", "DATA_OUT", "GND", "COMMAND", "MOTOR", "PROCEED",
                     "+5V/READY", "AUDIO_IN", "+12V", "INTERRUPT"]
            part("core", r, box_symbol("SIO", [(i + 1, nm) for i, nm in enumerate(names)], ref="J"), "SIO",
                 OWN + "SIO_Receptacle_Lrg_ThruHole", pins, bom="SIO jack")
        elif r == "J2":
            names = [("1", "LUMA"), ("2", "GND"), ("3", "AUDIO"), ("4", "COMPOSITE"), ("5", "CHROMA"), ("E1", "SHIELD")]
            part("core", r, box_symbol("MONITOR", names, ref="J"), "Monitor", OWN + "DIN-5_Monitor", pins, bom="monitor jack")
        elif r in ("JA4", "JB4"):                   # the pin names are the 130XE's net names
            cname = "CARTRIDGE" if r == "JA4" else "ECI"
            names = [(q["pin"], RENAME.get(q["net"], q["net"]) or "NC") for q in p["pads"]]
            part("core", r, box_symbol(cname, names, ref="J", rows="pairs" if False else "dip"), cname,
                 OWN + ("Cartridge_2x15_Edge" if r == "JA4" else "ECI_2x07_Edge"), pins, bom=cname.lower() + " connector")
        else: sys.exit("no rule for 130XE part %s (%s)" % (r, value))
        NOTES["kept"].append((r, value))
    for r in sorted(DROPPED, key=lambda r: order({"ref": r})): NOTES["dropped"].append((r, clean(table[r][0]["value"]), DROPPED[r]))
    # J9: the modulator's pins on a header, for an external modulator
    part("core", "J9", "Connector_Generic:Conn_01x06", "RF modulator", "Connector_PinHeader_2.54mm:PinHeader_1x06_P2.54mm_Vertical",
         {"1": "A1_1", "2": "Q3_E", "3": "A1_3", "4": "A1_Vcc", "5": "A1_5", "6": "GND"}, bom="header 1x6")

def venus():
    for ref, key in (("J29", "J29"), ("J30", "J30")):
        ent = SOM_PINS[key]
        if len(ent) != 120: sys.exit("%s: %d pins" % (key, len(ent)))
        names, pins = [], {}
        for i, e in enumerate(ent):
            sig = e.replace("/", "_")
            names.append((i + 1, sig))
            pins[str(i + 1)] = {"VCC5V": "+5V", "GND": "GND", "VCCIO_34": "VCCIO_34", "VCCIO_35": "VCCIO_35"}.get(e)
        part("venus", ref, box_symbol("AC7Z020_" + key, names, ref="J", rows="pairs"), "AC7Z020 " + key,
             OWN + "Panasonic_AXK6A2337YG_2x60_P0.5mm", pins, bom="AXK6A2337YG")
    # banks 34 and 35 take their supply from this board: 3.3 V through a link each, so one can be changed
    part("venus", "R600", "Device:R", "0R", R0603, {"1": "+3V3", "2": "VCCIO_34"}, bom="R 0R")
    part("venus", "R601", "Device:R", "0R", R0603, {"1": "+3V3", "2": "VCCIO_35"}, bom="R 0R")
    for i, net in enumerate(("VCCIO_34", "VCCIO_35", "+5V", "+5V")):
        part("venus", "C%d" % (600 + i), "Device:C", "100nF" if i < 2 else "10uF", C0603 if i < 2 else C0805, {"1": net, "2": "GND"},
             bom="C 100nF" if i < 2 else "C 10uF")

def vname(net):
    """The 3.3 V side's name for a 5 V bus net."""
    return "V" + net.replace("//", "").replace("/", "n", 1).replace("/", "") if net.startswith("/") else "V" + net.replace("//", "")

def bridge():
    _c = [700]
    def decouple(net):
        part("bridge", "C%d" % _c[0], "Device:C", "100nF", C0603, {"1": net, "2": "GND"}, bom="C 100nF"); _c[0] += 1
    _r = [700]
    def pull(net, rail, value="10k"):
        part("bridge", "R%d" % _r[0], "Device:R", value, R0603, {"1": rail, "2": net}, bom="R " + value); _r[0] += 1
    # inputs: 5 V bus -> 3.3 V, 74LVC245 at 3.3 V (its inputs stand 5 V), always enabled, A to B
    for k in range(0, 40, 8):
        ref = "U%d" % (40 + k // 8)
        nets = READ[k:k + 8]
        pins = {"A->B": "+3V3", "CE": "GND", "VCC": "+3V3", "GND": "GND"}
        for i in range(8):
            if i < len(nets):
                pins["A%d" % i], pins["B%d" % i] = nets[i], vname(nets[i])
                NOTES["bridge"].append((ref, nets[i], vname(nets[i]), "read"))
            else:
                pins["A%d" % i], pins["B%d" % i] = "GND", None
        part("bridge", ref, "74xx:74HC245", "74LVC245A", TSSOP20, pins, bom="SN74LVC245APWR"); decouple("+3V3")
    # data: both ways, 74LVC8T245, A side 3.3 V, B side 5 V; released until VD_OEn is driven low
    pins = {"V_{CCA}": "+3V3", "V_{CCB}": "+5A", "GND": "GND", "DIR": "VD_DIR", "~{OE}": "VD_OEn"}
    for i in range(8):
        pins["A%d" % (i + 1)], pins["B%d" % (i + 1)] = "VD%d" % i, "D%d" % i
        NOTES["bridge"].append(("U45", "D%d" % i, "VD%d" % i, "both ways"))
    part("bridge", "U45", "Logic_LevelTranslator:SN74LVC8T245", "SN74LVC8T245", TSSOP24, pins, bom="SN74LVC8T245PWR")
    decouple("+3V3"); decouple("+5A"); pull("VD_OEn", "+3V3"); pull("VD_DIR", "+3V3")
    # outputs: 3.3 V -> 5 V, 74AHCT245 at 5 V (TTL input levels), B to A unused; off until VOUT_OEn is low
    outs = DRIVEN + [None] * (16 - len(DRIVEN))
    for k in range(0, 16, 8):
        ref = "U%d" % (46 + k // 8)
        pins = {"A->B": "+5A", "CE": "VOUT_OEn", "VCC": "+5A", "GND": "GND"}
        for i in range(8):
            net = outs[k + i]
            if net:
                pins["A%d" % i], pins["B%d" % i] = vname(net), net
                NOTES["bridge"].append((ref, net, vname(net), "driven"))
            else:
                pins["A%d" % i], pins["B%d" % i] = "GND", None
        part("bridge", ref, "74xx:74HC245", "74AHCT245", TSSOP20, pins, bom="SN74AHCT245PWR"); decouple("+5A")
    pull("VOUT_OEn", "+3V3")
    for net in ("GTIAsel", "/POKEYCS", "/PIACS", "/CCTL", "D1xx", "S4", "S5"): pull(net, "+5A")     # selects idle high
    # wired-OR lines: 74LVC07 open-drain buffers at 3.3 V (outputs stand 5 V); a low input pulls the line low
    gates = [("1", "2"), ("3", "4"), ("5", "6"), ("9", "8"), ("11", "10"), ("13", "12")]
    pins = {"14": "+3V3", "7": "GND"}
    for i, (a, y) in enumerate(gates):
        if i < len(PULLED):
            pins[a], pins[y] = vname(PULLED[i]) + "_PULL", PULLED[i]
            pull(vname(PULLED[i]) + "_PULL", "+3V3")
            NOTES["bridge"].append(("U48", PULLED[i], vname(PULLED[i]) + "_PULL", "pulled low"))
        else:
            pins[a], pins[y] = "+3V3", None
    part("bridge", "U48", "74xx:74LS07", "74LVC07A", TSSOP14, pins, bom="SN74LVC07APWR"); decouple("+3V3")

POWER_FLAGS = [("core", "+5V"), ("core", "GND"), ("core", "+5A"), ("core", "+5C"), ("core", "+5D"), ("core", "U20G_VCC"),
               ("core", "U22_VCC"), ("bridge", "+3V3")]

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
            ["comment", "2", Q("Jezebel, stage 1 of the schematic; see hardware/jezebel/README.md")],
            ["comment", "3", Q("Generated by tools/make_jezebel.py")]]

def make_sheet(out, key, page_title, root, sheet_uuid, resolved):
    count = [0]
    def uid():
        count[0] += 1
        return Q(str(uuid.uuid5(NS, "%s sch %d" % (key, count[0]))))
    lib_symbols, items, seen = ["lib_symbols"], [], set()
    pos = {"x": 30.0, "y": 40.0, "shelf": 0.0}
    hidden = ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]
    LABEL = {0: (180, "right"), 180: (0, "left"), 90: (270, "right"), 270: (90, "left")}
    WIDTH = 900.0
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
            if pos["x"] + w > WIDTH: pos["x"], pos["y"], pos["shelf"] = 30.0, pos["y"] + pos["shelf"] + 6.0, 0.0
            sx = round((pos["x"] - x0) / 2.54) * 2.54
            sy = round((pos["y"] - y0) / 2.54) * 2.54
            pos["x"] += w + 4.0
            pos["shelf"] = max(pos["shelf"], h)
            top = min(-p[4] for p in mine)
            if horiz:
                ref_at = (["at", num(sx), num(sy + top - 6.35), "0"], ["at", num(sx), num(sy + top - 3.81), "0"])
                ref_font = FONT
            else:
                ref_at = (["at", num(sx + 2.54), num(sy - 1.27), "0"], ["at", num(sx + 2.54), num(sy + 1.27), "0"])
                ref_font = ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "left"]]
            fitted = not ref.startswith("#")
            inst = ["symbol", ["lib_id", Q(symname)], ["at", num(sx), num(sy), "0"], ["unit", str(unit)],
                    ["exclude_from_sim", "no"], ["in_bom", "yes" if fitted else "no"], ["on_board", "yes"], ["dnp", "no"],
                    ["uuid", Q(str(uuid.uuid5(NS, "symbol %s unit %d" % (ref, unit))))],
                    ["property", Q("Reference"), Q(ref), ref_at[0], ref_font],
                    ["property", Q("Value"), Q(value), ref_at[1], ref_font],
                    ["property", Q("Footprint"), Q(fp), ["at", num(sx), num(sy), "0"], hidden]]
            if fitted:
                lcsc = supplier(bom)
                inst += [["property", Q("LCSC"), Q(lcsc[0]), ["at", num(sx), num(sy), "0"], hidden],
                         ["property", Q("LCSC status"), Q(lcsc[1]), ["at", num(sx), num(sy), "0"], hidden]]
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
    paper = ["paper", Q("User"), num(WIDTH + 30.0), num(pos["y"] + pos["shelf"] + 40.0)]
    sch = ["kicad_sch", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")],
           ["uuid", Q(sheet_uuid)], paper, title_block(page_title), lib_symbols] + items
    open(out, "w").write(dump(sch) + "\n")
    return n

def make_schematic(out):
    core(); venus(); bridge()
    nets, resolved = netlist()
    d = os.path.dirname(os.path.abspath(out))
    root = str(uuid.uuid5(NS, "root"))
    hidden_no = ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "left", "bottom"]]
    sheets, counts = [], []
    for i, (key, page_title) in enumerate(SHEETS):
        su = str(uuid.uuid5(NS, "sheet " + key))
        fname = "%s-%s.kicad_sch" % (NAME, key)
        n = make_sheet(os.path.join(d, fname), key, page_title, root, su, resolved)
        used = {net for net, pins in nets.items() if any(ref in {p[1] for p in PARTS if p[0] == key} for ref, _ in pins)}
        counts.append((page_title, fname, n, len(used)))
        y = 40.0 + 30.0 * i
        sheets.append(["sheet", ["at", "40", num(y)], ["size", "70", "20"],
                       ["stroke", ["width", "0.1524"], ["type", "solid"]], ["fill", ["color", "0", "0", "0", "0.0000"]],
                       ["uuid", Q(su)],
                       ["property", Q("Sheetname"), Q(page_title), ["at", "40", num(y - 0.7), "0"], hidden_no],
                       ["property", Q("Sheetfile"), Q(fname), ["at", "40", num(y + 20.6), "0"],
                        ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "left", "top"]]],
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
        '(options "")(descr "Sockets and connectors drawn by tools/make_jezebel.py"))\n)\n' % (NAME, NAME))
    open(os.path.join(d, NAME + ".kicad_pro"), "w").write(
        json.dumps({"meta": {"filename": NAME + ".kicad_pro", "version": 3}}, indent=2) + "\n")
    write_readme(os.path.join(d, "README.md"), counts, nets)
    for page_title, fname, n, m in counts: print("%s (%s): %d parts, %d nets" % (page_title, fname, n, m))
    print("%s: %d parts, %d nets" % (out, len(PARTS), len(nets)))

def write_readme(path, counts, nets):
    w = []
    w.append("# Jezebel\n")
    w.append("Our 130XE-compatible main board: the five large chips in sockets, the 130XE's own video, keyboard,\n"
             "controller, SIO, cartridge and ECI circuits, and an FPGA module in place of the RAM, ROM, decoding\n"
             "and clock parts. This file is written by `tools/make_jezebel.py`; do not edit it by hand.\n")
    w.append("Stage 1 holds the schematic only (`jezebel.kicad_sch` and one file per sheet). There is no board yet.\n")
    w.append("## Sheets\n\n| Sheet | File | Parts | Nets |\n| --- | --- | --- | --- |")
    for t, f, n, m in counts: w.append("| %s | `%s` | %d | %d |" % (t, f, n, m))
    w.append("\n## 130XE parts left out\n\nThe netlist is `data/atari130xe_board.json` (C070067).\n\n| Parts | Why |\n| --- | --- |")
    by = {}
    for r, v, why in NOTES["dropped"]: by.setdefault(why, []).append("%s (%s)" % (r, v) if v else r)
    for why, refs in by.items(): w.append("| %s | %s |" % (", ".join(refs), why))
    w.append("\n## 130XE parts kept\n\n%d parts, with the 130XE's reference numbers and nets: %s.\n" % (
        len(NOTES["kept"]), ", ".join(r for r, _ in NOTES["kept"])))
    w.append("Through-hole parts became surface-mount ones of the same value; the 2N3904s became MMBT3904, the MPSA55\n"
             "an MMBTA56, the 74LS08 a 74HCT08. J9 is new: a header with the RF modulator's five pins and ground.\n")
    w.append("## Pins left open\n")
    if NOTES["orphans"]:
        w.append("These pins sat alone on a net once the parts above were gone, and are marked not connected:\n")
        w.append(", ".join("%s pin %s (%s)" % o for o in NOTES["orphans"]) + ".\n")
    else:
        w.append("None: no kept pin was left alone on a net once the parts above were gone.\n")
    w.append("## Bus bridge\n\n| Part | 5 V net | 3.3 V net | Use |\n| --- | --- | --- | --- |")
    for row in NOTES["bridge"]: w.append("| %s | `%s` | `%s` | %s |" % row)
    w.append("\n`VD_DIR` high sends the 3.3 V side onto the data bus; `VD_OEn` and `VOUT_OEn` are pulled high, so the bridge\n"
             "drives nothing until the 3.3 V logic is running. %d signals cross it.\n" % (len(NOTES["bridge"]) + 3))
    w.append("## Open points\n")
    for line in OPEN_POINTS: w.append("- " + line)
    w.append("\n## Supplier numbers\n\nFrom a search of JLCPCB's parts list on 2026-12-11.\n\n| Part | LCSC | Stock that day |\n| --- | --- | --- |")
    for k in sorted(LCSC): w.append("| %s | %s | %d |" % (k, LCSC[k][0], LCSC[k][1]))
    for k in sorted(UNCONFIRMED): w.append("| %s | unconfirmed | %s |" % (k, UNCONFIRMED[k]))
    open(path, "w").write("\n".join(w) + "\n")

OPEN_POINTS = [
    "The 3.3 V side of the bus bridge ends in labels. No FPGA is attached: the module has 120 FPGA pins, too few for "
    "everything, and a second FPGA on this board is the likely owner of the 5 V bus.",
    "No module pin has a job yet. Banks 34 and 35 are fed 3.3 V through R600 and R601; the module wants that supply "
    "to rise after its 5 V, which the power sheet has to arrange.",
    "Composite video left the 130XE through the RF modulator (its pin 5). With the modulator gone, the monitor jack's "
    "composite pin has a signal only when a modulator is on J9. Luma, chroma and audio are as on the 130XE.",
    "/RST is driven by the NE555 as on the 130XE. The 3.3 V logic reads it and cannot yet pull it.",
    "The +3V3, +5V and VCCIO rails have no source in this stage; the power sheet comes later.",
    "The netlist puts A0 on PIA pin 35 and A1 on pin 36. The 6520 data sheet names pin 36 RS0 and pin 35 RS1, "
    "which would make that swapped. The symbol shows the data sheet's names and the netlist's nets; to be checked "
    "against the 130XE schematic.",
    "Footprints named `jezebel:...` (keyboard, SIO, monitor, cartridge, ECI and module connectors) are still to be drawn.",
    "Decoupling capacitors of the 130XE are all kept except the sixteen at the RAMs; they have not been matched to "
    "the remaining chips one by one.",
]

if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "sch": make_schematic(sys.argv[2])
    else: sys.exit(__doc__)
