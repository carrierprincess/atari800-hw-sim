#!/usr/bin/env python3
"""
gen_atari2600_board.py - generate src/blocks/atari2600/board_data.c, the Atari 2600 (CX2600,
1976-1979 main board) netlist, from its schematic:

  Atari, "1976 to 1979 Video Computer System (main & switch boards)", CX-2600 sheet 1 of 4,
  as scanned by AtariAge (Schematic_Atari2600_2000.png); parts and reference designators of the
  ICs, sockets and crystal from the Atari 2600/2600A Field Service Manual FD100133 Rev. 02
  (Jan 1983), section 8, CX2600 parts list.

What the netlist holds: every pin of the 6507 (A200), TIA (A201), 6532 (A202) and 4050 (A203),
the cartridge socket J200, the two controller jacks, the pull-up resistors and the two reset
networks, the console switches (on the switch board, wired to the 6532's port B), and the
crystal oscillator's output to the TIA's OSC pin. The video summing network, the 4.5 MHz sound
oscillator (Q202), the RF modulator and the regulator are the board's video and power stages,
modeled by the board block itself (src/blocks/atari2600/atari2600.c), not as nets.

The scan gives no reference designators for the resistors, so they are named by what they do
(R_FIRE_L, R_RDY, ...); which of J202 and J203 is the left jack is not legible on the scan, so
the jacks are named J_LEFT and J_RIGHT as the schematic labels them. Pad positions are a plain
placement for drawing, not the real board's: the real board file does not exist yet.

Usage:
    python3 tools/gen_atari2600_board.py > src/blocks/atari2600/board_data.c
"""

PREFIX = "VCS$"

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
    """pins: list of net names for pins 1..N (None for unconnected)."""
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


A = ["A%d" % i for i in range(13)]
D = ["D%d" % i for i in range(8)]

# A200 6507: 1 /RES 2 VSS 3 RDY 4 VCC 5-17 A0-A12 18-25 D7-D0 26 R/W 27 PHI0 28 PHI2
dip("A200", "6507", ["/RES_CPU", "GND", "RDY", "+5V"] + A + D[::-1] + ["R/W", "PHI0", "PHI2"], 20, 20)

# A201 TIA: 1 VSS 2 SYNC 3 RDY 4 PHI0 5 LUM1 6 BLK 7 LUM2 8 LUM0 9 COL 10 DEL 11 OSC 12 AUD0
# 13 AUD1 14-19 D0-D5 20 VCC 21 /CS3 (A7) 22 /CS2 (GND) 23 CS1 (+5V) 24 /CS0 (A12) 25 R/W 26 PHI2
# 27-32 A5-A0 33 D6 34 D7 35 I5 36 I4 37 I3 38 I2 39 I1 40 I0
dip("A201", "TIA C010444", ["GND", "SYNC", "RDY", "PHI0", "LUM1", "BLK", "LUM2", "LUM0", "COL", "DEL", "OSC",
                            "AUDIO", "AUDIO"] + D[:6] + ["+5V", "A7", "GND", "+5V", "A12", "R/W", "PHI2"] +
    A[5::-1] + ["D6", "D7", "FIRE_R_BUF", "FIRE_L_BUF", "POT_R9", "POT_R5", "POT_L9", "POT_L5"], 60, 20)

# A202 6532: 1 VSS 2-7 A5-A0 8-15 PA0-PA7 16 PB7 17 PB6 18 PB5 19 PB4 20 VCC 21 PB3 22 PB2 23 PB1
# 24 PB0 25 /IRQ 26-33 D7-D0 34 /RES 35 R/W 36 /RS (A9) 37 /CS2 (A12) 38 CS1 (A7) 39 PHI2 40 A6
dip("A202", "6532 C010750", ["GND"] + A[5::-1] + ["PA%d" % i for i in range(8)] +
    ["PB7", "PB6", None, None, "+5V", "PB3", None, "PB1", "PB0", None] + D[::-1] +
    ["/RES_RIOT", "R/W", "A9", "A12", "A7", "PHI2", "A6"], 100, 20)

# A203 4050: a 3->2 LUM0, b 5->4 SYNC, c 7->6 right fire, d 9->10 left fire, e 11->12 LUM1, f 14->15 LUM2
dip("A203", "4050 C010816", ["+5V", "LUM0_BUF", "LUM0", "SYNC_BUF", "SYNC", "FIRE_R_BUF", "FIRE_R", "GND",
                             "FIRE_L", "FIRE_L_BUF", "LUM1", "LUM1_BUF", None, "LUM2", "LUM2_BUF", None], 140, 20)

