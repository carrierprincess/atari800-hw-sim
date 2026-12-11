#!/usr/bin/env python3
"""Build Sapphira, our ColecoVision cartridge board for one 16K EPROM, as a KiCad project:
schematic and routed board, both from the one description of the circuit in this file.

usage: make_coleco_cart_kicad.py sch    hardware/coleco-cart/coleco-cart.kicad_sch
       make_coleco_cart_kicad.py pcb    hardware/coleco-cart/coleco-cart.kicad_pcb   (routed, stamped)
       make_coleco_cart_kicad.py placed placed.kicad_pcb       (placed, not routed: for the router)
       make_coleco_cart_kicad.py route  --jar <freerouting-2.6.0.jar>   (writes hardware/coleco-cart/coleco-cart.ses)
       make_coleco_cart_kicad.py table  > src/blocks/coleco_cart/board_data.c   (the simulator's table, from the board)
       make_coleco_cart_kicad.py rotcheck <cache folder>   (each fitted footprint against JLCPCB's)

The pcb step also writes JLCPCB's files into hardware/coleco-cart/fab: Gerbers, drill file, BOM,
placement list, and the list of parts fitted by hand.

The circuit. Coleco's own cartridges put one chip on each 8K select (/CS1-/CS4: "Used to select
separate IC's inside the cartridge", ColecoVision Technical Manual). This board holds one 16K x 8
EPROM (27128 / 27C128 pinout) for 8000-BFFF instead: a 74LS08 gate ANDs /CS1 (8000) and /CS2 (A000)
into the EPROM's /CE and /OE, low while either select is low, and the slot's A13 picks the half.
A12-A0 and D7-D0 go straight through. VPP and /PGM are tied to +5 V, as for reading; the unused
gates' inputs are on ground. The EPROM sits in a socket, so a burned chip is pushed in by hand.

The edge. Thirty fingers at 2.54 mm, odd numbers on the back and even on the front, numbered as the
ColecoVision's cartridge slot J1 (links/coleco_cart.h; the same numbers as the slot on Johnathan
Convertino's mini_colecovision board). The footprint, with the finger end of the board outline, is
his Colecovision_Cartridge (MIT license, hardware/coleco-cart/LICENSE-mini_colecovision.txt),
copied into hardware/coleco-cart/coleco-cart.pretty with one change: it allows solder mask
bridges, for its one mask opening over all the fingers. The board is as wide as that
footprint (40.13 mm) and 59.0 mm long, the size of the ColecoVision cartridge board shared on
OSH Park (40.4 x 59.0 mm).

Parts are through-hole: a 28 pin DIP socket, a 74LS08 in DIP-14 and two 100 nF disc capacitors,
from the KiCad libraries. Two copper layers with ground poured on both; routed by Freerouting
(the session is kept beside the board and read back by the pcb step, so the board is the same on
every run; only the route step needs Java)."""
import json, os, re, shutil, subprocess, sys, tempfile, uuid

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_cart_kicad as kc            # the s-expression and library helpers

ROOT = os.path.normpath(os.path.join(HERE, ".."))
HW = os.path.join(ROOT, "hardware", "coleco-cart")
SES = os.path.join(HW, "coleco-cart.ses")
PRETTY = os.path.join(HW, "coleco-cart.pretty")
NS = uuid.UUID("2f0c9b77-1d55-5f0e-8a61-3c1b9d44a0e2")

# ------------------------------------------------------------------------------------------
# The circuit
# ------------------------------------------------------------------------------------------
PARTS = []      # (ref, symbol, value, footprint, {pin number: net}, (x, y, rotation) or None)

def part(ref, sym, value, fp, pins, at=None):
    PARTS.append((ref, sym, value, fp, pins, at))

