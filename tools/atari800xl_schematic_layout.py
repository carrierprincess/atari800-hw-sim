"""Hand-written layout of the Atari 800XL main board schematic, read by make_atari800xl_schematic.py.

Nothing here says what is connected to what: parts, values, pads and nets come from the board file.
This file says which sheet a part is drawn on and where, how the chips that no library has are drawn
(which pad on which side, and the pin names Atari's drawing C061852 and the service manual use), and
what the title block says. Positions are in steps of 2.54 mm from the top left of the page.

  ("place", "U8", x, y)            a part by its center; "U18:2" is one gate of a part with several
  ("place", "U20", x, y, 0, 7)     every unit of the part, one under another, 7 steps apart
  ("col", x, y, "R1 R2 ...")       two-pin parts lying flat, one under another; supply ends share a rail
  ("row", x, y, "C1 C2 ...")       two-pin parts standing, side by side, between supply rails
  ("chain", x, y, "R120 L29")      two-pin parts in a line, wired where they share a net
  ("decoupling", x, y, n, step)    every rail-to-ground capacitor not placed elsewhere, n per row
  ("flags", x, y)                  the supply flags
  ("note", x, y, "text")
A "~" after a reference turns a two-pin part end for end."""

TITLE = "ATARI 800XL MAIN BOARD (C061852)"
REVISION = "0.1"
SOURCE = "Drawn from the board file; net names after Atari drawing C061852 Rev D"
VERIFICATION = ("Nets identical to the board the simulator runs: 319 parts, 1373 pads, 344 nets, 0 differences",
                "Compared with an independent drawing: 101 groups of differing pins, listed in hardware/VERIFICATION.md")

def _seq(a, b): return [str(i) for i in range(a, b + 1)]
def _plain(pads): return {p: "~" for p in pads}

