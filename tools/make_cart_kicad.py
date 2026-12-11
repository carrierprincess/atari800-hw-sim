#!/usr/bin/env python3
"""Build the cartridge board as a KiCad project: schematic and placed, unrouted board, both
from the one description of the circuit in this file.

usage: make_cart_kicad.py sch   hardware/cart/cart.kicad_sch
       make_cart_kicad.py pcb   hardware/cart/cart.kicad_pcb
       make_cart_kicad.py check exported.net          (a netlist exported from the schematic)
       make_cart_kicad.py silk  hardware/cart/cart.kicad_pcb  (tidy the reference text, after routing)

The circuit: the image is in two 512K parallel flash chips that drive the computer's bus
directly. A microcontroller watches the cartridge control page ($D5xx), and chooses the bank
each window shows by driving the flash chips' upper address lines; it also tells the computer
which windows are occupied (RD4, RD5). Two gate packages make the flash chip enables and the
write strobe, so the microcontroller is never in the path of a memory read. A radio module is
connected to the microcontroller for the network.

Symbols and footprints come from the KiCad libraries; the edge connector footprint is from
the Atari library by binkul (github.com/binkul/Atari_KiCad_libraries)."""
import json, math, re, sys, uuid

SYMS = "/usr/share/kicad/symbols"
FPS = "/usr/share/kicad/footprints"
ATARI_FPS = "/home/user/dev/vendor/Atari_KiCad_libraries/Atari.pretty"

# ------------------------------------------------------------------------------------------
# The circuit
# ------------------------------------------------------------------------------------------
NC = None
PARTS = []      # (ref, symbol, value, footprint, {pin name or number: net}, placement)

def part(ref, sym, value, fp, pins, **place):
    PARTS.append((ref, sym, value, fp, pins, place))

R0402 = "Resistor_SMD:R_0402_1005Metric"
C0402 = "Capacitor_SMD:C_0402_1005Metric"
C0603 = "Capacitor_SMD:C_0603_1608Metric"
C0805 = "Capacitor_SMD:C_0805_2012Metric"

# The edge connector, as the computer numbers it: 1-15 on one side, A-S on the other.
EDGE = {"1": "S4_N", "2": "A3", "3": "A2", "4": "A1", "5": "A0", "6": "D4", "7": "D5", "8": "D2",
        "9": "D1", "10": "D0", "11": "D6", "12": "S5_N", "13": "CART_5V", "14": "RD5", "15": "CCTL_N",
        "A": "RD4", "B": "GND", "C": "A4", "D": "A5", "E": "A6", "F": "A7", "H": "A8", "J": "A9",
        "K": "A12", "L": "D3", "M": "D7", "N": "A11", "P": "A10", "R": "RW", "S": "PHI2"}
part("J1", "fujibench:Atari_Cartridge_Edge", "Cartridge edge", "Atari:Cartridge", EDGE,
     at=(33.0, 47.0, 180))

mcu = {"GND": "GND", "IOVDD": "+3V3", "QSPI_IOVDD": "+3V3", "USB_OTP_VDD": "+3V3", "ADC_AVDD": "+3V3",
       "DVDD": "+1V1", "VREG_VIN": "+3V3", "VREG_AVDD": "VREG_AVDD", "VREG_LX": "VREG_LX",
       "VREG_FB": "+1V1", "VREG_PGND": "GND",
       "XIN": "XIN", "XOUT": "XOUT", "SWCLK": "SWCLK", "SWDIO": "SWDIO", "RUN": "RUN",
       "USB_DP": "USB_DP", "USB_DM": "USB_DM",
       "~{QSPI_SS}": "QSPI_SS", "QSPI_SCLK": "QSPI_SCLK", "QSPI_SD0": "QSPI_SD0", "QSPI_SD1": "QSPI_SD1",
       "QSPI_SD2": "QSPI_SD2", "QSPI_SD3": "QSPI_SD3"}
for i in range(8):
    mcu["GPIO%d" % i] = "D%d" % i               # the data bus, read and (for $D5xx reads) driven
    mcu["GPIO%d" % (8 + i)] = "A%d" % i         # the low address byte, to decode $D5xx
