#!/usr/bin/env python3
"""
gen_colecovision_board.py - generate src/blocks/colecovision/board_data.c, the ColecoVision
(NTSC) logic board netlist, from its schematic:

  "Colecovision Logic Blocks", Rev J, a KiCad 5 redraw of the logic board in nine sheets
  (Processor, Clock, VideoController, Input, Sound, VideoMultiplexer, Expansion, Power), as
  published on colecovisionadam.com (Console-Schematic.pdf); reference designators and parts
  checked against Coleco's ColecoVision Technical Manual (logic board parts list, section V).
  The nets were read from the PDF plot's wires, labels and pins and checked against the sheets.

What the netlist holds: every pin of U1 (Z80A), U2 (BIOS ROM, 9464), U3/U4 (2114), U5/U6
(74LS138), U7 (74LS05), U8 (74LS74), U9 (TMS9928A), U10-U17 (4116), U18/U19 (74LS541), U20
(SN76489AN), U22 (74LS04), U23 (CD4066), U24 (74LS00); the cartridge connector J1, the expansion
connector J2, the controller jacks J5 (player 1) and J6 (player 2), the RF board riser J4; the
pull-up and pull-down resistors, the 22K packs U25/U26 that hold the controller inputs up, the
series resistors on the controller strobes and spinner lines, and the reset switch S1.

What the board block models itself rather than as nets (src/blocks/colecovision/colecovision.c):
- Y1 and its oscillator (U22E, U22D, R5, R6, C1, C70, R75): Y1 drives U22E's input with the
  7.15909 MHz oscillation; C1 couples U22E's output to U22D's input (here a link).
- The third-harmonic stage (Q2, R11, R13, C4, R62, C90, and the tank L14, C92): the tank drives
  U22A's input at three times the processor clock, locked to it; U22A and U22B square it into
  VCLK, the VDP's 10.738635 MHz clock.
- The reset network (R7, R9, C3, R78, R77 around U7F and U7E): C3 charging through R7 against R9.
- Q3, which closes U23's internal-video switches while EXVIDEN is low.
- The video stage and RF board (U23's switches, Q6, the RF modulator): from the VDP's Y, R-Y
  and B-Y pins to the RF lead.
- The spinner pulse stretchers (Q4, Q5 and their capacitors) are not modeled: the spinner inputs
  are carried through their series resistors only, and QUAD stays low (R1).
- The power sheet (J3, the filters L2-L6) is the board's own supply: +5 V, +12 V and -5 V nets.

Corrections to the plot made here: the two CPUCLK labels on the Clock sheet are U8B's Q (through
R60, the processor's clock) and /Q (U8B's own D input); the active-high RESET (U7F's output, R8)
and the active-low /RESET (U7E's output, to the Z80) carry the same text in the plot and are told
apart here; the solder traces beside U2 (WJ4/WJ5 for a 2764) are taken as fitted: A11 to pin 20,
A12 to pin 23. On J2 the plot's two RESET pins are taken as 12 /RESET and 35 RESET.

Pad positions are a plain placement for drawing, not the real board's.

Usage:
    python3 tools/gen_colecovision_board.py > src/blocks/colecovision/board_data.c
"""

PREFIX = "CV$"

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
    """pins: net names for pins 1..N (None for unconnected)."""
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
VA = ["VA%d" % i for i in range(8)]     # the VDP's AD lines, U9 pins 3-10
VD = ["VD%d" % i for i in range(8)]     # the VDP's RD lines, U9 pins 25-32

# --- Processor sheet ---------------------------------------------------------------------------
# U1 Z80A
dip("U1", "Z80A", ["A11", "A12", "A13", "A14", "A15", "CPUCLK", "D4", "D3", "D5", "D6", "+5V", "D2", "D7", "D0",
                   "D1", "/INT", "/NMI", "/HALT", "/MREQ", "/IORQ", "/RD", "/WR", "/BUSACK", "/WAIT", "/BUSRQ",
                   "/RESET", "/M1", "/RFSH", "GND"] + A[0:11], 20, 20)
