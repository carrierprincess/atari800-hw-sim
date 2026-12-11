#!/usr/bin/env python3
"""
gen_kim1_board.py - generate src/blocks/kim1/board_data.c, the MOS KIM-1 netlist, from its
schematic:

  MOS Technology / Rockwell, KIM-1 schematic sheet (Rockwell edition), as on
  retro.hansotten.nl ("Rockwell KIM-1.pdf"), read together with the KiCad redraw by Eduardo
  Casino (github.com/eduardocasino/kim-1, docs/kim-1-schematic.pdf) for legibility;
  parts list from the KIM-1 User Manual (6500-15B, August 1976), Appendix A; the edge
  connectors from the same manual's figures 3.9 (application) and 3.10 (expansion).

What the netlist holds: every pin of the 6502 (U1), the two 6530s (U2 -002, U3 -003), the
address decoder 74LS145 (U4), the eight 6102 RAMs (U5-U12) and their 74125 read buffers
(U13, U14), the 7400 (U15), 7404 (U16), 7406 (U17), 7438 (U26), the display decoder 74145 (U24),
the 556 (U25) with the RS and ST keys' networks, the six digit drivers (Q1-Q6) and the six
common-anode displays (U18-U23), the keypad's 23 keys, RS, ST and the SST switch, the crystal,
the pull-ups, and both edge connectors.

The 20 mA loop stage: the teletype keyboard's loop runs from A-R (KBD_R, +5V through R49 150R)
through the teletype's contacts back into A-T (TTY_KBD), the base of Q7 (2N5371), shunted to
ground by R47 220R, CR5 and C5 330nF; Q7's collector (KBD_IN, R17 1K up) is the 7400's input
(U15D) that makes PA7 of the -002. The printer's loop runs from A-S (PTR_R, +5V through R48 150R)
through the printer magnet into A-U (PTR), the 7438's open collector (U26C), clamped by CR6.
C1 and CR7 on the loop supply are not modeled.

The cassette stages (the Rockwell sheet; Appendix E of the User Manual):
  - receive: AUDIO IN (A-L) through C6 220nF and R8 10K into the 565 PLL U27's input pin 2, held
    at +5V by R14 1K with the clamp diodes CR1/CR2 (1N914) across it; pin 3 at +5V through R15 1K.
    The 565 runs on +11V: +12V (contact A-N) through CR4 and CR3 (1N914), C7 100nF across them.
    Its VCO: R1 = R50 2K2 + VR1 5K (a rheostat: wiper tied to the R50 end) from +11V to pin 8,
    C1 = C13 22nF on pin 9; C14 1nF from pin 7 to pin 8; pins 4 and 5 strapped. The loop filter is
    C12 47nF from pin 7 (DEM_OUT) to +12V; then three stages of 10K (R9, R10, R11) and 6.8nF (C9,
    C10, C11, to +12V) into the LM311 U28's inverting input (pin 3); REF_OUT (pin 6) through R51
    30K to its + input (pin 2), with R52 5M from its output for hysteresis. The 311 (V+ on +12V,
    pins 1 and 4 to ground) is open collector onto TAPE_IN, pulled up by R16 1K: PLL TEST
    (expansion contact X) and the 7438 that makes PB7 of the -002. C8 100nF decouples +12V.
  - send: TAPE_OUT (U15C, R40 560R up) through C4 1uF and R6 3K3 to AUDIO OUT HI (A-P), R34 2K2 on
    to AUDIO OUT LO (A-M), and R33 47R to ground.
C15-C17 (+5V decoupling) are not on the board. The regulator is not on the board (the manual's
power supply is off-board).

Reference designators are the manual's. The 560 ohm pull-ups on K6 and K7 are named R36 and R37
from the parts list's R35-R40 run (the scans do not show their labels legibly). Pad positions
are a plain placement for drawing, not the real board's.

Usage:
    python3 tools/gen_kim1_board.py > src/blocks/kim1/board_data.c
"""

PREFIX = "KIM$"

nets = []
net_idx = {}


def net(name):
    if name is None:
        return -1
    if name not in net_idx:
        net_idx[name] = len(nets)
        nets.append(name)
    return net_idx[name]


comps = []   # (ref, value, footprint, [(pad, x, y, net)])