mcu.update({"GPIO16": "CCTL_N", "GPIO17": "RW", "GPIO18": "PHI2", "GPIO19": "S4_N", "GPIO20": "S5_N",
            "GPIO21": "RD4", "GPIO22": "RD5", "GPIO23": NC,
            # the bank: flash address lines 13-18, and which of the two chips
            "GPIO24": "FA13", "GPIO25": "FA14", "GPIO26": "FA15", "GPIO27": "FA16", "GPIO28": "FA17",
            "GPIO29": "FA18", "GPIO30": "FA19", "GPIO31": "FA19_N",
            "GPIO32": "WREN_N", "GPIO33": "LED", "GPIO34": "ESP_IO4", "GPIO35": "ESP_IO5",
            "GPIO36": "ESP_RX", "GPIO37": "ESP_TX", "GPIO38": "ESP_EN", "GPIO39": "ESP_IO9"})
for i in range(8):
    mcu["GPIO%d/ADC%d" % (40 + i, i)] = NC
part("U1", "MCU_RaspberryPi:RP2350B", "RP2350B", "Package_DFN_QFN:QFN-80-1EP_10x10mm_P0.4mm_EP3.4x3.4mm",
     mcu, at=(45.0, 24.0, 0))

part("U2", "Memory_Flash:W25Q32JVSS", "W25Q32JVSS", "Package_SO:SOIC-8_5.3x5.3mm_P1.27mm",
     {"~{CS}": "QSPI_SS", "DO/IO_{1}": "QSPI_SD1", "~{WP}/IO_{2}": "QSPI_SD2", "GND": "GND",
      "DI/IO_{0}": "QSPI_SD0", "CLK": "QSPI_SCLK", "~{HOLD}/~{RESET}/IO_{3}": "QSPI_SD3", "VCC": "+3V3"},
     at=(33.0, 12.5, 0))

def flash(ref, ce, x):
    pins = {"VCC": "VSYS", "GND": "GND", "CE": ce, "OE": "OE_N", "PGM": "WE_N"}   # pin 31 is WE#
    for i in range(13): pins["A%d" % i] = "A%d" % i
    for i in range(13, 19): pins["A%d" % i] = "FA%d" % i
    for i in range(8): pins["D%d" % i] = "D%d" % i
    part(ref, "Memory_Flash:SST39SF040", "SST39SF040", "Package_LCC:PLCC-32_11.4x14.0mm_P1.27mm", pins,
         at=(x, 34.5, 0))
flash("U3", "CE0_N", 9.0)
flash("U4", "CE1_N", 23.5)

# 74HCT, not HC: several inputs come from the 3.3 V microcontroller.
part("U5", "74xx:74HCT00", "74HCT00", "Package_SO:SOIC-14_3.9x8.7mm_P1.27mm",
     {"1": "PHI2", "2": "PHI2", "3": "PHI2_N",          # PHI2 inverted
      "4": "RW", "5": "RW", "6": "OE_N",                # flash output enable: low on a read
      "9": "S4_N", "10": "S5_N", "8": "SEL",            # either window addressed
      "12": "SEL", "13": "SEL", "11": "SEL_N",
      "14": "VSYS", "7": "GND"}, at=(35.5, 36.5, 0))
part("U6", "74xx:74LS32", "74HCT32", "Package_SO:SOIC-14_3.9x8.7mm_P1.27mm",
     {"1": "SEL_N", "2": "FA19", "3": "CE0_N",          # chip enables
      "4": "SEL_N", "5": "FA19_N", "6": "CE1_N",
      "9": "PHI2_N", "10": "RW", "8": "WSTB_N",         # low while PHI2 is high on a write
      "12": "WSTB_N", "13": "WREN_N", "11": "WE_N",     # and only if the microcontroller allows it
      "14": "VSYS", "7": "GND"}, at=(59.5, 33.5, 0))

part("U7", "Regulator_Linear:AP2112K-3.3", "AP2112K-3.3", "Package_TO_SOT_SMD:SOT-23-5",
     {"VIN": "VSYS", "GND": "GND", "EN": "VSYS", "NC": NC, "VOUT": "+3V3"}, at=(61.8, 4.5, 0))

esp = {"3V3": "+3V3", "GND": "GND", "EN": "ESP_EN", "IO9": "ESP_IO9", "IO8": "ESP_IO8", "IO2": "ESP_IO2",
       "IO20/RXD": "ESP_RX", "IO21/TXD": "ESP_TX", "IO4": "ESP_IO4", "IO5": "ESP_IO5"}