# U2 BIOS ROM 9464C-0036: 1 NC(+5V) 2 NC(A12) 3-10 A7-A0 11-13 D0-D2 14 VSS 15-19 D3-D7 20 A11 21 A10
# 22 /EP 23 A12 24 A9 25 A8 26 VCC 27 NC(+5V) 28 NC(+5V)
dip("U2", "9464C-0036 BIOS", ["+5V", "A12", "A7", "A6", "A5", "A4", "A3", "A2", "A1", "A0", "D0", "D1", "D2", "GND",
                              "D3", "D4", "D5", "D6", "D7", "A11", "A10", "/AD0000", "A12", "A9", "A8", "+5V",
                              "+5V", "+5V"], 60, 20)
# U3, U4 2114: 1 A6 2 A5 3 A4 4 A3 5 A0 6 A1 7 A2 8 /CS 9 GND 10 /WE 11-14 I/O4-I/O1 15 A9 16 A8 17 A7 18 VCC
dip("U3", "2114", ["A6", "A5", "A4", "A3", "A0", "A1", "A2", "/AD6000", "GND", "/WR", "D3", "D2", "D1", "D0",
                   "A9", "A8", "A7", "+5V"], 100, 20)
dip("U4", "2114", ["A6", "A5", "A4", "A3", "A0", "A1", "A2", "/AD6000", "GND", "/WR", "D7", "D6", "D5", "D4",
                   "A9", "A8", "A7", "+5V"], 120, 20)
# U5 memory decoder: A13-A15, /MREQ on /G2A, inverted /RFSH on /G2B, MEMMAPOVR on G1
dip("U5", "74LS138", ["A13", "A14", "A15", "/MREQ", "RFSH_N", "MEMMAPOVR", "/ADE000", "GND", "/ADC000",
                      "/ADA000", "/AD8000", "/AD6000", "/AD4000", "/AD2000", "/AD0000", "+5V"], 140, 20)
# U6 I/O decoder: /WR, A5, A6 select; /IORQ on /G2A, IOEN (U7C) on /G2B, A7 on G1
dip("U6", "74LS138", ["/WR", "A5", "A6", "/IORQ", "IOEN_N", "A7", "/IOE0R", "GND", "/IOE0W", None, "/IOC0W",
                      "/IOA0R", "/IOA0W", None, "/IO80W", "+5V"], 160, 20)
# U7 74LS05: A A1 -> /A1; B the wait flip-flop -> /WAIT; C IOMAPOVR -> IOEN_N; D QUAD -> /INT;
# E RESET -> /RESET; F the reset network -> RESET
dip("U7", "74LS05", ["A1", "A1_N", "WAIT_FF", "/WAIT", "IOMAPOVR", "IOEN_N", "GND", "/INT", "QUAD", "/RESET",
                     "RESET", "RESET", "RST_RC", "+5V"], 180, 20)
# U8 74LS74: A the M1 wait state (D from /Q, clock CPUCLK, clear from /M1 inverted, preset R39);
# B the clock divider (clock from the oscillator, D from /Q)
dip("U8", "74LS74", ["M1_N", "WAIT_FF_N", "CPUCLK", "WAIT_PRE", "WAIT_FF", "WAIT_FF_N", "GND", "CLK_QN",
                     "CLK_Q", "+5V", "OSC", "CLK_QN", "+5V", "+5V"], 200, 20)
two("R60", "47", "CLK_Q", "CPUCLK", 200, 60)
# U22 74LS04: A, B square the tank into VCLK; C /M1 -> M1_N; D, E the oscillator; F /RFSH -> RFSH_N
dip("U22", "74LS04", ["TANK", "TANK2", "TANK2", "VCLK", "/M1", "M1_N", "GND", "OSC", "XC", "XB", "XA",
                      "RFSH_N", "/RFSH", "+5V"], 220, 20)
