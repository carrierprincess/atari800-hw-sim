#!/usr/bin/env python3
"""
fujiapple_from_gerbers.py - build a KiCad board of the Apple II FujiNet (FujiApple Rev1.1) from
its published manufacturing files.

The same reading as tools/fujinet_from_gerbers.py does for the Atari FujiNet, whose code this
uses: copper, pads, holes and part positions are the real board's, from the Gerbers, the drill
file and the placement list; nets are worked out from the copper. What is particular to this
board is here: the schematic's net names and pin numbers (FujiApple-Rev1.1-Schematic_20240218.jpg),
the land patterns of its packages, and the numbering of the parts no library pattern covers
(the radio module, the disk port header, the USB socket, the card socket and the buttons).

    python3 tools/fujiapple_from_gerbers.py GERBER_DIR --preview out.png
    python3 tools/fujiapple_from_gerbers.py GERBER_DIR --out hardware/fujinet-apple2/fujinet-apple2.kicad_pcb
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fujinet_from_gerbers as base

TITLE = "FujiNet for Apple II (FujiApple Rev1.1)"

NUMBERING = dict(base.NUMBERING)
NUMBERING.update({
    "TC_2917": ("Capacitor_Tantalum_SMD", "CP_EIA-7343-31_Kemet-D"),
})
REACH = dict(base.REACH)
REACH.update({"IDC20M": 13.0, "MicroSD Push/Push": 8.0, "VQFN-14 3.5x3.5mm": 2.6, "SOP-4/7x2.54": 5.0})

# Transcribed from the schematic: part -> pin -> net. Pins the schematic leaves open are not listed.
# J1 is numbered as the Disk II's 20-pin drive connector; on this board pin 7 carries EN3.5, pin 12
# HDSEL and pin 17 DRIVE2, which a Disk II card ties to ground, +5 V and +12 V.
def _lsf(a, b):
    d = {"1": "3V3", "7": "GND", "8": "IO25/BUF_EN", "14": "VCC", "15": "GND"}
    # 14: the schematic labels the translators' 5 V reference VCC_5V and draws it to nothing else; on
    # the copper it is VCC, the rail behind the two supply diodes. 15: the land under the part.
    for k, (x, y) in enumerate(zip(a, b)):
        if x: d[str(2 + k)] = x
        if y: d[str(13 - k)] = y
    return d

SCHEMATIC = {
    "U1": {"1": "GND", "2": "3V3", "3": "EN", "4": "IO36/DRIVE1", "5": "IO39/EN3.5", "6": "IO34/PH2", "7": "IO35/PH3",
           "8": "IO32/PH0/REQ", "9": "IO33/PH1", "10": "IO25/BUF_EN", "11": "IO26/WREQ", "12": "IO27/WRPROT/ACK",
           "13": "IO14/RDDATA", "14": "IO12/BUS_LED", "15": "GND", "16": "IO13/HDSEL", "23": "IO15/CARD_DET",
           "24": "IO2/WIFILED", "25": "IO0", "26": "IO4/SAFE_RESET", "29": "IO5/SPI_CS", "30": "IO18/SPI_CLK",
           "31": "IO19/SPI_MISO", "33": "IO21/DRIVE2", "34": "USB_TXO", "35": "USB_RXI", "36": "IO22/WRDATA",
           "37": "IO23/SPI_MOSI", "38": "GND", "39": "GND"},
    "J1": {"1": "GND", "2": "A2_PH0", "3": "GND", "4": "A2_PH1", "5": "GND", "6": "A2_PH2", "7": "A2_EN3.5", "8": "A2_PH3",
           "10": "A2_WREQ", "11": "APPLE2_5V", "12": "A2_HDSEL", "14": "A2_DRIVE1", "16": "A2_RDDATA", "17": "DRIVE2",
           "18": "A2_WRDATA", "20": "A2_WPROT"},
    "U3": _lsf(("IO32/PH0/REQ", "IO33/PH1", "IO34/PH2", "IO35/PH3"), ("A2_PH0", "A2_PH1", "A2_PH2", "A2_PH3")),
    "U4": _lsf(("IO39/EN3.5", "IO26/WREQ", None, "IO13/HDSEL"), ("A2_EN3.5", "A2_WREQ", None, "A2_HDSEL")),
    "U5": _lsf(("IO36/DRIVE1", "IO14/RDDATA", "IO22/WRDATA", "IO27/WRPROT/ACK"),
               ("A2_DRIVE1", "A2_RDDATA", "A2_WRDATA", "A2_WPROT")),
    "U2": {"2": "GND", "3": "USB_D+", "4": "USB_D-", "5": "Net-(U2-6)", "6": "Net-(U2-6)", "7": "USB_5V", "8": "Net-(U2-8)",
           "9": "CP2102_RESET", "19": "RTS", "20": "USB_RXI", "21": "USB_TXO", "23": "DTR"},
    "J2": {"1": "GND", "2": "USB_5V", "4": "Net-(J2-4)", "5": "USB_D-", "6": "USB_D+", "7": "USB_D-", "8": "USB_D+",
           "10": "Net-(J2-10)", "11": "USB_5V", "12": "GND"},
    "U6": {"1": "VCC", "2": "GND", "3": "VCC", "5": "3V3"},
    "VO1": {"1": "APPLE2_5V", "2": "Net-(VO1-2)", "3": "GND", "4": "IO21/DRIVE2"},
    "SD1": {"1": "DAT2", "2": "IO5/SPI_CS", "3": "IO23/SPI_MOSI", "4": "3V3", "5": "IO18/SPI_CLK", "6": "GND",
            "7": "IO19/SPI_MISO", "8": "DAT1", "9": "IO15/CARD_DET", "10": "GND"},
    "S1": {"1": "IO4/SAFE_RESET", "2": "GND"},
    "S2": {"1": "IO0", "2": "GND"},
}
# Two-pin parts: the two nets, in no order.
PAIRS = {
    "R1": ("IO4/SAFE_RESET", "3V3"), "R2": ("EN", "3V3"), "R3": ("3V3", "IO0"), "R4": ("Net-(D1-1)", "IO2/WIFILED"),
    "R5": ("Net-(D2-1)", "GND"), "R6": ("GND", "Net-(U2-8)"), "R7": ("CP2102_RESET", "Net-(U2-6)"),
    "R8": ("Net-(U2-8)", "USB_5V"), "R9": ("IO19/SPI_MISO", "3V3"), "R10": ("IO5/SPI_CS", "3V3"), "R11": ("DAT1", "3V3"),
    "R12": ("IO23/SPI_MOSI", "3V3"), "R13": ("IO15/CARD_DET", "3V3"), "R14": ("DAT2", "3V3"),
    "R15": ("Net-(J2-10)", "GND"), "R16": ("Net-(J2-4)", "GND"), "R17": ("A2_DRIVE1", "APPLE2_5V"),
    "R18": ("A2_RDDATA", "APPLE2_5V"), "R19": ("IO21/DRIVE2", "3V3"), "R20": ("Net-(VO1-2)", "DRIVE2"),
    "R21": ("A2_WREQ", "APPLE2_5V"), "R22": ("IO25/BUF_EN", "GND"),
    "C1": ("3V3", "GND"), "C2": ("EN", "GND"), "C3": ("Net-(U2-6)", "GND"), "C4": ("Net-(U2-6)", "GND"),
    "C5": ("USB_5V", "GND"), "C6": ("USB_5V", "GND"), "C7": ("3V3", "GND"), "C8": ("3V3", "GND"), "C9": ("VCC", "GND"),
    "C10": ("3V3", "GND"), "C11": ("APPLE2_5V", "GND"),
    "D1": ("3V3", "Net-(D1-1)"), "D2": ("IO12/BUS_LED", "Net-(D2-1)"), "D3": ("USB_D+", "GND"), "D4": ("USB_D-", "GND"),
    "D5": ("USB_5V", "VCC"), "D6": ("APPLE2_5V", "VCC"),
}


# The parts no library pattern numbers, and the pads that are theirs: (long side, short side) in mm.
OWN_PADS = {
    (2.0, 0.9): ("U1",), (5.0, 3.0): ("U1",), (1.52, 1.52): ("J1",),
    (1.14, 0.3): ("J2",), (1.14, 0.6): ("J2",), (1.8, 0.9): ("J2",), (2.1, 0.9): ("J2",),
    (0.85, 0.28): ("U3", "U4", "U5"), (2.05, 2.05): ("U3", "U4", "U5"),
    (2.0, 0.6): ("SD1",), (1.75, 1.45): ("SD1",), (2.25, 1.75): ("SD1",),
    (1.6, 1.6): ("S1", "S2"), (1.9, 1.9): ("S1", "S2"), (2.2, 1.2): ("VO1",),
}


def _rel(fp, pad):
    import pcbnew
    return (pcbnew.ToMM(pad.GetPosition().x - fp.GetPosition().x), pcbnew.ToMM(pad.GetPosition().y - fp.GetPosition().y))


def _size(pad):
    import pcbnew
    w, h = pcbnew.ToMM(pad.GetSize().x), pcbnew.ToMM(pad.GetSize().y)
    return (round(max(w, h), 2), round(min(w, h), 2))


def _ring(fp, pads):
    """Pads in the order pins count: counter-clockwise seen from the part's own side."""
    import math
    import pcbnew
    flip = -1.0 if fp.GetLayer() == pcbnew.B_Cu else 1.0
    cx = sum(_rel(fp, p)[0] for p in pads) / len(pads)
    cy = sum(_rel(fp, p)[1] for p in pads) / len(pads)
    return sorted(pads, key=lambda p: math.atan2(-(_rel(fp, p)[1] - cy), flip * (_rel(fp, p)[0] - cx)))