for n in ("IO6", "IO7", "IO10", "IO18", "IO19", "IO3", "IO1", "IO0"): esp[n] = NC
part("U8", "RF_Module:ESP32-C3-WROOM-02", "ESP32-C3-WROOM-02", "RF_Module:ESP32-C3-WROOM-02", esp,
     at=(11.0, 14.5, 0))

part("J2", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C", "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12",
     {"GND": "GND", "VBUS": "VBUS", "CC1": "CC1", "CC2": "CC2", "D+": "USB_CDP", "D-": "USB_CDM",
      "SBU1": NC, "SBU2": NC, "SHIELD": "GND"}, at=(51.0, 4.2, "mouth-up"))
part("J3", "Connector_Generic:Conn_01x04", "SWD", "Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical",
     {"1": "SWCLK", "2": "GND", "3": "SWDIO", "4": "RUN"}, at=(63.4, 17.0, 0))

part("Y1", "Device:Crystal_GND24", "12MHz", "Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm",
     {"1": "XIN", "3": "XTAL_R", "2": "GND", "4": "GND"}, at=(45.0, 33.8, 0))
part("SW1", "Switch:SW_Push", "BOOTSEL", "Button_Switch_SMD:SW_SPST_EVQP0", {"1": "BOOT_SW", "2": "GND"},
     at=(59.5, 42.3, 0))
part("L1", "Device:L", "3.3uH", "Inductor_SMD:L_0805_2012Metric", {"1": "VREG_LX", "2": "+1V1"}, near=("U1", "63", 2.6))
part("D1", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "CART_5V", "K": "VSYS"}, at=(40.5, 43.0, 0))
part("D2", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "VBUS", "K": "VSYS"}, at=(61.5, 9.5, 0))
part("D3", "Device:LED", "LED", "LED_SMD:LED_0603_1608Metric", {"A": "LED_A", "K": "GND"}, at=(52.5, 43.5, 0))

_n = {"R": 0, "C": 0}
def res(value, a, b, **place):
    _n["R"] += 1
    part("R%d" % _n["R"], "Device:R", value, R0402, {"1": a, "2": b}, **place)
def cap(value, net, fp=C0402, **place):
    _n["C"] += 1
    part("C%d" % _n["C"], "Device:C", value, fp, {"1": net, "2": "GND"}, **place)

res("27", "USB_DP", "USB_CDP", near=("U1", "67", 3.2))
res("27", "USB_DM", "USB_CDM", near=("U1", "66", 3.2))
res("5k1", "CC1", "GND", near=("J2", "A5", 3.0))
res("5k1", "CC2", "GND", near=("J2", "B5", 3.0))
res("1k", "XOUT", "XTAL_R", near=("Y1", "3", 2.0))
res("1k", "QSPI_SS", "BOOT_SW", near=("SW1", "1", 3.0))
res("33", "+3V3", "VREG_AVDD", near=("U1", "61", 3.0))
res("10k", "RD4", "GND", near=("U1", "21", 3.0))        # no cartridge until the microcontroller says so
res("10k", "RD5", "GND", near=("U1", "22", 3.0))
res("10k", "WREN_N", "+3V3", near=("U6", "13", 2.5))    # no flash writes until it says so
res("10k", "ESP_EN", "+3V3", near=("U8", "2", 2.5))
res("10k", "ESP_IO9", "+3V3", near=("U8", "8", 2.5))
res("10k", "ESP_IO8", "+3V3", near=("U8", "7", 2.5))
res("10k", "ESP_IO2", "+3V3", near=("U8", "16", 2.5))
res("1k", "LED", "LED_A", near=("D3", "2", 2.0))

cap("15p", "XIN", near=("Y1", "1", 2.0))
cap("15p", "XTAL_R", near=("Y1", "3", 2.6))
for pin in ("5", "15", "24", "29", "41", "50", "60", "76", "59", "68", "69"):
    cap("100n", "+3V3", near=("U1", pin, 2.2))
for pin in ("10", "32", "51"):
    cap("100n", "+1V1", near=("U1", pin, 2.2))