BOXES = {
    "U8": {"name": "SALLY_6502C",
           "left": ["37", "39", "3", None, "40", "2", "4", "6", "35", "38", None, "7", "36", "5", "34", None, "8", "1", "21"],
           "right": _seq(9, 20) + _seq(22, 25) + [None] + _seq(33, 26)[::1] if False else
                    _seq(9, 20) + _seq(22, 25) + [None, "33", "32", "31", "30", "29", "28", "27", "26"],
           "names": {"37": "PHI0", "39": "PHI2", "3": "PHI1", "40": "/RES", "2": "RDY", "4": "/IRQ", "6": "/NMI", "35": "/HALT",
                     "38": "SO", "7": "SYNC", "36": "R/W", "5": "NC", "34": "NC", "8": "VCC", "1": "VSS", "21": "VSS",
                     **{str(9 + i): "A%d" % i for i in range(12)}, **{str(22 + i): "A%d" % (12 + i) for i in range(4)},
                     **{str(33 - i): "D%d" % i for i in range(8)}}},
    "U7": {"name": "ANTIC",
           "left": ["35", "29", "36", "15", "9", "8", "7", "6", "4", "14", None, "30", "31", "32", "33", "40", "39", "38", "37", None, "21", "1"],
           "right": ["34", None, "13", "12", "11", "10", "28", "27", "26", "25", "24", "23", "16", "22", "17", "18", "19", "20", None, "2", "3", "5"],
           "names": {"35": "FPHI0", "29": "PHI2", "36": "/RST", "15": "RDY", "9": "/HALT", "8": "/REF", "7": "/NMI", "6": "/RNMI", "4": "/LP",
                     "14": "R/W", "30": "D0", "31": "D1", "32": "D2", "33": "D3", "40": "D4", "39": "D5", "38": "D6", "37": "D7", "21": "VCC", "1": "VSS",
                     "34": "PHI0", "13": "A0", "12": "A1", "11": "A2", "10": "A3", "28": "A4", "27": "A5", "26": "A6", "25": "A7", "24": "A8",
                     "23": "A9", "16": "A10", "22": "A11", "17": "A12", "18": "A13", "19": "A14", "20": "A15", "2": "AN0", "3": "AN1", "5": "AN2"}},
    "U17": {"name": "GTIA",
            "left": ["28", "30", "32", "33", "2", "1", "40", "39", "38", None, "7", "6", "5", "4", "37", "36", "35", "34", None, "18", "19", "20",
                     None, "8", "9", "10", "11", None, "27", "3"],
            "right": ["29", "26", None, "31", "22", "23", "24", "21", "25", "17", "16", None, "12", "13", "14", "15"],
            "names": {"28": "OSC", "30": "PHI2", "32": "/CS", "33": "R/W", "2": "A0", "1": "A1", "40": "A2", "39": "A3", "38": "A4",
                      "7": "D0", "6": "D1", "5": "D2", "4": "D3", "37": "D4", "36": "D5", "35": "D6", "34": "D7", "18": "AN0", "19": "AN1", "20": "AN2",
                      "8": "T0", "9": "T1", "10": "T2", "11": "T3", "27": "VCC", "3": "VSS", "29": "FPHI0", "26": "/HALT", "31": "LUM0", "22": "LUM1",
                      "23": "LUM2", "24": "LUM3", "21": "COLOR", "25": "CSYNC", "17": "CADJ", "16": "PAL", "12": "S0", "13": "S1", "14": "S2", "15": "S3"}},
    "U22": {"name": "POKEY",
            "left": ["7", "30", "31", "32", "36", "35", "34", "33", None, "38", "39", "40", "2", "3", "4", "5", "6", None, "29", None, "17", "1"],
            "right": ["37", None, "23", "22", "21", "20", "19", "18", "25", "16", None, "14", "15", "12", "13", "10", "11", "8", "9", None, "27", "26", "24", "28"],
            "names": {"7": "PHI2", "30": "/CS0", "31": "CS1", "32": "R/W", "36": "A0", "35": "A1", "34": "A2", "33": "A3", "38": "D0", "39": "D1",
                      "40": "D2", "2": "D3", "3": "D4", "4": "D5", "5": "D6", "6": "D7", "29": "/IRQ", "17": "VCC", "1": "VSS", "37": "AUD",
                      "23": "/K0", "22": "/K1", "21": "/K2", "20": "/K3", "19": "/K4", "18": "/K5", "25": "/KR1", "16": "/KR2", "14": "P0", "15": "P1",
                      "12": "P2", "13": "P3", "10": "P4", "11": "P5", "8": "P6", "9": "P7", "27": "ACLK", "26": "BCLK", "24": "SID", "28": "SOD"}},
    "U23": {"name": "PIA_6520",
            "left": ["25", "22", "24", "23", "21", "34", "36", "35", None, "33", "32", "31", "30", "29", "28", "27", "26", None, "38", "37", None, "20", "1"],
            "right": _seq(2, 9) + [None, "40", "39", None] + _seq(10, 17) + [None, "18", "19"],
            "names": {"25": "E", "22": "CS0", "24": "CS1", "23": "/CS2", "21": "R/W", "34": "/RES", "36": "RS0", "35": "RS1",
                      **{str(33 - i): "D%d" % i for i in range(8)}, "38": "/IRQA", "37": "/IRQB", "20": "VCC", "1": "VSS",
                      **{str(2 + i): "PA%d" % i for i in range(8)}, **{str(10 + i): "PB%d" % i for i in range(8)},
                      "40": "CA1", "39": "CA2", "18": "CB1", "19": "CB2"}},
    "U3": {"name": "MMU_C061618",
           "left": ["1", "2", "3", "4", "5", None, "6", "9", "18", "7", "8", "11", None, "20", "10"],
           "right": ["19", "12", "13", "15", "17", "14", "16"],
           "names": {"1": "A11", "2": "A12", "3": "A13", "4": "A14", "5": "A15", "6": "MAP", "9": "REN", "18": "BE", "7": "RD4", "8": "RD5",
                     "11": "/REF", "20": "VCC", "10": "VSS", "19": "/S4", "12": "/S5", "13": "/BASIC", "15": "/OS", "17": "/IO", "14": "/MPD", "16": "/CI"}},
    "U4": {"name": "ROM_8Kx8",
           "left": ["8", "7", "6", "5", "4", "3", "2", "1", "23", "22", "19", "18", "21", None, "20", None, "24", "12"],
           "right": ["9", "10", "11", "13", "14", "15", "16", "17"],
           "names": {"8": "A0", "7": "A1", "6": "A2", "5": "A3", "4": "A4", "3": "A5", "2": "A6", "1": "A7", "23": "A8", "22": "A9", "19": "A10",
                     "18": "A11", "21": "A12", "20": "/CS", "24": "VCC", "12": "VSS", "9": "D0", "10": "D1", "11": "D2", "13": "D3", "14": "D4",
                     "15": "D5", "16": "D6", "17": "D7"}},
    "U29": {"name": "DELAY_LINE",
            "left": ["1", None, None, None, None, None, None, None, None, "14", "7"],
            "right": ["12", "4", "10", "6", "8", None, "2", "3", "5", "9", "11", "13"],
            "names": {"1": "IN", "14": "VCC", "7": "VSS", "12": "25", "4": "190", "10": "260", "6": "315", "8": "440",
                      "2": "TAP", "3": "TAP", "5": "TAP", "9": "TAP", "11": "TAP", "13": "TAP"}},
    "J1": {"name": "SIO_13", "left": _seq(1, 13), "right": [], "names": _plain(_seq(1, 13))},
    "J3": {"name": "RF_MODULATOR", "left": ["1", "2", "3", "4", "GND"], "right": [],
           "names": {"1": "VIDEO", "2": "+5", "3": "AUDIO", "4": "CH SEL", "GND": "CASE"}},
    "J4": {"name": "CARTRIDGE", "left": _seq(1, 15), "right": list("ABCDEFHJKLMNPRS"), "names": _plain(_seq(1, 15) + list("ABCDEFHJKLMNPRS"))},
    "J9": {"name": "PARALLEL_BUS", "left": _seq(1, 25), "right": _seq(26, 47) + ["49", "50"], "names": _plain(_seq(1, 50))},
    "NF": {"name": "NOT_FITTED_PAL_PARTS", "left": ["NF%d" % i for i in range(1, 26)], "right": ["NF%d" % i for i in range(26, 51)],
           "names": _plain(["NF%d" % i for i in range(1, 51)])},
}