def dip(ref, value, pins, x, y):
    n = len(pins)
    half = n // 2
    span = 15.24 if n >= 24 else 7.62
    pads = []
    for i, name in enumerate(pins):
        k = i + 1
        if k <= half:
            px, py = x, y + (k - 1) * 2.54
        else:
            px, py = x + span, y + (n - k) * 2.54
        pads.append((str(k), px, py, net(name)))
    comps.append((ref, value, "DIP-%d" % n, pads))


def row(ref, value, fp, pins, x, y, dx=2.54, dy=0.0):
    pads = []
    for i, name in enumerate(pins):
        pads.append((str(i + 1), x + i * dx, y + i * dy, net(name)))
    comps.append((ref, value, fp, pads))


def two(ref, value, a, b, x, y):
    row(ref, value, "AXIAL-0.4", [a, b], x, y, dx=10.16)


A = ["A%d" % i for i in range(16)]
D = ["D%d" % i for i in range(8)]

# U1 6502
dip("U1", "6502", ["GND", "RDY", "PHI1", "/IRQ", None, "/NMI", "SYNC", "+5V"] + A[:12] + ["GND"] + A[12:] +
    D[::-1] + ["RW_CPU", None, None, "PHI0", "RO", "PHI2_CPU", "/RES"], 10, 10)


def r6530(ref, value, rs0, pa, pb, x, y):
    # 1 VSS 2 PA0 3 PHI2 4 RS0 5-8 A9-A6 9 R/W 10-15 A5-A0 16 /RES 17 PB7 18 PB6/CS1 19 PB5 20 VCC
    # 21-25 PB4-PB0 26-33 D7-D0 34 PA7 35-40 PA6-PA1
    dip(ref, value, ["GND", pa[0], "O2", rs0, "A9", "A8", "A7", "A6", "RW"] + A[5::-1] +
        ["/RES", pb[7], "K5", pb[5], "+5V", pb[4], pb[3], pb[2], pb[1], pb[0]] + D[::-1] +
        [pa[7], pa[6], pa[5], pa[4], pa[3], pa[2], pa[1]], x, y)


COLS = ["COLA", "COLB", "COLC", "COLD", "COLE", "COLF", "COLG"]
r6530("U2", "6530-002", "K7", COLS + ["PA7_2"], ["PB0_2", "KD1", "KD2", "KD3", "KD4", "PB5_2", None, "PB7_2"], 40, 10)
r6530("U3", "6530-003", "K6", ["PA%d" % i for i in range(8)], ["PB%d" % i for i in range(6)] + [None, "PB7"], 70, 10)

# U4 74LS145: A-C from A10-A12, D from DECODE ENABLE; outputs K0-K7
dip("U4", "74LS145", ["K0", "K1", "K2", "K3", "K4", "K5", "K6", "GND", "K7", None, None,
                      "DECEN", "A12", "A11", "A10", "+5V"], 100, 10)

# U5-U12 6102: U5 holds D7 ... U12 D0
for i in range(8):
    bit = 7 - i
    dip("U%d" % (5 + i), "6102", ["A6", "A5", "RAMRW", "A1", "A2", "A3", "A4", "A0", "GND", "+5V",
                                  "D%d" % bit, "DO%d" % bit, "K0", "A9", "A8", "A7"], 10 + 14 * i, 80)

# U13, U14 74125: the RAMs' outputs onto the data bus while RAM_OE is low
dip("U13", "74125", ["RAM_OE", "DO7", "D7", "RAM_OE", "DO6", "D6", "GND",
                     "D4", "DO4", "RAM_OE", "D5", "DO5", "RAM_OE", "+5V"], 10, 110)
dip("U14", "74125", ["RAM_OE", "DO3", "D3", "RAM_OE", "DO2", "D2", "GND",
                     "D0", "DO0", "RAM_OE", "D1", "DO1", "RAM_OE", "+5V"], 25, 110)

# U15 7400: A RAMRW = /(/R/W . O2); B RAM_OE = /(R/W . /K0); C TAPE_OUT = /(PB7 . 1);
# D PA7 of the -002 = /(KBD_IN . /PB5)
dip("U15", "7400", ["/RW", "O2", "RAMRW", "RW", "/K0", "RAM_OE", "GND",
                    "TAPE_OUT", "PB7_2", "+5V", "PA7_2", "KBD_IN", "/PB5", "+5V"], 40, 110)