# The slot's contacts (links/coleco_cart.h): pin 13 (shield) and 29 are ground, 30 is +5 V
EDGE = ["D2", "/CS3", "D1", "D3", "D0", "D4", "A0", "D5", "A1", "D6", "A2", "D7", "GND", "A11", "A3",
        "A10", "A4", "/CS1", "A13", "A14", "A5", "/CS2", "A6", "A12", "A7", "A9", "/CS4", "A8", "GND", "+5V"]
EDGE_NC = {"/CS3", "/CS4", "A14"}           # on the edge, used by nothing on this board
part("J1", "fujibench:Coleco_Cartridge_Edge", "ColecoVision cartridge edge", "coleco-cart:Colecovision_Cartridge",
     {str(i + 1): (None if n in EDGE_NC else n) for i, n in enumerate(EDGE)}, (0.0, 0.0, 0))

EPROM = ["+5V", "A12", "A7", "A6", "A5", "A4", "A3", "A2", "A1", "A0", "D0", "D1", "D2", "GND",
         "D3", "D4", "D5", "D6", "D7", "/ROMCE", "A10", "/ROMCE", "A11", "A9", "A8", "A13", "+5V", "+5V"]
part("U1", "Memory_EPROM:27C128", "27C128", "Package_DIP:DIP-28_W15.24mm_Socket",
     {str(i + 1): n for i, n in enumerate(EPROM)}, (6.0, -50.5, 0))

GATE = ["/CS1", "/CS2", "/ROMCE", "GND", "GND", None, "GND", None, "GND", "GND", None, "GND", "GND", "+5V"]
part("U2", "74xx:74LS08", "74LS08", "Package_DIP:DIP-14_W7.62mm",
     {str(i + 1): n for i, n in enumerate(GATE)}, (29.5, -50.5, 0))

part("C1", "Device:C", "100nF", "Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P5.00mm", {"1": "+5V", "2": "GND"}, (29.5, -30.0, 0))
part("C2", "Device:C", "100nF", "Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P5.00mm", {"1": "+5V", "2": "GND"}, (6.0, -12.5, 0))

# Supplier numbers, each read from JLCPCB's parts search on 2026-12-11 with its stock then, by
# reference: (LCSC number, maker part number, status). "assembled" parts go to JLCPCB's BOM and
# placement files (JLCPCB fits through-hole parts too); the rest go to fab/coleco-cart-hand-assembled.csv.
STOCK_DATE = "2026-12-11"
SUPPLY = {
    "J1": ("", "edge fingers of the board itself", "not a part"),
    "U1": ("C72121", "CONNFLY DS1009-28AT1WX-0A2 (28 pin DIP socket, 15.24 mm rows)",
           "assembled; extended; 1680 in stock"),
    "U2": ("C2869595", "Texas Instruments SN74LS08N", "assembled; extended; 63 in stock"),
    "C1": ("C254085", "Dersonic CC1H104MC1FD3F6C10MF (100 nF 50 V, 5.08 mm leads)", "assembled; extended; 246280 in stock"),
    "C2": ("C254085", "Dersonic CC1H104MC1FD3F6C10MF (100 nF 50 V, 5.08 mm leads)", "assembled; extended; 246280 in stock"),
}
# Fitted by hand into U1's socket after it is burned in a programmer; JLCPCB lists no 27C128 in stock
# (C17325843 and the other 27C128 numbers showed 0 on 2026-12-11).
HAND = [("U1", "27C128 EPROM, 16K x 8 (27128 pinout), burned with the game", "",
         "burned in an EPROM programmer, then pushed into the socket; no 27C128 in stock at JLCPCB")]

# The turn (degrees, added to the board's) and the offset (mm, in the footprint's own frame) that take
# each KiCad footprint to JLCPCB's footprint for the part, found by "make_coleco_cart_kicad.py rotcheck"
# (tools/jlc_rotcheck.py). The placement list applies them; a fitted part with no line here stops the build.
JLC_CORRECTION = {   # supplier number: (turn, dx, dy), checked 2026-12-11
    "C254085": (0, 2.500, -0.000),   # C_Disc_D5.0mm_W2.5mm_P5.00mm: 2 pads within 0.000 mm
    "C2869595": (270, 3.810, 7.620),   # DIP-14_W7.62mm: 14 pads within 0.000 mm
    "C72121": (270, 7.620, 16.510),   # DIP-28_W15.24mm_Socket: 28 pads within 0.000 mm
}

