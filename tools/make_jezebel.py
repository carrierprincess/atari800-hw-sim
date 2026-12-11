#!/usr/bin/env python3
"""Build the schematic of Jezebel, our 130XE-compatible main board with sockets for the five large
chips and a plug-in FPGA module, as a KiCad project of generated sheets.

usage: make_jezebel.py sch hardware/jezebel/jezebel.kicad_sch
       make_jezebel.py render <outdir>     one dark SVG and PNG per sheet

This is stage 2 of the schematic: five sheets under a root sheet, joined by global labels.

  Atari core     the SALLY, ANTIC, GTIA, POKEY and PIA sockets and the parts of the Atari 130XE main
                 board (C070067) that stay: video, keyboard, joystick, SIO, cartridge and ECI circuits
                 and the reset timer. Every pin's net is read from data/atari130xe_board.json when
                 this runs, so the sockets carry the 130XE's own wiring.
  Venus module   the two 120-pin connectors that take an ALINX AC7Z020 module (Zynq-7020), named
                 from the module's pin table (SOM_PINS below). No module pin is given a job yet.
  Bus bridge     the level shifters between the 5 V Atari bus and 3.3 V logic. The 3.3 V side (VA0,
                 VD0 and so on) goes to the board FPGA.
  Board FPGA     an Artix-7 XC7A100T in the FGG676 package with its supplies, decoupling, configuration
                 flash, oscillators and JTAG header. It owns the bus bridge and a link of eight
                 differential pairs to the module. Every other pin is still free.
  Power          XT60 and USB-C inputs, an ideal diode on each, an electronic fuse, the 5 V converter,
                 the low rails in the order the FPGA wants them, a supervisor and two current monitors.

The 3.3 V logic takes the place of the 130XE's sixteen 4164 RAMs, FREDDIE, the MMU and EMMU, the two ROMs,
the address decoder and both oscillators: it is to serve memory on the bus and drive the clocks and chip
selects those parts made. The RF modulator is replaced by a header with its five signals. The parts
kept and dropped, the module pins used and the open points are written to hardware/jezebel/README.md.

Symbols are KiCad's where it has one; the sockets, the Atari connectors and the module connectors are
drawn here as plain rectangles with the real pin names (hardware/jezebel/jezebel.kicad_sym). The
board, routing and fabrication outputs are not part of this stage. Every output is the same bytes on
every run."""
import importlib.util, json, os, re, shutil, subprocess, sys, uuid

SYMS = "/usr/share/kicad/symbols"
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
NS = uuid.UUID("5e7a1850-0000-4000-8000-6a657a6562ff")
NAME = "jezebel"
HW = os.path.join(ROOT, "hardware", NAME)
DATA = os.path.join(ROOT, "data", "atari130xe_board.json")
TITLE = "Jezebel: E-ATX main board"
REV = "0.1"