# J200 cartridge socket, 24 contacts as the schematic numbers them
row("J200", "CARTRIDGE", "CART-24",
    ["A7", "A6", "A5", "A4", "A3", "A2", "A1", "A0", "D0", "D1", "D2", "GND",
     "D3", "D4", "D5", "D6", "D7", "A12", "A10", "A11", "A9", "A8", "+5V", "GND"], 20, 90)

# controller jacks: 1-4 the switches to the 6532's port A, 5 and 9 the paddles (through 1800 ohms
# to the TIA's I0-I3), 6 the button, 7 +5 V, 8 ground
row("J_LEFT", "LEFT CONTROLLER", "DE9", ["PA4", "PA5", "PA6", "PA7", "JL5", "FIRE_L", "+5V", "GND", "JL9"], 100, 90)
row("J_RIGHT", "RIGHT CONTROLLER", "DE9", ["PA0", "PA1", "PA2", "PA3", "JR5", "FIRE_R", "+5V", "GND", "JR9"], 140, 90)
two("R_PAD_L5", "1800", "JL5", "POT_L5", 100, 105)
two("R_PAD_L9", "1800", "JL9", "POT_L9", 100, 110)
two("R_PAD_R5", "1800", "JR5", "POT_R5", 140, 105)
two("R_PAD_R9", "1800", "JR9", "POT_R9", 140, 110)

# pull-ups
two("R_FIRE_L", "10K", "+5V", "FIRE_L", 100, 70)
two("R_FIRE_R", "10K", "+5V", "FIRE_R", 140, 70)
two("R_RDY", "4700", "+5V", "RDY", 20, 70)
two("R_LUM0", "3300", "+5V", "LUM0", 60, 70)
two("R_SYNC", "3300", "+5V", "SYNC", 60, 74)
two("R_LUM1", "3300", "+5V", "LUM1", 60, 78)
two("R_LUM2", "3300", "+5V", "LUM2", 60, 82)
two("R_COL", "1K", "+5V", "COL", 75, 70)
two("R_AUD", "1K", "+5V", "AUDIO", 75, 74)

# the reset networks: 10K and 4.7 uF on the 6507's /RES, 24K and 0.1 uF on the 6532's
two("R_RES_CPU", "10K", "+5V", "/RES_CPU", 20, 78)
two("C_RES_CPU", "4.7uF", "/RES_CPU", "GND", 20, 82)
two("R_RES_RIOT", "24K", "+5V", "/RES_RIOT", 100, 78)
two("C_RES_RIOT", "0.1uF", "/RES_RIOT", "GND", 100, 82)

# the console switches on the switch board: each closes its 6532 port B line to ground
two("S_RESET", "GAME RESET", "PB0", "GND", 180, 20)
two("S_SELECT", "GAME SELECT", "PB1", "GND", 180, 25)
two("S_COLOR", "B/W - COLOR", "PB3", "GND", 180, 30)
two("S_DIFF_L", "LEFT DIFFICULTY", "PB6", "GND", 180, 35)
two("S_DIFF_R", "RIGHT DIFFICULTY", "PB7", "GND", 180, 40)

# X200 and its oscillator (Q200, Q201): its output is the TIA's OSC
row("X200", "3.579575 MHz", "OSC", ["OSC", "GND"], 60, 100)


def main():
    out = []
    w = out.append
    w("/* GENERATED by tools/gen_atari2600_board.py from the CX2600 main board schematic.")
    w(" * Edit the generator, not this file. */")
    w('#include "board_data.h"')
    w("")
    w("static const bd_zone_t zones[] = {")
    w('    { "ATARI CX2600 MAIN BOARD (C010434)", { 0.00f, 0.00f, 200.00f, 120.00f } },')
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
        w('    { "VCS_%s", "%s", "%s", %d, %d },' % (ref, val, fp, f, len(pads)))
    w("};")
    w("")
    w("const board_data_t bd_atari2600 = {")
    w("    .outline = { -4.00f, -4.00f, 204.00f, 124.00f },")
    w("    .zones   = zones,  .nzones  = 1,")
    w("    .nets    = nets,   .nnets   = %d," % len(nets))
    w("    .pads    = pads,   .npads   = %d," % npads)
    w("    .comps   = comps,  .ncomps  = %d," % len(comps))
    w("};")
    print("\n".join(out))


if __name__ == "__main__":
    main()