def _agree(sch, pin_net):
    pins = [p for p in sch if p in pin_net]
    return sum(1 for i, a in enumerate(pins) for c in pins[i + 1:] if (sch[a] == sch[c]) == (pin_net[a] == pin_net[c]))


def number_own_parts(board):
    """Gives each pad no library pattern claimed to the part it belongs to, by its land size, and
    numbers those parts' pins from their own geometry. Where a pattern fits more than one way
    round, the way the schematic's nets agree with the copper is kept, and it has to be the only
    one. Returns notes for the report."""
    import pcbnew
    notes = []
    fps = {f.GetReference(): f for f in board.GetFootprints()}
    stray, gone = 0, board.fa_gone
    for f in list(fps.values()):
        for pad in list(f.Pads()):
            if not pad.GetNumber().startswith("P"):
                continue
            size = _size(pad)
            if size[0] <= 0.25:                 # a dot of track copper flashed on a via, not a land
                pad.SetNetCode(0); f.Remove(pad); gone.append(pad); stray += 1
                continue
            owners = OWN_PADS.get(size)
            if not owners:
                notes.append(f"{f.GetReference()}: a {size[0]} x {size[1]} mm pad that belongs to no known part (left as {pad.GetNumber()})")
                continue
            side_ok = [fps[r] for r in owners if pad.HasHole() or pad.IsOnLayer(fps[r].GetLayer())]
            own = min(side_ok or [fps[r] for r in owners], key=lambda o: (o.GetPosition() - pad.GetPosition()).EuclideanNorm())
            if own is not f:
                f.Remove(pad); pad.SetParent(own); own.Add(pad)
            pad.SetNumber("P")
    if stray:
        notes.append(f"{stray} dots of track copper on vias were not made pads")

    # U1, the ESP32-WROVER: 19 lands a side on a 1.27 mm pitch. Seen from above with the antenna
    # up, pin 1 is top left, the pins count down the left side and back up the right, and pin 39
    # is the ground land under the can.
    u1 = fps["U1"]
    side = [p for p in u1.Pads() if _size(p) == (2.0, 0.9)]
    top = min(_rel(u1, p)[1] for p in side)
    for way in ("antenna up", "antenna down"):
        for p in u1.Pads():
            x, y = _rel(u1, p)
            k = round((y - top) / 1.27)
            if _size(p) != (2.0, 0.9): p.SetNumber("39")
            elif way == "antenna up": p.SetNumber(str(1 + k if x < 0 else 38 - k))
            else: p.SetNumber(str(1 + (18 - k) if x > 0 else 38 - (18 - k)))
        got = _agree(SCHEMATIC["U1"], {p.GetNumber(): p.GetNetCode() for p in u1.Pads()})
        notes.append(f"U1 numbered with the {way}: {got} pin pairs agree with the schematic")
        if way == "antenna up": up = got
    if up > got:
        for p in u1.Pads():
            x, y = _rel(u1, p)
            k = round((y - top) / 1.27)
            if _size(p) == (2.0, 0.9): p.SetNumber(str(1 + k if x < 0 else 38 - k))
    elif up == got:
        raise SystemExit("U1: the copper does not tell which end the antenna is at")
    gnd = next(p.GetNetCode() for p in u1.Pads() if p.GetNumber() == "1")

    # J1, the 2 x 10 header: the square land is pin 1, its row holds the odd pins.
    j1 = fps["J1"]
    one = [p for p in j1.Pads() if p.GetShape() == pcbnew.PAD_SHAPE_RECT]
    if len({(round(_rel(j1, p)[0], 1), round(_rel(j1, p)[1], 1)) for p in one}) != 1:
        raise SystemExit("J1: no single square land for pin 1")
    x1, y1 = _rel(j1, one[0])
    for p in j1.Pads():
        x, y = _rel(j1, p)
        p.SetNumber(str(1 + 2 * round(abs(x - x1) / 2.54) + (1 if abs(y - y1) > 1.0 else 0)))

    # U3 to U5, 14-pin VQFN (RGY): two lands on each end, five on each side, pins 1 and 14 on one
    # end, a ground land in the middle (15).
    for ref in ("U3", "U4", "U5"):
        f = fps[ref]
        edge = [p for p in f.Pads() if _size(p) == (0.85, 0.28)]
        for p in f.Pads(): p.SetNumber("15")
        if len(edge) != 14:
            raise SystemExit(f"{ref}: {len(edge)} edge lands, 14 expected")
        ring = _ring(f, edge)
        xs = [abs(_rel(f, p)[0]) for p in edge]
        ys = [abs(_rel(f, p)[1]) for p in edge]
        ends_x = sum(1 for v in xs if v > max(xs) - 0.2) == 4
        is_end = lambda p: (abs(_rel(f, p)[0]) > max(xs) - 0.2) if ends_x else (abs(_rel(f, p)[1]) > max(ys) - 0.2)
        starts = [k for k in range(14) if is_end(ring[k]) and not is_end(ring[(k + 1) % 14])]
        scores = []
        for k in starts:
            pin_net = {str(1 + (j - k) % 14): ring[j].GetNetCode() for j in range(14)}
            pin_net["15"] = next(p.GetNetCode() for p in f.Pads() if _size(p) == (2.05, 2.05))
            scores.append((_agree(SCHEMATIC[ref], pin_net), k))
        scores.sort(reverse=True)
        if len(scores) != 2 or scores[0][0] == scores[1][0]:
            for q in ring: print("     ", q.GetNumber(), [round(v, 2) for v in _rel(f, q)], q.GetNetCode())
            raise SystemExit(f"{ref}: the copper does not tell which way round it is {scores}")
        for j in range(14): ring[j].SetNumber(str(1 + (j - scores[0][1]) % 14))
        notes.append(f"{ref}: pin 1 placed by the schematic's nets ({scores[0][0]} pin pairs agree, {scores[1][0]} the other way round)")

    # VO1, the optocoupler: four lands, pin 3 (the emitter) is the one on ground.
    f = fps["VO1"]
    ring = _ring(f, list(f.Pads()))
    if len(ring) != 4: raise SystemExit(f"VO1: {len(ring)} lands, 4 expected")
    xs = {round(_rel(f, p)[0], 1) for p in ring}
    ys = {round(_rel(f, p)[1], 1) for p in ring}
    row = (lambda p: round(_rel(f, p)[1], 1)) if len(ys) == 2 and max(ys) - min(ys) > max(xs) - min(xs) else (lambda p: round(_rel(f, p)[0], 1))
    starts = [k for k in range(4) if row(ring[k]) == row(ring[(k + 1) % 4]) and ring[(k + 2) % 4].GetNetCode() == gnd]
    if len(starts) != 1: raise SystemExit("VO1: the ground land does not tell which way round it is")
    for j in range(4): ring[j].SetNumber(str(1 + (j - starts[0]) % 4))

    # SD1, the card socket: nine lands in a row, 1 to 8 the card's contacts and 9 the card switch;
    # pin 6 is ground. The shell's lands are 10.
    f = fps["SD1"]
    row = sorted((p for p in f.Pads() if _size(p) == (2.0, 0.6)), key=lambda p: (_rel(f, p)[1], _rel(f, p)[0]))
    for p in f.Pads(): p.SetNumber("10")
    ways = [w for w in (row, row[::-1]) if len(w) == 9 and w[5].GetNetCode() == gnd and w[3].GetNetCode() != gnd]
    if len(ways) != 1: raise SystemExit(f"SD1: {len(row)} contact lands; ground does not tell which end pin 1 is at")
    for n, p in enumerate(ways[0], 1): p.SetNumber(str(n))

    # S1, S2: the contact on ground is 2, the other 1; the larger holes are the body's lugs.
    for ref in ("S1", "S2"):
        f = fps[ref]
        for p in f.Pads():
            p.SetNumber("MP" if _size(p) != (1.6, 1.6) else "2" if p.GetNetCode() == gnd else "1")

    # J2, the USB-C socket: the twelve lands in a row are 1 to 12, the shell's lugs S1. The row
    # reads the same from both ends but for D+ and D-; see fix_usb().
    f = fps["J2"]
    row = sorted((p for p in f.Pads() if _size(p)[0] == 1.14), key=lambda p: (_rel(f, p)[1], _rel(f, p)[0]))
    if len(row) != 12: raise SystemExit(f"J2: {len(row)} signal lands, 12 expected")
    for p in f.Pads(): p.SetNumber("S1")
    for n, p in enumerate(row, 1): p.SetNumber(str(n))
    return notes