# ------------------------------------------------------------------------------------------
# Supplier numbers, as a search of JLCPCB's parts list showed on 2026-12-11 (stock is that day's)
# ------------------------------------------------------------------------------------------
LCSC = {
    "39281243": ("C114088", 1265),                # Molex Mini-Fit Jr 2x12 header, the ATX main power connector
    "JFC2410-2150TS": ("C136393", 56379),         # 15 A 125 V fuse, 2410
    "R 2mR": ("C2994640", 161886),                # 2 milliohm 3 W 2512
    "SATA-004-M07S1BY-B": ("C49568033", 6191),    # 7-contact SATA data connector, through-hole
    "SMD1812P110TF/33": ("C21000", 32778),
    "SMD1812P050TF/30": ("C12559", 191656),
    "INA226AIDGSR": ("C49851", 33589),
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
    "XC7A100T-2FGG676I": ("C1521803", 197),
    "W25Q128JVSIQ":      ("C97521",   69118),
    "LMH6643MMX/NOPB":   ("C478382",  13698),
    "HUSB238A-BB001-QN16R": ("C24833806", 6125),
    "LM74700QDBVRQ1":    ("C2941042", 2789),
    "AON7264E":          ("C431191",  19051),
    "TPS16630PWPR":      ("C1849461", 2087),
    "TPS54560BDDAR":     ("C1850354", 20675),
    "B560C-13-F":        ("C85100",   47800),
    "SY8089A1AAC":       ("C479074",  123095),
    "TPS3839L30DBZR":    ("C702205",  408),
    "INA3221AIRGVR":     ("C181255",  4031),
    "BLM18PG121SN1D":    ("C14709",   1314760),
    "TS-1187A-B-A-B":    ("C318884",  393235),
    "SMBJ28A":           ("C383705",  6157),
    "SMBJ20A":           ("C364296",  152279),
    "SRP4020TA-1R0M":    ("C913245",  1405),
    "TYPE-C 16PIN 2MD(073)": ("C2765186", 1066783),
    "RP2040":            ("C2040",    71446),
    "LMR38010SDDAR":     ("C5219310", 8522),
    "SWPA5040S220MT":    ("C68434",   23615),
    "PJ-002BH":          ("C22359705", 651),
    "X322512MOB4SI":     ("C70565",   119641),
    "USBLC6-2SC6-ES":    ("C5180249", 97917),
    "74HC4052PW,118":    ("C5646",    7777),
    "TCA9535PWR":        ("C130204",  7117),
    "MB85RC64TAPNF-G-BDERE1": ("C189804", 14663),
    "DS3231MZ":          ("C107410",  17339),
    "XDCR-2032-603":     ("C7498148", 28515),
    "TM1650-SOP16-TA1809D": ("C52200315", 52553),
    "FJ3261AH":          ("C10694",   1484),
    "TF-01A":            ("C91145",   90798),
    "2N7002":            ("C8545",    5125658),
    "PESD15VS2UT":       ("C3011176", 4800),
    "W5500":             ("C32843",   20415),
    "HR911105A":         ("C12074",   114001),
    "ATECC608A-SSHDA-T": ("C616024",  4847),
    "PCA9539PW":         ("C129516",  24731),
    "74LVC2G66DP,125":   ("C282354",  7885),
    "ADS7830IPWR":       ("C161747",  3581),
    "INA180A3IDBVR":     ("C122882",  58823),
    "SN74LV1T34DBVR":    ("C100024",  10631),
    "TPS56628DDAR":      ("C485522",  6817),
    "SMMS0650-1R5M":     ("C149579",  1871),
    "HMS0603-2R2":       ("C967697",  8577),
    "PI6C557-05BLE":     ("C212303",  1550),
    "LMK00334RTVR":      ("C201644",  984),
    "7V25000025":        ("C331600",  564),
}
UNCONFIRMED = {
    "lane reference clock": "read: PI6C557-05B and LMK00334 data sheets (pins, select tables, terminations). NOT read: AMD UG482 (the 100 nF coupling at each MGTREFCLK input and whether an HCSL swing suits it are from memory); what the LMK00334 wants on an unused OSCin (left open); the crystal's own data sheet (7V25000025: 18 pF by the stock listing). SATA from a 100 MHz reference is unchecked",
    "FPGA supply currents": "ASSUMED, not from a data sheet: AMD DS181 could not be fetched and the power estimator was not run (FPGA_EST in the generator: 1.5 A core, 0.25 A auxiliary, 0.1 A a 3.3 V bank, 0.2 A a 2.5 V bank, 0.25 A each transceiver supply, per FPGA)",
    "TPS56628 inductors": "SMMS0650-1R5M (1.5 uH) and HMS0603-2R2 (2.2 uH): current ratings from the stock listing (10 A class), data sheets and drawings NOT read; the footprint is a 0630-size stand-in",
    "transceiver supplies": "+1V0_MGT and +1V2 are switching converters with a bead and capacitors at each FPGA; AMD's ripple limit for MGTAVCC and MGTAVTT (UG482) was not read, and the supply order among core, MGTAVCC and MGTAVTT is as remembered",
    "74HCT08": "no 74HCT08 found in the search; any SOIC-14 74HCT08 fits",
    "39281083": "the 8-pin 12 V header (Molex Mini-Fit Jr 2x4): a search for 39281083 found nothing; pinout from memory of the EPS12V specification",
    "ATX connectors": "the 24-pin and 8-pin pinouts are from memory of the ATX12V and EPS12V specifications, not re-read; 6 A per contact is assumed",
    "R 0R5": "0.5 ohm sense resistor in the -12 V line, not looked up",
    "box header 2x20": "2.54 mm shrouded 2x20 header for the cartridge cable: DS1013-40SSiB1-B-0 C7430317 shows 9 in stock; a stocked part is still to be found. The cable's ground pins are from memory of the ATA pin list",
    "box header 2x10": "2.54 mm shrouded 2x10 header for the front controller cable: RA-H201TD-1190 C160781 shows 161 in stock, drawing not read",
    "DE-9 plug": "the two rear controller plugs stay single right-angle DE-9 parts side by side: searches for a stacked dual DE-9 found nothing. Two fit the ATX rear window by width (about 31 mm each, from memory)",
    "DIP-40 socket": "not looked up",
    "XT60PW-M": "searches for XT60PW-M, XT60-M, XT60PB-M and 'XT60 male' show only female parts (XT60PW-F C428722, XT60U-F C19191801)",
    "oscillator 50MHz": "searched again: only 50 MHz crystals and two temperature-compensated parts (8132H-50.000ML33DTL C19674255, 785) came up; no plain 3.3 V oscillator found",
    "oscillator 14.31818MHz": "searches for 14.31818MHz and 14.318 found nothing",
    "L 7.2uH": "searches for 7.2uH and 'SRP1038' found nothing; 6.8 uH parts found are too small (MS1350-6R8M C380073 is 10 A, 333 in stock, a different footprint)",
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

def box_symbol(name, pins, ref="U", rows="dip", units=1):
    """A rectangular symbol. pins: [(number, name)] in package order. rows "dip": the first half
    down the left side and the rest up the right, as a DIP is numbered; "pairs": odd entries on the
    left and even ones on the right, as a two-row connector is numbered. units (with "pairs"): the
    connector is drawn as that many boxes, each a run of consecutive rows, so a long one fits a page."""
    if units > 1:
        left, right = pins[0::2], pins[1::2]
        per = -(-len(left) // units)
        longest = max(len(p[1]) for p in pins)
        w = max(7.62, math_ceil((longest * 1.1 + 2.0) / 2.54) * 2.54)
        top = 2.54 * (per // 2)
        subs = []
        for u in range(units):
            l, r_ = left[u * per:(u + 1) * per], right[u * per:(u + 1) * per]
            sub = ["symbol", Q("%s_%d_1" % (name, u + 1)),
                   ["rectangle", ["start", num(-w), num(top + 2.54)], ["end", num(w), num(top - 2.54 * max(len(l), len(r_)))],
                    ["stroke", ["width", "0.254"], ["type", "default"]], ["fill", ["type", "background"]]]]
            for side, x, ang in ((l, -(w + 2.54), "0"), (r_, w + 2.54, "180")):
                for i, (number, pname) in enumerate(side):
                    sub.append(["pin", "passive", "line", ["at", num(x), num(top - 2.54 * i), ang], ["length", "2.54"],
                                ["name", Q(pname), FONT], ["number", Q(str(number)), FONT]])
            subs.append(sub)
        hidden = ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]
        BOX[name] = ["symbol", Q(name), ["pin_names", ["offset", "1.016"]], ["exclude_from_sim", "no"],
                     ["in_bom", "yes"], ["on_board", "yes"],
                     ["property", Q("Reference"), Q(ref), ["at", "0", num(top + 5.08), "0"], FONT],
                     ["property", Q("Value"), Q(name), ["at", "0", num(top - 2.54 * per - 2.54), "0"], FONT],
                     ["property", Q("Footprint"), Q(""), ["at", "0", "0", "0"], hidden],
                     ["property", Q("Datasheet"), Q(""), ["at", "0", "0", "0"], hidden]] + subs
        return NAME + ":" + name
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
# The circuit
# ------------------------------------------------------------------------------------------
# Two builds. The default is the ATX main board (the owner's decision of 2026-12-11, section 3.2b of the plan):
# the Atari core, both FPGAs, the service controller, storage, the USB host side, HDMI out, the compute
# sockets, seven card slots, the PC case headers and a PC power supply. "--all" builds the earlier
# everything-on-one-board schematic, with every sheet module and the XT60, jack and USB-C input.
ALL_IN_ONE = "--all" in sys.argv
if ALL_IN_ONE: sys.argv.remove("--all")
MAIN = not ALL_IN_ONE
SHEETS = ([("core", "Atari core"), ("venus", "Venus module"), ("bridge", "Bus bridge"), ("fpga", "Board FPGA")]
          + ([("cleo", "Second FPGA (Cleo) and reference clock"), ("f3", "Third FPGA")] if MAIN else [])
          + [("power", "Power (PC supply)" if MAIN else "Power"), ("svc", "Service controller")])
# Sheet modules built for the main board, and what each is cut down to there. A rule keeps or drops a part by
# the nets on its pins: "only" keeps parts with a net starting with one of the prefixes, "drop" drops them;
# a part on supply nets alone follows the part before it (a chip's decoupling follows the chip). "keep" names
# parts kept whatever their nets, with replacements for the nets (by prefix, or "pin:NAME" for one pin) that
# lead to dropped parts. "rename" renames a net. "rails" replaces the module's own load estimate.
# The main board is complete on its own (the owner, 2026-12-11): every standard function is built here. Only the
# instrument Ethernet ports leave (the network card, Lacey), and the old SO-DIMM card sheet stays out (slots.py replaces it).
MAIN_MODULES = ("audio", "cell", "comms", "compute", "io", "modem", "panel", "proto", "slots", "store", "usb", "video")
MAIN_RULES = {
    # the instrument Ethernet ports and their clock are the network card's
    "comms": {"drop": ("COM_E1_", "COM_E2_", "COM_E3_", "COM_ETH_", "COM_CLK25"),
              "rails": {"+3V3": 0.2, "+5V": 0.85, "+12V": 0.45, "+3V3_AON": 0.01, "+2V5": 0.05}},
    # the fan headers and their controllers are on the case-header sheet (panel.py); the other feeds' monitors stay
    "io": {"drop": ("IO_FAN1_", "IO_FAN2_", "IO_FAN3_", "IO_FAN4_"),
           "rails": {"+3V3_AON": 0.2, "+3V3": 0.8, "+5V": 5.0, "+12V": 2.0}},
    # hub port 4 feeds the front USB hub instead of a socket
    "usb": {"drop": ("USB_P4_VBUS",), "keep": {"U4051": {"pin:IN+3": None, "pin:IN-3": "USB_P4_5V"}}},
    # the drive takes its power from the PC supply's own cable: the 22-contact socket and its 5 V switch go,
    # and a 7-contact data connector is added below
    "store": {"drop": ("STO_SATA_SW", "STO_SATA_5V", "STO_SATA_EN", "STO_SATA_ILIM", "STO_SATA_HOLD", "STO_SATA_FLTn"),
              "keep": {"U9010": {"pin:IN+3": None, "pin:IN-3": "STO_SD2_VDD"}, "U9011": {"STO_SATA": None}},
              "rails": {"+3V3": 0.45, "+3V3_AON": 0.002}},
    # the two module supplies run from the 24-pin connector's +12 V, with the fans; the slots have the 8-pin connectors
    "compute": {"rename": {"VIN": "+12V_SL"}},
}
# Which FPGA a sheet's requests go to: Cleo takes the outside world, the first FPGA keeps the Atari side, the
# module link, slots, storage, compute and USB. A net prefix can override its sheet.
# The third FPGA (a third XC7A100T, the owner's decision of 2026-12-11) takes slots 4 to 7 whole (packet link, direct
# pairs, interrupt, lane), the modem, the prototype area, the compute modules' dedicated lines and their camera lanes.
FPGA_OF = {"audio": "cleo", "comms": "cleo", "io": "cleo", "proto": "f3", "video": "cleo", "modem": "f3"}
FPGA_OF_NET = {"VID_HDO": "fpga", "SL4_": "f3", "SL5_": "f3", "SL6_": "f3", "CM1_X": "f3", "CM2_X": "f3",
               "CM1_CSI": "f3", "CM2_CSI": "f3"}
RAIL_NETS = {"GND", "+5V", "+3V3", "+3V3_AON", "+1V8", "+2V5", "+1V2", "+1V0", "+1V0_MGT", "+12V", "-12V"}
PARTS = []      # (sheet, ref, symbol, value, footprint, {pin name or number: net}, bom key)
NOTES = {"kept": [], "dropped": [], "orphans": [], "bridge": [], "budget": [], "gtp": 0, "guard": []}

def _footprint_map():
    """'Was' -> 'Footprint to use' from hardware/jezebel/FOOTPRINTS.md: the footprints fetched from real sources."""
    out, path = {}, os.path.join(HW, "FOOTPRINTS.md")
    if not os.path.exists(path): return out
    for line in open(path):
        cells = [c.strip() for c in line.split("|")]
        if len(cells) > 5 and cells[3].startswith("`") and cells[4].startswith("`"):
            for was in re.findall(r"`([^`]+)`", cells[3]): out[was] = re.findall(r"`([^`]+)`", cells[4])[0]
    return out
FOOTPRINT_MAP = _footprint_map()
FOOTPRINT_FIX = {}      # further corrections, filled below
DROPPED_REFS = {}

def part(sheet, ref, sym, value, fp, pins, bom=None):
    fp = FOOTPRINT_FIX.get(fp, FOOTPRINT_MAP.get(fp, fp))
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
JOY = {}
# The cartridge port goes to a front drive-bay board over a standard 80-wire, 40-pin drive cable. The cable fixes
# some pins: 2, 19, 22, 24, 26, 30 and 40 are ground in it (the ATA pin list, from memory, not re-read), 20 is the
# key (no pin), and 28 and 34 are cut or grounded in some cables, so nothing is put on them.
CART_GND = (2, 19, 22, 24, 26, 30, 40)
CART_SKIP = (20, 28, 34)
CART_5V = (1, 39, 37)
CART_DRIVEN = ("A", "Bphi2", "R//W", "S4", "S5", "/CCTL")     # prefixes of the nets the main board drives
CART_PINS = []                                                         # (header pin, net, 33 ohm or not) for the README

def cart_header(pins):
    """The cartridge port's nets on a 2x20 shrouded header. Not a drive port."""
    nets = []
    for k in sorted(pins, key=lambda k: (len(k), k)):
        n = pins[k]
        if n and n not in nets and n not in ("GND", "+5V", "+5A"): nets.append(n)
    v5 = "+5A" if "+5A" in pins.values() else "+5V"            # the 130XE's own name for the cartridge port's 5 V
    five = list(CART_5V)
    free = [i for i in range(1, 41) if i not in CART_GND + CART_SKIP + CART_5V]
    while len(nets) > len(free) and len(five) > 1: free.append(five.pop()); free.sort()     # a 5 V pin gives way
    if len(nets) > len(free): sys.exit("cartridge header: %d signals, %d pins" % (len(nets), len(free)))
    hp = {str(i): "GND" for i in CART_GND}
    for i in CART_SKIP: hp[str(i)] = None
    for i in five: hp[str(i)] = v5
    n33 = 0
    for i, n in zip(free, nets):
        driven = n.startswith(CART_DRIVEN) and not n.startswith(("D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7"))
        if driven:
            hp[str(i)] = "CH_" + n.strip("/").replace("//", "_"); n33 += 1
            part("core", "R%d" % (9900 + n33), "Device:R", "33R", R0603, {"1": n, "2": hp[str(i)]}, bom="R 33R")
        else: hp[str(i)] = n
        CART_PINS.append((i, n, driven))
    for i in free[len(nets):]: hp[str(i)] = None
    CART_PINS.extend((i, "+5V", False) for i in five)
    CART_PINS.extend((i, "not used (spare)", False) for i in free[len(nets):])
    part("core", "JA4", "Connector_Generic:Conn_02x20_Odd_Even", "CARTRIDGE (NOT A DRIVE PORT)", "Connector_IDC:IDC-Header_2x20_P2.54mm_Vertical", hp, bom="box header 2x20")

DSUB9 = "Connector_Dsub:DSUB-9_Pins_Horizontal_P2.77x2.84mm_EdgePinOffset9.90mm_Housed_MountingHolesOffset11.32mm"
# Footprints still to be drawn for the board stage are named in this project's own library.
OWN = NAME + ":"

# --- The five sockets: each chip's pin names, 1 to 40 ---
def _bus(prefix, first_bit, last_bit):
    step = 1 if last_bit >= first_bit else -1
    return ["%s%d" % (prefix, i) for i in range(first_bit, last_bit + step, step)]

CHIP_PINS = {
    # 6502C "SALLY" (C014806). Pins 5 and 34 are not connected on the 130XE. Pin 38 is ground there and in
    # the bench's own pin table (src/blocks/atari800/atari800xl.c), so it is named VSS, not the 6502's SO.
    "U8": ("SALLY", ["VSS", "RDY", "PHI1", "~{IRQ}", "NC", "~{NMI}", "SYNC", "VCC"] + _bus("A", 0, 11) + ["VSS"]
           + _bus("A", 12, 15) + _bus("D", 7, 0) + ["NC", "~{HALT}", "R/~{W}", "PHI0", "VSS", "PHI2", "~{RES}"]),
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
DRIVEN = ["COLOR_OSC", "PAL", "GTIAsel", "/POKEYCS", "/PIACS", "/CCTL", "D1xx", "S4", "S5", "RST_TRIG"]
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
            vpin = str(names.index("VCC") + 1)                  # each of the five chips has one supply pin
            SENSE.append((r, cname, pins[vpin])); pins[vpin] = "%s_VCC_S" % r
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
        elif r in ("J5", "J6"):
            part("core", r, "Connector:DE9_Pins", "Controller", DSUB9, pins, bom="DE-9 plug")
            if MAIN: JOY[r] = dict(pins)
        elif r == "J8": part("core", r, "Connector_Generic:Conn_01x24", "Keyboard", OWN + "Keyboard_1x24", pins, bom="keyboard connector")
        elif r == "J1":
            names = ["CLOCK_IN", "CLOCK_OUT", "DATA_IN", "GND", "DATA_OUT", "GND", "COMMAND", "MOTOR", "PROCEED",
                     "+5V/READY", "AUDIO_IN", "+12V", "INTERRUPT"]
            part("core", r, box_symbol("SIO", [(i + 1, nm) for i, nm in enumerate(names)], ref="J"), "SIO",
                 OWN + "SIO_Receptacle_Lrg_ThruHole", pins, bom="SIO jack")
        elif r == "J2":
            names = [("1", "LUMA"), ("2", "GND"), ("3", "AUDIO"), ("4", "COMPOSITE"), ("5", "CHROMA"), ("E1", "SHIELD")]
            part("core", r, box_symbol("MONITOR", names, ref="J"), "Monitor", OWN + "DIN-5_Monitor", pins, bom="monitor jack")
        elif r == "JA4" and MAIN: cart_header(pins)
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
    if MAIN and len(JOY) == 2:
        # both controller ports again on a 2x10 header for the front bay board, in parallel with the rear plugs:
        # odd pins 1 to 17 are port 1's pins 1 to 9, even pins 2 to 18 are port 2's, 19 and 20 are ground
        jp = {"19": "GND", "20": "GND"}
        for k in range(1, 10): jp[str(2 * k - 1)], jp[str(2 * k)] = JOY["J5"].get(str(k)), JOY["J6"].get(str(k))
        part("core", "J12", "Connector_Generic:Conn_02x10_Odd_Even", "FRONT CONTROLLERS", "Connector_IDC:IDC-Header_2x10_P2.54mm_Vertical", jp, bom="box header 2x10")
    mixer()
    protect()
    sense()

SENSE = []          # (socket, chip, the 130XE supply net its VCC pin was on)
def sense():
    """Supply current of each of the five sockets, read by the service controller. A 50 milliohm resistor
    sits between the 130XE's own supply net and the socket's VCC pin, with 100 nF on the socket side,
    and an INA180A3 (TI data sheet: gain 100, inputs from -0.2 to 26 V whatever its own supply) across it.
    A chip drawing 150 mA loses 7.5 mV, which is the whole effect on the socket. The amplifier runs from
    the always-on supply and gives 5 V per amp: 0.75 V at 150 mA, and the converter's 2.5 V full scale at
    0.5 A, where a reversed or shorted chip pins the reading. The outputs go to an ADS7830 on the Service
    controller sheet (SNS_U8 and so on). Pins 1 to 5 of the SOT-23-5 are OUT, GND, IN+, IN-, VS (KiCad's symbol)."""
    for i, (ref, chip, rail) in enumerate(SENSE):
        part("core", "R%d" % (930 + i), "Device:R", "50mR", "Resistor_SMD:R_1206_3216Metric", {"1": rail, "2": "%s_VCC_S" % ref}, bom="R 50mR")
        part("core", "C%d" % (930 + i), "Device:C", "100nF", C0603, {"1": "%s_VCC_S" % ref, "2": "GND"}, bom="C 100nF")
        part("core", "U%d" % (51 + i), "Amplifier_Current:INA180A3", "INA180A3", "Package_TO_SOT_SMD:SOT-23-5",
             {"1": "SNS_%s" % ref, "2": "GND", "3": rail, "4": "%s_VCC_S" % ref, "5": "+3V3_AON"}, bom="INA180A3IDBVR")
        part("core", "C%d" % (940 + i), "Device:C", "100nF", C0603, {"1": "+3V3_AON", "2": "GND"}, bom="C 100nF")

def mixer():
    """Composite video. On the 130XE the modulator can takes luma with sync on its pin 2 (Q3's emitter)
    and chroma on pin 3 and gives composite on pin 5, which goes to the monitor jack. This is our own
    circuit in its place, not Atari's: an inverting summer and an inverter (one dual video amplifier)
    add Q3's emitter and Q2's emitter and drive the jack through 75 ohms (R907). The gains are set so
    the jack sees the same share of each signal as the 130XE's own luma and chroma pins do:
      luma    R904/R902 = 1.2, halved by 75 into 75 ohms = 0.60 (the luma pin: 75/(47+75) = 0.61)
      chroma  R904/R903 = 0.67, halved = 0.33            (the chroma pin: 75/(150+75) = 0.33)
    Estimated, not measured: the 2.0 V reference (R900/R901), chosen from the luma levels worked out
    from the 130XE's resistor ladder (sync 0.7 V, black 1.4 V, white 2.7 V at Q3's emitter with a
    0.65 V base-emitter drop), which keeps both stages between 0.4 V and 3.6 V on the 5 V supply.
    Take R907 off to use a modulator on J9, whose pin 5 drives the same net."""
    def r(n, value, a, b): part("core", "R%d" % n, "Device:R", value, R0603, {"1": a, "2": b}, bom="R " + value)
    def c(n, value, a, b="GND"): part("core", "C%d" % n, "Device:C", value, C0805 if "u" in value else C0603, {"1": a, "2": b}, bom="C " + value)
    r(900, "3k", "+5C", "MIX_VREF"); r(901, "2k", "MIX_VREF", "GND"); c(900, "10uF", "MIX_VREF"); c(901, "100nF", "MIX_VREF")
    r(902, "1k", "Q3_E", "MIX_SUM")                         # luma with sync
    c(902, "100nF", "Q2_E", "MIX_C"); r(903, "1k8", "MIX_C", "MIX_SUM")   # chroma, AC coupled into the virtual ground
    r(904, "1k2", "MIX_SUM", "MIX_A")
    r(905, "1k", "MIX_A", "MIX_INV"); r(906, "1k", "MIX_INV", "MIX_B")
    r(907, "75R", "MIX_B", "A1_5")
    c(903, "100nF", "+5C")
    part("core", "U50", "Amplifier_Operational:LM358", "LMH6643", "Package_SO:MSOP-8_3x3mm_P0.65mm",
         {"1": "MIX_A", "2": "MIX_SUM", "3": "MIX_VREF", "4": "GND", "5": "MIX_VREF", "6": "MIX_INV", "7": "MIX_B", "8": "+5C"},
         bom="LMH6643MMX/NOPB")

# Module pins the service controller reaches: the module's JTAG chain, its power-on reset and DONE, and
# two bank 34 (3.3 V) FPGA pins for a console, since the table shows no processor UART brought out by name.
SOM_SERVICE = {"FPGA_TCK/F9": "ZQ_TCK", "FPGA_TMS/J6": "ZQ_TMS", "FPGA_TDI/G6": "ZQ_TDI", "FPGA_TDO/F6": "ZQ_TDO",
               "PS_POR_B/C7": "ZQ_POR_B", "FPGA_DONE/R11": "ZQ_DONE", "IO34_L10P/V15": "ZQ_CON_RX", "IO34_L10N/W15": "ZQ_CON_TX"}

# Outside connectors that get a discharge diode on each signal pin, and the nets left alone
GUARDED = ["J5", "J6", "J1", "J2"]
UNGUARDED = {"GND": "ground", "+5D": "a supply pin", "READY_+5V": "a supply pin", "MONITOR_AUDIO": "audio, swings both ways",
             "SIO_AUDIO": "audio, swings both ways"}

def protect():
    """Static-discharge diodes on the controller ports, SIO and the monitor jack. Each signal pin gets one
    half of a PESD15VS2UT (two diodes to ground in a SOT-23; pins 1 and 2 cathodes, 3 the common anode, as
    remembered). The stock listing gives 15 V stand-off, 100 nA leakage at that voltage and 85 pF. Nothing
    is put in series and nothing clamps to a supply rail, so a 0 to 5 V signal sees only the capacitance
    and the leakage: a short, an overload or a dead peripheral looks exactly as it did. The two audio
    pins are left bare, because a diode to ground would clip a signal that swings below it. The cartridge
    and ECI connectors are left bare too: they are the processor bus, and capacitance on it is not free."""
    lines = []
    for sheet, ref, sym, value, fp, pins, bom in PARTS:
        if ref in GUARDED:
            for pin in sorted(pins, key=lambda p: (len(p), p)):
                net = pins[pin]
                if net and net not in UNGUARDED and net not in lines: lines.append(net); NOTES["guard"].append((ref, pin, net))
    sym = box_symbol("PESD15VS2UT", [(1, "K1"), (2, "K2"), (3, "A")], ref="D")
    for i in range(0, len(lines), 2):
        pair = lines[i:i + 2] + [None]
        part("core", "D%d" % (920 + i // 2), sym, "PESD15VS2UT", SOT23, {"K1": pair[0], "K2": pair[1], "A": "GND"}, bom="PESD15VS2UT")

def venus():
    found = set()
    for ref, key in (("J29", "J29"), ("J30", "J30")):
        ent = SOM_PINS[key]
        if len(ent) != 120: sys.exit("%s: %d pins" % (key, len(ent)))
        names, pins = [], {}
        for i, e in enumerate(ent):
            sig = e.replace("/", "_")
            names.append((i + 1, sig))
            pins[str(i + 1)] = {"VCC5V": "+5V", "GND": "GND", "VCCIO_34": "VCCIO_34", "VCCIO_35": "VCCIO_35"}.get(e)
            m = re.match(r"IO35_L(\d+)([PN])/", e)
            if m and int(m.group(1)) in LINK_SOM: pins[str(i + 1)] = "%s_%s" % (LINK_SOM[int(m.group(1))], m.group(2))
            if e in SOM_SERVICE: pins[str(i + 1)] = SOM_SERVICE[e]; found.add(e)
        SOMP[ref] = (pins, ent)
        part("venus", ref, box_symbol("AC7Z020_" + key, names, ref="J", rows="pairs"), "AC7Z020 " + key,
             OWN + "Panasonic_AXK6A2337YG_2x60_P0.5mm", pins, bom="AXK6A2337YG")
    if found != set(SOM_SERVICE): sys.exit("module pins not found: %s" % sorted(set(SOM_SERVICE) - found))
    # banks 34 and 35 take their supply from this board through a link each: 3.3 V for bank 34, and 2.5 V
    # for bank 35, which carries the differential link to the board FPGA
    part("venus", "R600", "Device:R", "0R", R0603, {"1": "+3V3", "2": "VCCIO_34"}, bom="R 0R")
    part("venus", "R601", "Device:R", "0R", R0603, {"1": "+2V5", "2": "VCCIO_35"}, bom="R 0R")    # the link bank: LVDS_25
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
    # Reset: the 130XE's NE555 holds /RST low while its threshold pin (C200 to +5 V, R200 to ground) is
    # high, as at power-on. A high on RST_TRIG recharges that node through a diode, so the 555 itself
    # resets the machine and releases it on its own timing; low or released, the diode is off.
    part("bridge", "D700", "Device:D", "1N4148WS", SOD323, {"A": "RST_TRIG", "K": "RST_TRIG_K"}, bom="1N4148WS")
    part("bridge", "R%d" % _r[0], "Device:R", "1k", R0603, {"1": "RST_TRIG_K", "2": "U19_THR"}, bom="R 1k"); _r[0] += 1
    part("bridge", "R%d" % _r[0], "Device:R", "10k", R0603, {"1": "VRST_TRIG", "2": "GND"}, bom="R 10k"); _r[0] += 1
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

# ------------------------------------------------------------------------------------------
# Board FPGA: Artix-7 XC7A100T-2FGG676I (KiCad's own symbol, FPGA_Xilinx_Artix7:XC7A100T-FGG676)
# ------------------------------------------------------------------------------------------
# The link to the module: eight differential pairs, a clock and three data pairs each way, LVDS_25.
# Both ends are 2.5 V banks (the FPGA's bank 16, the module's bank 35) and both receive their clock
# on a clock-capable pair. Pair number on each side -> net.
LINK_SOM = {12: "ZL_A2Z_CLK", 16: "ZL_A2Z_D0", 17: "ZL_A2Z_D1", 19: "ZL_A2Z_D2",
            14: "ZL_Z2A_CLK", 20: "ZL_Z2A_D0", 21: "ZL_Z2A_D1", 22: "ZL_Z2A_D2"}
LINK_FPGA = {14: "ZL_A2Z_CLK", 1: "ZL_A2Z_D0", 2: "ZL_A2Z_D1", 3: "ZL_A2Z_D2",
             12: "ZL_Z2A_CLK", 4: "ZL_Z2A_D0", 5: "ZL_Z2A_D1", 6: "ZL_Z2A_D2"}
BANK_SUPPLY = {"0": "+3V3", "13": "+3V3", "14": "+3V3", "15": "+3V3", "16": "+2V5", "34": "+3V3", "35": "+3V3",
               "12": "+3V3", "33": "+3V3"}        # 12 and 33 have supply balls but no I/O on the 100T
BANK_USE = {"13": "bus bridge overflow, service controller (console, heartbeats); the rest free", "14": "configuration flash, 50 MHz clock; the rest free",
            "15": "bus bridge", "16": "link to the module (LVDS_25); the rest free", "34": "free", "35": "free"}
FPGA_SYM = "FPGA_Xilinx_Artix7:XC7A100T-FGG676"
if MAIN:
    # Banks 34 and 35 become 2.5 V banks beside bank 16: the seven slots' packet links and direct lines are
    # 63 LVDS-capable pairs, and LVDS_25 outputs need a 2.5 V bank. The link's clock to the module moves from pair 14 to pair 7 (an output needs no
    # clock-capable pin), which leaves bank 16 three clock-capable pairs for clocks coming in from cards.
    BANK_SUPPLY["35"] = "+2V5"; BANK_SUPPLY["34"] = "+2V5"
    LINK_FPGA = {7: "ZL_A2Z_CLK", 1: "ZL_A2Z_D0", 2: "ZL_A2Z_D1", 3: "ZL_A2Z_D2", 12: "ZL_Z2A_CLK", 4: "ZL_Z2A_D0", 5: "ZL_Z2A_D1", 6: "ZL_Z2A_D2"}
    BANK_USE = {"13": "bus bridge overflow, service controller; then single-ended lines", "14": "configuration flash, 50 MHz clock; then single-ended lines and HDMI out",
                "15": "bus bridge; then single-ended lines", "16": "link to the module; slot links and direct pairs (2.5 V)", "34": "slot links and direct pairs (2.5 V)", "35": "slot links and direct pairs (2.5 V)"}
FPS = {"fpga": {}, "cleo": {}, "f3": {}}      # each FPGA's pin tables, kept for assign_pins()
FP = FPS["fpga"]
SOMP = {}           # the module connectors' pin tables, kept for assign_som()
# Cleo, the second XC7A100T: every bank at 3.3 V but bank 16, which is 2.5 V for the link to the first FPGA,
# the display's LVDS pairs and the level-bank lines whose translators' FPGA side is on +2V5.
CLEO_SUPPLY = {"0": "+3V3", "13": "+3V3", "14": "+3V3", "15": "+3V3", "16": "+2V5", "34": "+3V3", "35": "+3V3", "12": "+3V3", "33": "+3V3"}
CLEO_USE = {"13": "outside world, 3.3 V", "14": "configuration flash, clocks; outside world, 3.3 V", "15": "outside world, 3.3 V",
            "16": "link to the first FPGA, display pairs, level-bank lines 0 to 14 (2.5 V)", "34": "outside world, 3.3 V", "35": "outside world, 3.3 V"}
# The third FPGA: banks 13 and 14 at 3.3 V (configuration, the modem, the prototype area, the compute modules'
# dedicated lines, four slot interrupts), banks 15, 16, 34 and 35 at 2.5 V (slots 4 to 7, the link to the first
# FPGA, the 10 MHz reference, the camera lanes' high-speed pairs).
F3_SUPPLY = {"0": "+3V3", "13": "+3V3", "14": "+3V3", "15": "+2V5", "16": "+2V5", "34": "+2V5", "35": "+2V5", "12": "+3V3", "33": "+3V3"}
F3_USE = {"13": "modem, prototype area, compute modules' dedicated lines (3.3 V)", "14": "configuration flash, 50 MHz clock; then as bank 13",
          "15": "slots 4 to 7: packet links and direct pairs (2.5 V)", "16": "10 MHz reference, link to the first FPGA; then slot pairs and camera lanes (2.5 V)",
          "34": "slot pairs (2.5 V)", "35": "slot pairs (2.5 V)"}
SUPPLY_OF = {"fpga": BANK_SUPPLY, "cleo": CLEO_SUPPLY, "f3": F3_SUPPLY}
USE_OF = {"fpga": BANK_USE, "cleo": CLEO_USE, "f3": F3_USE}
FPGA_NAME = {"fpga": "first FPGA (U60)", "cleo": "Cleo (U62)", "f3": "third FPGA (U67)"}
PX = {"fpga": "", "cleo": "CL_", "f3": "F3_"}
# The links between the FPGAs are LVDS again (the third FPGA took four slots off the first FPGA's 2.5 V banks):
# a clock pair and a data pair each way, and one transceiver lane for the bulk. First FPGA to Cleo: XL_ nets, in the
# first FPGA's bank 34 and Cleo's bank 16, with a lane. First FPGA to the third: XT_ nets, in the first FPGA's bank 35
# and the third's bank 16; the first FPGA has no lane left, so the third's lane goes to Cleo. Each clock that comes
# in is on a clock-capable pair. (pair number on the first FPGA, pair number on the other FPGA, net)
XLINK = {"cleo": ("34", [(1, 13, "XL_A2C_CK"), (2, 1, "XL_A2C_D"), (12, 2, "XL_C2A_CK"), (3, 3, "XL_C2A_D")]),
         "f3": ("35", [(1, 13, "XT_A2T_CK"), (2, 1, "XT_A2T_D"), (12, 2, "XT_T2A_CK"), (3, 3, "XT_T2A_D")])}

def bridge_nets():
    return ([vname(n) for n in READ] + ["VD%d" % i for i in range(8)] + ["VD_DIR", "VD_OEn"]
            + [vname(n) for n in DRIVEN] + ["VOUT_OEn"] + [vname(n) + "_PULL" for n in PULLED])

def fpga(key="fpga"):
    """One XC7A100T with its configuration flash, decoupling and supplies. key "fpga" is the first FPGA (bus
    bridge, module link, service lines); key "cleo" is the second, on its own sheet, with its own nets (CL_...)."""
    cleo = key == "cleo"
    first = key == "fpga"
    two = MAIN                                   # the main board has all three, in one JTAG chain
    px = PX[key]
    supply = SUPPLY_OF[key]
    U, UF, base = {"fpga": ("U60", "U61", 800), "cleo": ("U62", "U63", 13800), "f3": ("U67", "U68", 15800)}[key]
    sp = symbol_pins(symbol_def(FPGA_SYM))
    pins, io = {}, {}
    for unit, number, name, *_ in sp:
        m = re.fullmatch(r"IO_(?:L(\d+)([PN])_)?.*_(\d+)", name)
        if m: io.setdefault(m.group(3), []).append((int(m.group(1) or 0), m.group(2) or "", name, number)); pins[number] = None
        elif name.startswith("VCCO_"): pins[number] = supply[name[5:]]
        elif name in ("VCCINT", "VCCBRAM"): pins[number] = "+1V0"
        elif name == "VCCAUX": pins[number] = "+1V8"
        elif name in ("GND", "GNDADC_0", "VCCBATT_0", "VP_0", "VN_0", "VREFP_0", "VREFN_0"): pins[number] = "GND"
        elif name == "VCCADC_0": pins[number] = px + "VCCADC"
        elif name.startswith("MGTAVCC"): pins[number] = px + "MGTAVCC"
        elif name.startswith("MGTAVTT"): pins[number] = px + "MGTAVTT"
        elif name.startswith("MGTRREF"): pins[number] = px + name
        elif name.startswith("MGT") or name in ("DXP_0", "DXN_0"): pins[number] = None
        else:
            # JTAG: one chain on the main board: the header's TDI into the first FPGA, on into Cleo, on into the third, and back
            tdi = {"fpga": "JTAG_TDI", "cleo": "JTAG_MID", "f3": "JTAG_MID2"}[key]
            tdo = {"fpga": "JTAG_MID" if two else "JTAG_TDO", "cleo": "JTAG_MID2", "f3": "JTAG_TDO"}[key]
            pins[number] = {"CCLK_0": px + "CFG_CCLK", "CFGBVS_0": "+3V3", "DONE_0": px + "CFG_DONE", "INIT_B_0": px + "CFG_INIT_B",
                            "PROGRAM_B_0": px + "CFG_PROGRAM_B", "M0_0": px + "CFG_M0", "M1_0": "GND", "M2_0": "GND",
                            "TCK_0": "JTAG_TCK", "TDI_0": tdi, "TDO_0": tdo, "TMS_0": "JTAG_TMS"}[name]
    for b in io: io[b].sort()
    def take(bank, test):
        for e in io[bank]:
            if test(e[2]) and pins[e[3]] is None and e[3] not in taken: taken.add(e[3]); return e[3]
        sys.exit("%s bank %s: no pin left" % (key, bank))
    taken = set()
    used = {b: [] for b in io}
    def give(bank, test, net):
        n = take(bank, test); pins[n] = net; used[bank].append(net)
    # configuration: master SPI from a quad flash in bank 14 (M[2:0] = 001), pull-ups off while configuring
    for tag, net in (("_D00_MOSI_", "CFG_D0"), ("_D01_DIN_", "CFG_D1"), ("_D02_", "CFG_D2"), ("_D03_", "CFG_D3"),
                     ("_FCS_B_", "CFG_FCS_B"), ("_PUDC_B_", "CFG_PUDC_B")):
        give("14", lambda nm, t=tag: t in nm, px + net)
    give("14", lambda nm: "L12P_T1_MRCC" in nm, px + "CLK50")
    plain = lambda nm: "MRCC" not in nm and "SRCC" not in nm
    def give_pair(bank, n, base_net):
        for pn in "PN": give(bank, lambda nm, pn=pn: nm.startswith("IO_L%d%s_" % (n, pn)), "%s_%s" % (base_net, pn))
    if two:
        # the 10 MHz reference on a clock-capable pin of each FPGA: the first FPGA's from the CDCLVC1104 on the Cleo
        # sheet, Cleo's the Headers sheet's own line (IO_REF_10M, given by assign_pins), the third's an LVDS pair
        # from the slot fan-out's eighth output
        if first:
            give("14", lambda nm: "L13P_T2_MRCC" in nm, "REF10_A7")
            give("13", plain, "SYNC_SRC")                       # the sync pulse is made here and fanned out on the Cleo sheet
            for other in ("cleo", "f3"):
                bank, pairs = XLINK[other]
                for n_first, n_other, net in pairs: give_pair(bank, n_first, net)
        else:
            if key == "f3": give_pair("16", 12, "REF10_F3")
            for n_first, n_other, net in XLINK[key][1]: give_pair("16", n_other, net)
    if first:
        # the bus bridge: PHI2 and the color-clock oscillator on clock-capable pins of bank 15
        nets = bridge_nets()
        give("15", lambda nm: "L12P_T1_MRCC" in nm, "VPHI2"); nets.remove("VPHI2")
        give("15", lambda nm: "L13P_T2_MRCC" in nm, "CLK14")
        free15 = sum(1 for e in io["15"] if plain(e[2]))
        for i, net in enumerate(nets): give("15" if i < free15 else "13", plain, net)
        for net in ("A7_CON_TX", "A7_CON_RX", "A7_HB", "SVC_HB"): give("13", plain, net)      # the service controller
        # the link to the module
        for n, base_net in sorted(LINK_FPGA.items()):
            for pn in "PN":
                give("16", lambda nm, n=n, pn=pn: nm.startswith("IO_L%d%s_" % (n, pn)), "%s_%s" % (base_net, pn))
    if MAIN:
        # the board's 100 MHz lane reference (lane_refclock, on the Cleo sheet) on one reference input of every
        # quad that has a lane in use: input 1 on the first FPGA, whose input 0 has the compute socket's own clock
        ballof = {name: number for unit, number, name, *_ in sp}
        for quad, idx in LANE_REF[key]:
            for q in "PN": pins[ballof["MGTREFCLK%d%s_%s" % (idx, q, quad)]] = "%sMGTRC%s_%s" % (px, quad, q)
    part(key, U, FPGA_SYM, "XC7A100T-2FGG676I", "Package_BGA:Xilinx_FGG676", pins, bom="XC7A100T-2FGG676I")
    # the clocks that come in on pins fixed above, for check_pins()
    CLOCK_IN[key].add(px + "CLK50")
    if first: CLOCK_IN[key].update(["VPHI2", "CLK14"])
    if two:
        if first: CLOCK_IN[key].add("REF10_A7")
        if key == "f3": CLOCK_IN[key].update(["REF10_F3_P", "REF10_F3_N"])
        for other in (("cleo", "f3") if first else (key,)):
            for n_first, n_other, net in XLINK[other][1]:
                if net.endswith("_CK") and ("2A_CK" in net) == first: CLOCK_IN[key].update([net + "_P", net + "_N"])
    if first:
        NOTES["budget"] = [(b, len(io[b]), len(used[b]), supply[b], BANK_USE[b]) for b in sorted(io, key=int)]
        NOTES["gtp"] = sum(1 for u, nb, nm, *_ in sp if nm.startswith("MGTPTXP"))
    FPS[key].update(io=io, pins=pins, sp=sp, fixed={n for n, v in pins.items() if v is not None})

    n = {"R": base, "C": base}
    def r(value, a, b): part(key, "R%d" % n["R"], "Device:R", value, R0603, {"1": a, "2": b}, bom="R " + value); n["R"] += 1
    def c(value, a, count=1, fp=None):
        for _ in range(count):
            part(key, "C%d" % n["C"], "Device:C_Polarized" if fp == CELEC else "Device:C", value,
                 fp or (C0805 if "u" in value and not value.startswith("0.") else C0603),
                 {"1": a, "2": "GND"}, bom=("CP " if fp == CELEC else "C ") + value); n["C"] += 1
    # Decoupling, per supply: one bulk, mid and high-frequency capacitors. The counts follow the scheme of
    # AMD's UG483 (7 Series PCB design guide) as remembered, not re-read: to be checked against its table
    # for the XC7A100T before the board is laid out.
    c("330uF", "+1V0", 1, CELEC); c("4.7uF", "+1V0", 4); c("0.47uF", "+1V0", 8)
    c("47uF", "+1V8", 1, C0805); c("4.7uF", "+1V8", 2); c("0.47uF", "+1V8", 4)
    for bank in ("13", "14", "15", "16", "34", "35"):
        c("47uF", supply[bank], 1, C0805); c("4.7uF", supply[bank], 2); c("0.47uF", supply[bank], 4)
    c("4.7uF", "+3V3"); c("0.47uF", "+3V3")                                    # bank 0
    # XADC supply through a bead; its inputs and reference pins are grounded (the converter is not used)
    part(key, "L%d" % base, "Device:FerriteBead", "BLM18PG121", "Inductor_SMD:L_0603_1608Metric", {"1": "+1V8", "2": px + "VCCADC"}, bom="BLM18PG121SN1D")
    c("0.47uF", px + "VCCADC"); c("100nF", px + "VCCADC")
    # Transceiver supplies: 1.0 V and 1.2 V through a bead each, and each quad's 100 ohm calibration
    # resistor to MGTAVTT. All eight transceivers are powered.
    part(key, "L%d" % (base + 1), "Device:FerriteBead", "BLM18PG121", "Inductor_SMD:L_0603_1608Metric", {"1": "+1V0_MGT" if MAIN else "+1V0", "2": px + "MGTAVCC"}, bom="BLM18PG121SN1D")
    part(key, "L%d" % (base + 2), "Device:FerriteBead", "BLM18PG121", "Inductor_SMD:L_0603_1608Metric", {"1": "+1V2", "2": px + "MGTAVTT"}, bom="BLM18PG121SN1D")
    c("4.7uF", px + "MGTAVCC", 2); c("100nF", px + "MGTAVCC", 4); c("4.7uF", px + "MGTAVTT", 2); c("100nF", px + "MGTAVTT", 4)
    r("100R", px + "MGTRREF_213", px + "MGTAVTT"); r("100R", px + "MGTRREF_216", px + "MGTAVTT")
    # configuration
    r("1k", px + "CFG_M0", "+3V3"); r("1k", px + "CFG_PUDC_B", "GND")
    r("4k7", px + "CFG_PROGRAM_B", "+3V3"); r("4k7", px + "CFG_INIT_B", "+3V3"); r("330R", px + "CFG_DONE", "+3V3")
    r("1k", px + "CFG_DONE", px + "CFG_LED"); part(key, "D%d" % base, "Device:LED", "DONE", "LED_SMD:LED_0603_1608Metric", {"A": px + "CFG_LED", "K": "GND"}, bom="LED 0603")
    part(key, "SW%d" % base, "Switch:SW_Push", "PROGRAM", "Button_Switch_SMD:SW_SPST_TL3342", {"1": px + "CFG_PROGRAM_B", "2": "GND"}, bom="TS-1187A-B-A-B")
    part(key, UF, "Memory_Flash:W25Q128JVS", "W25Q128JVSIQ", "Package_SO:SOIC-8_5.3x5.3mm_P1.27mm",
         {"~{CS}": px + "CFG_FCS_B", "DO/IO_{1}": px + "CFG_D1", "~{WP}/IO_{2}": px + "CFG_D2", "GND": "GND", "DI/IO_{0}": px + "CFG_D0",
          "CLK": px + "CFG_CCLK", "~{HOLD}/~{RESET}/IO_{3}": px + "CFG_D3", "VCC": "+3V3"}, bom="W25Q128JVSIQ")
    r("4k7", px + "CFG_FCS_B", "+3V3"); r("4k7", px + "CFG_D2", "+3V3"); r("4k7", px + "CFG_D3", "+3V3"); c("100nF", "+3V3")
    # No write-protect jumper: the IQ part's four-line bit is fixed at 1 (Winbond W25Q128JV data sheet,
    # section on the QE bit), which makes this pin IO2 and never a write-protect input.
    if first:
        # JTAG: the 2 x 7, 2 mm header AMD's cables use (odd pins ground, 2 reference, 4 TMS, 6 TCK, 8 TDO, 10 TDI)
        jt = {str(i): "GND" for i in range(1, 15, 2)}
        jt.update({"2": "+3V3", "4": "JTAG_TMS", "6": "JTAG_TCK", "8": "JTAG_TDO", "10": "JTAG_TDI", "12": None, "14": None})
        part(key, "J60", "Connector_Generic:Conn_02x07_Odd_Even", "JTAG", "Connector_PinHeader_2.00mm:PinHeader_2x07_P2.00mm_Vertical", jt, bom="header 2x7 2mm")
    # oscillators: 50 MHz for the logic, and on the first FPGA the 130XE's 14.31818 MHz master, a quarter of
    # which is the NTSC color clock the dropped oscillator fed to GTIA (COLOR_OSC)
    for ref, value, net in {"cleo": (("Y62", "50MHz", "CL_CLK50"),), "f3": (("Y63", "50MHz", "F3_CLK50"),),
                            "fpga": (("Y60", "50MHz", "CLK50"), ("Y61", "14.31818MHz", "CLK14"))}[key]:
        part(key, ref, "Oscillator:ASE-xxxMHz", value, "Oscillator:Oscillator_SMD_Abracon_ASE-4Pin_3.2x2.5mm",
             {"EN": "+3V3", "GND": "GND", "OUT": net, "Vdd": "+3V3"}, bom="oscillator " + value)
        c("100nF", "+3V3")
    if cleo: refclock(r, c)
    if cleo and MAIN: lane_refclock(r, c)

CDCLVD1208 = [(1, "GND"), (2, "OUTP7"), (3, "OUTN7"), (4, "IN_SEL"), (5, "INP1"), (6, "INN1"), (7, "VAC_REF1"), (8, "VCC"),
              (9, "INP0"), (10, "INN0"), (11, "VAC_REF0"), (12, "OUTP0"), (13, "OUTN0"), (14, "GND"), (15, "VCC"), (16, "OUTP1"),
              (17, "OUTN1"), (18, "OUTP2"), (19, "OUTN2"), (20, "OUTP3"), (21, "OUTN3"), (22, "OUTP4"), (23, "OUTN4"), (24, "OUTP5"),
              (25, "OUTN5"), (26, "OUTP6"), (27, "OUTN6"), (28, "VCC"), (29, "PAD")]
def refclock(r, c):
    """The time base's distribution, on the Cleo sheet. The 10 MHz oscillator is the Headers sheet's X7001 (its
    output IO_REF_OUT also goes to Cleo's clock pin there). A CDCLVC1104 (pins as on the Serial sheet, from TI's
    pin table) copies it to the first FPGA, the module and a test header; a CDCLVD1208 (TI SCAS901, pin table
    read: 2.5 V supply, LVCMOS or differential in, eight LVDS pairs out, IN_SEL low = input 0) sends it to the
    seven slots, and a second one sends the sync pulse, which the module makes."""
    K = "cleo"
    part(K, "U64", box_symbol("CDCLVC1104", [(1, "CLKIN"), (2, "1G"), (3, "Y0"), (4, "GND"), (5, "Y2"), (6, "VDD"), (7, "Y3"), (8, "Y1")]),
         "CDCLVC1104", "Package_SO:TSSOP-8_4.4x3mm_P0.65mm",
         {"CLKIN": "IO_REF_OUT", "1G": "+3V3", "Y0": "REF10_Y0", "Y1": "REF10_Y1", "Y2": "REF10_Y2", "Y3": "REF10_Y3", "GND": "GND", "VDD": "+3V3"},
         bom="CDCLVC1104PWR")
    c("100nF", "+3V3", 2)
    r("33R", "REF10_Y0", "REF10_A7"); r("33R", "REF10_Y1", "REF10_ZQ"); r("33R", "REF10_Y3", "REF10_TP")
    part(K, "J62", "Connector_Generic:Conn_01x02", "10 MHz test", "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical",
         {"1": "REF10_TP", "2": "GND"}, bom="header 1x2")
    sym = box_symbol("CDCLVD1208", CDCLVD1208)
    for ref, src, sig in (("U65", "REF10_Y2", "REF10"), ("U66", "SYNC_SRC", "SYNC")):
        t = sig + "_"
        pins = {"GND": "GND", "PAD": "GND", "VCC": "+2V5", "IN_SEL": "GND", "INP0": t + "IN", "INN0": t + "VREF", "VAC_REF0": t + "VREF",
                "INP1": t + "U1P", "INN1": t + "U1N", "VAC_REF1": None, "OUTP7": None, "OUTN7": None}
        for i in range(6): pins["OUTP%d" % i], pins["OUTN%d" % i] = "SL%d_%s_P" % (i + 1, sig), "SL%d_%s_N" % (i + 1, sig)
        pins["OUTP6"], pins["OUTN6"] = None, None                               # position 7 is the PC card slot
        if sig == "REF10": pins["OUTP7"], pins["OUTN7"] = "REF10_F3_P", "REF10_F3_N"       # the third FPGA's reference
        part(K, ref, sym, "CDCLVD1208", "Package_DFN_QFN:VQFN-28-1EP_5x5mm_P0.5mm_EP3.25x3.25mm", pins, bom="CDCLVD1208RHDR")
        # a 3.3 V line into a 2.5 V input: 82 ohm then 270 ohm to ground gives 2.53 V; the unused negative input
        # sits on the chip's own bias (VAC_REF) with 100 nF, as the data sheet asks for a single-ended clock
        r("82R", src, t + "IN"); r("270R", t + "IN", "GND"); c("100nF", t + "VREF")
        r("1k", t + "U1P", "GND"); r("1k", t + "U1N", "GND")                  # the unused input, as the data sheet recommends
        c("100nF", "+2V5", 3); c("10uF", "+2V5")
    r("100k", "SYNC_SRC", "GND")

# The lane reference clock: which reference input of which quad takes it on each FPGA (quad, input number).
LANE_REF = {"fpga": [("213", 1), ("216", 1)], "cleo": [("213", 0)], "f3": [("213", 0)]}
# (generator output, buffer, [four buffer outputs]); a buffer output is a net base, or (FPGA key, quad), or None
LANE_REF_TREE = [(0, "U171", ["SL1_REFCLK", "SL2_REFCLK", "SL3_REFCLK", ("fpga", "213")]),
                 (1, "U172", ["SL4_REFCLK", "SL5_REFCLK", "SL6_REFCLK", ("f3", "213")]),
                 (2, "U173", [("fpga", "216"), ("cleo", "213"), None, None])]
LANE_REF_AMPS = 0.13 + 3 * 0.14         # the generator's and three buffers' maximum supply currents (data sheets), on +3V3
def lane_refclock(r, c):
    """The 100 MHz reference of the transceiver lanes, on the Cleo sheet. U170, a PI6C557-05B (Diodes DS43156 rev
    1-2, read 2026-12-11), makes four 100 MHz HCSL pairs from a 25 MHz crystal: S2 low, S1 and S0 high is 100 MHz
    with no spread (table 2); PD low is power-down, OE high enables, both have pull-ups inside and are pulled up
    here too; 475 ohm on IREF for 50 ohm lines; each output line has 33 ohm in series and 49.9 ohm to ground
    (its PCI Express layout table); pins 20/19, 18/17, 14/13 and 12/11 are CLK0 to CLK3, true then complement.
    The data sheet names an 18 pF crystal and draws the pulling capacitors inside the chip, so none are fitted.
    Three outputs each feed an LMK00334 (TI SNAS635F, read: 32-pin WQFN pin table 4-1; CLKin_SEL1 and 0 low
    select CLKin0, CLKout_EN low is HCSL on, REFout_EN low is the CMOS output off; 50 ohm to ground at each
    output, section 8.2.2.2; unused outputs and the unused input left open, as its tables allow), four HCSL
    pairs each. The fourth generator output goes straight to the M.2 drive socket. Slots and the drive get HCSL
    direct, as a PCI Express connector does. Each FPGA reference input is AC-coupled with 100 nF (AMD UG482 as
    remembered, NOT re-read). The compute sockets' ports keep the clocks their modules supply."""
    K = "cleo"
    cap = [17000]
    def series_c(a, b):
        part(K, "C%d" % cap[0], "Device:C", "100nF", C0603, {"1": a, "2": b}, bom="C 100nF"); cap[0] += 1
    part(K, "U170", box_symbol("PI6C557-05B", [(1, "VDDXD"), (2, "S0"), (3, "S1"), (4, "S2"), (5, "X1"), (6, "X2"), (7, "PD"), (8, "OE"), (9, "GNDXD"), (10, "IREF"),
                                              (11, "CLK3N"), (12, "CLK3P"), (13, "CLK2N"), (14, "CLK2P"), (15, "VDDODA"), (16, "GNDODA"),
                                              (17, "CLK1N"), (18, "CLK1P"), (19, "CLK0N"), (20, "CLK0P")]),
         "PI6C557-05B", "Package_SO:TSSOP-20_4.4x6.5mm_P0.65mm",
         {"VDDXD": "+3V3", "S0": "RC_S0", "S1": "RC_S1", "S2": "GND", "X1": "RC_X1", "X2": "RC_X2", "PD": "RC_PD", "OE": "RC_OE", "GNDXD": "GND",
          "IREF": "RC_IREF", "VDDODA": "RC_VDDA", "GNDODA": "GND",
          **{"CLK%d%s" % (i, q): "RCG%d_%s" % (i, q) for i in range(4) for q in "PN"}}, bom="PI6C557-05BLE")
    part(K, "Y170", "Device:Crystal_GND24", "25MHz 18pF", "Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm", {"1": "RC_X1", "3": "RC_X2", "G": "GND"}, bom="7V25000025")
    part(K, "L170", "Device:FerriteBead", "BLM18PG121", "Inductor_SMD:L_0603_1608Metric", {"1": "+3V3", "2": "RC_VDDA"}, bom="BLM18PG121SN1D")
    c("10uF", "RC_VDDA"); c("100nF", "RC_VDDA"); c("100nF", "+3V3")
    for net in ("RC_S0", "RC_S1", "RC_PD", "RC_OE"): r("10k", net, "+3V3")
    r("475R", "RC_IREF", "GND")
    lmk = box_symbol("LMK00334", [(1, "GND"), (2, "VCCOA"), (3, "CLKoutA0"), (4, "CLKoutA0*"), (5, "VCCOA"), (6, "CLKoutA1"), (7, "CLKoutA1*"), (8, "GND"),
                                  (9, "CLKout_EN"), (10, "VCC"), (11, "OSCin"), (12, "OSCout"), (13, "CLKin_SEL0"), (14, "CLKin0"), (15, "CLKin0*"),
                                  (16, "CLKin_SEL1"), (17, "GND"), (18, "CLKoutB1*"), (19, "CLKoutB1"), (20, "VCCOB"), (21, "CLKoutB0*"), (22, "CLKoutB0"),
                                  (23, "VCCOB"), (24, "GND"), (25, "NC"), (26, "CLKin1*"), (27, "CLKin1"), (28, "VCC"), (29, "REFout"), (30, "VCCOC"),
                                  (31, "REFout_EN"), (32, "VCC"), (33, "DAP")])
    def terminate(g):
        for q in "PN": r("33R", "RCG%d_%s" % (g, q), "RC%d_%s" % (g, q) if g < 3 else "CARD_M2M_REFCLK_%s" % q)
        for q in "PN": r("49R9", "RC%d_%s" % (g, q) if g < 3 else "CARD_M2M_REFCLK_%s" % q, "GND")
    for g, ref, outs in LANE_REF_TREE:
        terminate(g)
        pins = {"GND": "GND", "DAP": "GND", "VCC": "+3V3", "VCCOA": "+3V3", "VCCOB": "+3V3", "VCCOC": "+3V3", "CLKout_EN": "GND", "CLKin_SEL0": "GND",
                "CLKin_SEL1": "GND", "REFout_EN": "GND", "REFout": None, "OSCin": None, "OSCout": None, "NC": None, "CLKin1": None, "CLKin1*": None,
                "CLKin0": "RC%d_P" % g, "CLKin0*": "RC%d_N" % g}
        for name, out in zip(("CLKoutA0", "CLKoutA1", "CLKoutB0", "CLKoutB1"), outs):
            for q, star in (("P", ""), ("N", "*")):
                if out is None: pins[name + star] = None; continue
                if isinstance(out, tuple):
                    net = "%sRCB%s_%s" % (PX[out[0]], out[1], q)
                    series_c(net, "%sMGTRC%s_%s" % (PX[out[0]], out[1], q))
                else: net = "%s_%s" % (out, q)
                pins[name + star] = net; r("49R9", net, "GND")
        part(K, ref, lmk, "LMK00334", "Package_DFN_QFN:WQFN-32-1EP_5x5mm_P0.5mm_EP3.1x3.1mm", pins, bom="LMK00334RTVR")
        c("100nF", "+3V3", 6)
    terminate(3)

# ------------------------------------------------------------------------------------------
# Power
# ------------------------------------------------------------------------------------------
# Rails: (net, volts, converter, upper feedback resistor with 100k below it, shunt, what enables it)
# The upper resistor is the data sheet's RH = (out - 0.6 V) x RL / 0.6 V with RL = 100k, to the nearest 1 % value:
# 66k5 gives 0.999 V, 200k 1.800 V, 453k 3.318 V, 316k 2.496 V, 100k 1.200 V.
LOW_RAILS = [("+1V0", "1.0", "U75", "66k5", "20mR", "EN_1V0"), ("+1V8", "1.8", "U76", "200k", "20mR", "EN_1V8"),
             ("+3V3", "3.3", "U77", "453k", "20mR", "EN_3V3"), ("+2V5", "2.5", "U78", "316k", "20mR", "EN_2V5"),
             ("+1V2", "1.2", "U79", "100k", None, "EN_1V2")]
# The main board has three FPGAs, so its heavier rails use a 6 A converter fed from +12V: TPS56628 (TI SLVSC94A,
# read 2026-12-11: HSOP-8 pins 1 EN, 2 VFB, 3 VREG5, 4 PG, 5 GND, 6 SW, 7 VBST, 8 VIN and the pad; 4.5 to 18 V in;
# 0.765 V reference (757 to 773 mV); EN high above 1.6 V, low under 0.6 V, 200k to 800k to ground inside, 18 V
# allowed; current limit 6.6 A at least; 650 kHz; table 1: R2 22.1k with R1 6.81k for 1.0 V, 49.9k for 2.5 V,
# 73.2k for 3.3 V; 1.5 uH (1.0 V) or 2.2 uH (2.5 and 3.3 V); 22 to 68 uF out; over 10 uF in; 1 uF on VREG5;
# 0.1 uF VBST to SW; PG open drain, 25k to 150k to VREG5). (converter: upper resistor, inductor, its stock key)
BIG_RAILS = {"U75": ("6k81", "1.5uH", "SMMS0650-1R5M"), "U77": ("73k2", "2.2uH", "HMS0603-2R2"), "U78": ("49k9", "2.2uH", "HMS0603-2R2")} if MAIN else {}
if MAIN:
    # the transceivers' 1.0 V is its own converter (MGTAVCC of all three FPGAs, through a bead each); +1V2 has only
    # their termination supply (MGTAVTT) and 10 mA of the display's pull-ups. Both start with EN_1V2.
    LOW_RAILS = [(n, v, u, up, "2mR" if u in BIG_RAILS else sh, en) for n, v, u, up, sh, en in LOW_RAILS] + [("+1V0_MGT", "1.0", "U87", "66k5", None, "EN_1V2")]
# What the FPGAs and the other first sheets draw, PER FPGA, in amps. ASSUMED: AMD's DS181 could not be fetched and
# the power estimator was not run. Core and block RAM 1.5 A (a full, fast design; the quiescent figure is a few
# tenths), auxiliary 0.25 A, 0.1 A for each 3.3 V bank (50 pins at 2 mA average), 0.2 A for each 2.5 V bank (LVDS
# drivers), 0.25 A each for the transceivers' 1.0 V and 1.2 V with up to four lanes running.
FPGA_EST = {"core": 1.5, "aux": 0.25, "bank33": 0.1, "bank25": 0.2, "mgtavcc": 0.25, "mgtavtt": 0.25}
OWN_OTHER = {"+3V3": 0.1 + 0.13 + 3 * 0.14, "+2V5": 0.2}      # flashes and oscillators (assumed); the lane clock tree (data sheets); two CDCLVD1208 (assumed)
def own_loads():
    """The first sheets' own load on each low rail: the three FPGAs (FPGA_EST) and what stands beside them."""
    own = {"+1V0": 0.0, "+1V8": 0.0, "+3V3": OWN_OTHER["+3V3"], "+2V5": OWN_OTHER["+2V5"], "+1V0_MGT": 0.0, "+1V2": 0.0}
    for fk in ("fpga", "cleo", "f3"):
        own["+1V0"] += FPGA_EST["core"]; own["+1V8"] += FPGA_EST["aux"]; own["+1V0_MGT"] += FPGA_EST["mgtavcc"]; own["+1V2"] += FPGA_EST["mgtavtt"]
        for b in ("13", "14", "15", "16", "34", "35"):
            own[SUPPLY_OF[fk][b]] += FPGA_EST["bank33"] if SUPPLY_OF[fk][b] == "+3V3" else FPGA_EST["bank25"]
    return own

# What the service controller can hold off: (hold net, the enable node its transistor pulls low, what stops)
HOLDS = [("HOLD_VIN", "EF_UV", "the fuse: everything after VIN"), ("HOLD_5V", "BUCK_EN", "+5V and all below it"),
         ("HOLD_1V0", "EN_1V0", "+1V0"), ("HOLD_1V8", "EN_1V8", "+1V8"), ("HOLD_3V3", "EN_3V3", "+3V3"),
         ("HOLD_2V5", "EN_2V5", "+2V5"), ("HOLD_1V2", "EN_1V2", "+1V2")]
RAILS_NOTE = [
    ("VIN", "6.4 to 27 V", "XT60, the barrel jack or USB-C (15 V requested), through an ideal diode each, then the fuse", "4.5 A limit (R(ILIM) 4.02k, data sheet table)", "limit from the data sheet; the load is not added up"),
    ("+5V", "5.0 V", "TPS54560, the data sheet's 5 V 5 A example at 400 kHz", "5 A converter rating", "values from the data sheet example; load is a guess: the five NMOS chips about 0.6 A, the module up to 1.5 A (its maker's figure for another module), the low rails about 1.5 A"),
    ("+1V0", "1.0 V", "SY8089A1 from +5V", "2 A converter rating", "FPGA core and block RAM; AMD's power estimator has not been run, so the load is a guess"),
    ("+1V8", "1.8 V", "SY8089A1 from +5V, after +1V0", "2 A rating", "FPGA auxiliary and XADC; a guess of under 0.3 A"),
    ("+3V3", "3.3 V", "SY8089A1 from +5V, after +1V8", "2 A rating", "FPGA banks, flash, oscillators, bus bridge, module bank 34; a guess of under 1 A in this stage"),
    ("+2V5", "2.5 V", "SY8089A1 from +5V, after +1V8", "2 A rating", "the link banks at both ends; a guess of under 0.2 A"),
    ("+1V2", "1.2 V", "SY8089A1 from +5V, after +1V8", "2 A rating", "transceiver termination supply; unused in this stage"),
]

POWER_SOURCES = [
    ("U70 HUSB238A", "11k on SNK_VSET = 15 V; 21k on SNK_ISET = 3 A; ADDR open = resistor mode; 900k (910k fitted) from DEBUG_N and EN_HVDCP to ground; 1 uF at VDD", "Hynetek HUSB238A data sheet rev 1.2, pin table, tables 8 and 9"),
    ("U71, U72, U83 LM74700-Q1", "100 nF charge pump capacitor from VCAP to ANODE; ANODE 65 V and CATHODE to ANODE 75 V absolute", "TI LM74700-Q1 data sheet, table 6.1"),
    ("Q50, Q51, Q61 AON7264E", "60 V, 9.5 mR at 10 V gate, gate +-20 V; DFN 3x3 pins: source 1-3, gate 4, drain 5-8 and the pad", "Alpha and Omega AON7264E data sheet"),
    ("U81 INA3221", "inputs 26 V absolute, so it no longer measures VIN; an unused channel has IN- tied to a used rail and IN+ open", "TI INA3221 data sheet, table 6.1 and section 7.3.2.3"),
    ("U73 TPS16630 (HTSSOP-20)", "pins: IN 1-3, P_IN 6, UVLO 7, OVP 8, GND 9, dVdT 10, ILIM 11, MODE 12, SHDN 13, IMON 14, FLT 15, PGOOD 16, OUT 18-20; 4.5 to 60 V, 67 V absolute; UVLO and OVP switch at 1.20 V rising (1.176 to 1.224 V), 1.122 V falling: on at 6.36 V, off above 27.1 V (26.5 V at the low end of the threshold), back on under 25.3 V; I(OL) = 18 / R(ILIM) in kilohms: 4.02k = 4.5 A; t(dVdT) = 20.8e3 x VIN x C: 82 nF = 0.59 V/ms; MODE open = latch off, reset by UVLO; PGOOD open drain, 60 V; IMON 27.9 uA/A", "TI TPS1663 data sheet SLVSET9G: pin table 5-1, tables 6.1, 6.3 and 6.5, equations 2 and 6, table 8-1, section 8.3.8"),
    ("U74 TPS54560B", "every value around it", "TI TPS54560B data sheet, the 5 V 5 A 400 kHz example (read for stage 2)"),
    ("U75-U79 SY8089A1", "pins 1 EN, 2 GND, 3 LX, 4 IN, 5 FB; 0.6 V reference; RL 100k and RH from the formula; 1.0 uH; 10 uF in; 2 x 22 uF out; 22 pF feed-forward", "Silergy AN_SY8089A1 rev 0.0, pin table, selection table, application section"),
    ("U86 SN74LV1T34", "pins 1 NC, 2 A, 3 GND, 4 Y, 5 VCC; VIH 1.39 V (3 V to 3.3 V), 1.48 V (3.6 V); VIL 0.65 V; input to 5.5 V; edges 20 ns/V or faster, hence the 10k and 330k feedback. PWR_OK reads high at or under 1.43 V and low at or above 0.56 V, against the PC supply's 2.4 V and 0.4 V (those two figures as the owner gave them)", "TI SN74LV1T34 data sheet, pin table 5-1, tables 6.3 and 6.5"),
    ("U75, U77, U78 TPS56628", "pins 1 EN, 2 VFB, 3 VREG5, 4 PG, 5 GND, 6 SW, 7 VBST, 8 VIN; 4.5 to 18 V in; 0.765 V reference; EN high above 1.6 V with 200k to 800k to ground inside; limit 6.6 A at least; R2 22.1k, R1 6.81k / 49.9k / 73.2k and 1.5 uH / 2.2 uH / 2.2 uH for 1.0 / 2.5 / 3.3 V; 22 to 68 uF out; over 10 uF in; 1 uF on VREG5; 0.1 uF VBST to SW", "TI TPS56628 data sheet SLVSC94A: pin table, electrical table, table 1, figure 17"),
    ("U80 TPS3839L30", "2.63 V falling threshold (2.564 to 2.669 V), 26 mV hysteresis, push-pull output", "TI TPS3839 data sheet"),
    ("D51, D53 SMBJ28A, D52 SMBJ20A", "28 V and 20 V stand-off; 45.4 V and 32.4 V clamp at full pulse current", "the JLCPCB stock listing, not a data sheet"),
]

ATX24 = ["+3V3", "+3V3", "COM", "+5V", "COM", "+5V", "COM", "PWR_OK", "+5VSB", "+12V", "+12V", "+3V3",
         "+3V3", "-12V", "COM", "PS_ON#", "COM", "COM", "COM", "NC", "+5V", "+5V", "+5V", "COM"]
EPS8 = ["COM", "COM", "COM", "COM", "+12V", "+12V", "+12V", "+12V"]
# Fuses on the PC supply's rails, from the per-rail sums in the budget and the connector contacts (6 A each, assumed):
# +12V has two 24-pin contacts (12 A) and now carries fans, headers and analog only; +5V five contacts (30 A);
# +3.3 V four (24 A); the slot and compute 12 V rail two 8-pin connectors, four contacts each, a 20 A fuse each.
FUSE_MAIN = {"+12V": 10, "+5V": 25, "+3V3_PC": 20, "+12V_SL": 20}
ATX_AMPS = 6.0      # per contact, assumed: the stocked header's listing says 9 A, PC supply cables are usually held to 6 A

def power_atx(r, c, C1206, R2512):
    """The PC supply. Both connector pinouts are FROM MEMORY of the ATX12V and EPS12V specifications (24-pin
    main connector: 1, 2, 12, 13 +3.3 V; 4, 6, 21, 22, 23 +5 V; 10, 11 +12 V; 14 -12 V; 9 standby 5 V; 8
    PWR_OK; 16 PS_ON#; 20 unused; the rest common. 8-pin: 1 to 4 common, 5 to 8 +12 V); not re-read.
    Every rail goes through a fuse and a 2 milliohm shunt read by an INA3221 (40 uV a step is 20 mA; the
    163.8 mV range is far above the fuse). The supply is asked to start by a transistor on PS_ON# whose gate
    is pulled up from the standby rail: with no service controller, a blank one or one in reset the board
    starts as soon as the supply's switch is on. The controller's HOLD_VIN line pulls that gate low and
    stops the supply; the case's power switch is only an input to the controller."""
    net = {"+3V3": "ATX_3V3", "+5V": "ATX_5V", "+12V": "ATX_12V", "-12V": "ATX_N12", "+5VSB": "ATX_5VSB", "PWR_OK": "ATX_PWR_OK",
           "PS_ON#": "ATX_PS_ONn", "COM": "GND", "NC": None}
    part("power", "J50", box_symbol("ATX_24", [(i + 1, "%d %s" % (i + 1, nm)) for i, nm in enumerate(ATX24)], ref="J"), "ATX 24-pin",
         OWN + "Molex_MiniFit-Jr_5566-24A_2x12_P4.20mm_Vertical", {str(i + 1): net[nm] for i, nm in enumerate(ATX24)}, bom="39281243")
    part("power", "J53", box_symbol("EPS_8", [(i + 1, "%d %s" % (i + 1, nm)) for i, nm in enumerate(EPS8)], ref="J"), "12 V 8-pin",
         OWN + "Molex_MiniFit-Jr_5566-08A_2x04_P4.20mm_Vertical", {str(i + 1): {"COM": "GND", "+12V": "EPS_12V"}[nm] for i, nm in enumerate(EPS8)},
         bom="39281083")
    # a second 8-pin connector onto the same slot and compute 12 V rail, with its own fuse: seven slots at their
    # limits and two compute modules ask about 42 A, and one connector's four contacts are held to 24 A
    part("power", "J54", box_symbol("EPS_8", [(i + 1, "%d %s" % (i + 1, nm)) for i, nm in enumerate(EPS8)], ref="J"), "12 V 8-pin (second)",
         OWN + "Molex_MiniFit-Jr_5566-08A_2x04_P4.20mm_Vertical", {str(i + 1): {"COM": "GND", "+12V": "EPS2_12V"}[nm] for i, nm in enumerate(EPS8)},
         bom="39281083")
    part("power", "F56", "Device:Fuse", "20A", "Fuse:Fuse_2410_6125Metric", {"1": "EPS2_12V", "2": "ATX_12VC_F"}, bom="fuse 20A 2410")
    # standby 5 V to the always-on converter, through a 1.1 A resettable fuse
    part("power", "F50", "Device:Polyfuse", "1.1A", "Fuse:Fuse_1812_4532Metric", {"1": "ATX_5VSB", "2": "VIN_OR"}, bom="SMD1812P110TF/33")
    c("10uF", "VIN_OR"); c("100nF", "VIN_OR")
    # PS_ON#: low starts the supply
    r("100k", "VIN_OR", "PSON_G")
    part("power", "Q50", "Transistor_FET:2N7002", "2N7002", SOT23, {"G": "PSON_G", "S": "GND", "D": "ATX_PS_ONn"}, bom="2N7002")
    # PWR_OK is a 5 V TTL-level signal (high 2.4 V at least, low 0.4 V at most) and the port expander wants 2.31 V
    # (0.7 x 3.3 V) for a high, so a buffer with TTL-level thresholds on the always-on 3.3 V reads it: SN74LV1T34
    # (TI SCLS743, read 2026-12-11: SOT-23-5 pins 1 NC, 2 A, 3 GND, 4 Y, 5 VCC; VIH 1.39 V at 3 V to 3.3 V and
    # 1.48 V at 3.6 V over temperature; VIL 0.65 V at 3 V to 3.6 V; input 0 to 5.5 V recommended whatever the supply
    # in its range, 7 V absolute). It is not a Schmitt trigger and asks for edges of 20 ns/V or faster, which PWR_OK
    # does not promise, so 10k in series and 330k from the output back to the input make it snap: about 0.1 V of
    # hysteresis. Worst case the output goes high with PWR_OK at or under 1.43 V (1.53 V at a 3.6 V supply) and low
    # with it at or above 0.56 V: a valid high (2.4 V) and a valid low (0.4 V) are both read correctly. The 10k also
    # limits the current if PWR_OK is present with the buffer unpowered (the data sheet gives no figure for an input
    # with the supply absent; both come from the same PC supply and the standby rail is first). 100k holds the
    # input low with no supply plugged in. The net keeps its earlier name.
    part("power", "U86", box_symbol("SN74LV1T34", [(1, "NC"), (2, "A"), (3, "GND"), (4, "Y"), (5, "VCC")]), "SN74LV1T34",
         "Package_TO_SOT_SMD:SOT-23-5", {"NC": None, "A": "PWR_OK_IN", "GND": "GND", "Y": "VIN_PG", "VCC": "+3V3_AON"}, bom="SN74LV1T34DBVR")
    r("100k", "ATX_PWR_OK", "GND"); r("10k", "ATX_PWR_OK", "PWR_OK_IN"); r("330k", "VIN_PG", "PWR_OK_IN"); c("100nF", "+3V3_AON")
    r("100k", "VIN_IMON", "GND")                         # the controller's converter input 2 has nothing to read on this board
    for i, (src, out) in enumerate((("ATX_12V", "+12V"), ("ATX_5V", "+5V"), ("ATX_3V3", "+3V3_PC"), ("EPS_12V", "+12V_SL"))):
        mid = (src if src != "EPS_12V" else "ATX_12VC") + "_F"
        amps = FUSE_MAIN[out]
        part("power", "F%d" % (51 + i), "Device:Fuse", "%dA" % amps, "Fuse:Fuse_2410_6125Metric", {"1": src, "2": mid},
             bom="JFC2410-2150TS" if amps == 15 else "fuse %dA 2410" % amps)
        r("1mR" if out == "+12V_SL" else "2mR", mid, out, R2512); c("22uF 25V", out, count=2, fp=C1206); c("100nF 50V", out)
    # the 8-pin connector's 12 V has its own monitor on the bus itself: INA226, A1 and A0 to SCL is 0x4F (TI data sheet, table 6-2)
    part("power", "U84", "Sensor_Energy:INA226", "INA226", "Package_SO:MSOP-10_3x3mm_P0.5mm",
         {"A1": "SVC_SCL", "A0": "SVC_SCL", "~{Alert}": None, "SDA": "SVC_SDA", "SCL": "SVC_SCL", "VS": "+3V3_AON", "GND": "GND",
          "Vbus": "+12V_SL", "Vin-": "+12V_SL", "Vin+": "ATX_12VC_F"}, bom="INA226AIDGSR")
    c("100nF", "+3V3_AON")
    # -12 V: a 0.5 A resettable fuse, then 0.5 ohm. Its voltage is lifted to the always-on 3.3 V by 10k over 47k
    # (0.62 V at -12 V) and its current is made 5 V per amp by an LM358 section run from +3V3_AON and -12 V (the
    # Card slots sheet's circuit); both go to spare inputs of the socket current converter U112.
    part("power", "F55", "Device:Polyfuse", "0.5A", "Fuse:Fuse_1812_4532Metric", {"1": "ATX_N12", "2": "ATX_N12_F"}, bom="SMD1812P050TF/30")
    r("0R5", "ATX_N12_F", "-12V", R2512); c("10uF 25V", "GND", "-12V", fp=C1206)
    part("power", "R498", "Device:R", "10k", R0603, {"1": "+3V3_AON", "2": "N12_VS"}, bom="R 10k 0.1%")
    part("power", "R499", "Device:R", "47k", R0603, {"1": "N12_VS", "2": "-12V"}, bom="R 47k 0.1%"); c("100nF", "N12_VS")
    for k, (a, b) in enumerate((("ATX_N12_F", "N12_IN"), ("N12_IN", "N12_IA"), ("-12V", "N12_IP"), ("N12_IP", "GND"))):
        part("power", "R%d" % (494 + k), "Device:R", "10k" if k % 2 == 0 else "100k", R0603, {"1": a, "2": b}, bom="R %s 0.1%%" % ("10k" if k % 2 == 0 else "100k"))
    part("power", "U85", "Amplifier_Operational:LM358", "LM358", SOIC8,
         {"8": "+3V3_AON", "4": "-12V", "1": "N12_IA", "2": "N12_IN", "3": "N12_IP", "5": "GND", "6": "N12_SPARE", "7": "N12_SPARE"}, bom="LM358")
    r("10k", "N12_IA", "N12_IS"); c("100nF", "N12_IS"); c("100nF", "+3V3_AON"); c("100nF", "GND", "-12V")

def power():
    n = {"R": 500, "C": 500}
    def r(value, a, b, fp=R0603): part("power", "R%d" % n["R"], "Device:R", value, fp, {"1": a, "2": b}, bom="R " + value); n["R"] += 1
    def c(value, a, b="GND", count=1, fp=None):
        for _ in range(count):
            part("power", "C%d" % n["C"], "Device:C", value, fp or (C0805 if "u" in value else C0603), {"1": a, "2": b}, bom="C " + value); n["C"] += 1
    C1206 = "Capacitor_SMD:C_1206_3216Metric"
    R2512 = "Resistor_SMD:R_2512_6332Metric"
    if MAIN: power_atx(r, c, C1206, R2512)
    else:
        # inputs
        part("power", "J50", box_symbol("XT60", [(1, "+"), (2, "-")], ref="J"), "XT60 male", OWN + "XT60PW-M", {"1": "VBAT", "2": "GND"}, bom="XT60PW-M")
        # DC barrel jack, center positive: Same Sky (CUI) PJ-002BH, through-hole, 2.5 mm center pin (a 2.1 mm
        # plug also seats on it, loosely), rated 24 V and 5 A (data sheet). The reference supply is a 24 V 5 A
        # brick (Mean Well GST120A24-P1M). It has its own net (VJACK), surge diode and ideal diode, so a pack on
        # the XT60 and a brick here can be plugged in together: the higher one feeds the board and no current
        # runs from one into the other. Terminals: 1 center pin, 2 sleeve, 3 the switched contact (left open).
        part("power", "J52", box_symbol("BARREL", [(1, "+"), (2, "-"), (3, "SW")], ref="J"), "DC jack 5.5/2.5", OWN + "PJ-002BH",
             {"1": "VJACK", "2": "GND", "3": None}, bom="PJ-002BH")
        part("power", "J51", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C", "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12",
             {"GND": "GND", "VBUS": "VBUS_C", "CC1": "USBC_CC1", "CC2": "USBC_CC2", "D+": "USBC_DP", "D-": "USBC_DM",
              "SBU1": None, "SBU2": None, "SHIELD": "GND"}, bom="TYPE-C 16PIN 2MD(073)")
        # USB-C sink controller, set by resistors (Hynetek HUSB238A data sheet rev 1.2, read 2026-12-11).
        # ADDR/ORIENT left open selects resistor ("GPIO") mode. Table 8: 11k on SNK_VSET asks for 15 V.
        # Table 9 and the electrical table: 21k on SNK_ISET asks for 3 A. The part takes the highest source
        # offer that is not above 15 V and gives at least 3 A; what it does when none fits (the next lower
        # voltage, or 5 V at once) is a factory option the data sheet does not give for this order code.
        # DEBUG_N and EN_HVDCP each take the 900k to ground the pin table asks for (910k, the nearest
        # standard value; EN_HVDCP low: no HVDCP). FLGIN is an input and is grounded; GATE (for an
        # outside switch) is not used: the ideal diode and the fuse follow.
        part("power", "U70", "Interface_USB:HUSB238A-xxxxx-QN16R", "HUSB238A", "Package_DFN_QFN:WQFN-16-1EP_3x3mm_P0.5mm_EP1.75x1.75mm",
             {"D+": "USBC_DP", "D-": "USBC_DM", "CC1": "USBC_CC1", "CC2": "USBC_CC2", "VDD": "HUSB_VDD", "~{DEBUG}": "HUSB_DEBUG",
              "EN_HVDCP/OUT1": "HUSB_HVDCP", "ADDR/ORIENT": None, "SDA/SNK_VSET": "HUSB_VSET", "SCL/SNK_ISET": "HUSB_ISET", "~{INT}": None,
              "~{EN}": "GND", "FAULT/OUT2": "USBC_FAULT", "FLGIN": "GND", "GATE": None, "VBUS": "VBUS_C", "GND": "GND"}, bom="HUSB238A-BB001-QN16R")
        c("1uF", "HUSB_VDD"); c("10uF", "VBUS_C", fp=C1206)
        r("11k", "HUSB_VSET", "GND"); r("21k", "HUSB_ISET", "GND"); r("910k", "HUSB_DEBUG", "GND"); r("910k", "HUSB_HVDCP", "GND")
        r("100k", "USBC_FAULT", "GND")
        # Surge diodes at both inputs, ahead of the ideal diodes. SMBJ28A at the battery input: 28 V
        # stand-off, above the 27 V the fuse lets through, clamping at 45.4 V, under the 60 V and more of
        # the ideal diode, its FET, the fuse and the 5 V converter. SMBJ20A at USB-C: 20 V stand-off,
        # clamping at 32.4 V, under the sink controller's 33 V limit (figures from the stock listing).
        part("power", "D51", "Device:D_TVS", "SMBJ28A", "Diode_SMD:D_SMB", {"A1": "VBAT", "A2": "GND"}, bom="SMBJ28A")
        part("power", "D52", "Device:D_TVS", "SMBJ20A", "Diode_SMD:D_SMB", {"A1": "VBUS_C", "A2": "GND"}, bom="SMBJ20A")
        part("power", "D53", "Device:D_TVS", "SMBJ28A", "Diode_SMD:D_SMB", {"A1": "VJACK", "A2": "GND"}, bom="SMBJ28A")
        # an ideal diode on each input: LM74700 driving an N-channel FET, source at the input
        fet = box_symbol("AON7264E", [(1, "S"), (2, "S"), (3, "S"), (4, "G"), (5, "D"), (6, "D"), (7, "D"), (8, "D"), (9, "D")], ref="Q")
        for u, q, src in (("U71", "Q50", "VBAT"), ("U72", "Q51", "VBUS_C"), ("U83", "Q61", "VJACK")):
            gate, cap = "%s_GATE" % u, "%s_VCAP" % u
            part("power", u, "Power_Management:LM74700", "LM74700-Q1", "Package_TO_SOT_SMD:SOT-23-6",
                 {"VCAP": cap, "GND": "GND", "EN": src, "CATHODE": "VIN_OR", "GATE": gate, "ANODE": src}, bom="LM74700QDBVRQ1")
            # AON7264E (60 V; data sheet): source on pins 1-3, gate on 4, drain on 5-8 and the pad
            part("power", q, fet, "AON7264E", "Package_DFN_QFN:DFN-8-1EP_3x3mm_P0.65mm_EP1.55x2.4mm",
                 {"S": src, "G": gate, "D": "VIN_OR"}, bom="AON7264E")
            c("100nF", cap, src)                                    # charge pump capacitor, VCAP to ANODE (data sheet: 0.1 uF)
        c("10uF 50V", "VBAT", fp=C1206); c("10uF 50V", "VIN_OR", fp=C1206); c("10uF 50V", "VJACK", fp=C1206)
        # Electronic fuse: TPS16630 in the 20-pin HTSSOP (TI data sheet SLVSET9G, read 2026-12-11). 4.5 to
        # 60 V, 67 V absolute. UVLO and OVP switch at 1.20 V rising (1.176 to 1.224 V) and 1.122 V falling:
        # on above 1.20 x 530k/100k = 6.36 V; off above 1.20 x 1046.4k/46.4k = 27.1 V (26.5 V at the low end
        # of the threshold), so a full six-cell pack at 25.2 V runs; back on under 25.3 V. Equation 6,
        # I(OL) = 18 / R(ILIM) in kilohms: 4.02k is the table's 4.5 A. Equation 2, t(dVdT) = 20.8e3 x VIN x C:
        # 82 nF gives 0.59 V/ms (20 ms at 12 V). MODE open: latch off after a fault, as the part before
        # did; taking UVLO low and high again (the HOLD_VIN transistor) resets it. SHDN open: on (it has
        # its own pull-up). PGOOD is open drain, pulled up on the service sheet. IMON gives 27.9 uA per
        # amp: 20k makes 0.558 V/A, 2.5 V at the limit. FLT is not used.
        part("power", "U73", box_symbol("TPS16630", [(1, "IN"), (2, "IN"), (3, "IN"), (4, "NC"), (5, "NC"), (6, "P_IN"), (7, "UVLO"), (8, "OVP"),
                                                    (9, "GND"), (10, "dVdT"), (11, "ILIM"), (12, "MODE"), (13, "SHDN"), (14, "IMON"),
                                                    (15, "FLT"), (16, "PGOOD"), (17, "NC"), (18, "OUT"), (19, "OUT"), (20, "OUT"), (21, "PAD")]),
             "TPS16630", "Package_SO:HTSSOP-20-1EP_4.4x6.5mm_P0.65mm_EP3.4x6.5mm_Mask2.75x3.43mm_ThermalVias",
             {"1": "VIN_OR", "2": "VIN_OR", "3": "VIN_OR", "4": None, "5": None, "6": "VIN_OR", "7": "EF_UV", "8": "EF_OV", "9": "GND",
              "10": "EF_DVDT", "11": "EF_ILM", "12": None, "13": None, "14": "VIN_IMON", "15": None, "16": "VIN_PG", "17": None,
              "18": "VIN_FUSED", "19": "VIN_FUSED", "20": "VIN_FUSED", "21": "GND"}, bom="TPS16630PWPR")
        r("430k", "VIN_OR", "EF_UV"); r("100k", "EF_UV", "GND")
        r("1M", "VIN_OR", "EF_OV"); r("46k4", "EF_OV", "GND")
        r("4k02", "EF_ILM", "GND"); c("82nF", "EF_DVDT"); r("20k", "VIN_IMON", "GND"); c("100nF", "VIN_IMON")
        c("100nF 50V", "VIN_OR"); c("100nF 50V", "VIN_FUSED")
        # A link where the input shunt was: the INA3221's inputs are rated 26 V, under this input's 27 V,
        # so the input current is no longer measured there. The fuse's IMON pin gives 27.9 uA per amp; into
        # 20k that is 0.558 V per amp on VIN_IMON, 2.5 V at the 4.5 A limit, read by the service controller's
        # converter input 2 (GPIO28). The controller-alive light moved to the port expander to free that pin.
        r("0R", "VIN_FUSED", "VIN", R2512)
        # 5 V: the TPS54560 data sheet's own example (7 to 60 V in, 5 V at 5 A, 400 kHz), part for part
        part("power", "U74", "Regulator_Switching:TPS54560BDDA", "TPS54560B", "Package_SO:Texas_R-PDSO-G8_EP2.95x4.9mm_Mask2.4x3.1mm_ThermalVias",
             {"BOOT": "BUCK_BOOT", "VIN": "VIN", "EN": "BUCK_EN", "RT/CLK": "BUCK_RT", "FB": "BUCK_FB", "COMP": "BUCK_COMP", "GND": "GND", "SW": "BUCK_SW"},
             bom="TPS54560BDDAR")
        c("2.2uF 50V", "VIN", count=4, fp=C1206); c("100nF", "BUCK_BOOT", "BUCK_SW")
        r("442k", "VIN", "BUCK_EN"); r("90k9", "BUCK_EN", "GND"); r("243k", "BUCK_RT", "GND")
        r("16k9", "BUCK_COMP", "BUCK_COMP_C"); c("4.7nF", "BUCK_COMP_C"); c("47pF", "BUCK_COMP")
        r("53k6", "+5V_REG", "BUCK_FB"); r("10k2", "BUCK_FB", "GND")
        part("power", "D50", "Device:D_Schottky", "B560C", "Diode_SMD:D_SMC", {"K": "BUCK_SW", "A": "GND"}, bom="B560C-13-F")
        part("power", "L50", "Device:L", "7.2uH", "Inductor_SMD:L_Bourns_SRP1038C_10.0x10.0mm", {"1": "BUCK_SW", "2": "+5V_REG"}, bom="L 7.2uH")
        c("47uF", "+5V_REG", count=3, fp=C1206)
        r("10mR", "+5V_REG", "+5V", R2512)
    # Low rails: SY8089A1 (Silergy data sheet AN_SY8089A1 rev 0.0). Pins: 1 EN, 2 GND, 3 LX, 4 IN, 5 FB.
    # 0.6 V reference (591 to 609 mV). Its selection table gives 1.0 uH with 22 uF or 2 x 22 uF for
    # 1.2, 1.8 and 3.3 V out; the formula L = Vout (1 - Vout/Vin) / (1.5 MHz x 2 A x 40 %) gives 0.67 uH
    # (1.0 V) to 0.94 uH (3.3 V) from 5 V. At least 10 uF at IN; 22 pF across the upper feedback
    # resistor as in its typical circuit. EN is high above 1.2 V and must not float.
    sy = box_symbol("SY8089A1", [(1, "EN"), (2, "GND"), (3, "LX"), (4, "IN"), (5, "FB")])
    tps = box_symbol("TPS56628", [(1, "EN"), (2, "VFB"), (3, "VREG5"), (4, "PG"), (5, "GND"), (6, "SW"), (7, "VBST"), (8, "VIN"), (9, "PAD")])
    for net, volts, u, upper, shunt, en in LOW_RAILS:
        reg, sw, fb = (net + "_REG") if shunt else net, "%s_SW" % u, "%s_FB" % u
        if u in BIG_RAILS:
            # TPS56628 from +12V, the data sheet's table 1 values; the feedback is taken after the 2 milliohm shunt
            upper, ind, ind_bom = BIG_RAILS[u]
            part("power", u, tps, "TPS56628", "Package_SO:HSOP-8-1EP_3.9x4.9mm_P1.27mm_EP2.41x3.1mm_ThermalVias",
                 {"EN": en, "VFB": fb, "VREG5": "%s_VREG5" % u, "PG": "%s_PG" % u, "GND": "GND", "PAD": "GND", "SW": sw, "VBST": "%s_BST" % u, "VIN": "+12V"},
                 bom="TPS56628DDAR")
            part("power", "L%d" % (50 + int(u[1:]) - 74), "Device:L", ind, "Inductor_SMD:L_Changjiang_FXL0630", {"1": sw, "2": reg}, bom=ind_bom)
            c("10uF 25V", "+12V", count=2, fp=C1206); c("100nF 50V", "+12V"); c("1uF", "%s_VREG5" % u); c("100nF", "%s_BST" % u, sw)
            r("100k", "%s_PG" % u, "%s_VREG5" % u); c("22uF", reg, count=3)
            r(upper, net, fb); r("22k1", fb, "GND")
            r(shunt, reg, net, R2512)
            continue
        part("power", u, sy, "SY8089A1", "Package_TO_SOT_SMD:SOT-23-5",
             {"EN": en, "GND": "GND", "LX": sw, "IN": "+5V", "FB": fb}, bom="SY8089A1AAC")
        part("power", "L%d" % (50 + int(u[1:]) - 74), "Device:L", "1.0uH", OWN + "L_Bourns_SRP4020TA_4.5x4.1mm", {"1": sw, "2": reg}, bom="SRP4020TA-1R0M")
        c("10uF", "+5V"); c("22uF", reg, count=2)
        r(upper, reg, fb); r("100k", fb, "GND"); c("22pF", reg, fb)
        if shunt: r(shunt, reg, net, R2512)
    # sequence: +1V0 when 5 V is up; +1V8 when +1V0 is above a base-emitter drop; the rest when +1V8 is up.
    # That is the FPGA's order (core, auxiliary, banks), and the module's bank supplies follow its 5 V.
    r("100k", "+5V", "EN_1V0"); r("100k", "EN_1V0", "GND")
    r("10k", "+1V0", "SEQ_B1"); r("100k", "+5V", "SEQ_A"); r("100k", "SEQ_A", "SEQ_B2"); r("100k", "+5V", "EN_1V8")
    part("power", "Q52", "Transistor_BJT:MMBT3904", "MMBT3904", SOT23, {"B": "SEQ_B1", "E": "GND", "C": "SEQ_A"})
    part("power", "Q53", "Transistor_BJT:MMBT3904", "MMBT3904", SOT23, {"B": "SEQ_B2", "E": "GND", "C": "EN_1V8"})
    if MAIN:
        # +3V3 and +2V5 are TPS56628s, whose enable wants 1.6 V and has 200k to ground inside: 10k from +1V8 would
        # leave under 0.1 V of margin, so +1V8 switches them through two transistors each way as +1V0 does +1V8,
        # with 47k to +5V on each enable (4.0 V at the pin at worst). EN_1V0's 100k over 100k gives 2.0 V at worst.
        r("10k", "+1V8", "SEQ_B3"); r("100k", "+5V", "SEQ_C")
        part("power", "Q62", "Transistor_BJT:MMBT3904", "MMBT3904", SOT23, {"B": "SEQ_B3", "E": "GND", "C": "SEQ_C"})
        for q, en in (("Q63", "EN_3V3"), ("Q64", "EN_2V5")):
            r("100k", "SEQ_C", "%s_B" % q); r("47k", "+5V", en); c("100nF", en)
            part("power", q, "Transistor_BJT:MMBT3904", "MMBT3904", SOT23, {"B": "%s_B" % q, "E": "GND", "C": en})
        r("10k", "+1V8", "EN_1V2"); c("100nF", "EN_1V2")
    else:
        for en in ("EN_3V3", "EN_2V5", "EN_1V2"): r("10k", "+1V8", en); c("100nF", en)
    # Holds: one N-channel FET on each enable node, its gate pulled low by 100k. With the gate low or
    # open (no controller, a blank one, one in reset) the FET is off and the chain above starts the
    # rails by itself in the same order as before. A high on a hold net stops that rail.
    for i, (hold, node, what) in enumerate(HOLDS):
        if MAIN:
            # on the main board the first hold stops the PC supply (it pulls the PS_ON driver's gate low);
            # the 5 V hold has nothing to stop, since +5V is the PC supply's own rail
            if hold == "HOLD_5V": r("100k", hold, "GND"); continue
            if hold == "HOLD_VIN": node = "PSON_G"
        part("power", "Q%d" % (54 + i), "Transistor_FET:2N7002", "2N7002", SOT23, {"G": hold, "S": "GND", "D": node}, bom="2N7002")
        r("100k", hold, "GND")
    # supervisor: holds the FPGA unconfigured (and so the bus bridge off) until 3.3 V is good. TPS3839L30
    # (TI data sheet): trips at 2.63 V falling (2.564 to 2.669 V), 26 mV hysteresis, push-pull output,
    # which is why it reaches PROGRAM_B through 1k: anything else may pull that line low.
    part("power", "U80", "Power_Supervisor:TPS3839DBZ", "TPS3839L30", SOT23, {"GND": "GND", "~{RESET}": "nPOR", "VDD": "+3V3"}, bom="TPS3839L30DBZR")
    r("1k", "nPOR", "CFG_PROGRAM_B"); c("100nF", "+3V3")
    # Current and voltage monitors on the service bus. U81's first channel is unused: its inputs are
    # rated 26 V, under the 27 V input. As the data sheet asks for an unused channel, IN- goes to a
    # used rail (so the power-valid output still works) and IN+ is left open.
    mon = ((("U81", "GND", [("ATX_12V_F", "+12V"), ("ATX_5V_F", "+5V"), ("ATX_3V3_F", "+3V3_PC")]),
            ("U82", "+3V3_AON", [("+1V0_REG", "+1V0"), ("+1V8_REG", "+1V8"), ("+3V3_REG", "+3V3")])) if MAIN else
           (("U81", "GND", [(None, "+5V"), ("+5V_REG", "+5V"), ("+3V3_REG", "+3V3")]),
            ("U82", "+3V3_AON", [("+1V0_REG", "+1V0"), ("+1V8_REG", "+1V8"), ("+2V5_REG", "+2V5")])))
    for u, a0, chans in mon:
        pins = {"GND": "GND", "VS": "+3V3_AON", "A0": a0, "SCL": "SVC_SCL", "SDA": "SVC_SDA", "WARNING": None, "CRITICAL": None,
                "PV": "PV_A" if u == "U81" else "PV_B", "TC": None, "VPU": "+3V3_AON", "EP": "GND"}
        for i, (hi, lo) in enumerate(chans): pins["IN+%d" % (i + 1)], pins["IN-%d" % (i + 1)] = hi, lo
        part("power", u, "Power_Management:INA3221", "INA3221", "Package_DFN_QFN:Texas_RGV0016A_VQFN-16-1EP_4x4mm_P0.65mm_EP2.1x2.1mm", pins, bom="INA3221AIRGVR")
        c("100nF", "+3V3_AON")


# ------------------------------------------------------------------------------------------
# Service controller: an RP2040 on its own supply, taken from the input ahead of the fuse
# ------------------------------------------------------------------------------------------
# (GPIO, net, what it is). The pin functions are those of the RP2040's function table: UART0 on GPIO0/1,
# I2C0 on GPIO4/5, SPI0 on GPIO18 (SCK), 19 (TX), 20 (RX), 21 (CSn), the converter on GPIO26-29.
SVC_GPIO = [
    (0, "SVC_TX", "console out, to the selector"), (1, "SVC_RX", "console in, from the selector"),
    (2, "SVC_CAN_TX", "service CAN transmit (the transceiver on the header sheet is not fitted)"), (3, "SVC_CAN_RX", "service CAN receive"),
    (4, "SVC_SDA", "service bus data"), (5, "SVC_SCL", "service bus clock"),
    (6, "SVC_A7_TCK", "board FPGA JTAG clock"), (7, "SVC_A7_TMS", "board FPGA JTAG mode"),
    (8, "SVC_A7_TDI", "board FPGA JTAG data in"), (9, "SVC_A7_TDO", "board FPGA JTAG data out (read)"),
    (10, "SVC_ZQ_TCK", "module JTAG clock"), (11, "SVC_ZQ_TMS", "module JTAG mode"),
    (12, "SVC_ZQ_TDI", "module JTAG data in"), (13, "SVC_ZQ_TDO", "module JTAG data out (read)"),
    (14, "SVC_PROG", "high pulls the board FPGA's PROGRAM_B low"), (15, "SVC_INIT", "board FPGA INIT_B: read, or held low"),
    (16, "ETH_CSn", "service network chip select (it shares the recovery card's SPI lines)"), (17, "SVC_POR", "high pulls the module's PS_POR_B low"),
    (18, "SD_SCK", "recovery card clock"), (19, "SD_MOSI", "recovery card data out"),
    (20, "SD_MISO", "recovery card data in"), (21, "SD_CS", "recovery card select"),
    (22, "SVC_HB_R", "heartbeat to the board FPGA"), (23, "A7_HB_R", "heartbeat from the board FPGA"),
    (24, "IO_LED_SVC", "light chain data, when the controller takes the chain over"), (25, "SVC_BEEP", "beeper tone for start-up codes"),
    (26, "SENSE_1V2", "+1V2 level (converter input 0)"), (27, "SVC_XINT", "port expander interrupt"),
    (28, "VIN_IMON", "input current from the fuse, 0.558 V per amp (converter input 2)"), (29, "SENSE_VIN", "input voltage ahead of the fuse, 1/11 (converter input 3)"),
]
# The port expander (TCA9535, address 0x20): slow lines. Its pins are inputs at power-on, with no pull-ups inside.
SVC_EXP = [("P00", "HOLD_VIN"), ("P01", "HOLD_5V"), ("P02", "HOLD_1V0"), ("P03", "HOLD_1V8"), ("P04", "HOLD_3V3"),
           ("P05", "HOLD_2V5"), ("P06", "HOLD_1V2"), ("P07", "SD_DET"), ("P10", "VIN_PG"), ("P11", "PV_A"), ("P12", "PV_B"),
           ("P13", "USBC_FAULT_R"), ("P14", "ZQ_DONE_R"), ("P15", "SVC_ALIVE"), ("P16", "SVC_SEL0"), ("P17", "SVC_SEL1")]
# The second expander (PCA9539, address 0x74, an address nothing else on the board uses): the switches that join
# each sheet's own stretch of the service bus to the controller, and the slow lines moved off the RP2040.
# SEGMENTS is filled as the sheet modules load: (key, what hangs on that stretch).
SEGMENTS = [("SNS", "socket current converter (ADS7830, 0x48) on this sheet")]
SVC_EXP2_FIXED = ["BTN_RECOVERY", "BTN_RESET", "SVC_DONE", "ETH_INTn", "ETH_RSTn"]
def exp2_pin(i): return "IO%d_%d" % (i // 8, i % 8)
def exp2_fixed(): return [(exp2_pin(len(SEGMENTS) + i), net) for i, net in enumerate(SVC_EXP2_FIXED)]
def svc_moved():
    at = {net: pin for pin, net in exp2_fixed()}
    return [("console select 0 and 1", "GPIO2, GPIO3", "U93 P16, P17"), ("recovery button", "GPIO24", "U99 " + at["BTN_RECOVERY"]),
            ("reset button", "GPIO25", "U99 " + at["BTN_RESET"]), ("board FPGA DONE (read)", "GPIO16", "U99 " + at["SVC_DONE"])]
SVC_BUS = [("0x20", "U93 TCA9535", "holds, power-good lines, card detect, console select"),
           ("0x24-0x27, 0x34-0x37", "U96 TM1650", "start-up code display"),
           ("0x40", "U81 INA3221", "+5V, +3V3"), ("0x41", "U82 INA3221", "+1V0, +1V8, +2V5"),
           ("0x57", "U94 MB85RC64TA", "event log, 64 kbit FRAM (moved from 0x50 so a card's ID chip at 0x50 to 0x56 cannot answer for it)"),
           ("0x60", "U111 ATECC608A", "secure store (its factory address, as remembered)"),
           ("0x68", "U95 DS3231M", "clock, coin cell"),
           ("0x74", "U99 PCA9539", "bus stretch switches, buttons, board FPGA DONE, service network interrupt and reset")]
SVC_LIGHTS = ["VIN", "+5V", "+3V3", "+2V5", "+1V8", "+1V2", "+1V0"]
if MAIN:
    SVC_LIGHTS = ["+12V", "+5V", "+3V3", "+2V5", "+1V8", "+1V2", "+1V0"]
    SVC_EXP = [(p, {"USBC_FAULT_R": "BTN_POWER"}.get(net, net)) for p, net in SVC_EXP]
    SVC_GPIO = [(g, net, {"VIN_IMON": "not used on the main board (100k to ground)",
                          "SENSE_VIN": "standby 5 V from the PC supply, 1/11 (converter input 3)",
                          "SVC_BEEP": "tone for the case speaker header",
                          "IO_LED_SVC": "light chain data (no chain is drawn on the main board yet)"}.get(net, use)) for g, net, use in SVC_GPIO]
    SVC_BUS = SVC_BUS[:2] + [("0x40", "U81 INA3221", "the PC supply's +12 V, +5 V and +3.3 V"), ("0x41", "U82 INA3221", "+1V0, +1V8, +3V3"),
                             ("0x4F", "U84 INA226", "the 8-pin connector's +12 V (the slots)")] + SVC_BUS[4:] + [
               ("0x3A", "U130 PCF8574A", "Cleo's and the third FPGA's DONE, INIT_B and PROGRAM_B"),
               ("0x3B", "U131 PCF8574A", "service panel: encoder, two buttons, display reset"),
               ("0x3C", "service panel display", "an SSD1309 OLED module on the panel cable (address as such modules are usually set; not read)")]

def svc():
    AON = "+3V3_AON"
    n = {"R": 1000, "C": 1000, "D": 900, "Q": 900}
    def r(value, a, b): part("svc", "R%d" % n["R"], "Device:R", value, R0603, {"1": a, "2": b}, bom="R " + value); n["R"] += 1
    def c(value, a, b="GND", count=1, fp=None):
        for _ in range(count):
            part("svc", "C%d" % n["C"], "Device:C", value, fp or (C0805 if "u" in value else C0603), {"1": a, "2": b}, bom="C " + value); n["C"] += 1
    def led(name, a, k):
        part("svc", "D%d" % n["D"], "Device:LED", name, "LED_SMD:LED_0603_1608Metric", {"A": a, "K": k}, bom="LED 0603"); n["D"] += 1
    def button(ref, name, net):
        part("svc", ref, "Switch:SW_Push", name, "Button_Switch_SMD:SW_SPST_TL3342", {"1": net, "2": "GND"}, bom="TS-1187A-B-A-B")
    C1206 = "Capacitor_SMD:C_1206_3216Metric"
    # Always-on 3.3 V from VIN_OR, the joined inputs ahead of the fuse: LMR38010S (TI data sheet SNVSC73B).
    # 4.2 to 80 V in, 85 V absolute, so it is above the surge diode's 45.4 V clamp and still runs from a 5 V
    # source that cannot start the board. Pins (table 6-1, HSOIC-8): 1 GND, 2 EN, 3 VIN, 4 RT/SYNC, 5 FB, 6 PG,
    # 7 BOOT, 8 SW, pad to ground. Reference 1.0 V: RFBT 100k (recommended), RFBB = 100k / (3.3 - 1) = 43.5k,
    # 43k2 fitted = 3.31 V. RT 52.3k = 500 kHz (table 8-1); 1 MHz would need a 122 ns on-time at 27 V in,
    # under the 131 ns worst-case minimum. Table 9-1 has no 3.3 V row: 22 uH is from the section's 30 % ripple
    # rule at 27 V in and 1 A, and 2 x 22 uF is the table's 5 V row. 100 nF bootstrap, 4.7 uF and 100 nF at
    # the input (section 9.2.2.6). EN may go straight to VIN; PG is left open as the data sheet allows.
    part("svc", "U97", box_symbol("LMR38010", [(1, "GND"), (2, "EN"), (3, "VIN"), (4, "RT/SYNC"), (5, "FB"), (6, "PG"), (7, "BOOT"),
                                                (8, "SW"), (9, "PAD")]), "LMR38010S",
         "Package_SO:Texas_HSOP-8-1EP_3.9x4.9mm_P1.27mm_ThermalVias",
         {"1": "GND", "2": "VIN_OR", "3": "VIN_OR", "4": "SVC_RT", "5": "SVC_FB", "6": None, "7": "SVC_CB", "8": "SVC_SW", "9": "GND"},
         bom="LMR38010SDDAR")
    r("52k3", "SVC_RT", "GND"); c("4.7uF 100V", "VIN_OR", count=2, fp=C1206); c("100nF 100V", "VIN_OR"); c("100nF", "SVC_CB", "SVC_SW")
    part("svc", "L90", "Device:L", "22uH", "Inductor_SMD:L_Sunlord_SWPA5040S", {"1": "SVC_SW", "2": AON}, bom="SWPA5040S220MT")
    r("100k", AON, "SVC_FB"); r("43k2", "SVC_FB", "GND"); c("22uF", AON, count=2)
    # the controller
    pins = {"IOVDD": AON, "USB_VDD": AON, "ADC_AVDD": AON, "VREG_VIN": AON, "VREG_VOUT": "SVC_1V1", "DVDD": "SVC_1V1",
            "GND": "GND", "TESTEN": "GND", "XIN": "SVC_XIN", "XOUT": "SVC_XOUT", "SWCLK": "SVC_SWCLK", "SWDIO": "SVC_SWDIO",
            "RUN": "SVC_RUN", "USB_DP": "SVC_USB_DP", "USB_DM": "SVC_USB_DM", "QSPI_SCLK": "SVC_Q_CLK", "QSPI_SD0": "SVC_Q_D0",
            "QSPI_SD1": "SVC_Q_D1", "QSPI_SD2": "SVC_Q_D2", "QSPI_SD3": "SVC_Q_D3", "~{QSPI_SS}": "SVC_Q_CS"}
    for g, net, use in SVC_GPIO: pins["GPIO%d" % g if g < 26 else "GPIO%d/ADC%d" % (g, g - 26)] = net
    part("svc", "U90", "MCU_RaspberryPi:RP2040", "RP2040", "Package_DFN_QFN:QFN-56-1EP_7x7mm_P0.4mm_EP3.2x3.2mm", pins, bom="RP2040")
    c("100nF", AON, count=8); c("1uF", AON); c("1uF", "SVC_1V1"); c("100nF", "SVC_1V1", count=2)
    part("svc", "Y90", "Device:Crystal_GND24", "12MHz", "Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm",
         {"1": "SVC_XIN", "3": "SVC_XOUT_X", "G": "GND"}, bom="X322512MOB4SI")
    c("15pF", "SVC_XIN"); c("15pF", "SVC_XOUT_X"); r("1k", "SVC_XOUT", "SVC_XOUT_X")
    part("svc", "U91", "Memory_Flash:W25Q128JVS", "W25Q128JVSIQ", "Package_SO:SOIC-8_5.3x5.3mm_P1.27mm",
         {"~{CS}": "SVC_Q_CS", "DO/IO_{1}": "SVC_Q_D1", "~{WP}/IO_{2}": "SVC_Q_D2", "GND": "GND", "DI/IO_{0}": "SVC_Q_D0",
          "CLK": "SVC_Q_CLK", "~{HOLD}/~{RESET}/IO_{3}": "SVC_Q_D3", "VCC": AON}, bom="W25Q128JVSIQ")
    c("100nF", AON); r("10k", AON, "SVC_Q_CS"); r("1k", "SVC_Q_CS", "SVC_BOOT"); button("SW90", "SVC BOOT", "SVC_BOOT")
    r("10k", AON, "SVC_RUN"); button("SW91", "SVC RUN", "SVC_RUN")
    part("svc", "J91", "Connector_Generic:Conn_01x03", "SWD", "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical",
         {"1": "SVC_SWCLK", "2": "GND", "3": "SVC_SWDIO"}, bom="header 1x3")
    # debug port: USB 2.0 device only. Its 5 V powers nothing on the board.
    part("svc", "J90", "Connector:USB_C_Receptacle_USB2.0_16P", "DEBUG", "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12",
         {"GND": "GND", "VBUS": "VBUS_DBG", "CC1": "DBG_CC1", "CC2": "DBG_CC2", "D+": "DBG_DP", "D-": "DBG_DM",
          "SBU1": None, "SBU2": None, "SHIELD": "GND"}, bom="TYPE-C 16PIN 2MD(073)")
    r("5k1", "DBG_CC1", "GND"); r("5k1", "DBG_CC2", "GND"); c("100nF", "VBUS_DBG")
    part("svc", "U98", "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6", "Package_TO_SOT_SMD:SOT-23-6",
         {"1": "DBG_DP", "6": "DBG_DP", "3": "DBG_DM", "4": "DBG_DM", "2": "GND", "5": "VBUS_DBG"}, bom="USBLC6-2SC6-ES")
    r("27R", "SVC_USB_DP", "DBG_DP"); r("27R", "SVC_USB_DM", "DBG_DM")
    # JTAG: two chains, one per device, so a dead device cannot break the other's chain. 100 ohm in each
    # line. The board FPGA's chain is the same four nets as the J60 header: the controller leaves its
    # pins as inputs unless it is using the chain, and a cable on J60 then works as before.
    for g, net, use in SVC_GPIO[6:14]:
        r("100R", net, {"SVC_A7": "JTAG", "SVC_ZQ": "ZQ"}[net[:6]] + net[6:])
    r("10k", "ZQ_TMS", "+3V3"); r("10k", "ZQ_TDI", "+3V3"); r("10k", "ZQ_TCK", "GND")
    # configuration and reset lines: a FET pulls each low, so the controller can only add a low to what the
    # supervisor, the button and the module's own reset circuit do. INIT_B and DONE come back through 1k.
    for gate, node in (("SVC_PROG", "CFG_PROGRAM_B"), ("SVC_POR", "ZQ_POR_B")):
        part("svc", "Q%d" % n["Q"], "Transistor_FET:2N7002", "2N7002", SOT23, {"G": gate, "S": "GND", "D": node}, bom="2N7002"); n["Q"] += 1
        r("100k", gate, "GND")
    r("1k", "SVC_INIT", "CFG_INIT_B"); r("1k", "SVC_DONE", "CFG_DONE")
    # heartbeats, each way, 1k in line (the FPGA's bank may be off while the controller is on)
    r("1k", "SVC_HB_R", "SVC_HB"); r("1k", "A7_HB_R", "A7_HB"); r("100k", "A7_HB_R", "GND")
    # console selector: one UART to four places through a dual 4-way analog switch
    mux = box_symbol("74HC4052", [(1, "2Y0"), (2, "2Y2"), (3, "2Z"), (4, "2Y3"), (5, "2Y1"), (6, "~{E}"), (7, "VEE"), (8, "GND"),
                                  (9, "S1"), (10, "S0"), (11, "1Y3"), (12, "1Y0"), (13, "1Z"), (14, "1Y1"), (15, "1Y2"), (16, "VCC")])
    part("svc", "U92", mux, "74HC4052", "Package_SO:TSSOP-16_4.4x5mm_P0.65mm",
         {"1Z": "SVC_TX", "1Y0": "CON0_TX", "1Y1": "CON1_TX", "1Y2": "CON2_TX", "1Y3": "CON3_TX",
          "2Z": "SVC_RX", "2Y0": "CON0_RX", "2Y1": "CON1_RX", "2Y2": "CON2_RX", "2Y3": "CON3_RX",
          "S0": "SVC_SEL0", "S1": "SVC_SEL1", "~{E}": "GND", "VEE": "GND", "GND": "GND", "VCC": AON}, bom="74HC4052PW,118")
    c("100nF", AON); r("100k", AON, "SVC_RX"); r("100k", "SVC_SEL0", "GND"); r("100k", "SVC_SEL1", "GND")
    r("1k", "CON0_TX", "A7_CON_RX"); r("1k", "CON0_RX", "A7_CON_TX"); r("1k", "CON1_TX", "ZQ_CON_RX"); r("1k", "CON1_RX", "ZQ_CON_TX")
    part("svc", "J93", "Connector_Generic:Conn_01x06", "Spare consoles", "Connector_PinHeader_2.54mm:PinHeader_1x06_P2.54mm_Vertical",
         {"1": "CON2_TX", "2": "CON2_RX", "3": "GND", "4": "CON3_TX", "5": "CON3_RX", "6": "GND"}, bom="header 1x6")
    # service bus: both power monitors (on the Power sheet), the port expander, the log memory, the clock, the display
    r("4k7", AON, "SVC_SDA"); r("4k7", AON, "SVC_SCL")
    pins = {"VCC": AON, "GND": "GND", "A0": "GND", "A1": "GND", "A2": "GND", "SCL": "SVC_SCL", "SDA": "SVC_SDA", "~{INT}": "SVC_XINT"}
    pins.update(dict(SVC_EXP))
    part("svc", "U93", "Interface_Expansion:TCA9535DBR", "TCA9535", TSSOP24, pins, bom="TCA9535PWR")
    c("100nF", AON); r("10k", AON, "SVC_XINT")
    for net in ("VIN_PG", "PV_A", "PV_B"): r("100k", AON, net)
    if not MAIN: r("10k", "USBC_FAULT", "USBC_FAULT_R")
    r("10k", "ZQ_DONE", "ZQ_DONE_R"); r("100k", "ZQ_DONE_R", "GND")
    part("svc", "U94", "Memory_NVRAM:FM24C64B", "MB85RC64TA", SOIC8,
         {"A0": AON, "A1": AON, "A2": AON, "VSS": "GND", "SDA": "SVC_SDA", "SCL": "SVC_SCL", "WP": "GND", "VDD": AON},
         bom="MB85RC64TAPNF-G-BDERE1")
    c("100nF", AON)
    part("svc", "U95", "Timer_RTC:DS3231MZ", "DS3231MZ", SOIC8,
         {"32KHZ": None, "VCC": AON, "~{INT}/SQW": None, "~{RST}": None, "GND": "GND", "VBAT": "RTC_VBAT", "SDA": "SVC_SDA", "SCL": "SVC_SCL"},
         bom="DS3231MZ")
    c("100nF", AON); c("100nF", "RTC_VBAT")
    part("svc", "BT90", "Device:Battery_Cell", "CR2032", OWN + "BatteryHolder_XDCR-2032-603", {"+": "RTC_VBAT", "-": "GND"}, bom="XDCR-2032-603")
    # start-up code: two digits on a TM1650 display driver, which sits on the service bus (no extra pins)
    tm = box_symbol("TM1650", [(1, "DIG1"), (2, "SCL"), (3, "SDA"), (4, "GND"), (5, "DIG2"), (6, "DIG3"), (7, "DIG4"), (8, "A"),
                               (9, "B"), (10, "VDD"), (11, "C"), (12, "D"), (13, "E"), (14, "F"), (15, "G"), (16, "DP")])
    seg = ["A", "B", "C", "D", "E", "F", "G", "DP"]
    tpins = {"DIG1": "CODE_DIG1", "DIG2": "CODE_DIG2", "DIG3": None, "DIG4": None, "SCL": "SVC_SCL", "SDA": "SVC_SDA", "GND": "GND", "VDD": AON}
    tpins.update({x: "CODE_" + x for x in seg})
    part("svc", "U96", tm, "TM1650", SOIC16, tpins, bom="TM1650-SOP16-TA1809D"); c("100nF", AON)
    disp = box_symbol("DISPLAY_2DIGIT", [(1, "E"), (2, "D"), (3, "C"), (4, "G"), (5, "DP"), (6, "A"), (7, "B"), (8, "DIG2"), (9, "F"), (10, "DIG1")], ref="DS")
    dpins = {x: "CODE_" + x for x in seg}; dpins.update({"DIG1": "CODE_DIG1", "DIG2": "CODE_DIG2"})
    part("svc", "DS90", disp, "FJ3261AH", OWN + "Display_2x7seg_0.36in_10pin", dpins, bom="FJ3261AH")
    # recovery card
    part("svc", "J92", "Connector:Micro_SD_Card_Det1", "RECOVERY CARD", OWN + "microSD_TF-01A",
         {"DAT2": None, "DAT3/CD": "SD_CS", "CMD": "SD_MOSI", "VDD": AON, "CLK": "SD_SCK", "VSS": "GND", "DAT0": "SD_MISO", "DAT1": None,
          "DET": "SD_DET", "SHIELD": "GND"}, bom="TF-01A")
    c("10uF", AON); c("100nF", AON); r("10k", AON, "SD_CS"); r("10k", AON, "SD_MISO"); r("100k", AON, "SD_DET")
    # buttons and sensing
    for ref, name, net in (("SW92", "RECOVERY", "BTN_RECOVERY"), ("SW93", "RESET", "BTN_RESET")):
        r("10k", AON, net); c("100nF", net); button(ref, name, net)
    r("10k", "+1V2", "SENSE_1V2"); r("100k", "VIN_OR", "SENSE_VIN"); r("10k", "SENSE_VIN", "GND"); c("100nF", "SENSE_VIN")
    # lights: the controller's own, the always-on supply, and one per rail. A rail's light is a transistor
    # switched by the rail itself, so it shows the rail is present (above about 0.7 V) with no controller
    # at all; whether a rail is in range is what the monitors report.
    r("1k", "SVC_ALIVE", "LED_ALIVE"); led("ALIVE", "LED_ALIVE", "GND")
    r("1k", AON, "LED_AON"); led("+3V3_AON", "LED_AON", "GND")
    for rail in SVC_LIGHTS:
        t = rail.replace("+", "")
        r("100k" if rail == "VIN" else "10k", rail, "LED_%s_B" % t); r("1k", AON, "LED_%s_A" % t)
        led(rail, "LED_%s_A" % t, "LED_%s_K" % t)
        part("svc", "Q%d" % n["Q"], "Transistor_BJT:MMBT3904", "MMBT3904", SOT23, {"B": "LED_%s_B" % t, "E": "GND", "C": "LED_%s_K" % t}); n["Q"] += 1
    # The second expander: PCA9539 (NXP; address 11101 A1 A0, both low: 0x74). Its pins are inputs at power-on,
    # and every switch enable has 100k to ground, so with no controller every stretch of the bus is cut off.
    pins = {"V_{DD}": AON, "V_{SS}": "GND", "A0": "GND", "A1": "GND", "~{RESET}": "SVC_X2_RST", "SCL": "SVC_SCL", "SDA": "SVC_SDA",
            "~{INT}": "SVC_XINT"}
    pins.update({"IO%d_%d" % (i // 8, i % 8): None for i in range(16)})
    if len(SEGMENTS) + len(SVC_EXP2_FIXED) > 16: sys.exit("more bus stretches than the second expander has pins for")
    for i, (key, what) in enumerate(SEGMENTS): pins[exp2_pin(i)] = "SB_%s_EN" % key
    pins.update(dict(exp2_fixed()))
    part("svc", "U99", "Interface_Expansion:PCA9539xPW", "PCA9539", TSSOP24, pins, bom="PCA9539PW")
    c("100nF", AON); r("10k", AON, "SVC_X2_RST")
    # One 74LVC2G66 (two analog switches) per stretch, wired as on the card sheet: 1-2 data, 5-6 clock,
    # 7 and 3 the enables. 47k on the far side keeps a cut-off stretch idle.
    for i, (key, what) in enumerate(SEGMENTS):
        en, sda, scl = "SB_%s_EN" % key, "SB_%s_SDA" % key, "SB_%s_SCL" % key
        part("svc", "U%d" % (113 + i), "74xGxx:74LVC2G66", "74LVC2G66", "Package_SO:TSSOP-8_3x3mm_P0.65mm",
             {"1": "SVC_SDA", "2": sda, "7": en, "5": "SVC_SCL", "6": scl, "3": en, "8": AON, "4": "GND"}, bom="74LVC2G66DP,125")
        c("100nF", AON); r("100k", en, "GND"); r("47k", AON, sda); r("47k", AON, scl)
    # interrupt lines of the sheets that named their own: open drain, joined to the one line
    for net in XINT_JOIN: r("0R", net, "SVC_XINT")
    # Socket currents: ADS7830 (TI data sheet: eight inputs, 8 bits, its own 2.5 V reference, address
    # 10010 A1 A0, both low: 0x48) on its own stretch, because 0x48 to 0x4B are taken on other stretches.
    spins = {"CH%d" % i: "GND" for i in range(8)}
    for i, (ref, chip, rail) in enumerate(SENSE): spins["CH%d" % i] = "SNS_%s" % ref
    if MAIN: spins["CH%d" % len(SENSE)], spins["CH%d" % (len(SENSE) + 1)] = "N12_VS", "N12_IS"      # the -12 V rail's voltage and current
    spins.update({"GND": "GND", "REFin/REFout": "SNS_REF", "COM": "GND", "A0": "GND", "A1": "GND", "SCL": "SB_SNS_SCL", "SDA": "SB_SNS_SDA", "VDD": AON})
    part("svc", "U112", "Analog_DAC:ADS7830", "ADS7830", "Package_SO:TSSOP-16_4.4x5mm_P0.65mm", spins, bom="ADS7830IPWR")
    c("100nF", AON); c("100nF", "SNS_REF")
    # Secure store: ATECC608A in SOIC-8 (Microchip summary data sheet: 4 GND, 5 SDA, 6 SCL, 8 VCC, the rest
    # not connected; 2.0 to 5.5 V) on the bus itself.
    if MAIN:
        # Two PCF8574A on the bus itself (0x3A, 0x3B: A1 high; pin numbers are the KiCad symbol's, not re-read from NXP's
        # sheet). The first reads Cleo's and the third FPGA's DONE and INIT_B and pulls their PROGRAM_B low through
        # 1k (a port is a weak pull-up when high, so nothing is asserted at power-on). The second reads the service
        # panel's encoder and buttons and resets its display.
        for ref, a0, nets8 in (("U130", "GND", ["SVC_CL_DONE", "SVC_F3_DONE", "SVC_CL_INIT", "SVC_F3_INIT", "SVC_CL_PROGn", "SVC_F3_PROGn", None, None]),
                               ("U131", AON, ["PNL_ENC_A", "PNL_ENC_B", "PNL_ENC_SW", "PNL_BTN_A", "PNL_BTN_B", "PNL_OLED_RSTn", None, None])):
            xp = {"VDD": AON, "GND": "GND", "A0": a0, "A1": AON, "A2": "GND", "SCL": "SVC_SCL", "SDA": "SVC_SDA", "~{INT}": "SVC_XINT"}
            for k, net in enumerate(nets8): xp["P%d" % k] = net
            part("svc", ref, "Interface_Expansion:PCF8574AT", "PCF8574A", "Package_SO:SOIC-16W_7.5x10.3mm_P1.27mm", xp, bom="PCF8574AT/3,518")
            c("100nF", AON)
        for px in ("CL", "F3"):
            r("1k", "SVC_%s_DONE" % px, px + "_CFG_DONE"); r("1k", "SVC_%s_INIT" % px, px + "_CFG_INIT_B"); r("1k", "SVC_%s_PROGn" % px, px + "_CFG_PROGRAM_B")
        # Service panel header: display and controls on a cable, on the always-on supply. The display is an I2C
        # OLED module on the service bus; no panel drive circuit is drawn (no panel data sheet was read).
        part("svc", "J130", "Connector_Generic:Conn_02x07_Odd_Even", "Service panel", "Connector_IDC:IDC-Header_2x07_P2.54mm_Vertical",
             {"1": AON, "2": "GND", "3": "SVC_SCL", "4": "SVC_SDA", "5": "PNL_OLED_RSTn", "6": "GND", "7": "PNL_ENC_A", "8": "PNL_ENC_B",
              "9": "PNL_ENC_SW", "10": "GND", "11": "PNL_BTN_A", "12": "PNL_BTN_B", "13": "SVC_BEEP", "14": "GND"}, bom="IDC header 2x7")
    part("svc", "U111", "Security:ATECC608A-SSHDA", "ATECC608A", SOIC8,
         {"1": None, "2": None, "3": None, "7": None, "GND": "GND", "SDA": "SVC_SDA", "SCL": "SVC_SCL", "VCC": AON}, bom="ATECC608A-SSHDA-T")
    c("100nF", AON)
    # Service network port: W5500 (WIZnet data sheet v1.1.0, pin table). It shares the recovery card's SPI
    # lines with its own select. 12.4k 1 % from EXRES1 to ground, 4.7 uF at TOCAP, 10 nF at 1V2O, pin 23 to
    # ground, pins 38 to 42 left open, PMODE pins left to their pull-ups (111: all capable, auto-negotiation),
    # a 25 MHz crystal. Interrupt and reset are on the second expander. The analog supply comes through a bead.
    wp = {"TXN": "ETH_TXN", "TXP": "ETH_TXP", "RXN": "ETH_RXN", "RXP": "ETH_RXP", "AGND": "GND", "AVDD": "ETH_3V3A", "DNC": None,
          "EXRES1": "ETH_EXRES", "NC": None, "VBG": None, "TOCAP": "ETH_TOCAP", "1V2O": "ETH_1V2O", "23": "GND",
          "38": None, "39": None, "40": None, "41": None, "42": None, "SPDLED": None, "LINKLED": "ETH_LLNK", "DUPLED": None,
          "ACTLED": "ETH_LACT", "VDD": AON, "GND": "GND", "XI/CLKIN": "ETH_XI", "XO": "ETH_XO", "~{SCS}": "ETH_CSn", "SCLK": "SD_SCK",
          "MISO": "SD_MISO", "MOSI": "SD_MOSI", "~{INT}": "ETH_INTn", "~{RST}": "ETH_RSTn", "PMODE0": None, "PMODE1": None, "PMODE2": None}
    part("svc", "U110", "Interface_Ethernet:W5500", "W5500", "Package_QFP:LQFP-48_7x7mm_P0.5mm", wp, bom="W5500")
    part("svc", "L91", "Device:FerriteBead", "BLM18PG121", "Inductor_SMD:L_0603_1608Metric", {"1": AON, "2": "ETH_3V3A"}, bom="BLM18PG121SN1D")
    c("10uF", "ETH_3V3A"); c("100nF", "ETH_3V3A", count=6); c("100nF", AON)
    r("12k4", "ETH_EXRES", "GND"); c("4.7uF", "ETH_TOCAP"); c("10nF", "ETH_1V2O")
    r("10k", AON, "ETH_CSn"); r("10k", AON, "ETH_INTn"); r("10k", AON, "ETH_RSTn")
    part("svc", "Y91", "Device:Crystal_GND24", "25MHz", "Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm",
         {"1": "ETH_XI", "3": "ETH_XO", "G": "GND"}, bom="crystal 25MHz")
    c("18pF", "ETH_XI"); c("18pF", "ETH_XO"); r("1M", "ETH_XI", "ETH_XO")
    # line side, to a jack with its transformer inside (as remembered from WIZnet's reference schematic, to be
    # checked against it): 49.9 ohm from each line to the analog supply on the transmit pair and to a 10 nF
    # node on the receive pair, the transformer's center taps to the analog supply and to ground through 10 nF
    for net in ("ETH_TXP", "ETH_TXN"): r("49R9", net, "ETH_3V3A")
    for net in ("ETH_RXP", "ETH_RXN"): r("49R9", net, "ETH_RXC")
    c("10nF", "ETH_RXC"); c("10nF", "ETH_RCT")
    part("svc", "J94", "Connector:RJ45_Hanrun_HR911105A_Horizontal", "SERVICE NET", "Connector_RJ:RJ45_Hanrun_HR911105A_Horizontal",
         {"1": "ETH_TXP", "2": "ETH_TXN", "3": "ETH_RXP", "4": "ETH_3V3A", "5": "ETH_RCT", "6": "ETH_RXN", "7": None, "8": "GND",
          "9": "ETH_LEDG", "10": "ETH_LLNK", "11": "ETH_LACT", "12": "ETH_LEDY", "SH": "GND"}, bom="HR911105A")
    r("330R", AON, "ETH_LEDG"); r("330R", AON, "ETH_LEDY")

XINT_JOIN = []      # other sheets' own interrupt nets, filled as the sheet modules load

POWER_FLAGS = [("power", n) for n in ("+12V", "+12V_SL", "+3V3_PC", "-12V", "+1V0_MGT")] if MAIN else []
POWER_FLAGS += [("core", "GND"), ("core", "+5A"), ("core", "+5C"), ("core", "+5D"), ("core", "U20G_VCC"),
               ("core", "U22_VCC"), ("venus", "VCCIO_34"), ("venus", "VCCIO_35"),
               ("fpga", "MGTAVCC"), ("fpga", "MGTAVTT"), ("fpga", "VCCADC"), ("fpga", "MGTRREF_213"), ("fpga", "MGTRREF_216"),
               ("cleo", "CL_MGTAVCC"), ("cleo", "CL_MGTAVTT"), ("cleo", "CL_VCCADC"), ("cleo", "CL_MGTRREF_213"), ("cleo", "CL_MGTRREF_216"),
               ("f3", "F3_MGTAVCC"), ("f3", "F3_MGTAVTT"), ("f3", "F3_VCCADC"), ("f3", "F3_MGTRREF_213"), ("f3", "F3_MGTRREF_216"),
               ("power", "HUSB_VDD"), ("svc", "+3V3_AON"), ("svc", "VBUS_DBG"), ("svc", "RTC_VBAT"),
               ("power", "+5V"), ("power", "+3V3"), ("power", "+1V0"), ("power", "+1V8"), ("power", "+2V5"), ("power", "+1V2"),
               ("power", "VIN"), ("power", "VIN_OR"), ("power", "VIN_FUSED"), ("power", "VBUS_C"), ("power", "VBAT"), ("power", "VJACK"),
               ("svc", "ETH_3V3A")]

# ------------------------------------------------------------------------------------------
# The sheet modules in tools/jezebel_sheets: one file a sheet, loaded by path (never through sys.path:
# one of them is called io.py) in name order. Each gives KEY, TITLE, build(g) and the tables merged here.
# ------------------------------------------------------------------------------------------
MODULES, NOT_FITTED, MODULE_README, LCSC_CLASH = [], set(), [], []
CARD_MODULES = []   # loaded but not built in this mode
BUDGET_OUT = os.path.join(os.path.dirname(os.path.dirname(ROOT)), "temp", "jezebel", "budget.md")

# On the main board several sheets share one stretch of the service bus where their addresses differ, because the
# second expander (U99) has sixteen pins for stretch enables and its other lines.
STRETCH_ALIAS = {"MODEM": "AUDIO", "COMPUTE": "AUDIO", "PROTO": "IO", "STORE": "VIDEO", "CELL": "SNS"}

class SheetAccess:
    """What a sheet module's build() is handed: this generator, with one change. The sheet's parts on the
    service bus are put on the sheet's own stretch of it (SB_<KEY>_SDA and _SCL, behind a switch on the
    Service controller sheet), so equal addresses on different sheets never share a wire."""
    def __init__(self, mod): self._mod = mod; self._last = True; self.dropped = 0
    def __getattr__(self, name): return globals()[name]
    def part(self, sheet, ref, sym, value, fp, pins, bom=None):
        rule = MAIN_RULES.get(self._mod.KEY) if MAIN else None
        if rule:
            if ref in rule.get("keep", {}):
                m, keep = rule["keep"][ref], True
                def swap_net(k, v):
                    if "pin:" + k in m: return m["pin:" + k]
                    for pre, to in m.items():
                        if v and not pre.startswith("pin:") and v.startswith(pre): return to
                    return v
                pins = {k: swap_net(k, v) for k, v in pins.items()}
            else:
                sig = [v for v in pins.values() if v and v not in RAIL_NETS and not v.startswith("SVC_")]
                if not sig: keep = self._last
                elif "only" in rule: keep = any(v.startswith(rule["only"]) for v in sig)
                elif "drop" in rule: keep = not any(v.startswith(rule["drop"]) for v in sig)
                else: keep = True
            self._last = keep
            if not keep: self.dropped += 1; DROPPED_REFS.setdefault(self._mod.KEY, []).append(ref); return
            ren = rule.get("rename", {})
            pins = {k: ren.get(v, v) for k, v in pins.items()}
        seg = STRETCH_ALIAS.get(self._mod.KEY.upper(), self._mod.KEY.upper()) if MAIN else self._mod.KEY.upper()
        swap = {"SVC_SDA": "SB_%s_SDA" % seg, "SVC_SCL": "SB_%s_SCL" % seg}
        if any(v in swap for v in pins.values()) and seg not in dict(SEGMENTS):
            SEGMENTS.append((seg, "the %s sheet" % self._mod.TITLE))
        part(sheet, ref, sym, value, fp, {k: swap.get(v, v) for k, v in pins.items()}, bom)

def load_sheets():
    d = os.path.join(os.path.dirname(os.path.abspath(__file__)), "jezebel_sheets")
    flagged = {net for _, net in POWER_FLAGS}
    for fn in sorted(os.listdir(d)) if os.path.isdir(d) else []:
        if not fn.endswith(".py") or fn.startswith("_"): continue
        spec = importlib.util.spec_from_file_location("jezebel_sheet_" + fn[:-3], os.path.join(d, fn))
        m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
        if m.KEY in dict(SHEETS): sys.exit("two sheets called %s" % m.KEY)
        for k, v in getattr(m, "LCSC", {}).items():              # part numbers are taken from every module, built or not
            v = (v, None) if isinstance(v, str) else (v[0], v[1])
            if k in LCSC and LCSC[k][0] != v[0]: LCSC_CLASH.append((k, LCSC[k][0], v[0], m.TITLE)); continue    # the first one named is used
            if k not in LCSC or LCSC[k][1] is None: LCSC[k] = v
        main_only = getattr(m, "BOARD", "") == "main"
        if (MAIN and m.KEY not in MAIN_MODULES) or (not MAIN and main_only): CARD_MODULES.append(m); continue
        MODULES.append(m); SHEETS.append((m.KEY, m.TITLE))
        for k, v in getattr(m, "UNCONFIRMED", {}).items():
            if k not in LCSC: UNCONFIRMED.setdefault(k, v)
        for net in getattr(m, "POWER_FLAGS", []):
            if net not in flagged: flagged.add(net); POWER_FLAGS.append((m.KEY, net))
        NOT_FITTED.update(getattr(m, "NOT_FITTED", []))
        sig = dict(getattr(m, "SVC_SIGNALS", []))
        for net in sig:
            if net.endswith(("XINT", "XINTn", "INTn")) and net != "SVC_XINT": XINT_JOIN.append(net)
        MODULE_README.append((m.TITLE, list(getattr(m, "README", []))))
load_sheets()
if MAIN and any(m.KEY == "compute" for m in MODULES): SVC_EXP2_FIXED += ["CM_FAULT", "CM_HDMI_SEL"]
for _k in list(UNCONFIRMED):
    if _k in LCSC: del UNCONFIRMED[_k]

# The service bus, stretch by stretch. A stretch is joined to the controller by its switch (U99 sets it);
# the controller joins one at a time. Addresses on a stretch must differ from each other and from the
# parts on the bus itself, which answer whatever is joined. Kept by hand from the sheets and checked below.
STRETCH_MAP = {
    "SNS": [("0x48", "U112 ADS7830", "supply current of the five Atari sockets")],
    "AUDIO": [("0x42", "U3090 INA3221", "audio supplies"), ("0x43", "U3091 INA3221", "audio supplies")],
    "CARDS": [("0x21", "TCA9535", "slot 1 manager"), ("0x22", "TCA9535", "slot 2 manager"),
              ("0x23", "TCA9535", "card rails, M.2, and the two switches below"),
              ("0x61", "MCP4725", "programming voltage (moved from 0x60, the secure store's address)"),
              ("0x42, 0x43", "INA3221", "behind the sheet's monitor switch: slot supplies"),
              ("0x44-0x47, 0x4C-0x4E", "INA226", "behind the monitor switch: +12V, +9V, VPP, M.2 supplies"),
              ("0x48, 0x49, 0x4B", "ADS1115", "behind the monitor switch: negative rails"),
              ("0x50-0x56", "a card's ID chip", "behind each slot's ID switch, one slot at a time; 0x57 is the event log's")],
    "COMMS": [("0x21", "U6090 TCA9535", "port control"), ("0x42", "U6091 INA3221", "level bank"), ("0x43", "U6092 INA3221", "level bank, plug supply")],
    "IO": [("0x21", "U7000 TCA9535", "branch enables, fan and light control"),
           ("0x48, 0x49, 0x4A", "TMP102", "branch 1 (buffer U7001): board FPGA, module, power section"),
           ("0x4B", "U7013 ADS1115", "branch 1: thermistors"),
           ("0x38, 0x23, 0x18, 0x33", "AHT20, BH1750, LIS3DH, thermal-array header", "branch 2 (buffer U7002)"),
           ("0x4C, 0x42", "EMC2101, INA3221", "branch 3, one position of the 74HC4052 selector at a time: fans")],
    "CELL": [("0x43", "U10010 INA3221", "cellular card supply"), ("0x21", "U10011 TCA9535", "supply enable, faults, card configuration lines")],
    "PROTO": [("0x43", "INA3221", "prototyping area supplies")],
    "STORE": [("0x43", "U9010 INA3221", "card and SATA supplies"), ("0x22", "U9011 TCA9535", "holds, faults, card detect")],
    "USB": [("0x42", "U4050 INA3221", "port supplies"), ("0x43", "U4051 INA3221", "port supplies"), ("0x21", "U4052 TCA9535", "port control")],
    "VIDEO": [("0x42", "INA3221", "video supplies"), ("0x21", "TCA9535", "video port control")],
    "COMPUTE": [("0x44, 0x45", "INA226", "compute socket supplies"), ("0x21", "TCA9535", "compute socket control")],
    "PANEL": [("0x21", "TCA9535", "fan selector, front audio presence"), ("0x42, 0x43", "INA3221", "fan and front USB supplies"),
              ("0x4C", "EMC2101", "behind the fan selector, one position at a time: four fan controllers")],
    "SLOTS": [("0x21, 0x22, 0x23", "TCA9535", "managers of slots 1, 2 and 3"), ("0x75, 0x76", "PCA9539", "managers of slots 4 and 5"),
              ("0x77", "PCA9539", "M.2 sockets"), ("0x44, 0x45", "INA226", "M.2 supplies"),
              ("0x42", "INA3221", "behind each slot's monitor switch: that slot's +12 V, +5 V and +3.3 V"),
              ("0x50", "a card's ID chip", "behind each slot's ID switch, with the card's own parts")],
    "MODEM": [("0x10", "ES8388 codec", "telephone line audio (address select low; the address is from memory)"), ("0x50", "M24C02", "the modem circuit's ID memory")],
    "SLOTB": [("0x21, 0x22", "TCA9535", "managers of slots 6 and 7"),
              ("0x42", "INA3221", "behind each slot's monitor switch"), ("0x50", "a card's ID chip", "behind each slot's ID switch")],
}

def _addresses(text):
    out = []
    for piece in text.split(","):
        a, _, b = piece.strip().partition("-")
        out += list(range(int(a, 16), int(b or a, 16) + 1))
    return out

def check_bus():
    main = {}
    for a, what, use in SVC_BUS:
        for n in _addresses(a):
            if n in main: sys.exit("service bus: 0x%02X is both %s and %s" % (n, main[n], what))
            main[n] = what
    if MAIN:
        for member, to in STRETCH_ALIAS.items():
            if member in STRETCH_MAP and to in STRETCH_MAP and not STRETCH_MAP[to][-1][2].endswith("(%s sheet)" % member.lower()):
                STRETCH_MAP[to] = STRETCH_MAP[to] + [(a_, w_, u_ + " (%s sheet)" % member.lower()) for a_, w_, u_ in STRETCH_MAP[member]]
        for member in STRETCH_ALIAS: STRETCH_MAP.pop(member, None)
    for key, _ in SEGMENTS:
        if key not in STRETCH_MAP: sys.exit("no address list for the %s stretch of the service bus" % key)
        for a, what, use in STRETCH_MAP[key]:
            for n in _addresses(a):
                if n in main: sys.exit("service bus: 0x%02X on the %s stretch (%s) is also %s on the bus itself" % (n, key, what, main[n]))
    # inside a stretch, parts behind that sheet's own second switch or selector may repeat an address of
    # another branch; the sheets' own notes cover that, and a repeat on the same wire is checked here
    for key, rows in STRETCH_MAP.items():
        seen = {}
        for a, what, use in rows:
            if "behind" in use or "branch" in use: continue
            for n in _addresses(a):
                if n in seen: sys.exit("service bus: 0x%02X twice on the %s stretch" % (n, key))
                seen[n] = what

RATINGS = [("VIN", 4.5, "U73 fuse limit"), ("+5V", 5.0, "U74 TPS54560B"), ("+3V3", 2.0, "U77 SY8089A1"), ("+1V8", 2.0, "U76 SY8089A1"),
           ("+2V5", 2.0, "U78 SY8089A1"), ("+1V2", 2.0, "U79 SY8089A1"), ("+1V0", 2.0, "U75 SY8089A1"),
           ("+3V3_AON", 1.0, "U97 LMR38010"), ("+12V", 2.0, "TPS54560B on the card sheet, set for 2 A"),
           ("-12V", 0.3, "MC34063 on the card sheet"), ("-5V", None, "made on the card sheet"), ("+9V", None, "made on the card sheet")]

def budget_tables():
    """The three tables: pins asked of the two FPGAs, amps asked of each rail, the service bus addresses."""
    w = []
    if MAIN: return main_budget() + area_table() + rear_panel() + bus_table()
    kinds, soms = [], []
    for m in MODULES:
        for sig in getattr(m, "FPGA_SIGNALS", []):
            if sig[1] not in kinds: kinds.append(sig[1])
        for sig in getattr(m, "SOM_SIGNALS", []):
            if sig[1] not in soms: soms.append(sig[1])
    kinds.sort(); soms.sort()
    w.append("### Pins asked of the board FPGA\n")
    w.append("None of these is assigned: each is a named label on its sheet until the pin plan is decided. The numbers are\n"
             "counted from each sheet module's own list; the voltage is the one the module names.\n")
    w.append("| Sheet | " + " | ".join(kinds) + " | All |\n| --- |" + " --- |" * (len(kinds) + 1))
    tot = {k: 0 for k in kinds}
    for m in MODULES:
        row = {k: sum(1 for sig in getattr(m, "FPGA_SIGNALS", []) if sig[1] == k) for k in kinds}
        for k in kinds: tot[k] += row[k]
        w.append("| %s | %s | %d |" % (m.TITLE, " | ".join(str(row[k]) for k in kinds), sum(row.values())))
    w.append("| asked | %s | %d |" % (" | ".join(str(tot[k]) for k in kinds), sum(tot.values())))
    free33 = sum(t - u for b, t, u, sup, use in NOTES["budget"] if sup == "+3V3")
    free25 = sum(t - u for b, t, u, sup, use in NOTES["budget"] if sup == "+2V5")
    w.append("\nFree on the board FPGA after the bridge, configuration, service and link pins: %d pins in the 3.3 V banks,\n"
             "%d in the 2.5 V bank (bank 16, with the link), and %d transceiver lanes, none used. Asked for: %d ordinary pins\n"
             "(everything that is not a transceiver pin) against %d free.\n"
             % (free33, free25, NOTES["gtp"], sum(v for k, v in tot.items() if not k.startswith(("transceiver", "GTP"))), free33 + free25))
    fabric = [e for v in SOM_PINS.values() for e in v if re.match(r"IO\d+_", e)]
    mio = [e for v in SOM_PINS.values() for e in v if "MIO" in e]
    used = len(LINK_SOM) * 2 + sum(1 for e in SOM_SERVICE if re.match(r"IO\d+_", e))
    w.append("### Pins asked of the module\n")
    w.append("| Sheet | " + " | ".join(soms) + " | All |\n| --- |" + " --- |" * (len(soms) + 1))
    tot = {k: 0 for k in soms}
    for m in MODULES:
        row = {k: sum(1 for sig in getattr(m, "SOM_SIGNALS", []) if sig[1] == k) for k in soms}
        for k in soms: tot[k] += row[k]
        if sum(row.values()): w.append("| %s | %s | %d |" % (m.TITLE, " | ".join(str(row[k]) for k in soms), sum(row.values())))
    w.append("| asked | %s | %d |" % (" | ".join(str(tot[k]) for k in soms), sum(tot.values())))
    w.append("\nThe module's connectors carry %d FPGA pins, of which %d are used (the link and the console pair), leaving %d,\n"
             "and %d processor (MIO) pins, none used on this board yet. Whether a request is for an FPGA pin or a fixed\n"
             "processor pin is in each module's note, not in this count.\n" % (len(fabric), used, len(fabric) - used, len(mio)))
    w.append("### Amps asked of each rail\n")
    w.append("Each sheet's own estimate at the limits it sets, not a measurement. The five low rails are made from +5V, so\n"
             "their load is on +5V as well and is not added to it here; the base board's own load (the first six sheets) is\n"
             "not in the sum either.\n")
    rails = [r for r, _, _ in RATINGS]
    for m in MODULES:
        for r in getattr(m, "RAILS", {}):
            if r not in rails: rails.append(r)
    w.append("| Rail | " + " | ".join(m.TITLE for m in MODULES) + " | Asked | Source | Rating | |\n| --- |" + " --- |" * (len(MODULES) + 4))
    rating = {r: (a, src) for r, a, src in RATINGS}
    for r in rails:
        vals = [getattr(m, "RAILS", {}).get(r) for m in MODULES]
        if not any(vals): continue
        total = sum(v for v in vals if v)
        a, src = rating.get(r, (None, "not known"))
        verdict = "not known" if a is None else ("over" if total > a else "within")
        w.append("| %s | %s | %.2f | %s | %s | %s |" % (r, " | ".join("%.2f" % v if v else "" for v in vals), total, src,
                                                        "%.1f A" % a if a is not None else "not known", verdict))
    return w + bus_table()

def bus_table():
    w = []
    w.append("\n### Service bus addresses\n")
    w.append("On the bus itself, always answering:\n\n| Address | Part | Use |\n| --- | --- | --- |")
    for row in SVC_BUS: w.append("| %s | %s | %s |" % row)
    w.append("\nEach sheet's parts are on that sheet's own stretch of the bus, joined by a 74LVC2G66 on the Service controller\n"
             "sheet when U99 raises its enable. Every enable has 100k to ground. The controller joins one stretch at a time,\n"
             "so the same address on two stretches never shares a wire.\n\n| Stretch | U99 pin | Switch | Address | Part | Use |\n| --- | --- | --- | --- | --- | --- |")
    for i, (key, what) in enumerate(SEGMENTS):
        for a, part_, use in STRETCH_MAP[key]:
            w.append("| %s | %s | U%d | %s | %s | %s |" % (key, exp2_pin(i), 113 + i, a, part_, use))
    return w

DIFF33 = {}                 # net -> "TMDS" for the 3.3 V differential requests
CUT = {}                    # sheet key -> parts its main-board rule left out
ASSIGNED = []               # (sheet title, net, ball, pin name, bank) on the board FPGA
LANES = []                  # (quad, channel, use)
SOM_ASSIGNED, SOM_UNASSIGNED = [], []

def main_extras():
    """Main-board parts that belong on a module's sheet but are not in the module."""
    # SATA: the 7-contact data connector (S1 ground, S2 and S3 the pair the host transmits on, S4 ground, S5 and
    # S6 the pair it receives on, S7 ground: the Storage sheet's order). The drive's power comes from the PC
    # supply's own drive cable, so 12 V drives work and nothing here limits or reads the drive's current.
    part("store", "J9004", box_symbol("SATA_7P", [(i, "S%d" % i) for i in range(1, 8)], ref="J"), "SATA data", OWN + "SATA_7P_SATA-004-M07S1BY-B",
         {"S1": "GND", "S2": "STO_SATA_TXP_C", "S3": "STO_SATA_TXN_C", "S4": "GND", "S5": "STO_SATA_RXN_C", "S6": "STO_SATA_RXP_C", "S7": "GND"},
         bom="SATA-004-M07S1BY-B")

SPARES = []                 # (header, pin, net, ball, bank, supply): the third FPGA's spare lines
def f3_spares():
    """Every I/O pin of the third FPGA that no request took becomes a named spare line on a header, so none is
    left unassigned: 2 x 20 headers, pin 1 the bank supply, pins 2, 39 and 40 ground, 36 lines each, the 2.5 V
    banks' pins (in pair order) and the 3.3 V banks' on separate headers."""
    io, pins = FPS["f3"]["io"], FPS["f3"]["pins"]
    ref = 15900
    for supply, tag in (("+2V5", "A"), ("+3V3", "B")):
        free = [(b, e) for b in sorted(io, key=int) if F3_SUPPLY[b] == supply for e in io[b] if pins[e[3]] is None]
        for h in range(0, len(free), 36):
            hp = {"1": supply, "2": "GND", "39": "GND", "40": "GND"}
            for k in range(36):
                if h + k < len(free):
                    b, e = free[h + k]
                    net = "F3_SP%s%d" % (tag, h + k); pins[e[3]] = net; hp[str(3 + k)] = net
                    SPARES.append(("J%d" % ref, 3 + k, net, e[3], b, supply))
                else: hp[str(3 + k)] = None
            part("f3", "J%d" % ref, "Connector_Generic:Conn_02x20_Odd_Even", "Spare lines %s" % supply.replace("+", "").replace("V", "."),
                 "Connector_PinHeader_2.54mm:PinHeader_2x20_P2.54mm_Vertical", hp, bom="header 2x20")
            ref += 1

def is_clock_input(name, direction, note=""):
    """A requested signal is a clock coming into the FPGA when its sheet says so ("clock" in the direction, or
    clock-capable or MRCC in its note), or when it can be driven from outside ("in" or "io") and is named as a
    clock (_CLK, _BCLK, _BCK, _CK). A clock the FPGA only drives ("out") needs no clock-capable pin."""
    return ("clock" in direction or "clock-capable" in note or "MRCC" in note
            or (direction in ("in", "io") and re.search(r"_(CLK|BCLK|BCK|CK)$", name) is not None))

NO_PIN = []                 # (sheet title, net): requests with no pin anywhere; the budget says so
OVERFLOW = []               # (sheet title, net): Cleo requests that went to the module's free 3.3 V pins
def assign_pins(nets):
    """Give every FPGA request that exists on this board a real ball, on the FPGA its sheet belongs to.
    Differential requests go to whole pairs in a bank of the right supply (LVDS_25 in a 2.5 V bank, TMDS_33 in a
    3.3 V bank), plain 2.5 V requests to a 2.5 V bank, clocks coming in to clock-capable pins. The first FPGA's
    build stops if a bank group has no pin left. When Cleo's 3.3 V banks are full, the remaining plain 3.3 V
    requests go to the module's free 3.3 V FPGA pins (assign_som), and the build stops if those run out too."""
    cc = lambda name: "MRCC" in name or "SRCC" in name
    order = ("13", "14", "34", "16", "35", "15")
    def tools(fk):
        io, pins, sup = FPS[fk]["io"], FPS[fk]["pins"], SUPPLY_OF[fk]
        banks = lambda supply: [b for b in order if b in io and sup[b] == supply]
        def pair(base, title, supply, clock):
            for want in ((True,) if clock else (False, True)):
                for b in banks(supply):
                    byn = {}
                    for e in io[b]:
                        if e[0] and pins[e[3]] is None: byn.setdefault(e[0], {})[e[1]] = e
                    for k in sorted(byn):
                        if "P" in byn[k] and "N" in byn[k] and cc(byn[k]["P"][2]) == want:
                            for q in "PN":
                                pins[byn[k][q][3]] = "%s_%s" % (base, q); ASSIGNED.append((title, "%s_%s" % (base, q), byn[k][q][3], byn[k][q][2], b, fk))
                                if clock: CLOCK_IN[fk].add("%s_%s" % (base, q))
                            return
            sys.exit("%s: no %sdifferential pair left for %s: the %s banks are overcommitted" % (FPGA_NAME[fk], "clock-capable " if clock else "", base, supply))
        def single(net, title, clock, supply="+3V3"):
            for want in ((True,) if clock else (False, True)):             # a clock coming in takes a clock-capable P ball or the build stops
                for b in banks(supply):
                    for e in io[b]:
                        if pins[e[3]] is None and cc(e[2]) == want and (not (clock and want) or e[1] == "P"):
                            pins[e[3]] = net; ASSIGNED.append((title, net, e[3], e[2], b, fk))
                            if clock and not want: NOTES.setdefault("plain_clock", []).append(net)
                            return
            if fk == "cleo" and supply == "+3V3" and not clock: OVERFLOW.append((title, net)); return
            sys.exit("%s: no %s%s pin left for %s: those banks are overcommitted" % (FPGA_NAME[fk], "clock-capable " if clock else "", supply, net))
        return pair, single
    T = {fk: tools(fk) for fk in FPS if FPS[fk]}
    diff, one, lane_nets = [], [], set()
    single_names = {sig[0] for m in MODULES for sig in getattr(m, "FPGA_SIGNALS", []) if sig[0] in nets and "LVDS" not in sig[1] and "TMDS" not in sig[1]}
    for m in MODULES:
        for sig in getattr(m, "FPGA_SIGNALS", []):
            name, kind, direction = sig[0], sig[1], sig[2]
            if name not in nets: continue                      # not on this board (a cut part), or not a net at all
            fk = FPGA_OF.get(m.KEY, "fpga")
            for pre, to in FPGA_OF_NET.items():
                if name.startswith(pre): fk = to
            if fk not in T: fk = "fpga"
            if kind.startswith(("transceiver", "GTP", "MGT")): lane_nets.add(name); continue
            if "LVDS" in kind or "TMDS" in kind:
                base = name[:-2]
                if "TMDS" in kind: DIFF33[name] = "TMDS"
                if name.endswith("_P"): diff.append(("clock" not in direction, base, m.TITLE, "+2V5" if "LVDS" in kind else "+3V3", fk))
            else:
                clock = is_clock_input(name, direction, sig[3])
                if clock: CLOCK_IN[fk].add(name)
                elif name[-2:] in ("_P", "_N") and name[:-2] + "_P" in single_names and name[:-2] + "_N" in single_names:
                    # two plain lines named as the P and N of one thing (the display's low-power lines): on the P and N
                    # balls of one pair, so the names match the balls
                    if name.endswith("_P"): diff.append((True, name[:-2], m.TITLE, "+2V5" if kind.startswith("2V5") else "+3V3", fk))
                    continue
                one.append((not clock, name, m.TITLE, "+2V5" if kind.startswith("2V5") else "+3V3", fk))
    for plain, base, title, supply, fk in sorted(diff, key=lambda d: d[0]): T[fk][0](base, title, supply, not plain)
    for plain, name, title, supply, fk in sorted(one, key=lambda d: (d[0], d[3] != "+2V5")): T[fk][1](name, title, not plain, supply)
    # Transceivers: eight lanes in two quads on each FPGA. (FPGA, quad, channel, use, the FPGA transmits on, the FPGA receives on)
    plan = [("fpga", "213", 0, "M.2 drive", "CARD_M2M_TX", "CARD_M2M_RX"), ("fpga", "213", 1, "SATA", "STO_SATA_TX", "STO_SATA_RX"),
            ("fpga", "213", 2, "compute socket 1", "CM1_PCIE_RX_", "CM1_PCIE_TX_"), ("fpga", "213", 3, "slot 1", "SL1_TX_", "SL1_RX_"),
            ("fpga", "216", 0, "compute socket 2", "CM2_PCIE_RX_", "CM2_PCIE_TX_"), ("fpga", "216", 1, "slot 2", "SL2_TX_", "SL2_RX_"),
            ("fpga", "216", 2, "slot 3", "SL3_TX_", "SL3_RX_"), ("fpga", "216", 3, "link to Cleo", "XL_A2C_LANE_", "XL_C2A_LANE_"),
            ("cleo", "213", 0, "link to the first FPGA", "XL_C2A_LANE_", "XL_A2C_LANE_"), ("cleo", "213", 1, "link to the third FPGA", "XL_C2T_LANE_", "XL_T2C_LANE_"),
            ("cleo", "213", 2, "free", None, None), ("cleo", "213", 3, "free", None, None),
            ("cleo", "216", 0, "free", None, None), ("cleo", "216", 1, "free", None, None),
            ("cleo", "216", 2, "free", None, None), ("cleo", "216", 3, "free", None, None),
            ("f3", "213", 0, "link to Cleo", "XL_T2C_LANE_", "XL_C2T_LANE_"), ("f3", "213", 1, "slot 4", "SL4_TX_", "SL4_RX_"),
            ("f3", "213", 2, "slot 5", "SL5_TX_", "SL5_RX_"), ("f3", "213", 3, "slot 6", "SL6_TX_", "SL6_RX_"),
            ("f3", "216", 0, "free", None, None), ("f3", "216", 1, "free", None, None),
            ("f3", "216", 2, "free", None, None), ("f3", "216", 3, "free", None, None)]
    def lane_net(base, q):
        for cand in (base + q, base + "_" + q):                     # SL1_TX_P, STO_SATA_TXP, CARD_M2M_TX_P, CM1_PCIE_RX_P
            if cand in nets: return cand
        return base + q
    for fk, quad, ch, use, tx, rx in plan:
        if fk not in T: continue
        pins, ball = FPS[fk]["pins"], {name: number for unit, number, name, *_ in FPS[fk]["sp"]}
        if tx is None: LANES.append((fk, quad, ch, use)); continue
        ok = []
        for d, base in (("TX", tx), ("RX", rx)):
            for q in "PN":
                net = lane_net(base.rstrip("_"), q)
                if base.startswith("XL_"): net = base + q; pins[ball["MGTP%s%s%d_%s" % (d, q, ch, quad)]] = net; ok.append(True); continue   # FPGA to FPGA, direct
                if net in nets: pins[ball["MGTP%s%s%d_%s" % (d, q, ch, quad)]] = net; lane_nets.discard(net); ok.append(True)
                else: ok.append(False)
        LANES.append((fk, quad, ch, use if all(ok) else "free (%s is not on this board)" % use))
    pins, ball = FPS["fpga"]["pins"], {name: number for unit, number, name, *_ in FPS["fpga"]["sp"]}
    for quad, n in (("213", 1), ("216", 2)):
        for q in "PN":
            net = "CM%d_PCIE_CLK_%s" % (n, q)
            if net in nets: pins[ball["MGTREFCLK0%s_%s" % (q, quad)]] = net; lane_nets.discard(net)
    if lane_nets: sys.exit("transceiver nets with no lane: %s" % sorted(lane_nets))
    if FPS["f3"]: f3_spares()
    NOTES["budget"] = [(b, len(FP["io"][b]), sum(1 for e in FP["io"][b] if FP["pins"][e[3]] is not None), BANK_SUPPLY[b], BANK_USE[b]) for b in sorted(FP["io"], key=int)]
    if FPS["cleo"]:
        io, pins = FPS["cleo"]["io"], FPS["cleo"]["pins"]
        NOTES["budget_cleo"] = [(b, len(io[b]), sum(1 for e in io[b] if pins[e[3]] is not None), CLEO_SUPPLY[b], CLEO_USE[b]) for b in sorted(io, key=int)]
    if FPS["f3"]:
        io, pins = FPS["f3"]["io"], FPS["f3"]["pins"]
        NOTES["budget_f3"] = [(b, len(io[b]), sum(1 for e in io[b] if pins[e[3]] is not None), F3_SUPPLY[b], F3_USE[b]) for b in sorted(io, key=int)]

PKG_PINS = os.path.join(ROOT, "data", "xc7a100tfgg676_pins.tsv")
CLOCK_IN = {"fpga": set(), "cleo": set(), "f3": set()}     # nets that are clocks coming into that FPGA
PIN_CHECK = {}
def check_pins():
    """Pin legality against AMD's package table (data/xc7a100tfgg676_pins.tsv: ball, bank, function), not against
    names kept here: the symbol's pin name must be the table's function for every ball; every net pair X_P / X_N
    on I/O balls of one FPGA must sit on the P and N balls of one pair of one bank; every clock coming in must be
    on a clock-capable ball (MRCC or SRCC), a single line on the P side. The build stops on any fault."""
    table = {}
    for line in open(PKG_PINS):
        if line.startswith("#") or not line.strip(): continue
        ball, bank, fn = line.rstrip("\n").split("\t"); table[ball] = fn
    faults, pairs, clocks = [], 0, 0
    for fk in FPS:
        if not FPS[fk]: continue
        pins = FPS[fk]["pins"]
        for unit, number, name, *_ in FPS[fk]["sp"]:
            if number in table and table[number] != name: faults.append("%s ball %s: the symbol says %s, the package table %s" % (FPGA_NAME[fk], number, name, table.get(number)))
        at = {net: ball for ball, net in pins.items() if net and table.get(ball, "").startswith("IO_")}
        for net, ball in sorted(at.items()):
            if net.endswith("_P") and net[:-2] + "_N" in at:
                pairs += 1
                a = re.fullmatch(r"IO_L(\d+)P_.*_(\d+)", table[ball]); b = re.fullmatch(r"IO_L(\d+)N_.*_(\d+)", table[at[net[:-2] + "_N"]])
                if not (a and b and a.groups() == b.groups()):
                    faults.append("%s: %s on %s (%s) and %s on %s (%s) are not the P and N of one pair" % (FPGA_NAME[fk], net, ball, table[ball], net[:-2] + "_N", at[net[:-2] + "_N"], table[at[net[:-2] + "_N"]]))
        for net in sorted(CLOCK_IN[fk]):
            if net not in at: faults.append("%s: clock input %s is on no I/O ball" % (FPGA_NAME[fk], net)); continue
            clocks += 1
            fn = table[at[net]]
            lone = not (net.endswith(("_P", "_N")) and (net[:-2] + "_P") in at and (net[:-2] + "_N") in at)
            if not re.search(r"[MS]RCC", fn) or (lone and not re.fullmatch(r"IO_L\d+P_.*", fn)):
                faults.append("%s: clock input %s is on %s (%s), not a clock-capable ball" % (FPGA_NAME[fk], net, at[net], fn))
    PIN_CHECK.update(pairs=pairs, clocks=clocks, faults=faults)
    print("pin check: %d pairs, %d clock inputs, %d faults" % (pairs, clocks, len(faults)))
    for f in faults: print("  " + f)
    if faults and not os.environ.get("JEZEBEL_PIN_REPORT_ONLY"): sys.exit("pin check failed")

def assign_som(nets):
    """The module's pins: 3.3 V requests go to its bank 34 and then bank 13 FPGA pins, the USB host
    transceiver to the processor pins its ULPI port is fixed to. Anything else is listed as not assigned."""
    free, mio = [], {}
    for ref in sorted(SOMP):
        p, ent = SOMP[ref]
        for i, e in enumerate(ent):
            m = re.match(r"IO(13|34)_", e)
            if m and p[str(i + 1)] is None: free.append((0 if m.group(1) == "34" else 1, ref, i + 1, e))
            m = re.match(r"PS_MIO(\d+)/", e)
            if m: mio[int(m.group(1))] = (ref, i + 1, e)
    free.sort()
    for m in MODULES:
        ulpi = getattr(m, "_ULPI_MIO", {})
        for sig in getattr(m, "SOM_SIGNALS", []):
            name, kind = sig[0], sig[1]
            if name not in nets: continue
            if name.startswith("USB_HOST_") and name[9:] in ulpi and ulpi[name[9:]] in mio:
                ref, n, e = mio[ulpi[name[9:]]]
            elif name == "USB_HOST_RESET_N":
                # a free processor pin of bank 501 (1.8 V, the transceiver's own I/O supply). MIO53, else MIO52: kept
                # clear of MIO46 to MIO51, which the radio socket's SDIO would need. The module's own use of the pin
                # is NOT checked (its schematic was not read): to be confirmed against ALINX's AC7Z020 documents.
                pick = next((k for k in (53, 52, 47, 46) if k in mio and SOMP[mio[k][0]][0][str(mio[k][1])] is None), None)
                if pick is None: sys.exit("module: no free bank 501 processor pin for USB_HOST_RESET_N")
                ref, n, e = mio[pick]
            elif kind.startswith("3V3"):
                if not free: sys.exit("module: no 3.3 V FPGA pin left for %s: banks 34 and 13 are overcommitted" % name)
                _, ref, n, e = free.pop(0)
            else: SOM_UNASSIGNED.append((m.TITLE, name, kind)); continue
            SOMP[ref][0][str(n)] = name; SOM_ASSIGNED.append((m.TITLE, name, ref, n, e))
    for name in ("REF10_ZQ",):                               # the time base: the reference in (the sync pulse is the first FPGA's)
        if name in nets and free:
            _, ref, n, e = free.pop(0); SOMP[ref][0][str(n)] = name; SOM_ASSIGNED.append(("Second FPGA (Cleo) and reference clock", name, ref, n, e))
    for title, name in OVERFLOW:
        if not free: NO_PIN.append((title, name)); continue      # reported loudly in the budget: an open question, not a pass
        _, ref, n, e = free.pop(0); SOMP[ref][0][str(n)] = name; SOM_ASSIGNED.append((title + " (overflow from Cleo)", name, ref, n, e))
    NOTES["som_free"] = len(free)

RATINGS_MAIN = [("+12V", 10.0, "fuse F51, 10 A; two 24-pin contacts at 6 A (assumed)"),
                ("+12V_SL", 40.0, "fuses F54 and F56, 20 A each, one per 8-pin connector; eight contacts at 6 A (assumed)"),
                ("+5V", 25.0, "fuse F52, 25 A; five 24-pin contacts at 6 A (assumed) are 30 A"), ("+3V3_PC", 20.0, "fuse F53, 20 A; four 24-pin contacts are 24 A"),
                ("-12V", 0.3, "a PC supply's -12 V is usually 0.3 to 0.8 A (from memory); fuse F55 is 0.5 A"),
                ("+3V3", 6.0, "U77 TPS56628 from +12V"), ("+1V8", 2.0, "U76 SY8089A1 from +5V"), ("+2V5", 6.0, "U78 TPS56628 from +12V"), ("+1V2", 2.0, "U79 SY8089A1 from +5V"),
                ("+1V0", 6.0, "U75 TPS56628 from +12V"), ("+1V0_MGT", 2.0, "U87 SY8089A1 from +5V"), ("+3V3_AON", 1.0, "U97 LMR38010 from the standby 5 V")]

def main_budget():
    w = ["### Board FPGA pins, by bank\n", "Every request of a sheet on this board has a ball. The build stops if a bank group runs out.\n",
         "| Bank | Supply | Pins | Used | Free | Use |\n| --- | --- | --- | --- | --- | --- |"]
    for b, total, used, supply, use in NOTES["budget"]: w.append("| %s | %s | %d | %d | %d | %s |" % (b, supply, total, used, total - used, use))
    w.append("| all | | %d | %d | %d | |" % (sum(b[1] for b in NOTES["budget"]), sum(b[2] for b in NOTES["budget"]), sum(b[1] - b[2] for b in NOTES["budget"])))
    if NOTES.get("budget_cleo"):
        w.append("\n### Cleo (second FPGA) pins, by bank\n\n| Bank | Supply | Pins | Used | Free | Use |\n| --- | --- | --- | --- | --- | --- |")
        for b, total, used, supply, use in NOTES["budget_cleo"]: w.append("| %s | %s | %d | %d | %d | %s |" % (b, supply, total, used, total - used, use))
        bc = NOTES["budget_cleo"]
        w.append("| all | | %d | %d | %d | |" % (sum(b[1] for b in bc), sum(b[2] for b in bc), sum(b[1] - b[2] for b in bc)))
        w.append("\n%d plain 3.3 V requests did not fit Cleo's 3.3 V banks and are on the module's free 3.3 V FPGA pins%s\n"
                 % (len(OVERFLOW), (": " + ", ".join("`%s`" % n for _, n in OVERFLOW) + ".") if OVERFLOW else "."))
    if NOTES.get("budget_f3"):
        w.append("\n### Third FPGA pins, by bank\n\n| Bank | Supply | Pins | Used | Free | Use |\n| --- | --- | --- | --- | --- | --- |")
        bc = NOTES["budget_f3"]
        for b, total, used, supply, use in bc: w.append("| %s | %s | %d | %d | %d | %s |" % (b, supply, total, used, total - used, use))
        w.append("| all | | %d | %d | %d | |\n" % (sum(b[1] for b in bc), sum(b[2] for b in bc), sum(b[1] - b[2] for b in bc)))
    if NO_PIN:
        w.append("**NOT ASSIGNED: %d requests have no pin.** Cleo's 3.3 V banks and the module's free 3.3 V pins are both full. These nets "
                 "are labels only and the board is over its pin budget by this many until something is decided: %s.\n"
                 % (len(NO_PIN), ", ".join("`%s`" % n for _, n in NO_PIN)))
    if NOTES.get("plain_clock"): w.append("Clock inputs on a pin that is not clock-capable, because none was left: " + ", ".join("`%s`" % n for n in NOTES["plain_clock"]) + ".\n")
    w.append("\n### FPGA pins, by sheet\n\n| Sheet | FPGA | 2.5 V pins | 3.3 V pair pins | 3.3 V single | All |\n| --- | --- | --- | --- | --- | --- |")
    keys = []
    for a in ASSIGNED:
        if (a[0], a[5]) not in keys: keys.append((a[0], a[5]))
    sup = lambda a: SUPPLY_OF[a[5]][a[4]]
    for t, fk in keys:
        mine = [a for a in ASSIGNED if a[0] == t and a[5] == fk]
        lv = sum(1 for a in mine if sup(a) == "+2V5"); td = sum(1 for a in mine if sup(a) == "+3V3" and "TMDS" in DIFF33.get(a[1], ""))
        w.append("| %s | %s | %d | %d | %d | %d |" % (t, FPGA_NAME[fk], lv, td, len(mine) - lv - td, len(mine)))
    w.append("| all sheets | | | | | %d |" % len(ASSIGNED))
    w.append("\nBefore these, on the first FPGA the bus bridge, configuration, service, reference, module link and FPGA link pins take %d;\n"
             "on Cleo, configuration, the 50 MHz clock and the FPGA link take %d.\n"
             % (sum(b[2] for b in NOTES["budget"]) - sum(1 for a in ASSIGNED if a[5] == "fpga"),
                sum(b[2] for b in NOTES.get("budget_cleo", [])) - sum(1 for a in ASSIGNED if a[5] == "cleo")))
    if SPARES:
        w.append("### Third FPGA spare lines\n\n%d pins no request took, each a named line on a header of the Third FPGA sheet "
                 "(pin 1 the bank supply; 2, 39 and 40 ground).\n\n| Header | Pin | Net | Ball | Bank | Supply |\n| --- | --- | --- | --- | --- | --- |" % len(SPARES))
        for row in SPARES: w.append("| %s | %d | `%s` | %s | %s | %s |" % row)
        w.append("")
    w.append("### Transceiver lanes\n\n| FPGA | Quad | Lane | Use |\n| --- | --- | --- | --- |")
    for fk, quad, ch, use in LANES: w.append("| %s | %s | %d | %s |" % (FPGA_NAME[fk], quad, ch, use))
    w.append("\nEvery one of our six slots has a lane; the PC card slot's four lanes are compute socket 2's. Reference clocks: each compute socket's PCIE1 clock goes to input 0 of the first FPGA's\n"
             "quad its lane is in, and the M.2 slot on socket 1 and the PC card slot take the clock of the module port they are on.\n"
             "The board's own 100 MHz lane reference (Cleo sheet): U170 (PI6C557-05B, a 25 MHz crystal, no spread) makes four HCSL pairs;\n"
             "three feed an LMK00334 each (four HCSL pairs) and the fourth goes to the M.2 drive socket.\n")
    w.append("| Source | Output | Goes to |\n| --- | --- | --- |")
    w.append("| U170 | CLK3 | M.2 drive socket (`CARD_M2M_REFCLK`) |")
    for g, ref, outs in LANE_REF_TREE:
        for name, out in zip(("A0", "A1", "B0", "B1"), outs):
            to = "not used (left open)" if out is None else ("%s, quad %s, reference input %d, through 100 nF" % (FPGA_NAME[out[0]], out[1], dict(LANE_REF[out[0]])[out[1]])
                                                               if isinstance(out, tuple) else "slot %s (`%s`)" % (out[2], out))
            w.append("| %s (from U170 CLK%d) | %s | %s |" % (ref, g, name, to))
    w.append("\nAll of it is one frequency, 100 MHz. **SATA is not settled by this:** a 7-series GTP usually runs SATA from 150 MHz, and whether\n"
             "the SATA lane can run from 100 MHz was not checked (AMD UG482 not read). Cleo's and the third FPGA's quad 216 have no lane and no clock.\n"
             "Jitter of the two-stage tree against a PCI Express limit was not worked out. The generator and buffers draw up to %.2f A from +3V3 (data sheet maximums).\n" % LANE_REF_AMPS)
    w.append("### Module pins\n")
    by = {}
    for t, name, ref, n, e in SOM_ASSIGNED: by.setdefault(t, []).append(e)
    w.append("| Sheet | Pins given | Of which processor (MIO) |\n| --- | --- | --- |")
    for t in by: w.append("| %s | %d | %d |" % (t, len(by[t]), sum(1 for e in by[t] if "MIO" in e)))
    w.append("\n%d of the module's bank 34 and bank 13 FPGA pins are left free. Bank 13's supply is fixed on the module and is taken\n"
             "to be 3.3 V (from memory of the maker's manual, not checked).\n" % NOTES.get("som_free", 0))
    if SOM_UNASSIGNED:
        w.append("Not assigned (a 1.8 V request, or one that needs a fixed processor pin not chosen yet): "
                 + ", ".join("`%s`" % n for _, n, _ in SOM_UNASSIGNED) + ".\n")
    w.append("### Amps asked of each rail\n")
    w.append("Each sheet's own estimate at the limits it sets, not a measurement, and not the expected load: the slot figures are\n"
             "all six slots and the PC card slot at their switch limits at once. The column \"FPGAs\" is the three FPGAs and the parts beside them,\n"
             "**assumed, not from AMD's data sheet (DS181 could not be fetched) or its power estimator**: per FPGA %.1f A core, %.2f A auxiliary, %.1f A a 3.3 V bank,\n"
             "%.1f A a 2.5 V bank, %.2f A on each transceiver supply; plus the lane clock tree and the flashes on +3V3. On +12V and +5V that column is the\n"
             "low-rail converters' input current at these loads (88 %% and 85 %% efficiency assumed). The Atari sockets, the module and the bus bridge are still not in the sum.\n"
             % (FPGA_EST["core"], FPGA_EST["aux"], FPGA_EST["bank33"], FPGA_EST["bank25"], FPGA_EST["mgtavcc"]))
    def rails_of(m):
        rule = MAIN_RULES.get(m.KEY, {})
        r = dict(rule.get("rails", getattr(m, "RAILS", {})))
        return {rule.get("rename", {}).get(k, k): v for k, v in r.items()}
    rails = [r for r, _, _ in RATINGS_MAIN]
    w.append("| Rail | " + " | ".join(m.TITLE for m in MODULES) + " | FPGAs | Asked | Rating | From | |\n| --- |" + " --- |" * (len(MODULES) + 5))
    own = own_loads()
    low = {r: own.get(r, 0.0) + sum(rails_of(m).get(r) or 0 for m in MODULES) for r in own}
    volts = {n: float(v) for n, v, *_ in LOW_RAILS}
    own["+12V"] = sum(volts[n] * low[n] for n, v, u, *_ in LOW_RAILS if u in BIG_RAILS) / 0.88 / 12.0
    own["+5V"] = sum(volts[n] * low[n] for n, v, u, *_ in LOW_RAILS if u not in BIG_RAILS) / 0.85 / 5.0
    NOTES["low_rail_asked"] = low
    for r, a, src in RATINGS_MAIN:
        vals = [rails_of(m).get(r) for m in MODULES] + [own.get(r)]
        total = sum(v for v in vals if v)
        w.append("| %s | %s | %.2f | %.1f A | %s | %s |" % (r, " | ".join("%.2f" % v if v else "" for v in vals), total, a, src, "over" if total > a else "within"))
    return w

# Rear-panel connectors on the main board: (what, width along the edge in mm, estimated from the part's footprint or its usual size)
REAR = [("Two joystick ports (DE-9, side by side)", 62), ("SIO", 28), ("Monitor DIN", 21), ("HDMI out", 16), ("HDMI in", 16),
        ("Network jack with two USB, compute socket 1", 18), ("Network jack, compute socket 2", 17), ("Service network jack", 17),
        ("USB host, stacked pair x2", 30), ("USB-C device port", 10), ("USB-C recovery, compute sockets x2", 20), ("USB 3, compute sockets x2", 30),
        ("Composite in and out (RCA x2)", 24), ("Analog RGB in and out (two connectors)", 50), ("Line in, line out, S/PDIF optical in and out", 48),
        ("MIDI in and out (DIN-5 x2)", 42), ("RS-232 (DE-9)", 31), ("RS-422/485 and current loop (terminal blocks)", 35),
        ("Telephone line (RJ11)", 14), ("Compute HDMI", 16), ("Antenna jacks: FujiNet, Wi-Fi 6, cellular x2, GNSS", 50)]
REAR_WINDOW = 158.75
def rear_panel():
    w = ["\n### Rear panel\n",
         "Widths are estimates, to the nearest connector body, not measured from footprints. The rear window of an ATX case is %.2f mm wide\n"
         "and about 44 mm high, so connectors can stack two high where a stacked part exists; none is chosen here except as drawn.\n" % REAR_WINDOW,
         "| Connector | Width, mm | Running total |\n| --- | --- | --- |"]
    run = 0
    for what, mm in REAR:
        run += mm; w.append("| %s | %d | %d%s |" % (what, mm, run, "" if run <= REAR_WINDOW else " (past the window)"))
    w.append("\nAll of it side by side is %d mm against %.0f mm: about %.1f windows' worth. The Atari connectors, HDMI out, the network jacks and\n"
             "USB fit in the window in one row (the first rows above); everything from the first line marked past the window has to stack above\n"
             "another connector, go on a case-bracket plate in a slot position on a cable from a header, or go to the front bay. Which goes where\n"
             "is a question for the owner; nothing has been moved.\n" % (run, REAR_WINDOW, run / REAR_WINDOW))
    return w

_AREA = {}
def footprint_area(fp):
    """mm2 of a footprint: its front courtyard's bounding box, or its pads' if it has none. None if the file is not found."""
    if fp in _AREA: return _AREA[fp]
    lib, _, name = fp.partition(":")
    path = os.path.join(HW, lib + ".pretty", name + ".kicad_mod") if lib == NAME else os.path.join("/usr/share/kicad/footprints", lib + ".pretty", name + ".kicad_mod")
    area = None
    if name and os.path.exists(path):
        text = open(path).read()
        xs, ys = [], []
        for blk in re.findall(r"\((?:fp_line|fp_rect|fp_poly|fp_circle)\b(?:[^()]|\((?:[^()]|\([^()]*\))*\))*\)", text):
            if "CrtYd" not in blk: continue
            for x, y in re.findall(r"\((?:start|end|xy|center)\s+(-?[\d.]+)\s+(-?[\d.]+)\)", blk): xs.append(float(x)); ys.append(float(y))
        if not xs:
            for x, y, w, h in re.findall(r"\(pad\b[^\n]*?\(at\s+(-?[\d.]+)\s+(-?[\d.]+)[^)]*\)\s*\(size\s+([\d.]+)\s+([\d.]+)\)", text.replace("\n", " ")):
                xs += [float(x) - float(w) / 2, float(x) + float(w) / 2]; ys += [float(y) - float(h) / 2, float(y) + float(h) / 2]
        if xs: area = (max(xs) - min(xs)) * (max(ys) - min(ys))
    _AREA[fp] = area
    return area

BOARD_MM2 = 304.8 * 330.2        # E-ATX (SSI EEB), 12 x 13 inches; the specification was not fetched: size and hole count from memory
# Keep-outs on the top side, estimates: seven slot connectors (six of ours and the PC card slot) with the strip a card's edge and bracket need (7 x 20.3 x 100),
# the module (60 x 35 counted once: parts fit under it only on the back), two compute modules (2 x 70 x 45), twelve mounting holes (from memory).
KEEPOUT_MM2 = 7 * 20.3 * 100 + 60 * 35 + 2 * 70 * 45 + 12 * 80
def area_table():
    w = ["\n### Placement area estimate\n",
         "The sum of each part's footprint courtyard (bounding box), by sheet, from the footprint files. It is not a placement: parts need\n"
         "routing room around them, usually taken as two to three times their own area on a dense board. Not fitted parts are counted.\n",
         "| Sheet | Parts | Footprints found | Courtyard area, mm2 |\n| --- | --- | --- | --- |"]
    tot = found = parts = 0.0
    for key, title in SHEETS:
        mine = [p for p in PARTS if p[0] == key]
        a = [footprint_area(p[4]) for p in mine]
        got = [x for x in a if x is not None]
        w.append("| %s | %d | %d | %.0f |" % (title, len(mine), len(got), sum(got)))
        tot += sum(got); found += len(got); parts += len(mine)
    w.append("| all | %d | %d | %.0f |" % (parts, found, tot))
    usable = 2 * BOARD_MM2 - KEEPOUT_MM2
    w.append("\nThe E-ATX board is %.0f mm2 a side, %.0f mm2 on two sides. Less the slot strips, the modules and the mounting holes on the top side\n"
             "(%.0f mm2, estimated) that leaves %.0f mm2. The parts' own area is %.0f mm2: **%.0f %% of the two-sided area** before any routing room;\n"
             "at two and a half times its own area a part would need %.0f mm2, which is %.0f %% of it. %d parts have no footprint file and are not in the sum.\n"
             "Through-hole sockets and connectors occupy both sides, which this does not count twice.\n"
             % (BOARD_MM2, 2 * BOARD_MM2, KEEPOUT_MM2, usable, tot, 100 * tot / usable, 2.5 * tot, 250 * tot / usable, parts - found))
    return w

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
    if key in LCSC:
        if LCSC[key][1] is None: return LCSC[key][0], "JLCPCB part, stock not recorded"
        return LCSC[key][0], "JLCPCB part, %d in stock on 2026-12-11" % LCSC[key][1]
    if key in UNCONFIRMED: return "unconfirmed", UNCONFIRMED[key]
    return "unconfirmed", "not looked up"

# ------------------------------------------------------------------------------------------
# Schematic
# ------------------------------------------------------------------------------------------
def title_block(page_title):
    return ["title_block", ["title", Q(TITLE)], ["rev", Q(REV)], ["company", Q("fujibench.com")],
            ["comment", "1", Q(page_title)],
            ["comment", "2", Q("Jezebel, stage 4 of the schematic; see hardware/jezebel/README.md")],
            ["comment", "3", Q("Generated by tools/make_jezebel.py")]]

def make_sheet(out, key, page_title, root, sheet_uuid, resolved, WIDTH=900.0):
    count = [0]
    def uid():
        count[0] += 1
        return Q(str(uuid.uuid5(NS, "%s sch %d" % (key, count[0]))))
    lib_symbols, items, seen = ["lib_symbols"], [], set()
    pos = {"x": 30.0, "y": 40.0, "shelf": 0.0}
    hidden = ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]
    LABEL = {0: (180, "right"), 180: (0, "left"), 90: (270, "right"), 270: (90, "left")}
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
                up = 22.86 if any(p[5] == 270 for p in mine) else 0.0     # clear of the labels on pins along the top
                over = -body_top(sdef) - top                              # a body drawn well above its top pin
                if over < -5.0: up = max(up, -over)
                ref_at = (["at", num(sx), num(sy + top - 6.35 - up), "0"], ["at", num(sx), num(sy + top - 3.81 - up), "0"])
                ref_font = FONT
            else:
                ref_at = (["at", num(sx + 2.54), num(sy - 1.27), "0"], ["at", num(sx + 2.54), num(sy + 1.27), "0"])
                ref_font = ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "left"]]
            fitted = not ref.startswith("#")
            inst = ["symbol", ["lib_id", Q(symname)], ["at", num(sx), num(sy), "0"], ["unit", str(unit)],
                    ["exclude_from_sim", "no"], ["in_bom", "yes" if fitted else "no"], ["on_board", "yes"], ["dnp", "yes" if ref in NOT_FITTED else "no"],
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
    return n, pos["y"] + pos["shelf"] + 40.0

# Checks the build fails on (added 2026-12-11 after faults were found in the exported netlist).
# WAIVED: net -> reason. A waived net is printed with its reason on every build and listed in the README.
OPEN = "OPEN, not a pass: "
WAIVED = {"-5V": "the -5 V rail has no load on this board; its fuse's far end is the rail's only pin",
          "AUD_FP_SENSE1": "front audio header jack-sense contact, unused: no jack detection is drawn",
          "AUD_FP_SENSE2": "front audio header jack-sense contact, unused", "AUD_FP_SENSE_SEND": "front audio header jack-sense contact, unused"}
for _n in (1, 2):
    for _k in range(4):
        for _l in ("CLK", "D0", "D1"):
            for _q in "PN": WAIVED["CM%d_CSI%d_%s_%s" % (_n, _k, _l, _q)] = OPEN + "camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched)"
    for _q in ("DP", "DM"): WAIVED["CM%d_USB2_%s" % (_n, _q)] = OPEN + "the socket's second USB 2.0 port is a host port of the compute module: it cannot go on a hub's downstream port, and what it should reach (a socket, a hub of its own, a device) is the owner's choice"
for _x in ("SDIO_CLK", "SDIO_CMD", "SDIO_D0", "SDIO_D1", "SDIO_D2", "SDIO_D3", "SDIO_RSTn", "UART_TXD", "UART_RXD", "UART_RTS", "UART_CTS"):
    WAIVED["CARD_M2E_" + _x] = OPEN + "the radio socket's 1.8 V SDIO and UART lines have no module pin: bank 501 processor pins are not assigned for them yet"
CONTROLLERS = ("fpga", "cleo", "f3", "venus", "svc")
def check_nets(nets):
    """(1) every signal a sheet asks of an FPGA, the module or the service controller reaches a controller sheet;
    (2) no net has a single endpoint. Both stop the build unless the net is in WAIVED."""
    sheet_of = {p[1]: p[0] for p in PARTS}
    asked, unreached = 0, []
    for m in MODULES:
        for attr in ("FPGA_SIGNALS", "SOM_SIGNALS", "SVC_SIGNALS"):
            for sig in getattr(m, attr, []):
                name = sig[0]
                if name not in nets: continue                     # the part that carries it is not on this board
                asked += 1
                if not any(sheet_of[ref] in CONTROLLERS for ref, _ in nets[name]): unreached.append((m.KEY, attr, name))
    single = sorted(n for n, pins in nets.items() if len(pins) == 1)
    bad1 = [u for u in unreached if u[2] not in WAIVED]; bad2 = [n for n in single if n not in WAIVED]
    NOTES["checks"] = (asked, len(unreached), len(bad1), len(single), len(bad2))
    print("net checks: %d requested signals, %d not on a controller sheet (%d waived); %d single-endpoint nets (%d waived)"
          % (asked, len(unreached), len(unreached) - len(bad1), len(single), len(single) - len(bad2)))
    for n in sorted(WAIVED):
        if n in nets: print("  waived: %s: %s" % (n, WAIVED[n]))
    if os.environ.get("JEZEBEL_CHECK_REPORT"):
        for u in bad1: print("  UNREACHED %s %s %s" % u)
        for n in bad2: print("  SINGLE %s %s" % (n, sorted(nets[n])))
        return
    if bad1: sys.exit("requested signals that reach no controller sheet: " + ", ".join("%s (%s)" % (u[2], u[0]) for u in bad1))
    if bad2: sys.exit("nets with a single endpoint: " + ", ".join(bad2))

def make_schematic(out):
    core(); venus(); bridge(); fpga(); power()
    if MAIN: fpga("cleo"); fpga("f3")
    for m in MODULES:
        acc = SheetAccess(m); m.build(acc)
        if acc.dropped: CUT[m.KEY] = acc.dropped
    if MAIN: main_extras()
    check_bus()
    svc()
    nets, resolved = netlist()
    if MAIN:
        assign_pins(nets); check_pins(); assign_som(nets)
        nets, resolved = netlist()
        check_nets(nets)
        open(os.path.join(os.path.dirname(os.path.abspath(out)), "SLOTS.md"), "w").write(
            next(m for m in MODULES if m.KEY == "slots").slots_md())
    POWER_FLAGS[:] = [(sh, n) for sh, n in POWER_FLAGS if n in nets and sh in dict(SHEETS)]
    d = os.path.dirname(os.path.abspath(out))
    root = str(uuid.uuid5(NS, "root"))
    hidden_no = ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "left", "bottom"]]
    sheets, counts = [], []
    for i, (key, page_title) in enumerate(SHEETS):
        su = str(uuid.uuid5(NS, "sheet " + key))
        fname = "%s-%s.kicad_sch" % (NAME, key)
        for width in (900.0, 1200.0, 1500.0, 1800.0):          # a long sheet gets a wider page, so no page is taller than wide
            n, height = make_sheet(os.path.join(d, fname), key, page_title, root, su, resolved, width)
            if height <= width + 30.0: break
        used = {net for net, pins in nets.items() if any(ref in {p[1] for p in PARTS if p[0] == key} for ref, _ in pins)}
        counts.append((page_title, fname, n, len(used)))
        x, y = 40.0 + 85.0 * (i // 6), 40.0 + 30.0 * (i % 6)          # six to a column, clear of the title block and inside the page
        sheets.append(["sheet", ["at", num(x), num(y)], ["size", "70", "20"],
                       ["stroke", ["width", "0.1524"], ["type", "solid"]], ["fill", ["color", "0", "0", "0", "0.0000"]],
                       ["uuid", Q(su)],
                       ["property", Q("Sheetname"), Q(page_title), ["at", num(x), num(y - 0.7), "0"], hidden_no],
                       ["property", Q("Sheetfile"), Q(fname), ["at", num(x), num(y + 20.6), "0"],
                        ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "left", "top"], ["hide", "yes"]]],
                       ["instances", ["project", Q(NAME), ["path", Q("/" + root), ["page", Q(str(i + 2))]]]]])
    sch = ["kicad_sch", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")],
           ["uuid", Q(root)], ["paper", Q("A3")], title_block("Sheets"), ["lib_symbols"]] + sheets + [
           ["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    open(out, "w").write(dump(sch) + "\n")
    lib = ["kicad_symbol_lib", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")]] + [
        BOX[k] for k in sorted(BOX)]
    open(os.path.join(d, NAME + ".kicad_sym"), "w").write(dump(lib) + "\n")
    open(os.path.join(d, "sym-lib-table"), "w").write(
        '(sym_lib_table\n  (version 7)\n  (lib (name "%s")(type "KiCad")(uri "${KIPRJMOD}/%s.kicad_sym")'
        '(options "")(descr "Sockets and connectors drawn by tools/make_jezebel.py"))\n)\n' % (NAME, NAME))
    open(os.path.join(d, "fp-lib-table"), "w").write(
        '(fp_lib_table\n  (version 7)\n  (lib (name "%s")(type "KiCad")(uri "${KIPRJMOD}/%s.pretty")'
        '(options "")(descr "Footprints fetched for Jezebel; see FOOTPRINTS.md"))\n)\n' % (NAME, NAME))
    open(os.path.join(d, NAME + ".kicad_pro"), "w").write(
        json.dumps({"meta": {"filename": NAME + ".kicad_pro", "version": 3},
                    "schematic": {"page_layout_descr_file": "fujibench.kicad_wks"}}, indent=2) + "\n")
    shutil.copyfile(os.path.join(ROOT, "hardware", "atari800xl", "fujibench.kicad_wks"), os.path.join(d, "fujibench.kicad_wks"))
    write_readme(os.path.join(d, "README.md"), counts, nets)
    if os.path.isdir(os.path.dirname(BUDGET_OUT)):
        open(BUDGET_OUT, "w").write("# Jezebel budgets\n\nWritten by tools/make_jezebel.py.\n\n" + "\n".join(budget_tables()) + "\n")
    for page_title, fname, n, m in counts: print("%s (%s): %d parts, %d nets" % (page_title, fname, n, m))
    print("%s: %d parts, %d nets" % (out, len(PARTS), len(nets)))

def write_readme(path, counts, nets):
    w = []
    w.append("# Jezebel\n")
    w.append("Our 130XE-compatible main board: the five large chips in sockets, the 130XE's own video, keyboard,\n"
             "controller, SIO, cartridge and ECI circuits, and an FPGA module in place of the RAM, ROM, decoding\n"
             "and clock parts. This file is written by `tools/make_jezebel.py`; do not edit it by hand.\n")
    w.append("Stage 3 holds the schematic only (`jezebel.kicad_sch` and one file per sheet). There is no board yet.\n")
    if MAIN:
        w.append("**This is the E-ATX main board** (305 x 330 mm, a PC case and a PC power supply), complete on its own: the Atari\n"
                 "core, three FPGAs, the Zynq module, the service controller, storage, USB with the on-board FujiNet and the\n"
                 "ESP32-C6 radio, video in and out, sound, serial ports and the level bank, the cellular socket, the telephone\n"
                 "line and modem, the headers, lights, sensors and receiver, the prototype area, two compute sockets and the\n"
                 "headers a PC case plugs into. The six card slots (`SLOTS.md`) and the PC card slot are for expansion only. The first FPGA (U60)\n"
                 "has the Atari side, the module link, the slots, storage and the compute sockets; the second, Cleo (U62), has\n"
                 "the outside world. They are joined by six 2.5 V lines and one transceiver lane, and share one JTAG chain and\n"
                 "the 10 MHz reference. Not on this board: the instrument network ports and SFP cage (cut from the Serial\n"
                 "sheet by net prefix; they are the card **Lacey**), and the card-only modules (%s).\n"
                 "`python3 tools/make_jezebel.py sch <file> --all` still builds the earlier everything-on-one-board\n"
                 "schematic with its own DC inputs, kept so that nothing is deleted. **This board is a PC motherboard: its\n"
                 "only power input is the PC supply** (the 24-pin connector and two 8-pin 12 V connectors).\n" % (", ".join(sorted(m.KEY for m in CARD_MODULES)) or "none"))
        if CUT: w.append("Sheet modules cut down for the main board (parts left out): %s. The rules are `MAIN_RULES` in the generator.\n"
                         % ", ".join("%s %d" % (k, CUT[k]) for k in sorted(CUT)))
    w.append("## Sheets\n\n| Sheet | File | Parts | Nets |\n| --- | --- | --- | --- |")
    for t, f, n, m in counts: w.append("| %s | `%s` | %d | %d |" % (t, f, n, m))
    w.append("\n## 130XE parts left out\n\nThe netlist is `data/atari130xe_board.json` (C070067).\n\n| Parts | Why |\n| --- | --- |")
    by = {}
    for r, v, why in NOTES["dropped"]: by.setdefault(why, []).append("%s (%s)" % (r, v) if v else r)
    for why, refs in by.items(): w.append("| %s | %s |" % (", ".join(refs), why))
    w.append("\n## 130XE parts kept\n\n%d parts, with the 130XE's reference numbers and nets: %s.\n" % (
        len(NOTES["kept"]), ", ".join(r for r, _ in NOTES["kept"])))
    w.append("Through-hole parts became surface-mount ones of the same value; the 2N3904s became MMBT3904, the MPSA55\n"
             "an MMBTA56, the 74LS08 a 74HCT08. J9 is new: a header with the RF modulator's five pins and ground.\n"
             "SALLY's pin 38 is named VSS: it is ground in the netlist and in the bench's pin table.\n")
    w.append("## Pins left open\n")
    if NOTES["orphans"]:
        w.append("These pins sat alone on a net once the parts above were gone, and are marked not connected:\n")
        w.append(", ".join("%s pin %s (%s)" % o for o in NOTES["orphans"]) + ".\n")
    else:
        w.append("None: no kept pin was left alone on a net once the parts above were gone.\n")
    w.append("## Bus bridge\n\n| Part | 5 V net | 3.3 V net | Use |\n| --- | --- | --- | --- |")
    for row in NOTES["bridge"]: w.append("| %s | `%s` | `%s` | %s |" % row)
    w.append("\n`VD_DIR` high sends the 3.3 V side onto the data bus; `VD_OEn` and `VOUT_OEn` are pulled high, so the bridge\n"
             "drives nothing until the FPGA is running. %d signals cross it, all on the board FPGA.\n" % (len(NOTES["bridge"]) + 3))
    w.append("## Composite video\n")
    w.append("The 130XE makes composite inside its RF modulator can: luma with sync goes in on the can's pin 2 (Q3's\n"
             "emitter), chroma on pin 3, and composite comes out on pin 5 to the monitor jack (traced in the netlist).\n"
             "With the can gone, U50 (LMH6643) and R900-R907 do that job. **This mixer is ours, not Atari's.** Its two\n"
             "gains are set from the 130XE's own output resistors so the composite pin carries the same share of luma\n"
             "and chroma as the luma and chroma pins do (0.60 and 0.33 into 75 ohms). The 2.0 V reference is estimated\n"
             "from signal levels worked out from the resistor ladder, not measured. Take R907 off to use a modulator\n"
             "on J9 instead.\n")
    w.append("## Board FPGA pins\n\nXC7A100T-2FGG676I, from KiCad's symbol for this device and package: %d I/O pins in six banks and\n"
             "%d transceivers (two quads). All of its banks are of the 3.3 V-capable kind.\n" % (sum(b[1] for b in NOTES["budget"]), NOTES["gtp"]))
    w.append("| Bank | Supply | Pins | Used | Free | Use |\n| --- | --- | --- | --- | --- | --- |")
    for b, total, used, supply, use in NOTES["budget"]: w.append("| %s | %s | %d | %d | %d | %s |" % (b, supply, total, used, total - used, use))
    w.append("| all | | %d | %d | %d | |" % (sum(b[1] for b in NOTES["budget"]), sum(b[2] for b in NOTES["budget"]),
                                             sum(b[1] - b[2] for b in NOTES["budget"])))
    w.append("\nThe link to the module is eight differential pairs (LVDS_25): a clock and three data pairs each way, the\n"
             "clock received on a clock-capable pair at both ends. That is the fewest pairs that give each direction its\n"
             "own clock and more than one data lane; the protocol is not designed. The module's bank 35 runs at 2.5 V for it.\n")
    w.append("Clocks the FPGA makes in place of the dropped oscillators: `COLOR_OSC` (GTIA's oscillator input, 3.579545 MHz\n"
             "on NTSC, a quarter of Y61) and `PAL` (GTIA pin 16). GTIA still makes the fast clock for ANTIC, and ANTIC the\n"
             "processor clock, as on the 130XE. The PAL frequencies (3.546894 and 4.433619 MHz) have no oscillator yet.\n")
    w.append("Reset: `RST_TRIG` recharges the 130XE's own reset timer through D700, so the NE555 resets the machine and\n"
             "lets it go on its usual timing.\n")
    w.append("## Power rails\n\n| Rail | Voltage | Source | Limit | Load |\n| --- | --- | --- | --- | --- |")
    rows = RAILS_NOTE
    if MAIN:
        rows = [("+12V", "12 V", "the PC supply's 24-pin connector, fuse F51 (15 A), 2 milliohm shunt", "12 A: two contacts at 6 A (assumed)", "the two compute sockets' converters, fans"),
                ("+12V_SL", "12 V", "the PC supply's 8-pin 12 V connector, fuse F54 (15 A), 2 milliohm shunt", "15 A fuse", "the seven slots' +12 V"),
                ("+5V", "5.0 V", "the 24-pin connector, fuse F52 (15 A), 2 milliohm shunt", "15 A fuse", "the Atari chips, the module, the five low rails, USB, slots"),
                ("+3V3_PC", "3.3 V", "the 24-pin connector, fuse F53 (15 A), 2 milliohm shunt", "15 A fuse", "slots and the M.2 sockets only"),
                ("-12V", "-12 V", "the 24-pin connector, 0.5 A resettable fuse, 0.5 ohm sense", "about 0.3 A from a PC supply (from memory)", "slots"),
                ("+3V3_AON", "3.3 V", "LMR38010 from the standby 5 V through a 1.1 A resettable fuse", "1 A converter rating", "service controller and everything it watches with"),
                ("+1V0", "1.0 V", "TPS56628 (U75) from +12V", "6 A converter rating (limit 6.6 A at least)", "core and block RAM of the three FPGAs: 4.5 A assumed (1.5 A each; DS181 not read, estimator not run)"),
                ("+1V8", "1.8 V", "SY8089A1 (U76) from +5V, after +1V0", "2 A rating", "FPGA auxiliary and XADC, 0.75 A assumed, and the sheets' 0.52 A"),
                ("+3V3", "3.3 V", "TPS56628 (U77) from +12V, after +1V8", "6 A rating", "ten 3.3 V FPGA banks (1.0 A assumed), flashes, oscillators, the lane clock tree (0.55 A) and the sheets' loads at their limits: see the budget"),
                ("+2V5", "2.5 V", "TPS56628 (U78) from +12V, after +1V8", "6 A rating", "eight 2.5 V FPGA banks (1.6 A assumed), the two reference fan-outs, the level bank"),
                ("+1V2", "1.2 V", "SY8089A1 (U79) from +5V, after +1V8", "2 A rating", "the transceivers' termination supply MGTAVTT, through a bead and capacitors at each FPGA: 0.75 A assumed; 10 mA of display pull-ups"),
                ("+1V0_MGT", "1.0 V", "SY8089A1 (U87) from +5V, with +1V2", "2 A rating", "the transceivers' MGTAVCC only, through a bead and capacitors at each FPGA: 0.75 A assumed")]
    for row in rows: w.append("| `%s` | %s | %s | %s | %s |" % row)
    w.append("\nOrder: 5 V, then +1V0, then +1V8, then +3V3, +2V5, +1V2%s together.\n" % (" and +1V0_MGT" if MAIN else ""))
    w.append("### Where the power sheet's values come from\n\nData sheets read on 2026-12-11.\n\n| Part | Values | Source |\n| --- | --- | --- |")
    for row in POWER_SOURCES:
        if MAIN and row[0].startswith(("U70", "U71", "Q50", "U73", "U74", "D51", "U81")): continue
        w.append("| %s | %s | %s |" % row)
    if MAIN:
        w.append("| J50, J53 | the 24-pin and 8-pin pinouts; 6 A a contact | **from memory** of the ATX12V and EPS12V specifications |")
        w.append("| U84 INA226 | A1 and A0 to SCL: address 0x4F | TI INA226 data sheet, table 6-2, as remembered |")
        w.append("\n**PC supply.** The board's own +3V3 (FPGA banks and logic) is still made here from +5V, after +1V0 and +1V8, so\n"
                 "the FPGA's supply order does not depend on the PC supply's; the PC supply's 3.3 V (`+3V3_PC`) feeds only the slots\n"
                 "and the M.2 sockets. The supply is started by Q50 on PS_ON#, whose gate is pulled up from the standby rail: with no\n"
                 "service controller the board starts when the supply's own switch is on. `HOLD_VIN` high stops the supply;\n"
                 "`HOLD_5V` does nothing on this board. PWR_OK is read on U93 (`VIN_PG`) through the buffer U86. The case's power switch is an input to the\n"
                 "controller (`BTN_POWER`, U93 P13) and does nothing by itself. Read back: +12 V, +5 V and +3.3 V at the connector\n"
                 "(U81), +1V0, +1V8 and +3V3 (U82), the 8-pin 12 V (U84), -12 V voltage and current (U112 inputs 5 and 6).\n"
                 "**Not read: +2V5, +1V2 and +1V0_MGT currents.** There is no -5 V: a card that needs it makes it.\n")
        w.append("**12 V budget.** The 24-pin connector's two +12 V contacts (12 A at the assumed 6 A each) carry the two compute\n"
                 "sockets (about 7.4 A with both at 40 W) and the four fans (3.2 A at their fuses): 10.6 A. The slots' +12 V is\n"
                 "the 8-pin connector's, through one 15 A fuse: each slot may take 5 A, so three slots at full load use all of\n"
                 "it. The limits are ceilings, not expected loads; the service controller must refuse a set of cards whose ID\n"
                 "records ask for more than the fuse gives. A larger fuse or a second 8-pin connector is an open choice.\n")
    if not MAIN: w.append("\n**Input range.** 6.4 to 27 V: on above 6.36 V, off above 27.1 V (26.5 V at the low end of the fuse's\n"
             "threshold), back on under 25.3 V. A full six-cell pack (25.2 V) runs, which meets the specification's 26 V.\n"
             "The fuse (TPS16630), the ideal diodes and their FETs and the 5 V converter are 60 V parts or better, above the\n"
             "battery surge diode's 45.4 V clamp, and so is the always-on converter (LMR38010, 80 V).\n")
    if not MAIN: w.append("**Inputs.** J50 (XT60, `VBAT`), J52 (a 5.5 mm barrel jack with a 2.5 mm pin, center positive, PJ-002BH, `VJACK`)\n"
             "and J51 (USB-C) each have their own surge diode and ideal diode (LM74700 with an AON7264E) into `VIN_OR`, so\n"
             "any of them may be plugged in together: the highest feeds the board and none feeds another. The reference\n"
             "supply is a 24 V 5 A brick (Mean Well GST120A24-P1M, 2.5 mm plug). The jack is rated 24 V and 5 A, so inputs\n"
             "above 24 V belong on the XT60.\n")
    if not MAIN: w.append("**Input current.** The INA3221's inputs are rated 26 V, under this input's range, so the input shunt is gone\n"
             "(a 0 ohm link is in its place) and U81's first channel is unused. The fuse's IMON pin puts 0.558 V per amp on\n"
             "`VIN_IMON` (27.9 uA per amp into 20k; 2.5 V at the 4.5 A limit), read by the service controller's GPIO28.\n"
             "It reads nothing while the fuse is off.\n")
    if not MAIN: w.append("**USB-C.** The board asks a USB-C PD source for 15 V at 3 A. On a source that offers 5 V only, the fuse's\n"
             "6.36 V turn-on threshold is never reached: the board does not start, and nothing works around that.\n")
    w.append("Still estimated on this sheet: every load current; the 20 mR and 10 mR shunt values; the 50 V rating written on the input capacitors (chosen for 27 V working, not taken from a part); the two-transistor\n"
             "sequencer's resistor values; the decoupling counts at the FPGA.\n")
    w.append("## Protection on the outside connectors\n")
    w.append("D920 and up: one half of a PESD15VS2UT (C3011176; two diodes to ground, 15 V stand-off, 100 nA leakage at\n"
             "15 V and 85 pF by the stock listing) on each of these %d pins:\n" % len(NOTES["guard"]))
    by = {}
    for ref, pin, net in NOTES["guard"]: by.setdefault(ref, []).append("%s (`%s`)" % (pin, net))
    for ref in GUARDED: w.append("- %s: pins %s" % (ref, ", ".join(by.get(ref, []))))
    if MAIN and CART_PINS:
        w.append("**The cartridge port is a cable header, JA4, and it is not a drive port.** The cartridge socket itself is on a\n"
                 "front drive-bay board (a separate board, not drawn), joined by a standard 80-wire, 40-pin drive cable. The\n"
                 "pins follow what the cable fixes: 2, 19, 22, 24, 26, 30 and 40 are ground (the ATA pin list, **from memory, not\n"
                 "re-read**), 20 is the key, 28 and 34 carry nothing because some cables cut or ground them. The lines the main\n"
                 "board drives have 33 ohm in series at the header; the data lines and the lines the cartridge drives are\n"
                 "direct, as on the cartridge port before, and want their series resistors on the front board. Nothing detects\n"
                 "what is plugged in: a disk drive on this cable, or this cable on a PC, is simply wrong and is not protected.\n")
        w.append("| Pin | Signal | 33 ohm | Pin | Signal | 33 ohm |\n| --- | --- | --- | --- | --- | --- |")
        cp = {i: (n, d) for i, n, d in CART_PINS}
        for i in CART_GND: cp[i] = ("GND", False)
        for i in CART_SKIP: cp[i] = ("no pin (key)" if i == 20 else "not used", False)
        for i in range(1, 40, 2):
            a_, b_ = cp.get(i, ("not used", False)), cp.get(i + 1, ("not used", False))
            w.append("| %d | %s | %s | %d | %s | %s |" % (i, a_[0], "yes" if a_[1] else "", i + 1, b_[0], "yes" if b_[1] else ""))
        w.append("\nThe cartridge port has 28 signals and the cable leaves 29 pins, so +5 V has the pins left over.")
        w.append("%d pins carry +5 V. **The front controller header, J12** (2x10), carries both controller ports for the same\n"
                 "front board, wired straight across the rear plugs: odd pins 1 to 17 are port 1's pins 1 to 9, even pins 2 to\n"
                 "18 are port 2's, 19 and 20 are ground. Two sticks plugged into the same port front and rear fight each other,\n"
                 "as they would on any machine wired this way.\n" % sum(1 for _, n, _ in CART_PINS if n == "+5V"))
    w.append("\nWhy a real peripheral cannot tell: nothing is in series, and nothing clamps to a supply, so the diodes do\n"
             "nothing between 0 and 15 V except add 85 pF and their leakage. On the paddle pins (5 and 9 of J5 and J6) 85 pF\n"
             "sits beside the 130XE's 47 nF timing capacitor, under 0.2 %; the leakage at 5 V is below the listed 100 nA at\n"
             "15 V, which across a 1 megohm paddle would be 0.1 V at the very worst. That last figure is the one to measure.\n"
             "No fuse or current limit is added to the 5 V pins of the controller ports or SIO: a short there pulls the\n"
             "rail down as on a 130XE. Left bare: the two audio pins (a diode to ground would clip a signal that swings\n"
             "below ground), every supply and ground pin, and the cartridge and ECI connectors (the processor bus).\n"
             "The diode's pin numbers are as remembered, not from a data sheet read today.\n")
    w.append("## Service controller\n")
    w.append("U90 is an RP2040 (C2040) with its own flash and 12 MHz crystal. It was picked because it is cheap and well\n"
             "stocked, has a USB device port and a ROM loader that takes firmware over USB with a blank flash (hold SVC BOOT\n"
             "while it starts), and open debug-probe firmware for JTAG, SWD and serial already exists for it. It runs from\n"
             "`+3V3_AON`, a small converter (U97) fed from `VIN_OR`, the joined inputs ahead of the fuse, so it stays up\n"
             "when the fuse or any rail is off, and needs neither FPGA.\n")
    w.append("| Pin | Net | Use |\n| --- | --- | --- |")
    for g, net, use in SVC_GPIO: w.append("| GPIO%d | `%s` | %s |" % (g, net, use))
    w.append("\nAll 30 pins are used. The slower lines are on a port expander:\n\n| Expander pin | Net |\n| --- | --- |")
    for p, net in SVC_EXP: w.append("| %s | %s |" % (p, "`%s`" % net.replace("_R", "") if net else "free"))
    w.append("\nService bus (I2C, 3.3 V, always on):\n\n| Address | Part | Use |\n| --- | --- | --- |")
    for row in SVC_BUS: w.append("| %s | %s | %s |" % row)
    w.append("\nSecond expander U99 (PCA9539, 0x74):\n\n| Pin | Net |\n| --- | --- |")
    for i, (key, what) in enumerate(SEGMENTS): w.append("| %s | `SB_%s_EN`: joins %s to the bus |" % (exp2_pin(i), key, what))
    for p, net in exp2_fixed(): w.append("| %s | `%s` |" % (p, net))
    w.append("\nMoved to make room on the RP2040 for the service network select (GPIO16), the unfitted CAN pair (GPIO2, GPIO3),\n"
             "the light chain (GPIO24) and the beeper (GPIO25):\n\n| Line | Was on | Now on |\n| --- | --- | --- |")
    for row in svc_moved(): w.append("| %s | %s | %s |" % row)
    w.append("\nThe buttons and DONE are now read over the bus, a few milliseconds later than before; the console select\n"
             "lines have 100k to ground, so with no controller the console is on the board FPGA.\n")
    w.append("**Service network.** U110 is a W5500 on the recovery card's SPI lines with its own select, a 25 MHz crystal\n"
             "and jack J94 (HR911105A, transformer inside). Pins and the EXRES1, TOCAP, 1V2O and PMODE connections are from\n"
             "WIZnet's data sheet v1.1.0; the 49.9 ohm line terminations and center-tap connections are as remembered from\n"
             "WIZnet's reference schematic and are not checked against it.\n")
    w.append("**Secure store.** U111 is an ATECC608A (SOIC-8, pins from Microchip's summary data sheet) on the bus itself.\n"
             "Its address, 0x60, is the factory default as remembered; the summary data sheet does not print it.\n")
    w.append("**Socket currents.** Each of the five Atari sockets has a 50 milliohm resistor in its supply pin's feed (%s)\n"
             "with an INA180A3 across it (U51 to U55, gain 100: 5 V per amp) into U112, an ADS7830 on its own stretch of the\n"
             "bus. A chip drawing 150 mA sees 7.5 mV less supply; nothing else about the socket changes. The reading stops\n"
             "at 0.5 A (the converter's 2.5 V reference). The amplifiers run from the always-on supply.\n"
             % ", ".join("%s %s from `%s`" % (ref, chip, rail) for ref, chip, rail in SENSE))
    w.append("\n**What it can hold off.** Each hold net drives a transistor that pulls one enable low:\n\n| Hold | Stops |\n| --- | --- |")
    for hold, node, what in HOLDS: w.append("| `%s` | %s |" % (hold, what))
    w.append("\n**With no controller.** Every hold gate has 100k to ground and the expander's pins are inputs at power-on, so\n"
             "with U90 or U93 missing, blank or in reset no hold is active and the rails start by themselves in the order\n"
             "above, from the same chain as before (the three last rails now have an enable each, all fed from +1V8). The\n"
             "PROGRAM_B and PS_POR_B transistors are off the same way, JTAG belongs to the J60 header, and the board FPGA\n"
             "configures from its flash. Lost without the controller: the console selector, the start-up code, the log,\n"
             "the clock, recovery from the card and the power report. The rail lights still work.\n")
    w.append("**With a controller.** It can stop any rail or the whole board, let them go in any order no faster than\n"
             "the chain allows, and power-cycle one rail. It cannot start a rail the chain is not ready to start.\n")
    w.append("**Power good.** The SY8089A1 has no power-good pin. The controller reads the fuse's PG (`VIN_PG`), each power\n"
             "monitor's power-valid output (`PV_A`: +5V, +3V3; `PV_B`: +1V0, +1V8, +2V5; limits set over the bus), every\n"
             "monitored voltage and current over the bus, `+1V2` and the input voltage on its own converter inputs. The\n"
             "monitors moved to the always-on supply and are no longer on the board FPGA, which learns of power through\n"
             "the controller.\n")
    w.append("**JTAG.** Two chains, one per device, so a dead device cannot break the other's. The board FPGA's is shared\n"
             "with J60 through 100 ohm. The module's goes to its connector's JTAG pins.\n")
    w.append("**Console.** One UART through a 74HC4052 to: 0 the board FPGA (two bank 13 pins), 1 the module (FPGA pins V15\n"
             "and W15 in bank 34, since the module's table names no processor UART; they carry a console only once the\n"
             "module's FPGA is loaded to pass one through), 2 and 3 the J93 header for later processors.\n")
    w.append("**Write protect.** There is no write-protect jumper. Both flashes are the W25Q128JVSIQ, whose four-line bit\n"
             "is fixed at 1 at the factory; the pin is then IO2 and is never a write-protect input (Winbond W25Q128JV data\n"
             "sheet, the QE bit and the pin description). Protection is by the flash's status register bits only, set by\n"
             "software. A jumper to ground on that pin would also have broken four-line reads.\n")
    w.append("**Lights.** One per rail, switched by the rail itself: lit means present, not in range. Plus the always-on\n"
             "supply and a controller-alive light.\n")
    w.append("Estimated on this sheet, not from a data sheet read today: everything around the RP2040 (crystal load\n"
             "capacitors, 1k in the crystal line, 27 ohm USB resistors, decoupling, the 1k boot resistor: Raspberry Pi's\n"
             "reference design as remembered); the 74HC4052, TM1650 and display pin numbers (FJ3261AH's pin order in\n"
             "particular is a guess); the bus addresses; the TCA9535's power-on state; all series and pull resistor values.\n"
             "From data sheets read today: the LMR38010 pins and values (TI SNVSC73B, tables 6-1, 8-1 and 9-1, section 9.2.2;\n"
             "the 22 uH is calculated, the table has no 3.3 V row) and the INA3221's open-drain PV pin.\n")
    w.append("## Budgets\n")
    w += budget_tables()
    for title, lines in MODULE_README:
        w.append("\n## Sheet: %s\n" % title)
        w += lines
    if MAIN:
        w.append("\n## Before layout\n\nStill open after the pass of 2026-12-11. None of these is a pass.\n")
        for line in BEFORE_LAYOUT: w.append("- " + line)
        if NOTES.get("checks"):
            w.append("\n### Net checks\n\nThe build stops on a requested signal that reaches no controller sheet (the FPGAs, the module, the service\n"
                     "controller) and on a net with a single endpoint, unless the net is waived here with a reason. This build: %d requested\n"
                     "signals, %d on no controller sheet (%d not waived); %d single-endpoint nets (%d not waived).\n\n| Waived net | Reason |\n| --- | --- |" % NOTES["checks"])
            for n in sorted(WAIVED): w.append("| `%s` | %s |" % (n, WAIVED[n]))
    w.append("\n## Open points\n")
    old_input = ("USB-C: when the source", "VIN_IMON", "barrel jack", "A source between 5 V and 6.4 V", "USB-C receptacle's supplier", "Surge diode figures")
    for line in OPEN_POINTS:
        if MAIN and any(k in line for k in old_input): continue          # the DC inputs exist only in the --all build
        if MAIN: line = line.replace("a male XT60, ", "").replace(", XT60, barrel jack)", ")")
        w.append("- " + line)
    w.append("\n## Supplier numbers\n\nFrom a search of JLCPCB's parts list on 2026-12-11.\n\n| Part | LCSC | Stock that day |\n| --- | --- | --- |")
    for k in sorted(LCSC): w.append("| %s | %s | %s |" % (k, LCSC[k][0], "not recorded" if LCSC[k][1] is None else "%d" % LCSC[k][1]))
    for k in sorted(UNCONFIRMED): w.append("| %s | unconfirmed | %s |" % (k, UNCONFIRMED[k]))
    if LCSC_CLASH:
        w.append("\nTwo supplier numbers were given for the same part name; the first is the one used:\n")
        for k, a, b, title in LCSC_CLASH: w.append("- %s: %s is used; the %s sheet named %s." % (k, a, title, b))
    open(path, "w").write("\n".join(w) + "\n")

BEFORE_LAYOUT = [
    "FPGA pin assignment is not verified in Vivado: bank rules, differential standards and simultaneous switching are the generator's own checks only. The build now checks, against AMD's package table (`data/xc7a100tfgg676_pins.tsv`), that every P/N net pair is on the P and N balls of one pair and every clock coming in is on a clock-capable ball; a clock an FPGA only drives is not held to that.",
    "No placement study: the area figure is a sum of courtyards, and the rear panel list is wider than the window.",
    "No audit of each custom symbol and footprint against its data sheet; 17 parts had no footprint at the last ERC before this pass and FOOTPRINTS.md's corrections are not applied.",
    "Clocks: the 100 MHz lane reference is drawn (one generator, three buffers) but SATA's reference frequency is not settled (a GTP usually wants 150 MHz for it; UG482 not read), the FPGA inputs' 100 nF coupling is from memory, and the tree's jitter is not worked out.",
    "USB: each compute socket's second USB 2.0 port (a host port) reaches nothing. The host transceiver's reset is on module processor pin MIO53 (else MIO52), whose use on the module itself is not checked: no ALINX document was found on disk. The root hub's unused-port strap is from memory.",
    "Supplies: +1V0, +3V3 and +2V5 are now 6 A converters from +12V and the transceivers have their own 1.0 V converter, but every FPGA current is an assumption (DS181 not fetched, the power estimator not run), +3V3 is asked for 5.6 A of its 6 A when every sheet is at its limit (see the budget), the two inductors' data sheets are not read, and the transceiver rails are switching converters behind beads with their ripple unchecked.",
    "Slot power: the switch limits are as before; -12 V is asked for 3.6 A against about 0.3 A and no converter is added; three rail fuses have no supplier number.",
    "The PC card slot's connector drawing, the 75 W figures and the contact table are from memory; its 3.3Vaux is on the switched 3.3 V.",
    "PAL clock sources and the PAL/NTSC switch, the ECI ribbon header, the Jetson socket's pin-by-pin check, its network jack pads and its larger supply, and the front-panel audio driver are not drawn.",
    "The camera inputs have reserved pins and no circuit; the service panel has a connector and no display or encoder chosen.",
    "E-ATX mounting holes and slot positions are not taken from the SSI EEB specification (not fetched).",
]
OPEN_POINTS = [
    "Third FPGA (U67, a third XC7A100T-2FGG676I): it has slots 4 to 6, the modem, the prototype area, the compute modules' dedicated "
    "lines and the reserved camera pins. Every request on the board now has a pin and nothing overflows onto the Zynq module. The FPGA "
    "links are LVDS pairs again and the sync pulse comes from the first FPGA. Every pin of the third FPGA that no request took is a "
    "named spare line (F3_SPA: 2.5 V banks, F3_SPB: 3.3 V banks) on 2 x 20 headers on its sheet; the list is in the budget.",
    "Camera inputs: Xilinx XAPP894 could not be fetched (the address returned a web page, not the note), and no stocked bridge was "
    "looked for. So no camera circuit is drawn: each socket's 24 CSI pins are named nets left open, and 24 pins a socket are reserved "
    "in the third FPGA's 2.5 V banks (CM<n>_CSIF*). A D-PHY transmitter needs more than the pins.",
    "Compute sockets' PCI Express: the 4-lane port (PCIE0) goes to an M.2 key M 2280 slot on socket 1 and to the PC card slot on "
    "socket 2, so each socket's FPGA lane moved to the module's one-lane port PCIE1 (pins 167 to 175, 182, 183, as Antmicro's key E "
    "socket uses it). PERST#, CLKREQ# and WAKE# go straight through; Antmicro has two parts in those lines that are not copied.",
    "Dedicated module lines: two SN74LVC8T245 a socket (C27643; 1 to 7.4 ns from 1.8 V to 3.3 V, 0.7 to 23.4 ns from 3.3 V to 1.8 V, "
    "TI's sheet section 5.7): SPI1, two interrupts each way, the time-base pulse and four more GPIO, fixed direction. Which way each "
    "GPIO runs and the module being the SPI1 master are choices, not read from NVIDIA.",
    "Service panel: header J130 (2 x 7, always-on supply) carries the service bus for an I2C OLED module, its reset, an encoder with "
    "push, two buttons and the beeper line; the controls are read by a PCF8574A at 0x3B. **Only the connector is drawn.** No display "
    "module, panel drive circuit or encoder is chosen: the mirror lists 2.42 inch SSD1309 panels HS242L03B2C01 (C7466000, 93) and "
    "HS242L01WZ01 (C5139769, 11), whose data sheets were not read. A 256 x 64 SSD1322 panel on SPI was not looked into. What the "
    "controller can already show there: every rail's voltage and current, per-socket and per-slot current, temperatures, fan speeds, "
    "power-good and fault lines, FPGA configuration state (now all three: the PCF8574A at 0x3A reads Cleo's and the third FPGA's DONE "
    "and INIT_B and drives PROGRAM_B), slot presence and card IDs, and the event log in FRAM. The seven-segment displays and the "
    "beeper stay.",
    "Radio antennas: a rear-panel antenna is an option, not fitted. The ESP32-WROVER-IE (C701352) has a U.FL socket and no board "
    "antenna, so it always needs an antenna plugged in: at least a small 2.4 GHz U.FL antenna inside the case (the mirror lists "
    "2118309-1, C589712, 13 in stock, 2.4 and 5 GHz; its data sheet and connector were not read), or, for the rear panel, a U.FL to "
    "SMA bulkhead cable such as HJ-IPEX1-SMA-RG1.13-110mm (C1509145, 105 in stock; not read) in a bracket hole. No jack is drawn on "
    "the board. The ESP32-C6-WROOM-1 keeps its board antenna, which needs a copper keep-out at layout and works on an open bench. "
    "There is no RF switch and no detection.",
    "The lane reference clock is 100 MHz for everything, SATA included, which is probably wrong for SATA; the two compute sockets supply their own ports' clocks.",
    "Not done in this pass: PAL clock sources and the PAL/NTSC switch; the ECI ribbon header and rear antenna jacks; the Jetson socket's "
    "pin-by-pin check, network jack pads and larger supply; the footprint corrections of FOOTPRINTS.md; -12 V, +3V3, +1V0 and +1V8 "
    "re-sizing (the third FPGA adds to +1V0, +1V8, +2V5 and +3V3 and is not in the rail sums); the front-panel audio driver.",
    "Supplies at the sheets' limits exceed their ratings on +5V, +3V3 (the 2 A converter against about 4 A asked, before the two FPGAs' own "
    "pins), the PC supply's 3.3 V, the slot 12 V rail and -12 V; see the budget. The +3V3 rail should probably come from the PC supply's "
    "3.3 V through a switch; not drawn.",
    "The 20 A, 25 A and 10 A fuses on the PC supply's rails have no supplier number.",
    "PIA register selects: settled. The netlist's A0 on pin 35 (RS1) and A1 on pin 36 (RS0) is right. The 6520 puts "
    "the two data registers at RS1 = 0 and 1 with RS0 = 0, and Atari's map has PORTA at $D300, PORTB at $D301 and the "
    "control registers at $D302 and $D303 (Altirra Hardware Reference Manual; src/chips/pia6520.h and .c agree).",
    "GTIA luminance pins: the generator and the netlist have L0 on pin 31 and L1-L3 on pins 22-24. The bench's own "
    "table (IC_GTIA in src/blocks/atari800/atari800.c) names pins 22, 23, 24, 31 LUM0-LUM3. No data sheet is on disk "
    "to settle which numbering is Atari's.",
    "USB-C: when the source has no offer at or under 15 V with 3 A, the HUSB238A either tries the next lower voltage or "
    "asks for 5 V at once, by a factory option (RDO_VOLTAGE_SELECT) the data sheet does not state for the BB001 order "
    "code. A 9 V or 12 V result runs the board with less power in hand; a 5 V result leaves it off.",
    "The controller-alive light is now on the port expander (P15), so it needs the service bus working as well as the "
    "controller; its pin went to the input-current reading. The 100 nF on `VIN_IMON` and the 20k are chosen, not from "
    "a data sheet example; the fuse's IMON pin is rated 4 V.",
    "The barrel jack's terminal numbers (1 center, 2 sleeve, 3 switched contact) are read off the data sheet's small "
    "schematic and should be checked against the part; its footprint is still to be drawn. A 2.1 mm plug in the "
    "2.5 mm jack makes loose contact.",
    "The always-on converter's inductor (22 uH, SWPA5040S220MT, 1.5 A) is rated under the LMR38010's 1.6 A typical "
    "switch limit; the controller's load is far below 1 A, but the load is not added up.",
    "Surge diode figures (28 V stand-off, 45.4 V clamp; 20 V, 32.4 V) are from the stock listing, not a data sheet.",
    "A source between 5 V and 6.4 V, a 5 V USB source included, still does not start the board.",
    "The USB-C receptacle's supplier number is a generic 16-pin part (C2765186); the footprint named is still the HRO "
    "TYPE-C-31-M-12's and has to be matched to the part bought.",
    "Not found in JLCPCB's list: a male XT60, the two oscillators, a 7.2 uH 5 V inductor of the example's size.",
    "No oscillator for PAL (14.187576 MHz and 4.433619 MHz).",
    "The module's pins are unused except its 5 V, the two bank supplies and the eight link pairs.",
    "The transceivers are powered but not wired; MGTAVTT comes from a switching converter through a bead, which is "
    "a draft, not what AMD recommends for a transceiver supply.",
    "Sequencing by default is still enable chaining with two transistors, not measured power-good signals. +1V8 "
    "enables the last three converters, whose enable is high above 1.2 V (data sheet).",
    "Hardware write protection of the two flashes is not possible with the IQ part fitted (the IM version was not "
    "found at JLCPCB); see Write protect above.",
    "The module's PS_POR_B is pulled low by a transistor here; ALINX's schematic was not checked for what else drives it.",
    "Lines from the always-on controller into parts on switched rails have 100 ohm or 1k in line and no isolating "
    "buffer; the firmware must leave them low or as inputs while that rail is off.",
    "The debug port's 5 V powers nothing, so the controller cannot be reached with no input power on the board.",
    "The module's processor console: no UART pin is known on the module's connectors; two FPGA pins stand in.",
    "The FPGA's power has not been estimated with AMD's tool, and the board's total draw is not added up.",
    "The FPGA's block RAM and flash hold layer 0's memory and ROM images; nothing here checks they are large enough.",
    "Joining pass: no board FPGA or module pin is assigned for the nine added sheets; the request is far above what is free "
    "(see Budgets). Three inputs of U8120 on the glue sheet have no driver until then, and the rule check reports them.",
    "Joining pass: +5V and +3V3 are asked for several times their converters' ratings, +12V and -12V too (see Budgets); "
    "the supplies are not redrawn for that.",
    "Service bus: the controller must join one stretch at a time; nothing in hardware stops firmware joining two. A card's "
    "ID chip must not use 0x57 (the event log). The sheets' own notes below still describe their addresses as they asked for "
    "them; the table under Budgets is the one that holds. The io sheet's note that no RP2040 pin is free is out of date.",
    "Service network: line terminations and center taps as remembered, not checked against WIZnet's reference schematic. "
    "The ATECC608A address is from memory. The 25 MHz crystal, 12.4k and 49.9 ohm resistors, the 50 milliohm shunts and "
    "the bead have no supplier number looked up.",
    "Socket current sensing: values calculated, not simulated; the 7.5 mV drop at 150 mA is the only intended effect on a socket.",
    "Footprints named `jezebel:...` (keyboard, SIO, monitor, cartridge, ECI, module connectors, XT60, barrel jack) are still to be drawn.",
    "Decoupling capacitors of the 130XE are all kept except the sixteen at the RAMs; they have not been matched to "
    "the remaining chips one by one.",
]

def render(outdir):
    """One picture per sheet in the bench's dark schematic look (the theme and page frame the other boards
    use), as SVG and PNG, named 1-sheets, 2-core and so on."""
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
                wide = float(re.search(r'width="([0-9.]+)mm"', open(os.path.join(tmp, f)).read(2000)).group(1))
                subprocess.run(["rsvg-convert", "-w", str(int(round(6000 * max(1.0, wide / 930.0)))), "-b", STYLES["dark"][0], "-o", os.path.join(outdir, stem + ".png"),
                                os.path.join(tmp, f)], check=True)
                print(os.path.join(outdir, stem + ".png"))

if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "sch": make_schematic(sys.argv[2])
    elif len(sys.argv) == 3 and sys.argv[1] == "render": render(sys.argv[2])
    else: sys.exit(__doc__)