row("Y1", "7.15909 MHz", "HC-18", ["XA", "XY"], 220, 60)
two("C1", "2.2nF", "XB", "XC", 220, 66)           # couples U22E to U22D: carried as a link
two("C70", "100pF", "XY", "OSC", 220, 72)
row("L14", "2.7uH TANK", "TANK", ["TANK", "GND"], 240, 60)
# pull-ups on the processor sheet
two("R12", "3.3K", "+5V", "/BUSRQ", 20, 80)
two("R15", "2.7K", "+5V", "/WAIT", 20, 84)
two("R37", "3.3K", "+5V", "/INT", 20, 88)
two("R10", "3.3K", "+5V", "/RESET", 20, 92)
two("R14", "3.3K", "+5V", "/HALT", 20, 96)
two("R17", "3.3K", "+5V", "IOMAPOVR", 40, 80)
two("R16", "3.3K", "+5V", "MEMMAPOVR", 40, 84)
two("R35", "3.3K", "+5V", "IOEN_N", 40, 88)
two("R39", "1K", "+5V", "WAIT_PRE", 40, 92)

# --- Clock sheet: reset -----------------------------------------------------------------------
two("R8", "3.3K", "+5V", "RESET", 60, 80)
two("R77", "22K", "/RESET", "RST_RC", 60, 84)
two("R78", "1K", "RST_RC", "EXT_RST", 60, 88)     # carried as a link
row("C3", "1uF", "RADIAL", ["EXT_RST", "GND"], 60, 92)
row("S1", "RESET", "SWITCH", ["GND", "EXT_RST"], 60, 96)

# --- Video controller sheet --------------------------------------------------------------------
# U9 TMS9928A: 1 /RAS 2 /CAS 3-10 AD lines 11 R/W 12 VSS 13 MODE 14 /CSW 15 /CSR 16 /INT 17-24 CPU D0-D7
# 25-32 RD lines 33 VCC 34 /RESET 35 B-Y 36 Y 37 NC 38 R-Y 39 NC 40 XTAL1
dip("U9", "TMS9928A", ["/RAS", "/CAS"] + VA + ["VRW", "GND", "A0", "/IOA0W", "/IOA0R", "/NMI"] + D + VD +
    ["+5V", "VDCRST", "B-Y", "Y", None, "R-Y", None, "VCLK"], 20, 120)
two("R73", "1K", "+5V", "VDCRST", 20, 180)
# U10-U17 4116: 1 VBB 2 DIN 3 /W 4 /RAS 5 A0 6 A2 7 A1 8 VDD 9 VCC 10 A5 11 A4 12 A3 13 A6 14 DOUT 15 /CAS 16 VSS
for ref, bit in (("U11", 0), ("U13", 1), ("U15", 2), ("U17", 3), ("U10", 4), ("U12", 5), ("U14", 6), ("U16", 7)):
    n = int(ref[1:]) - 10
    dip(ref, "4116", ["-5V", VA[bit], "VRW", "/RAS", "VA0", "VA2", "VA1", "+12V", "+5V", "VA5", "VA4", "VA3",
                      "VA6", VD[bit], "/CAS", "GND"], 60 + n * 14, 120)

# --- Input sheet -------------------------------------------------------------------------------
# J5 player 1, J6 player 2 (DE-9 male on the console)
row("J5", "CONTROLLER 1", "DE9", ["P1_1", "P1_2", "P1_3", "P1_4", "KEYPAD_COM", "P1_6", "P1_7", "JOY_COM", "P1_9"],
    20, 200)
row("J6", "CONTROLLER 2", "DE9", ["P2_1", "P2_2", "P2_3", "P2_4", "KEYPAD_COM", "P2_6", "P2_7", "JOY_COM", "P2_9"],
    60, 200)
# U24 74LS00: A, B the strobe latch (set by IO80W for the keypads, IOC0W for the sticks);
# C, D the spinner gates of player 2 and player 1
dip("U24", "74LS00", ["STB_J", "/IOC0W", "STB_K", "STB_K", "/IO80W", "STB_J", "GND", "SPIN2_OUT", "SPIN2_A",
                      "SPIN2_B", "SPIN1_OUT", "SPIN1_A", "SPIN1_B", "+5V"], 100, 200)