def fix_usb(board):
    """True if J2's row had to be counted from the other end: pin 5 is on the bridge's D- pin."""
    fps = {f.GetReference(): f for f in board.GetFootprints()}
    net = lambda ref, pin: next(p.GetNetCode() for p in fps[ref].Pads() if p.GetNumber() == pin)
    dm, dp = net("U2", "4"), net("U2", "3")
    if net("J2", "5") == dm and net("J2", "6") == dp:
        return False
    if not (net("J2", "5") == dp and net("J2", "6") == dm):
        raise SystemExit("J2: its data lands are not on the USB bridge's D+ and D- pins")
    for p in fps["J2"].Pads():
        if p.GetNumber().isdigit(): p.SetNumber(str(13 - int(p.GetNumber())))
    return True


def apply_schematic(board):
    import contextlib
    import io
    board.fa_gone = []                      # removed pads are kept alive until the board is saved
    notes = number_own_parts(board)
    with contextlib.redirect_stdout(io.StringIO()):
        _base_apply(board)                      # numbers U2, which tells which way J2's row counts
    if fix_usb(board):
        notes.append("J2: row counted from the other end, so that pin 5 is on the USB bridge's D-")
    _base_apply(board)
    for n in notes: print("   " + n)
    tb = board.GetTitleBlock()
    tb.SetTitle(TITLE)
    for f in board.GetFootprints():
        left = sorted({p.GetNumber() for p in f.Pads() if p.GetNumber().startswith("P")})
        if left: print(f"   {f.GetReference()}: pads without a pin number: {left}")
        f.SetFPID(type(f.GetFPID())("fujiapple", str(f.GetFPID().GetLibItemName())))