cap("4u7", "+3V3", C0603, near=("U1", "64", 3.0))
cap("4u7", "VREG_AVDD", C0603, near=("U1", "61", 3.6))
cap("4u7", "+1V1", C0603, near=("L1", "2", 2.0))
cap("4u7", "+1V1", C0603, near=("U1", "65", 3.4))
cap("100n", "+3V3", near=("U2", "8", 2.0))
cap("100n", "VSYS", near=("U3", "32", 2.2))
cap("100n", "VSYS", near=("U4", "32", 2.2))
cap("100n", "VSYS", near=("U5", "14", 2.0))
cap("100n", "VSYS", near=("U6", "14", 2.0))
cap("1u", "VSYS", C0603, near=("U7", "1", 2.2))
cap("1u", "+3V3", C0603, near=("U7", "5", 2.2))
cap("10u", "VSYS", C0805, near=("D1", "1", 2.6))
cap("100n", "+3V3", near=("U8", "1", 2.2))
cap("10u", "+3V3", C0805, near=("U8", "1", 3.6))
cap("1u", "ESP_EN", C0603, near=("U8", "2", 3.6))

POWER_FLAGS = ["GND", "VSYS", "+1V1", "VREG_AVDD", "VBUS", "CART_5V"]
POWER_NETS = ["+3V3", "+1V1", "VSYS", "VBUS", "CART_5V", "VREG_AVDD", "VREG_LX", "GND"]

BOARD_W, BODY_H, TAB_W, TAB_H = 66.0, 46.0, 39.4, 13.0      # mm; the tab carries the edge fingers
ORIGIN = (100.0, 50.0)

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

def edge_symbol():
    """The edge connector: numbers down the left, letters down the right, named by signal."""
    f = lambda s: ["effects", ["font", ["size", "1.27", "1.27"]]] + ([["hide", "yes"]] if s else [])
    sym = ["symbol", Q("fujibench:Atari_Cartridge_Edge"), ["exclude_from_sim", "no"], ["in_bom", "yes"],
           ["on_board", "yes"],
           ["property", Q("Reference"), Q("J"), ["at", "0", "22.86", "0"], f(0)],
           ["property", Q("Value"), Q("Atari_Cartridge_Edge"), ["at", "0", "-22.86", "0"], f(0)],
           ["property", Q("Footprint"), Q("Atari:Cartridge"), ["at", "0", "0", "0"], f(1)],
           ["property", Q("Datasheet"), Q(""), ["at", "0", "0", "0"], f(1)],
           ["property", Q("Description"), Q("Atari 8-bit cartridge edge connector, 2x15"), ["at", "0", "0", "0"], f(1)]]
    body = ["symbol", Q("Atari_Cartridge_Edge_0_1"),
            ["rectangle", ["start", "-10.16", "20.32"], ["end", "10.16", "-20.32"],
             ["stroke", ["width", "0.254"], ["type", "default"]], ["fill", ["type", "background"]]]]
    pins = ["symbol", Q("Atari_Cartridge_Edge_1_1")]
    nums = [str(i) for i in range(1, 16)]
    for side, names in ((0, nums), (1, list("ABCDEFHJKLMNPRS"))):
        for i, num in enumerate(names):
            y = 17.78 - 2.54 * i
            pins.append(["pin", "passive", "line", ["at", "%.2f" % (-12.7 if side == 0 else 12.7), "%.2f" % y,
                                                   "0" if side == 0 else "180"], ["length", "2.54"],
                         ["name", Q(EDGE[num]), f(0)], ["number", Q(num), f(0)]])
    return sym + [body, pins]

def symbol_def(symname):
    lib, name = symname.split(":")
    return edge_symbol() if lib == "fujibench" else library_symbol(lib, name)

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
    sp = symbol_pins(sdef)
    out, used = {}, set()
    for unit, num, name, *_ in sp:
        if num in pins: out[num] = pins[num]; used.add(num)
        elif name in pins: out[num] = pins[name]; used.add(name)
        else: sys.exit("%s: pin %s (%s) has no net" % (ref, num, name))
    extra = set(pins) - used
    if extra: sys.exit("%s: no such pins: %s" % (ref, sorted(extra)))
    return out

def netlist():
    """{net: {(ref, pin number)}} for the whole circuit, and each part's resolved pins."""
    nets, resolved = {}, {}
    for ref, sym, value, fp, pins, place in PARTS:
        r = resolve(ref, symbol_def(sym), pins)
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