two("R22", "120", "STB_K", "KEYPAD_COM", 100, 230)     # carried as a link
two("R23", "120", "STB_J", "JOY_COM", 100, 234)        # carried as a link
two("R21", "1.5K", "-5V", "STB_K", 100, 238)
two("R25", "1.5K", "-5V", "STB_J", 100, 242)
two("R19", "1.8K", "P1_9", "SPIN1_B", 100, 246)        # carried as a link
two("R20", "1.8K", "P2_9", "SPIN2_B", 100, 250)        # carried as a link
# U19 player 1 buffer: A1..A8 = J5.1, J5.4, J5.2, J5.3, spinner, J5.7, J5.6, spinner gate; Y1..Y8 -> D0..D7
dip("U19", "74LS541", ["/IOE0R", "P1_1", "P1_4", "P1_2", "P1_3", "SPIN1_A", "P1_7", "P1_6", "SPIN1_OUT", "GND",
                       "D7", "D6", "D5", "D4", "D3", "D2", "D1", "D0", "A1", "+5V"], 140, 200)
# U18 player 2 buffer: A1 the spinner gate, A2 J6.6, A3 J6.7, A4 spinner, A5 J6.3, A6 J6.2, A7 J6.4,
# A8 J6.1; Y1..Y8 -> D7..D0
dip("U18", "74LS541", ["/IOE0R", "SPIN2_OUT", "P2_6", "P2_7", "SPIN2_A", "P2_3", "P2_2", "P2_4", "P2_1", "GND",
                       "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "A1_N", "+5V"], 160, 200)
two("R34", "3.3K", "+5V", "A1_N", 160, 240)
# the 22K packs, pin 1 common to 2V5 (R65/R67 from +5 V)
row("U25", "22K x7", "SIP-8", ["2V5", "P1_6", "P1_7", "SPIN1_A", "P1_3", "P1_2", "P1_4", "P1_1"], 180, 200)
row("U26", "22K x7", "SIP-8", ["2V5", "P2_1", "P2_4", "P2_2", "P2_3", "SPIN2_A", "P2_7", "P2_6"], 180, 210)
two("R65", "210", "+5V", "2V5", 180, 220)
two("R67", "210", "2V5", "GND", 180, 224)
two("R1", "1.5K", "QUAD", "GND", 180, 228)

# --- Sound sheet -------------------------------------------------------------------------------
# U20 SN76489AN: 1 D2 2 D1 3 D0 (MSB) 4 READY 5 /WE 6 /CE 7 AUDIO 8 GND 9 NC 10 D7 (LSB) 11 D6 12 D5
# 13 D4 14 CLOCK 15 D3 16 VCC; CPU D7 to pin 3, CPU D0 to pin 10
dip("U20", "SN76489AN", ["D5", "D6", "D7", "/WAIT", "/IOE0W", "/IOE0W", "AUDIOOUT", "GND", None, "D0", "D1",
                         "D2", "D3", "PCLK", "D4", "+5V"], 200, 200)
two("R61", "1K", "CLK_Q", "PCLK", 200, 230)            # carried as a link
two("R64", "1K", "PCLK", "GND", 200, 234)

# --- Video multiplexer sheet -------------------------------------------------------------------
# U23 CD4066: A B-Y, B R-Y, D Y to the RF board, closed by Q3 while EXVIDEN is low; C the
# expansion's video, closed by EXVIDEN
dip("U23", "CD4066", ["RF_BY", "VMUX_C", "VMUX_C", "RF_RY", "VMUX_SEL", "EXVIDEN", "GND", "RF_EXVID", "EXVID",
                      "VMUX_C", "VMUX_Y", "VMUX_SEL", "VMUX_SEL", "+12V"], 220, 200)
two("R43", "10K", "EXVIDEN", "GND", 220, 230)
# Q3 closes A, B and D while EXVIDEN is low (its base through R48, folded in here)
row("Q3", "2N3906", "TO-92", ["+12V", "EXVIDEN", "VMUX_SEL"], 240, 230)
# J4 pin 8: the RF board's color subcarrier, PCLK through L15 (32 uH) and C78 (10 nF); both carried
# as links. The RF board's encoder takes its subcarrier from this pin.
two("L15", "32uH", "PCLK", "SUBC_L", 220, 236)
two("C78", "10nF", "SUBC_L", "RF_SUBC", 220, 238)
row("J4", "RF BOARD", "RISER-8", ["GND", "RF_AUDIO", "RF_RY", "RF_POWER", "VMUX_C", "RF_EXVID", "RF_BY", "RF_SUBC"],
    220, 240)

# --- Expansion and cartridge sheet -------------------------------------------------------------
# J1 cartridge connector, 30 contacts
row("J1", "CARTRIDGE", "EDGE-30",
    ["D2", "/ADC000", "D1", "D3", "D0", "D4", "A0", "D5", "A1", "D6", "A2", "D7", "GND", "A11", "A3", "A10", "A4",
     "/AD8000", "A13", "A14", "A5", "/ADA000", "A6", "A12", "A7", "A9", "/ADE000", "A8", "GND", "+5V"], 20, 280)
# J2 expansion connector, 60 contacts (40, 41, 59, 60 not wired on the plot)
J2 = {1: "GND", 2: "D3", 3: "A14", 4: "/AD4000", 5: "/AD2000", 6: "/HALT", 7: "/WR", 8: "/NMI", 9: "QUAD",
      10: "/BUSRQ", 11: "D1", 12: "/RESET", 13: "D0", 14: "/M1", 15: "D7", 16: "D6", 17: "A1", 18: "D4", 19: "A2",
      20: "A4", 21: "A13", 22: "A5", 23: "A6", 24: "A7", 25: "A8", 26: "A9", 27: "A10", 28: "MEMMAPOVR",
      29: "IOMAPOVR", 30: "EXAUD", 31: "EXVIDEN", 32: "EXVID", 33: "EXT_RST", 34: "PCLK", 35: "RESET", 36: "A11",
      37: "A12", 38: "VDCRST", 39: "J2_39", 42: "A15", 43: "A3", 44: "CPUCLK", 45: "D2", 46: "A0", 47: "D5",
      48: "/RFSH", 49: "/WAIT", 50: "/INT", 51: "/BUSACK", 52: "/RD", 53: "/MREQ", 54: "/IORQ", 55: "AUDIOOUT",
      56: "+12V", 57: "+5V", 58: "-5V"}
row("J2", "EXPANSION", "EDGE-60", [J2.get(k) for k in range(1, 61)], 100, 280, dx=2.0)
two("R26", "47", "CPUCLK", "J2_39", 100, 290)


def main():
    out = []
    w = out.append
    w("/* GENERATED by tools/gen_colecovision_board.py from the ColecoVision logic board schematic.")
    w(" * Edit the generator, not this file. */")
    w('#include "board_data.h"')
    w("")
    w("static const bd_zone_t zones[] = {")
    w('    { "COLECOVISION LOGIC BOARD", { 0.00f, 0.00f, 260.00f, 300.00f } },')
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
        w('    { "CV_%s", "%s", "%s", %d, %d },' % (ref, val, fp, f, len(pads)))
    w("};")
    w("")
    w("const board_data_t bd_colecovision = {")
    w("    .outline = { -4.00f, -4.00f, 264.00f, 304.00f },")
    w("    .zones   = zones,  .nzones  = 1,")
    w("    .nets    = nets,   .nnets   = %d," % len(nets))
    w("    .pads    = pads,   .npads   = %d," % npads)
    w("    .comps   = comps,  .ncomps  = %d," % len(comps))
    w("};")
    print("\n".join(out))


if __name__ == "__main__":
    main()