LIBRARY = {
    "U1": "Amplifier_Operational:LM358", "U2": "74xx:74LS138", "U5": "Memory_EPROM:27128",
    **{"U%d" % i: "Memory_RAM:MK4164N" for i in range(9, 17)},
    "U18": "74xx:74LS08", "U19": "74xx:74LS14", "U20": "4xxx:4050", "U24": "4xxx:4051", "U25": "4xxx:4051",
    "U26": "74xx:74LS158", "U27": "74xx:74LS158", "U28": "74xx:74LS375", "U30": "74xx:74LS51",
    "J2": "Connector:DIN-5_180degree", "J7": "Connector:DIN-7", "J8": "Connector_Generic:Conn_01x24",
    "J5": "Connector_Generic:Conn_01x09", "J6": "Connector_Generic:Conn_01x09", "S1": "Switch:SW_SPDT",
}

# pads the board has that the library symbol does not draw: (pad, pin name, x, y) in the symbol's own millimeters
EXTRA_PINS = {"U20": {"unit": 7, "pins": [("13", "NC", -7.62, 2.54), ("16", "NC", -7.62, -2.54)]}}

SHEETS = [
    {"key": "cpu", "title": "CPU, CLOCK AND RESET",
     "summary": ["U8 6502C SALLY", "Q8 Q9 Y1 color clock oscillator", "U18 phase 0 / phase 2 buffers", "U19 R39 C49 power-on reset", "bus and interrupt pull-ups"],
     "items": [
        ("note", 8, 7, "COLOR CLOCK OSCILLATOR"),
        ("place", "Q9", 16, 15), ("place", "Q8", 34, 15),
        ("col", 20, 25, "R113 R114 C109 R109 Y1 R112 R111 R110 W2"),
        ("note", 8, 56, "CLOCK BUFFERS"),
        ("place", "U18:2", 24, 62), ("place", "U18:4", 24, 70),
        ("note", 8, 78, "POWER-ON RESET"),
        ("col", 16, 83, "R39 C49 CR1"),
        ("place", "U19:5", 40, 84), ("place", "U19:4", 62, 84), ("chain", 40, 94, "R40 L14"),
        ("note", 52, 7, "PROCESSOR"),
        ("place", "U8", 72, 28),
        ("note", 52, 50, "GATE SUPPLIES AND SPARE GATE"),
        ("place", "U18:5", 58, 62), ("place", "U19:7", 72, 62), ("place", "U19:3", 90, 62),
        ("note", 104, 7, "PULL-UPS"),
        ("col", 116, 12, "R19 R20 R21 R22 R34 R23 R24 R25 R26 R27 R28 R29 R30"),
     ]},
    {"key": "ram", "title": "RAM, ADDRESS MULTIPLEXER AND RAM TIMING",
     "summary": ["U9-U16 64K x 1 dynamic RAM", "U26 U27 address multiplexer", "U29 delay line, U30 RAS/CAS", "U28 latch, U19 inverters"],
     "items": [
        ("note", 6, 6, "ADDRESS MULTIPLEXER"),
        ("place", "U26", 20, 20), ("place", "U27", 20, 50),
        ("col", 42, 11, "R98 R99 R100 R101"), ("col", 42, 41, "R102 R103 R104 R105"),
        ("note", 58, 6, "RAM DATA"),
        ("col", 68, 11, "R138 R139 R140 R141 R142 R143 R144 R145"),
        ("note", 58, 38, "RAM TIMING"),
        ("place", "U19:1", 68, 44), ("place", "U29", 68, 58),
        ("place", "U19:2", 96, 12), ("place", "U19:6", 96, 20), ("place", "U18:3", 96, 30),
        ("place", "U28", 100, 52),
        ("place", "U30:1", 128, 16), ("place", "U30:2", 128, 34), ("place", "U30:3", 152, 16),
        ("col", 132, 48, "R106 R107 R108 R32"),
        ("note", 6, 74, "64K RAM"),
        ] + [("place", "U%d" % (9 + i), 16 + 18 * i, 90) for i in range(8)]},
    {"key": "rom", "title": "MEMORY MANAGEMENT, ROMS AND ADDRESS DECODE",
     "summary": ["U3 memory management unit", "U2 I/O address decode", "U5 operating system ROM", "U4 BASIC ROM"],
     "items": [
        ("note", 8, 7, "MEMORY MANAGEMENT"), ("place", "U3", 28, 22),
        ("note", 8, 44, "I/O DECODE  D000-D7FF"), ("place", "U2", 28, 58),
        ("note", 8, 76, "PULL-UPS AND CARTRIDGE SENSE"),
        ("col", 28, 81, "R12 R15 R16 R13 R14"),
        ("note", 60, 7, "OS ROM"), ("place", "U5", 76, 26),
        ("note", 104, 7, "BASIC ROM"), ("place", "U4", 118, 24),
     ]},
    {"key": "video", "title": "VIDEO: ANTIC, GTIA, COLOR AND VIDEO SUMMING",
     "summary": ["U7 ANTIC, U17 GTIA", "U20 luminance buffers, Q3 summing", "Q1 R38 color adjust", "Q2 Q4 Q5 chroma amplifier", "feeds J2 and J3 (connectors)"],
     "items": [
        ("note", 6, 6, "ANTIC"), ("place", "U7", 24, 22),
        ("note", 48, 6, "GTIA"), ("place", "U17", 66, 26),
        ("note", 6, 40, "LIGHT PEN"),
        ("place", "U18:1", 24, 46), ("col", 16, 53, "R31 R33"),
        ("note", 92, 6, "LUMINANCE BUFFERS AND VIDEO SUMMING"),
        ] + [("place", "U20:%d" % u, 104, 12 + 6 * (u - 1)) for u in range(1, 7)] + [
        ("place", "U20:7", 104, 58),
        ("col", 130, 10, "R41 R42 R43 R44 R45 R47 R48 R49 R50 R46 R52 R51 CR4 R116 R53 R54 R55 R56 L9 L7 L6"),
        ("place", "Q3", 152, 30),
        ("note", 6, 62, "CHROMA AMPLIFIER"),
        ("place", "Q2", 14, 70), ("place", "Q4", 30, 70), ("place", "Q5", 46, 70),
        ("col", 16, 80, "R58 R59 R60 R61 C52 C53 R62 R63"), ("col", 42, 80, "R64 R65 R97 R66 R67 R68 C54 C55"),
        ("note", 62, 62, "COLOR ADJUST"),
        ("place", "Q1", 68, 70), ("place", "R38", 86, 70),
        ("col", 74, 80, "R35 R36 C44 C45 CR3 C46 R37 C47 C48"),
     ]},
    {"key": "io", "title": "SOUND AND I/O: POKEY, PIA, AUDIO AND SERIAL LINES",
     "summary": ["U22 POKEY, U23 PIA", "U1 audio amplifier", "serial I/O series resistors", "Q7 cassette motor control"],
     "items": [
        ("note", 6, 6, "POKEY"), ("place", "U22", 24, 22),
        ("note", 6, 44, "PIA"), ("place", "U23", 24, 62),
        ("note", 52, 6, "POKEY PULL-UPS AND SERIAL LINES"),
        ("col", 64, 11, "R74 R75 W1 R80 R81 R82 R83 R84"), ("col", 64, 37, "R128 R129 R130 R131"),
        ("note", 52, 51, "PIA PULL-UPS AND CONTROL LINES"),
        ("col", 64, 56, "R85 R86 R87 R88 R92 R93 R94"), ("col", 64, 79, "R117 R118 R119 R91"),
        ("note", 96, 6, "AUDIO"),
        ("place", "U1:1", 108, 14), ("place", "U1:2", 108, 26), ("place", "U1:3", 152, 18),
        ("col", 106, 36, "R1 R2 R3 R4 R5 R6 R7 R8 R9"), ("col", 136, 36, "R10 R11 C17 C19 C20 C21 C22 C23 C24"),
        ("note", 96, 68, "CASSETTE MOTOR"),
        ("place", "Q7", 104, 76), ("col", 126, 76, "L11"),
     ]},
    {"key": "kbd", "title": "KEYBOARD AND CONTROLLER PORTS",
     "summary": ["U24 U25 keyboard matrix selectors", "J8 keyboard connector", "J5 J6 controller jacks", "RF filters on every line"],
     "items": [
        ("note", 6, 6, "KEYBOARD"),
        ("place", "U24", 22, 22), ("place", "U25", 22, 54),
        ("place", "RN1", 52, 12), ("place", "RN2", 52, 28), ("place", "RN3", 52, 44), ("place", "RN4", 52, 60),
        ("place", "J8", 86, 30),
        ("col", 22, 76, "R134 R135 R136 R137 R89 R90 R95 R96 C94 C95"),
        ("note", 92, 6, "CONTROLLER PORTS"),
        ("place", "J5", 154, 14), ("place", "J6", 154, 34),
        ] + [("chain", 100, 11 + 3 * i, c) for i, c in enumerate(
            "R120 L29|R121 L28|R122 L27|R123 L26|R132 L30|R124 L22|R125 L21|R126 L20|R127 L19|R133 L23|R77 L18|R76 L17|R78 L15|R79 L16".split("|"))] + [
        ("col", 128, 11, "C85 C86 C87 C88 C97 C89 C90 C91 C92"),
        ("col", 128, 42, "C96 C71 C72 C73 C74 C63 C64 C65 C66"),
        ("col", 100, 58, "L25 C102 L24"),
     ]},
    {"key": "power", "title": "POWER INPUT AND SUPPLY RAILS",
     "summary": ["J7 power jack, S1 power switch", "L1-L5 L12 rail filters", "+5A +5B +5C +5D +5P rails", "all decoupling capacitors"],
     "items": [
        ("note", 6, 6, "POWER INPUT"),
        ("place", "J7", 18, 16), ("place", "S1", 44, 16),
        ("note", 62, 6, "RAIL FILTERS"),
        ("col", 72, 11, "L1 L2 L5 L12"), ("chain", 72, 25, "L4 L3"),
        ("note", 100, 6, "SUPPLY FLAGS"), ("flags", 104, 16),
        ("note", 6, 30, "DECOUPLING, BY RAIL"),
        ("decoupling", 12, 38, 28, 13),
     ]},
    {"key": "con", "title": "CONNECTORS: CARTRIDGE, PARALLEL BUS, MONITOR, SERIAL I/O",
     "summary": ["J4 cartridge, J9 parallel bus", "J1 serial I/O, J2 monitor", "J3 RF modulator", "footprints left empty (PAL parts)"],
     "items": [
        ("note", 6, 6, "CARTRIDGE"), ("place", "J4", 22, 20),
        ("note", 44, 6, "PARALLEL BUS"), ("place", "J9", 60, 24),
        ("note", 82, 6, "SERIAL I/O"), ("place", "J1", 100, 18),
        ("col", 92, 32, "C75 C76 C77 C78 C79 C80 C81 C82 C83 C84 C112 L10"),
        ("note", 6, 44, "MONITOR"), ("place", "J2", 22, 52),
        ("note", 6, 64, "RF MODULATOR"), ("place", "J3", 26, 72), ("col", 22, 84, "L13"),
        ("note", 112, 6, "FOOTPRINTS LEFT EMPTY (PAL PARTS, SHEET NOTE 7)"), ("place", "NF", 136, 26),
     ]},
]