POWER_FLAGS = ["+5V", "GND"]
POWER_NETS = ["+5V", "GND"]

# The board: footprint coordinates of J1, whose origin is at ORIGIN on the sheet. Its outline
# lines give the finger end (y up to -6.858); the rest is drawn here.
ORIGIN = (100.0, 100.0)
X0, X1 = 1.524, 41.656                  # the footprint's sides
FINGER_TOP = -6.858                     # where the footprint's outline lines stop
TOP = 3.302 - 59.0                      # the far end of the board
KEEP_FINGERS = -8.6                     # no parts below this (the fingers go into the slot)

CLASSES = {"Default": (0.25, 0.2, 0.7, 0.35), "Power": (0.5, 0.2, 0.8, 0.4)}
MIN_TRACK = 0.25

# ------------------------------------------------------------------------------------------
# Symbols and the netlist
# ------------------------------------------------------------------------------------------
Q = kc.Q

def edge_symbol():
    f = lambda s: ["effects", ["font", ["size", "1.27", "1.27"]]] + ([["hide", "yes"]] if s else [])
    sym = ["symbol", Q("fujibench:Coleco_Cartridge_Edge"), ["exclude_from_sim", "no"], ["in_bom", "yes"],
           ["on_board", "yes"],
           ["property", Q("Reference"), Q("J"), ["at", "0", "22.86", "0"], f(0)],
           ["property", Q("Value"), Q("Coleco_Cartridge_Edge"), ["at", "0", "-22.86", "0"], f(0)],
           ["property", Q("Footprint"), Q("coleco-cart:Colecovision_Cartridge"), ["at", "0", "0", "0"], f(1)],
           ["property", Q("Datasheet"), Q(""), ["at", "0", "0", "0"], f(1)],
           ["property", Q("Description"), Q("ColecoVision / Adam cartridge edge, 2x15, 2.54 mm"), ["at", "0", "0", "0"], f(1)]]
    body = ["symbol", Q("Coleco_Cartridge_Edge_0_1"),
            ["rectangle", ["start", "-10.16", "20.32"], ["end", "10.16", "-20.32"],
             ["stroke", ["width", "0.254"], ["type", "default"]], ["fill", ["type", "background"]]]]
    pins = ["symbol", Q("Coleco_Cartridge_Edge_1_1")]
    for i in range(30):
        side, row = i % 2, i // 2          # odd numbers down the left (back), even down the right (front)
        y = 17.78 - 2.54 * row
        pins.append(["pin", "passive", "line", ["at", "%.2f" % (-12.7 if side == 0 else 12.7), "%.2f" % y,
                                               "0" if side == 0 else "180"], ["length", "2.54"],
                     ["name", Q(EDGE[i]), f(0)], ["number", Q(str(i + 1)), f(0)]])
    return sym + [body, pins]

def symbol_def(symname):
    lib, name = symname.split(":")
    return edge_symbol() if lib == "fujibench" else kc.library_symbol(lib, name)

def resolve(ref, sdef, pins):
    out = {}
    for unit, num, name, *_ in kc.symbol_pins(sdef):
        if num not in pins: sys.exit("%s: pin %s (%s) has no net" % (ref, num, name))
        out[num] = pins[num]
    extra = set(pins) - set(out)
    if extra: sys.exit("%s: no such pins: %s" % (ref, sorted(extra)))
    return out

def netlist():
    nets, resolved = {}, {}
    for ref, sym, value, fp, pins, at in PARTS:
        r = resolve(ref, symbol_def(sym), pins)
        resolved[ref] = r
        for num, net in r.items():
            if net is not None: nets.setdefault(net, set()).add((ref, num))
    return nets, resolved