_base_apply = base.apply_schematic


def dump(board):
    import pcbnew
    for f in board.GetFootprints():
        if f.GetReference() in ("U1", "J1", "J2", "U3", "U4", "U5", "SD1", "S1", "S2", "VO1", "Q1", "U6", "C11", "U2"):
            print(f.GetReference(), "layer", f.GetLayerName(), len(f.Pads()))
            for p in sorted(f.Pads(), key=lambda p: (p.GetNumber())):
                x, y = _rel(f, p)
                print("   %-4s %7.2f %7.2f  %.2fx%.2f %s hole=%d net=%d" % (p.GetNumber(), x, y, pcbnew.ToMM(p.GetSize().x),
                      pcbnew.ToMM(p.GetSize().y), p.GetOrientationDegrees(), p.HasHole(), p.GetNetCode()))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("gerbers")
    ap.add_argument("--preview")
    ap.add_argument("--out", help="write the KiCad board here")
    ap.add_argument("--dump", action="store_true")
    args = ap.parse_args()
    b = base.load(args.gerbers)
    x0, y0, x1, y1 = b["box"]
    b["origin"] = ((x0 + x1) / 2, (y0 + y1) / 2)
    print(f"holes: {len(b['holes'])}, parts: {len(b['places'])}, board {x1 - x0:.2f} x {y1 - y0:.2f} mm")
    base.NUMBERING, base.REACH, base.SCHEMATIC, base.PAIRS = NUMBERING, REACH, SCHEMATIC, PAIRS
    base.apply_schematic = apply_schematic
    base.finish_pins = dump if args.dump else (lambda board: None)
    if args.preview:
        base.preview(b, args.preview)
    if args.out:
        base.write_kicad(b, args.out)


if __name__ == "__main__":
    main()