# U16 7404: A /K0, B /R/W, C R/W (buffered), D /PB5, E O2, F the clock's inverter (/O2)
dip("U16", "7404", ["K0", "/K0", "RW_CPU", "/RW", "/RW", "RW", "GND",
                    "/PB5", "PB5_2", "O2", "/O2", "/O2", "PHI2_CPU", "+5V"], 55, 110)
# U17 7406: the segment sinks for a, c, f, g, e, b (d is U26A)
dip("U17", "7406", ["COLA", "SA", "COLC", "SC", "COLF", "SF", "GND",
                    "SG", "COLG", "SE", "COLE", "SB", "COLB", "+5V"], 70, 110)
# U26 7438: A segment d sink; B single step (SYNC . K7) onto SST; C the TTY printer drive;
# D the tape bit onto PB7 of the -002
dip("U26", "7438", ["+5V", "COLD", "SD", "K7", "SYNC", "SST", "GND",
                    "PTR", "PB0_2", "PA7_2", "PB7_2", "/PB5", "TAPE_IN", "+5V"], 85, 110)

# U24 74145: rows 0-3 and the six digits' drivers
dip("U24", "74145", ["ROW0", "ROW1", "ROW2", "ROW3", "DIG4", "DIG5", "DIG6", "GND",
                     "DIG7", "DIG8", "DIG9", "KD4", "KD3", "KD2", "KD1", "+5V"], 130, 10)

# U25 556: A the ST key onto /NMI, B the RS key onto /RES (discharge outputs)
dip("U25", "556", ["/NMI", "ST_C", None, "+5V", None, "ST_C", "GND",
                   "RS_C", None, "+5V", None, "RS_C", "/RES", "+5V"], 100, 110)

# Q1-Q6 2N5375 PNP: emitter +5V, base through 100 ohms from the 74145, collector the anodes
for i in range(6):
    q = i + 1
    row("Q%d" % q, "2N5375", "TO-92", ["+5V", "QB%d" % q, "AN%d" % q], 130 + 12 * i, 40)
    two("R%d" % (41 + i), "100", "DIG%d" % (4 + i), "QB%d" % q, 130 + 12 * i, 46)
    two("R%d" % (18 + i), "1K", "+5V", "QB%d" % q, 130 + 12 * i, 50)
    # U18-U23 common-anode displays, left to right
    dip("U%d" % (18 + i), "7 SEG .3\" RED", ["SEG_A", "SEG_F", "AN%d" % q, None, None, None, "SEG_E",
                                            "SEG_D", None, "SEG_C", "SEG_G", None, "SEG_B", "AN%d" % q],
        130 + 12 * i, 56)

# R26-R32 82 ohms: the segment sinks to the displays' cathodes
for k, s in enumerate("ABCDEFG"):
    two("R%d" % (26 + k), "82", "S" + s, "SEG_" + s, 130, 80 + 4 * k)

# pull-ups
two("R1", "3K3", "+5V", "/NMI", 10, 64)
two("R2", "3K3", "+5V", "RDY", 10, 66)
two("R3", "3K3", "+5V", "/IRQ", 10, 68)
two("R4", "3K3", "+5V", "/RES", 10, 70)
two("R7", "10K", "+5V", "SST", 25, 64)
two("R35", "560", "+5V", "K0", 25, 66)
two("R38", "560", "+5V", "K5", 25, 68)
two("R36", "560", "+5V", "K6", 25, 70)
two("R37", "560", "+5V", "K7", 25, 72)
two("R39", "560", "+5V", "RAMRW", 40, 64)
two("R17", "1K", "+5V", "KBD_IN", 40, 66)
two("R16", "1K", "+5V", "TAPE_IN", 40, 68)
two("R40", "560", "+5V", "TAPE_OUT", 40, 70)

# the RS and ST keys' networks: each key joins its line to +5V; 47K holds the line low; 1K and
# 220 nF make the 556's threshold node
two("R25", "47K", "RS", "GND", 100, 130)
two("R13", "1K", "RS", "RS_C", 100, 134)
two("C3", "220nF", "RS_C", "GND", 100, 138)
two("R24", "47K", "ST", "GND", 115, 130)
two("R12", "1K", "ST", "ST_C", 115, 134)
two("C2", "220nF", "ST_C", "GND", 115, 138)
two("S_RS", "RS", "RS", "+5V", 130, 130)
two("S_ST", "ST", "ST", "+5V", 140, 130)
two("S_SST", "SST", "SST", "/NMI", 150, 130)