def make_schematic(out):
    root = str(uuid.uuid4())
    nets, resolved = netlist()
    lib_symbols, items, seen = ["lib_symbols"], [], {}
    x, y, shelf = 30.0, 40.0, 0.0
    font = ["effects", ["font", ["size", "1.27", "1.27"]]]
    LABEL = {0: (180, "right"), 180: (0, "left"), 90: (270, "right"), 270: (90, "left")}

    def place(ref, symname, value, fp, table, flag_net=None):
        nonlocal x, y, shelf
        if symname not in seen:
            seen[symname] = symbol_def(symname)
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
            if x + w > 810.0: x, y, shelf = 30.0, y + shelf + 6.0, 0.0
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
                    ["instances", ["project", Q("cart"), ["path", Q("/" + root), ["reference", Q(ref)], ["unit", str(unit)]]]]]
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

    for ref, sym, value, fp, pins, _ in PARTS:
        place(ref, sym, value, fp, resolved[ref])
    for i, net in enumerate(POWER_FLAGS):
        place("#FLG%02d" % (i + 1), "power:PWR_FLAG", "PWR_FLAG", "", None, flag_net=net)

    sch = ["kicad_sch", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")],
           ["uuid", Q(root)], ["paper", Q("A1")],
           ["title_block", ["title", Q("Fujibench cartridge")], ["rev", Q("0.1")], ["company", Q("fujibench.com")],
            ["comment", "1", Q("Two 512K flash chips on the bus; RP2350B chooses the bank; ESP32-C3 for the network")]],
           lib_symbols] + items + [["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    open(out, "w").write(dump(sch) + "\n")
    print("%s: %d parts, %d nets" % (out, len(PARTS), len(nets)))

def check(netfile):
    """Compare a netlist exported from the schematic with the circuit in this file."""
    want, _ = netlist()
    t = parse(open(netfile).read())
    got = {}
    for net in find(first(t, "nets"), "net"):
        name = str(first(net, "name")[1]).lstrip("/")
        nodes = {(str(first(n, "ref")[1]), str(first(n, "pin")[1])) for n in find(net, "node")}
        nodes = {n for n in nodes if not n[0].startswith("#")}
        if nodes: got[name] = nodes
    got = {k: v for k, v in got.items() if not k.startswith("unconnected-")}
    bad = 0
    for name in sorted(set(want) | set(got)):
        if want.get(name) != got.get(name):
            bad += 1
            print("DIFFERENT %s: only in file %s, only in schematic %s" % (
                name, sorted(want.get(name, set()) - got.get(name, set())),
                sorted(got.get(name, set()) - want.get(name, set()))))
    print("schematic netlist: %d nets, %d pins, %d different from the circuit description" % (
        len(got), sum(len(v) for v in got.values()), bad))
    sys.exit(1 if bad else 0)

# ------------------------------------------------------------------------------------------
# Board
# ------------------------------------------------------------------------------------------
def make_board(out):
    import pcbnew
    mm = lambda v: pcbnew.FromMM(float(v))
    P = lambda x, y: pcbnew.VECTOR2I(mm(ORIGIN[0] + x), mm(ORIGIN[1] + y))
    nets, resolved = netlist()
    board = pcbnew.BOARD()
    board.SetCopperLayerCount(4)
    netinfo = {}
    for name in sorted(nets):
        n = pcbnew.NETINFO_ITEM(board, name)
        board.Add(n)
        netinfo[name] = n

    tx0, tx1 = (BOARD_W - TAB_W) / 2, (BOARD_W + TAB_W) / 2
    outline = [(0, 0), (BOARD_W, 0), (BOARD_W, BODY_H), (tx1, BODY_H), (tx1, BODY_H + TAB_H),
               (tx0, BODY_H + TAB_H), (tx0, BODY_H), (0, BODY_H)]
    for a, b in zip(outline, outline[1:] + outline[:1]):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(P(*a)); s.SetEnd(P(*b))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        board.Add(s)

    placed, boxes = {}, []
    def box_of(fp, margin=0.12):
        fp.BuildCourtyardCaches()
        c = fp.GetCourtyard(pcbnew.F_CrtYd).BBox()
        if c.GetWidth() <= 0: c = fp.GetBoundingBox(False)
        return (pcbnew.ToMM(c.GetLeft()) - margin, pcbnew.ToMM(c.GetTop()) - margin,
                pcbnew.ToMM(c.GetRight()) + margin, pcbnew.ToMM(c.GetBottom()) + margin)
    def clash(b):
        return any(b[0] < o[2] and o[0] < b[2] and b[1] < o[3] and o[1] < b[3] for o in boxes)
    def load(ref, value, fpname, table):
        lib, name = fpname.split(":")
        fp = pcbnew.FootprintLoad(ATARI_FPS if lib == "Atari" else "%s/%s.pretty" % (FPS, lib), name)
        if fp is None: sys.exit("%s: footprint %s not found" % (ref, fpname))
        fp.SetReference(ref); fp.SetValue(value)
        fp.SetFPID(pcbnew.LIB_ID(lib, name))
        numbers = {p.GetNumber() for p in fp.Pads()}
        for pnum, net in table.items():
            if pnum not in numbers: sys.exit("%s: footprint %s has no pad %s" % (ref, fpname, pnum))
        for p in fp.Pads():
            net = table.get(p.GetNumber())
            if net is not None: p.SetNet(netinfo[net])
        board.Add(fp)
        return fp
    def pad_xy(ref, pnum):
        fp = placed[ref]
        pts = [p.GetPosition() for p in fp.Pads() if p.GetNumber() == pnum]
        return (pcbnew.ToMM(pts[0].x) - ORIGIN[0], pcbnew.ToMM(pts[0].y) - ORIGIN[1])

    for ref, sym, value, fpname, pins, place in PARTS:
        if "at" not in place: continue
        fp = load(ref, value, fpname, resolved[ref])
        x, y, rot = place["at"]
        if rot == "mouth-up":           # a connector: contacts toward the board, opening at the top edge
            fp.SetPosition(pcbnew.VECTOR2I(0, 0))
            sig = [p.GetPosition().y for p in fp.Pads() if re.match(r"[AB]\d", p.GetNumber())]
            rot = 0 if sum(sig) / len(sig) > fp.GetBoundingBox(False).GetCenter().y else 180
        fp.SetOrientationDegrees(rot)
        fp.SetPosition(P(x, y))
        placed[ref] = fp
        if ref == "U8":     # the module's courtyard includes the clear space its antenna wants on
            xs = [pcbnew.ToMM(q.GetPosition().x) for q in fp.Pads()]      # both sides; keep parts off
            ys = [pcbnew.ToMM(q.GetPosition().y) for q in fp.Pads()]      # the module and above it only
            boxes.append((min(xs) - 1.2, ORIGIN[1] - 5, max(xs) + 1.2, max(ys) + 1.2))
        else:
            boxes.append(box_of(fp))

    for ref, sym, value, fpname, pins, place in PARTS:
        if "near" not in place: continue
        tref, tpin, dist = place["near"]
        fp = load(ref, value, fpname, resolved[ref])
        tx, ty = pad_xy(tref, tpin)
        c = placed[tref].GetPosition()
        cx, cy = pcbnew.ToMM(c.x) - ORIGIN[0], pcbnew.ToMM(c.y) - ORIGIN[1]
        d = math.hypot(tx - cx, ty - cy) or 1.0
        wx, wy = tx + (tx - cx) / d * dist, ty + (ty - cy) / d * dist
        tnet = next(p.GetNetname() for p in placed[tref].Pads() if p.GetNumber() == tpin)
        best = None
        for rot in (0, 90, 180, 270):
            fp.SetOrientationDegrees(rot)
            for iy in range(-88, 89):
                for ix in range(-88, 89):
                    x, y = wx + ix * 0.25, wy + iy * 0.25
                    cost = math.hypot(x - wx, y - wy)
                    if best and cost >= best[0]: continue
                    fp.SetPosition(P(x, y))
                    b = box_of(fp)
                    if b[0] < ORIGIN[0] + 0.6 or b[2] > ORIGIN[0] + BOARD_W - 0.6: continue
                    if b[1] < ORIGIN[1] + 0.6 or b[3] > ORIGIN[1] + BODY_H - 0.6: continue
                    if clash(b): continue
                    # the pad on the target's net should be the one facing it
                    same = [p for p in fp.Pads() if p.GetNetname() == tnet]
                    if same:
                        q = same[0].GetPosition()
                        cost += 0.3 * math.hypot(pcbnew.ToMM(q.x) - ORIGIN[0] - tx, pcbnew.ToMM(q.y) - ORIGIN[1] - ty)
                    if not best or cost < best[0]: best = (cost, rot, x, y)
        if not best: sys.exit("%s: no room near %s pad %s" % (ref, tref, tpin))
        fp.SetOrientationDegrees(best[1])
        fp.SetPosition(P(best[2], best[3]))
        placed[ref] = fp
        boxes.append(box_of(fp))

    for fp in board.GetFootprints():           # small reference text, values on the fabrication layer
        fp.Reference().SetTextSize(pcbnew.VECTOR2I(mm(0.7), mm(0.7)))
        fp.Reference().SetTextThickness(mm(0.12))
        fp.Value().SetLayer(pcbnew.F_Fab)

    mark(board, pcbnew)
    z = pcbnew.ZONE(board)                       # ground plane on the first inner layer
    z.SetLayer(pcbnew.In1_Cu)
    z.SetNet(netinfo["GND"])
    z.SetZoneName("GND")
    o = z.Outline(); o.NewOutline()
    for a in outline: o.Append(mm(ORIGIN[0] + a[0]), mm(ORIGIN[1] + a[1]))
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
    board.Add(z)
    pcbnew.SaveBoard(out, board)

    classes = [{"name": "Default", "clearance": 0.15, "track_width": 0.15, "via_diameter": 0.5, "via_drill": 0.3,
                "microvia_diameter": 0.3, "microvia_drill": 0.1, "diff_pair_width": 0.2, "diff_pair_gap": 0.25,
                "diff_pair_via_gap": 0.25, "wire_width": 6, "bus_width": 12, "line_style": 0,
                "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)", "priority": 2147483647},
               {"name": "Power", "clearance": 0.15, "track_width": 0.3, "via_diameter": 0.6, "via_drill": 0.3,
                "microvia_diameter": 0.3, "microvia_drill": 0.1, "diff_pair_width": 0.2, "diff_pair_gap": 0.25,
                "diff_pair_via_gap": 0.25, "wire_width": 6, "bus_width": 12, "line_style": 0,
                "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)", "priority": 0}]
    pro = {"board": {"design_settings": {"rules": {"min_clearance": 0.1, "min_track_width": 0.1,
                                                    "min_via_diameter": 0.45, "min_through_hole_diameter": 0.2,
                                                    "min_via_annular_width": 0.075, "min_copper_edge_clearance": 0.3,
                                                    "min_hole_clearance": 0.2, "min_hole_to_hole": 0.25}}},
           "net_settings": {"classes": classes, "meta": {"version": 4},
                            "netclass_patterns": [{"netclass": "Power", "pattern": n} for n in POWER_NETS]},
           "meta": {"filename": out.rsplit("/", 1)[-1].replace(".kicad_pcb", ".kicad_pro"), "version": 3}}
    open(out.replace(".kicad_pcb", ".kicad_pro"), "w").write(json.dumps(pro, indent=2) + "\n")
    print("%s: %d footprints, %d nets" % (out, len(board.GetFootprints()), len(nets)))

def mark(board, pcbnew):
    """Whose board this is: on the silkscreen and in the title block."""
    mm = pcbnew.FromMM
    for t in list(board.GetDrawings()):
        if t.GetClass() == "PCB_TEXT" and t.GetLayer() == pcbnew.F_SilkS: board.Remove(t)
    for text, y, size in (("fujibench.com", 3.0, 1.6), ("cartridge rev 0.1", 5.6, 1.0)):
        t = pcbnew.PCB_TEXT(board)
        t.SetText(text)
        t.SetLayer(pcbnew.F_SilkS)
        t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
        t.SetTextThickness(mm(size * 0.16))
        t.SetPosition(pcbnew.VECTOR2I(mm(ORIGIN[0] + 34.5), mm(ORIGIN[1] + y)))
        board.Add(t)
    tb = board.GetTitleBlock()
    tb.SetTitle("Fujibench cartridge")
    tb.SetCompany("fujibench.com")
    tb.SetRevision("0.1")

def place_silk(path):
    """Put each reference where it covers no pad, no other part and no other text; a part with no
    such place nearby has its reference moved to the fabrication layer. Copper is not touched."""
    import pcbnew
    mm = pcbnew.FromMM
    board = pcbnew.LoadBoard(path)
    edge = board.GetBoardEdgesBoundingBox()
    def rect(bb, grow=0.0):
        g = mm(grow)
        return (bb.GetLeft() - g, bb.GetTop() - g, bb.GetRight() + g, bb.GetBottom() + g)
    def hits(a, b): return a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]
    mark(board, pcbnew)
    fps = sorted(board.GetFootprints(), key=lambda f: -f.GetBoundingBox(False).GetWidth() * f.GetBoundingBox(False).GetHeight())
    bodies = {f.GetReference(): rect(f.GetBoundingBox(False), 0.1) for f in fps}
    pads = [rect(p.GetBoundingBox(), 0.15) for f in fps for p in f.Pads()]
    vias = [rect(t.GetBoundingBox(), 0.1) for t in board.GetTracks() if t.Type() == pcbnew.PCB_VIA_T]
    texts, shown = [rect(t.GetBoundingBox(), 0.2) for t in board.GetDrawings() if t.GetClass() == "PCB_TEXT"], 0
    for f in fps:
        ref = f.Reference()
        ref.SetLayer(pcbnew.F_SilkS)
        ref.SetVisible(True)
        ref.SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8)))
        ref.SetTextThickness(mm(0.15))
        ref.SetKeepUpright(True)
        body = f.GetBoundingBox(False)
        cx, cy = body.GetCenter().x, body.GetCenter().y
        best = None
        for ang in (0, 90):
            ref.SetTextAngleDegrees(ang)
            ref.SetPosition(pcbnew.VECTOR2I(cx, cy))
            tb = ref.GetBoundingBox()
            hw, hh = tb.GetWidth() // 2, tb.GetHeight() // 2
            if ang == 0 and f.GetReference() != "J1" and body.GetWidth() > mm(8) and body.GetHeight() > mm(8):
                for dy in (0, -body.GetHeight() // 3, body.GetHeight() // 3):   # a big part: inside its outline
                    x, y = cx, cy + dy
                    r = (x - hw, y - hh, x + hw, y + hh)
                    if not best and not any(hits(r, o) for o in pads) and not any(hits(r, o) for o in texts):
                        best = (-1, 0, x, y, r)
            for gap in (() if f.GetReference() == "J1" else (0.25, 0.6, 1.0, 1.5, 2.2, 3.0)):
                g = mm(gap)
                for x, y in ((cx, body.GetTop() - g - hh), (cx, body.GetBottom() + g + hh),
                             (body.GetLeft() - g - hw, cy), (body.GetRight() + g + hw, cy)):
                    r = (x - hw, y - hh, x + hw, y + hh)
                    if r[0] < edge.GetLeft() + mm(0.5) or r[2] > edge.GetRight() - mm(0.5): continue
                    if r[1] < edge.GetTop() + mm(0.5) or r[3] > edge.GetTop() + mm(BODY_H - 0.5): continue
                    if any(hits(r, o) for o in pads) or any(hits(r, o) for o in vias) or any(hits(r, o) for o in texts): continue
                    if any(hits(r, o) for k, o in bodies.items() if k != f.GetReference()): continue
                    cost = gap + (0.4 if ang else 0)
                    if not best or cost < best[0]: best = (cost, ang, x, y, r)
        if best:
            ref.SetTextAngleDegrees(best[1])
            ref.SetPosition(pcbnew.VECTOR2I(best[2], best[3]))
            texts.append(best[4])
            shown += 1
        else:
            ref.SetTextAngleDegrees(0)
            ref.SetPosition(pcbnew.VECTOR2I(cx, cy))
            ref.SetLayer(pcbnew.F_Fab)
    pcbnew.SaveBoard(path, board)
    print("%s: %d references on the silkscreen, %d on the fabrication layer only" % (path, shown, len(fps) - shown))

if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in ("sch", "pcb", "check", "silk"): sys.exit(__doc__)
    {"sch": make_schematic, "pcb": make_board, "check": check, "silk": place_silk}[sys.argv[1]](sys.argv[2])