# ------------------------------------------------------------------------------------------
# Schematic
# ------------------------------------------------------------------------------------------
def make_schematic(out):
    root = str(uuid.uuid5(NS, "sheet"))
    nets, resolved = netlist()
    lib_symbols, items, seen = ["lib_symbols"], [], {}
    x, y, shelf = 30.0, 40.0, 0.0
    font = ["effects", ["font", ["size", "1.27", "1.27"]]]
    LABEL = {0: (180, "right"), 180: (0, "left"), 90: (270, "right"), 270: (90, "left")}
    n = [0]
    def uid():
        n[0] += 1
        return Q(str(uuid.uuid5(NS, "sch %d" % n[0])))
    num = kc.num

    def place(ref, symname, value, fp, table, flag_net=None):
        nonlocal x, y, shelf
        if symname not in seen:
            seen[symname] = symbol_def(symname)
            lib_symbols.append(seen[symname])
        sp = kc.symbol_pins(seen[symname])
        units = sorted({u for u, *_ in sp if u != 0}) or [1]
        for unit in units:
            mine = [p for p in sp if p[0] in (0, unit)]
            horiz = any(p[5] in (0, 180) for p in mine)
            vert = any(p[5] in (90, 270) for p in mine)
            mx, my = (30.0 if horiz else 6.0), (30.0 if vert else 9.0)
            x0, x1 = min(p[3] for p in mine) - mx, max(p[3] for p in mine) + mx
            y0, y1 = min(-p[4] for p in mine) - my, max(-p[4] for p in mine) + my
            w, h = x1 - x0, y1 - y0
            if x + w > 400.0: x, y, shelf = 30.0, y + shelf + 6.0, 0.0
            sx = round((x - x0) / 2.54) * 2.54
            sy = round((y - y0) / 2.54) * 2.54
            x += w + 4.0
            shelf = max(shelf, h)
            top = min(-p[4] for p in mine)
            items.append(["symbol", ["lib_id", Q(symname)], ["at", num(sx), num(sy), "0"], ["unit", str(unit)],
                          ["exclude_from_sim", "no"], ["in_bom", "yes"], ["on_board", "yes"], ["dnp", "no"], ["uuid", uid()],
                          ["property", Q("Reference"), Q(ref), ["at", num(sx), num(sy + top - 6.35), "0"], font],
                          ["property", Q("Value"), Q(value), ["at", num(sx), num(sy + top - 3.81), "0"], font],
                          ["property", Q("Footprint"), Q(fp), ["at", num(sx), num(sy), "0"],
                           ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]],
                          ["instances", ["project", Q("coleco-cart"),
                                         ["path", Q("/" + root), ["reference", Q(ref)], ["unit", str(unit)]]]]])
            done = set()
            for u, pnum, name, px, py, ang in mine:
                net = flag_net if flag_net else table[pnum]
                wx, wy = sx + px, sy - py
                if (wx, wy) in done: continue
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
           ["uuid", Q(root)], ["paper", Q("A3")],
           ["title_block", ["title", Q("Sapphira: ColecoVision cartridge, 16K EPROM")], ["rev", Q("0.1")],
            ["company", Q("fujibench.com")],
            ["comment", "1", Q("27C128 at 8000-BFFF: /CE = /OE = /CS1 AND /CS2 (74LS08), A13 from the slot")]],
           lib_symbols] + items + [["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    open(out, "w").write(kc.dump(sch) + "\n")
    print("%s: %d parts, %d nets" % (out, len(PARTS), len(nets)))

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
    for net in POWER_NETS: ns.SetNetclassPatternAssignment(net, "Power")
    ns.RecomputeEffectiveNetclasses()
    board.SynchronizeNetsAndNetClasses(True)

def add_routes(board, pcbnew, netinfo, path):
    ses = kc.parse(open(path).read())
    routes = kc.first(ses, "routes")
    res = kc.first(routes, "resolution")
    unit = {"um": 1000.0, "mil": 25400.0, "mm": 1e6}[str(res[1])] / float(res[2])
    pt = lambda x, y: pcbnew.VECTOR2I(int(round(float(x) * unit)), int(round(-float(y) * unit)))
    layers = {"F.Cu": pcbnew.F_Cu, "B.Cu": pcbnew.B_Cu}
    added = [0, 0]
    for net in kc.find(kc.first(routes, "network_out"), "net"):
        ni = netinfo[str(net[1])]
        for w in kc.find(net, "wire"):
            p = kc.first(w, "path")
            layer, width, xy = layers[str(p[1])], int(round(float(p[2]) * unit)), p[3:]
            width = max(width, pcbnew.FromMM(MIN_TRACK))
            pts = [pt(xy[i], xy[i + 1]) for i in range(0, len(xy), 2)]
            for a, b in zip(pts, pts[1:]):
                if a == b: continue
                t = pcbnew.PCB_TRACK(board)
                t.SetStart(a); t.SetEnd(b); t.SetWidth(width); t.SetLayer(layer); t.SetNet(ni)
                board.Add(t); added[0] += 1
        for v in kc.find(net, "via"):
            d, h = re.search(r"_(\d+):(\d+)_um", str(v[1])).groups()
            via = pcbnew.PCB_VIA(board)
            via.SetPosition(pt(v[2], v[3])); via.SetWidth(pcbnew.FromMM(int(d) / 1000.0))
            via.SetDrill(pcbnew.FromMM(int(h) / 1000.0)); via.SetNet(ni)
            board.Add(via); added[1] += 1
    return added

def make_board(out, routed=True):
    import pcbnew
    mm = pcbnew.FromMM
    P = lambda x, y: pcbnew.VECTOR2I(mm(ORIGIN[0] + x), mm(ORIGIN[1] + y))
    nets, resolved = netlist()
    board = pcbnew.BOARD()
    board.SetCopperLayerCount(2)
    netinfo = {}
    for name in sorted(nets):
        ni = pcbnew.NETINFO_ITEM(board, name)
        board.Add(ni)
        netinfo[name] = ni
    # the outline beyond the edge footprint's own lines
    for a, b in (((X0, FINGER_TOP), (X0, TOP)), ((X0, TOP), (X1, TOP)), ((X1, TOP), (X1, FINGER_TOP))):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(P(*a)); s.SetEnd(P(*b))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        board.Add(s)
    for ref, sym, value, fpname, pins, at in PARTS:
        lib, name = fpname.split(":")
        path = PRETTY if lib == "coleco-cart" else "%s/%s.pretty" % (kc.FPS, lib)
        fp = pcbnew.FootprintLoad(path, name)
        if fp is None: sys.exit("%s: footprint %s not found" % (ref, fpname))
        fp.SetReference(ref); fp.SetValue(value)
        fp.SetFPID(pcbnew.LIB_ID(lib, name))
        lcsc, mpn, status = SUPPLY[ref]
        for fname, text in (("LCSC", lcsc), ("MPN", mpn), ("LCSC status", "%s (JLCPCB, %s)" % (status, STOCK_DATE))):
            fp.SetField(fname, text)
            next(f for f in fp.GetFields() if f.GetName() == fname).SetVisible(False)
        table = resolved[ref]
        numbers = {p.GetNumber() for p in fp.Pads()}
        for pnum in table:
            if pnum not in numbers: sys.exit("%s: footprint %s has no pad %s" % (ref, fpname, pnum))
        for p in fp.Pads():
            net = table.get(p.GetNumber())
            if net is not None: p.SetNet(netinfo[net])
        if ref == "J1": fp.SetAllowSolderMaskBridges(True)   # one mask opening over all the fingers, for the gold
        x, y, rot = at
        fp.SetOrientationDegrees(rot)
        fp.SetPosition(P(x, y))
        board.Add(fp)
        if ref != "J1":
            bb = fp.GetBoundingBox(False)
            if pcbnew.ToMM(bb.GetBottom()) - ORIGIN[1] > KEEP_FINGERS or pcbnew.ToMM(bb.GetTop()) - ORIGIN[1] < TOP + 0.5 \
               or pcbnew.ToMM(bb.GetLeft()) - ORIGIN[0] < X0 + 0.5 or pcbnew.ToMM(bb.GetRight()) - ORIGIN[0] > X1 - 0.5:
                sys.exit("%s: placed off the board or over the fingers" % ref)
    for fp in board.GetFootprints():
        fp.Reference().SetTextSize(pcbnew.VECTOR2I(mm(1.0), mm(1.0)))
        fp.Reference().SetTextThickness(mm(0.15))
        fp.Value().SetLayer(pcbnew.F_Fab)
    # the board's name on the back, and in the title block
    t = pcbnew.PCB_TEXT(board)
    t.SetText("ColecoVision cartridge 16K rev 0.1")
    t.SetLayer(pcbnew.B_SilkS)
    t.SetMirrored(True)
    t.SetTextSize(pcbnew.VECTOR2I(mm(1.2), mm(1.2)))
    t.SetTextThickness(mm(0.18))
    t.SetPosition(P((X0 + X1) / 2, TOP + 3.0))
    board.Add(t)
    tb = board.GetTitleBlock()
    tb.SetTitle("Sapphira: ColecoVision cartridge, 16K EPROM")
    tb.SetCompany("fujibench.com")
    tb.SetRevision("0.1")
    set_netclasses(board, pcbnew)
    routing = ""
    if routed:
        if not os.path.exists(SES): sys.exit("%s: no routing session; run make_coleco_cart_kicad.py route" % SES)
        wires, vias = add_routes(board, pcbnew, netinfo, SES)
        routing = "; routed: %d segments, %d vias" % (wires, vias)
        body = [(X0, TOP), (X1, TOP), (X1, KEEP_FINGERS), (X0, KEEP_FINGERS)]
        for layer in (pcbnew.F_Cu, pcbnew.B_Cu):     # ground poured around the routes, not among the fingers
            z = pcbnew.ZONE(board)
            z.SetLayer(layer)
            z.SetNet(netinfo["GND"])
            z.SetZoneName("GND")
            z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
            z.SetLocalClearance(mm(0.3))
            o = z.Outline(); o.NewOutline()
            for a in body: o.Append(mm(ORIGIN[0] + a[0]), mm(ORIGIN[1] + a[1]))
            board.Add(z)
        pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    k = [0]
    def one(item):
        k[0] += 1
        item.SetUuid(pcbnew.KIID(str(uuid.uuid5(NS, "item %d" % k[0]))))
    for fp in sorted(board.GetFootprints(), key=lambda f: f.GetReference()):
        one(fp)
        for item in list(fp.Pads()) + list(fp.GraphicalItems()) + list(fp.GetFields()): one(item)
    for item in list(board.GetDrawings()) + list(board.GetTracks()) + list(board.Zones()): one(item)
    pcbnew.SaveBoard(out, board)
    classes = [{"name": name, "clearance": c, "track_width": w, "via_diameter": vd, "via_drill": vh,
                "microvia_diameter": 0.3, "microvia_drill": 0.1, "diff_pair_width": 0.2, "diff_pair_gap": 0.25,
                "diff_pair_via_gap": 0.25, "wire_width": 6, "bus_width": 12, "line_style": 0,
                "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)",
                "priority": 2147483647 if name == "Default" else 0}
               for name, (w, c, vd, vh) in CLASSES.items()]
    pro = {"board": {"design_settings": {"rules": {"min_clearance": 0.15, "min_track_width": 0.2,
                                                    "min_via_diameter": 0.6, "min_through_hole_diameter": 0.3,
                                                    "min_via_annular_width": 0.13, "min_copper_edge_clearance": 0.3,
                                                    "min_hole_clearance": 0.25, "min_hole_to_hole": 0.25}}},
           "net_settings": {"classes": classes, "meta": {"version": 4},
                            "netclass_patterns": [{"netclass": "Power", "pattern": n} for n in POWER_NETS]},
           "meta": {"filename": os.path.basename(out).replace(".kicad_pcb", ".kicad_pro"), "version": 3}}
    open(out.replace(".kicad_pcb", ".kicad_pro"), "w").write(json.dumps(pro, indent=2) + "\n")
    open(os.path.join(os.path.dirname(out), "fp-lib-table"), "w").write(
        '(fp_lib_table\n  (version 7)\n'
        '  (lib (name "coleco-cart")(type "KiCad")(uri "${KIPRJMOD}/coleco-cart.pretty")(options "")'
        '(descr "ColecoVision cartridge edge, from mini_colecovision (MIT)"))\n'
        '  (lib (name "Package_DIP")(type "KiCad")(uri "${KICAD10_FOOTPRINT_DIR}/Package_DIP.pretty")(options "")(descr ""))\n'
        '  (lib (name "Capacitor_THT")(type "KiCad")(uri "${KICAD10_FOOTPRINT_DIR}/Capacitor_THT.pretty")(options "")(descr ""))\n'
        ')\n')
    print("%s: %d footprints, %d nets%s" % (out, len(board.GetFootprints()), len(nets), routing))
    if routed:
        sys.stdout.flush()
        subprocess.run([sys.executable, os.path.join(HERE, "stamp_fujibench.py"), "--move", out], check=True)
        count = [0]
        def stable(m):
            count[0] += 1
            return '(uuid "%s")' % uuid.uuid5(NS, "pcb %d" % count[0])
        text = re.sub(r'\(uuid "[0-9a-f-]+"\)', stable, open(out).read())
        open(out, "w").write(text)
        write_fab(out)

FAB_LAYERS = "F.Cu,B.Cu,F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts"

def write_fab(out):
    """JLCPCB's files, in fab/ beside the board: Gerbers and drill file from kicad-cli with their dates
    taken out (the same bytes on every run), the BOM and placement lists of the parts JLCPCB fits, in
    its column names, and the parts fitted by hand."""
    import csv
    sys.path.insert(0, HERE)
    import jlc_rotcheck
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
            for rx, r in kc.DATED: text = rx.sub(r, text)
            open(os.path.join(fab, f), "w").write(text)
    rows = {r["Ref"]: r for r in csv.DictReader(open(pos))}
    os.remove(pos)
    import pcbnew
    board = pcbnew.LoadBoard(out)
    where = {}
    for fp in board.GetFootprints():          # through-hole parts are left out of KiCad's placement export
        p = fp.GetPosition()
        where[fp.GetReference()] = (pcbnew.ToMM(p.x), -pcbnew.ToMM(p.y), fp.GetOrientationDegrees(),
                                    "top" if fp.GetLayer() == pcbnew.F_Cu else "bottom")
    key = lambda r: (re.match(r"[A-Z]+", r).group(), int(re.search(r"\d+", r).group()))
    fitted = [ref for ref, *_ in PARTS if SUPPLY[ref][2].startswith("assembled")]
    groups = {}
    for ref in fitted: groups.setdefault(SUPPLY[ref][:2], []).append(ref)
    with open(os.path.join(fab, name + "-bom.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for (lcsc, mpn), refs in groups.items():
            refs = sorted(refs, key=key)
            fpname = next(fp for r, sym, v, fp, *_ in PARTS if r == refs[0]).split(":")[1]
            w.writerow([mpn, ",".join(refs), fpname, lcsc])
    with open(os.path.join(fab, name + "-cpl.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for ref in sorted(fitted, key=key):
            x, y, rot, side = (float(rows[ref]["PosX"]), float(rows[ref]["PosY"]), float(rows[ref]["Rot"]),
                               rows[ref]["Side"]) if ref in rows else where[ref]
            if side != "top": sys.exit("%s: on the back; the JLCPCB corrections are worked out for the front" % ref)
            lcsc = SUPPLY[ref][0]
            if lcsc not in JLC_CORRECTION: sys.exit("%s: part %s has no JLCPCB rotation check (run rotcheck)" % (ref, lcsc))
            mx, my, r = jlc_rotcheck.placement(x, y, rot, JLC_CORRECTION[lcsc])
            w.writerow([ref, "%.3fmm" % mx, "%.3fmm" % my, "Top", "%g" % r])
    with open(os.path.join(fab, name + "-hand-assembled.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Designator", "Part", "LCSC Part #", "Why"])
        for row in HAND: w.writerow(row)
    print("%s: Gerbers, drill, BOM (%d lines), placement (%d parts), %d fitted by hand"
          % (os.path.relpath(fab, ROOT), len(groups), len(fitted), len(HAND)))

def rotcheck(cache):
    """Each fitted footprint against JLCPCB's for its part number (tools/jlc_rotcheck.py): prints the
    lines JLC_CORRECTION holds, and the part numbers it could not check."""
    import jlc_rotcheck
    seen = {}
    for ref, sym, value, fpname, pins, at in PARTS:
        lcsc, mpn, status = SUPPLY[ref]
        if status.startswith("assembled"): seen.setdefault(lcsc, fpname)
    items = [(c, PRETTY if f.split(":")[0] == "coleco-cart" else "%s/%s.pretty" % (kc.FPS, f.split(":")[0]),
              f.split(":")[1]) for c, f in seen.items()]
    jlc_rotcheck.check(items, cache)

def route(jar, passes=100):
    work = tempfile.mkdtemp(prefix="route-coleco-cart-")
    placed = os.path.join(work, "placed.kicad_pcb")
    make_board(placed, routed=False)
    import pcbnew
    board = pcbnew.LoadBoard(placed)
    set_netclasses(board, pcbnew)
    dsn = os.path.join(work, "placed.dsn")
    if not pcbnew.ExportSpecctraDSN(board, dsn): sys.exit("Specctra export failed")
    subprocess.run(["java", "-Djava.awt.headless=true", "-jar", jar, "-de", "placed.dsn", "-do", "placed.ses",
                    "-mp", str(passes), "-mt", "1", "--gui.enabled=false"], check=True, cwd=work)
    ses = os.path.join(work, "placed.ses")
    if not os.path.exists(ses): sys.exit("Freerouting wrote no session")
    shutil.copyfile(ses, SES)
    print("%s: written from %s" % (os.path.relpath(SES, ROOT), dsn))

def table():
    pcb = os.path.join(HW, "coleco-cart.kicad_pcb")
    subprocess.run([sys.executable, os.path.join(HERE, "gen_board_from_kicad.py"), pcb, "bd_coleco_cart",
                    "--title", "SAPPHIRA - COLECOVISION CARTRIDGE 16K", "--ref-prefix", "CC_", "--net-prefix", "CC$"],
                   check=True)

if __name__ == "__main__":
    if len(sys.argv) < 2: sys.exit(__doc__)
    cmd = sys.argv[1]
    if cmd == "sch": make_schematic(sys.argv[2])
    elif cmd == "pcb": make_board(sys.argv[2])
    elif cmd == "placed": make_board(sys.argv[2], routed=False)
    elif cmd == "route":
        jar = sys.argv[sys.argv.index("--jar") + 1] if "--jar" in sys.argv else sys.exit("route needs --jar")
        route(jar)
    elif cmd == "table": table()
    elif cmd == "rotcheck": rotcheck(sys.argv[2])
    else: sys.exit(__doc__)