# the keypad: each key joins its row to its column
KEYS = [("0", 0, "G"), ("1", 0, "F"), ("2", 0, "E"), ("3", 0, "D"), ("4", 0, "C"), ("5", 0, "B"), ("6", 0, "A"),
        ("7", 1, "G"), ("8", 1, "F"), ("9", 1, "E"), ("A", 1, "D"), ("B", 1, "C"), ("C", 1, "B"), ("D", 1, "A"),
        ("E", 2, "G"), ("F", 2, "F"), ("AD", 2, "E"), ("DA", 2, "D"), ("PLUS", 2, "C"), ("GO", 2, "B"),
        ("PC", 2, "A")]
for i, (k, r, c) in enumerate(KEYS):
    two("S_" + k, k if k != "PLUS" else "+", "ROW%d" % r, "COL" + c, 130 + 8 * (i % 7), 140 + 4 * (i // 7))

# the 20 mA loops: Q7 2N5371 (1 collector, 2 base, 3 emitter) and its base network; the loop
# supplies R49 (keyboard) and R48 (printer); CR6 across the printer's 7438 output
row("Q7", "2N5371", "TO-92", ["KBD_IN", "TTY_KBD", "GND"], 55, 130)
two("R47", "220", "TTY_KBD", "GND", 55, 134)
two("CR5", "1N4001", "GND", "TTY_KBD", 55, 138)
two("C5", "330nF", "TTY_KBD", "GND", 55, 142)
two("CR6", "1N4001", "GND", "PTR", 70, 134)
two("R49", "150", "+5V", "KBD_R", 70, 138)
two("R48", "150", "+5V", "PTR_R", 70, 142)

# the cassette receive stage: U27 565 (14-pin DIP: pins 11-14 not connected), U28 LM311
dip("U27", "565", ["GND", "PLL_IN2", "PLL_IN3", "VCO", "VCO", "PLL_REF", "DEM", "PLL_R", "PLL_C", "+11V",
                   None, None, None, None], 85, 130)
dip("U28", "LM311", ["GND", "CMP_P", "CMP_N", "GND", None, None, "TAPE_IN", "+12V"], 85, 150)
two("C6", "220nF", "AUDIN", "AUD_X", 100, 150)
two("R8", "10K", "AUD_X", "PLL_IN2", 100, 154)
two("R14", "1K", "+5V", "PLL_IN2", 100, 158)
two("CR1", "1N914", "+5V", "PLL_IN2", 100, 162)
two("CR2", "1N914", "PLL_IN2", "+5V", 100, 166)
two("R15", "1K", "+5V", "PLL_IN3", 100, 170)
two("CR4", "1N914", "+12V", "+12V_D", 115, 150)
two("CR3", "1N914", "+12V_D", "+11V", 115, 154)
two("C7", "100nF", "+12V", "+11V", 115, 158)
two("R50", "2K2", "+11V", "VR1_B", 115, 162)
row("VR1", "5K", "POT", ["PLL_R", "VR1_B", "VR1_B"], 115, 166)
two("C13", "22nF", "PLL_C", "GND", 115, 170)
two("C14", "1nF", "DEM", "PLL_R", 130, 150)
two("C12", "47nF", "DEM", "+12V", 130, 154)
two("R9", "10K", "DEM", "FLT1", 130, 158)
two("C9", "6.8nF", "FLT1", "+12V", 130, 162)
two("R10", "10K", "FLT1", "FLT2", 130, 166)
two("C10", "6.8nF", "FLT2", "+12V", 130, 170)
two("R11", "10K", "FLT2", "CMP_N", 145, 150)
two("C11", "6.8nF", "CMP_N", "+12V", 145, 154)
two("R51", "30K", "PLL_REF", "CMP_P", 145, 158)
two("R52", "5M", "TAPE_IN", "CMP_P", 145, 162)
two("C8", "100nF", "+12V", "GND", 145, 166)
# the cassette send stage
two("C4", "1uF", "TAPE_OUT", "AUD_C", 160, 150)
two("R6", "3K3", "AUD_C", "AUD_H", 160, 154)
two("R34", "2K2", "AUD_H", "AUD_L", 160, 158)
two("R33", "47", "AUD_L", "GND", 160, 162)

# X1 1 MHz crystal, between the 6502's PHI0 input and the 7404 (U16F) that closes the loop
row("X1", "1 MHz", "XTAL", ["PHI0", "/O2"], 10, 60)

# the edge connectors, contacts 1-22 then A-Z (no G, I, O, Q) as port pins 1-44
APP = {1: "GND", 2: "PA3", 3: "PA2", 4: "PA1", 5: "PA4", 6: "PA5", 7: "PA6", 8: "PA7", 9: "PB0", 10: "PB1",
       11: "PB2", 12: "PB3", 13: "PB4", 14: "PA0", 15: "PB7", 16: "PB5", 17: "ROW0", 18: "COLF", 19: "COLB",
       20: "COLE", 21: "COLA", 22: "COLD",
       "A": "+5V", "B": "K0", "C": "K1", "D": "K2", "E": "K3", "F": "K4", "H": "K5", "J": "K7", "K": "DECEN",
       "L": "AUDIN", "M": "AUD_L", "N": "+12V", "P": "AUD_H", "R": "KBD_R", "S": "PTR_R", "T": "TTY_KBD", "U": "PTR",
       "V": "ROW3", "W": "COLG", "X": "ROW2", "Y": "COLC", "Z": "ROW1"}
EXP = {1: "SYNC", 2: "RDY", 3: "PHI1", 4: "/IRQ", 5: "RO", 6: "/NMI", 7: "/RES", 16: "K6", 17: "SST",
       21: "+5V", 22: "GND", "U": "O2", "V": "RW", "W": "/RW", "X": "TAPE_IN", "Y": "/O2", "Z": "RAMRW"}
for i in range(8):
    EXP[8 + i] = "D%d" % (7 - i)
LETTERS = "ABCDEFHJKLMNPRSTUVWXYZ"
for i in range(16):
    EXP[LETTERS[i]] = "A%d" % i


def edge(ref, value, table, x, y):
    pins = []
    for k in range(1, 23):
        pins.append(table.get(k))
    for c in LETTERS:
        pins.append(table.get(c))
    row(ref, value, "EDGE-44", pins, x, y, dx=3.96)


edge("J_APP", "APPLICATION", APP, 10, 160)
edge("J_EXP", "EXPANSION", EXP, 10, 170)


def main():
    out = []
    w = out.append
    w("/* GENERATED by tools/gen_kim1_board.py from the KIM-1 schematic.")
    w(" * Edit the generator, not this file. */")
    w('#include "board_data.h"')
    w("")
    w("static const bd_zone_t zones[] = {")
    w('    { "MOS KIM-1", { 0.00f, 0.00f, 210.00f, 180.00f } },')
    w("};")
    w("")
    w("static const char *const nets[] = {")
    for n in nets:
        w('    "%s%s",' % (PREFIX, n))
    w("};")
    w("")
    w("static const bd_pad_t pads[] = {")
    npads = 0
    first = []
    for ref, val, fp, pads in comps:
        first.append(npads)
        for name, x, y, n in pads:
            w('    { "%s", %.3ff, %.3ff, 1.600f, 1.600f, %d },' % (name, x, y, n))
            npads += 1
    w("};")
    w("")
    w("static const bd_comp_t comps[] = {")
    for (ref, val, fp, pads), f in zip(comps, first):
        w('    { "KIM_%s", "%s", "%s", %d, %d },' % (ref, val.replace('"', '\\"'), fp, f, len(pads)))
    w("};")
    w("")
    w("const board_data_t bd_kim1 = {")
    w("    .outline = { -4.00f, -4.00f, 214.00f, 184.00f },")
    w("    .zones   = zones,  .nzones  = 1,")
    w("    .nets    = nets,   .nnets   = %d," % len(nets))
    w("    .pads    = pads,   .npads   = %d," % npads)
    w("    .comps   = comps,  .ncomps  = %d," % len(comps))
    w("};")
    print("\n".join(out))


if __name__ == "__main__":
    main()
