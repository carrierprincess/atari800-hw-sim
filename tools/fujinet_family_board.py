#!/usr/bin/env python3
"""Shared code for remaking FujiNet-family boards as fujibench boards (tools/make_fujinet_*.py).

A board generator describes one design as data: its parts (symbol, value, footprint, pin -> net,
side, position and turn), its outline, supplier numbers and net classes. This module turns that
description into a KiCad project the same way tools/make_fujimesh.py does for our own boards:

  schematic   one sheet, every pin labeled with its net, KiCad library symbols (or the project's own)
  placed      the board with every footprint where the description puts it, no copper
  pcb         the placed board with the Freerouting session (<name>.ses) read back, ground pours,
              stitching vias, references and the fujibench.com stamp
  fab         Gerbers, drill, BOM and placement list for JLCPCB
  compare     the schematic's exported netlist against the board file, pin by pin
  rotcheck    each footprint against the part's JLCPCB (EasyEDA) footprint, for the placement list
  render      schematic and board pictures in the bench's own colors

Most of the methods are tools/make_fujimesh.py's, made to take the design as an argument. Every
output is the same bytes on every run."""
import csv, json, math, os, re, subprocess, sys, tempfile, uuid

SYMS = "/usr/share/kicad/symbols"
FPS = "/usr/share/kicad/footprints"
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))

# JLCPCB's capabilities (jlcpcb.com/capabilities/pcb-capabilities, as tools/make_fujinet_kim1.py)
JLC_2LAYER = {"min_clearance": 0.127, "min_track_width": 0.127, "min_via_diameter": 0.4,
              "min_through_hole_diameter": 0.2, "min_via_annular_width": 0.1, "min_copper_edge_clearance": 0.3,
              "min_hole_clearance": 0.25, "min_hole_to_hole": 0.5}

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
    s = "%.2f" % v
    return s.rstrip("0").rstrip(".") if "." in s else s

def nat(r):
    m = re.match(r"([A-Z]+)(\d*)", r)
    return (m.group(1), int(m.group(2) or 0), r)

# ------------------------------------------------------------------------------------------
# The design
# ------------------------------------------------------------------------------------------
class Design:
    """One board. The generator fills these in; see tools/make_fujinet_sio.py."""
    def __init__(self, name, title, rev, comments, ns):
        self.name, self.title, self.rev, self.comments = name, title, rev, comments
        self.ns = uuid.UUID(ns)
        self.hw = os.path.join(ROOT, "hardware", name)
        self.parts = []          # (ref, symbol, value, footprint, {pin name or number: net}, place, bom key)
        self.lcsc = {}           # bom key -> (LCSC number, note)
        self.dnp = set()         # bom keys not fitted
        self.power_flags = []    # nets driven from off the board (connector pins), for ERC
        self.classes = {"Default": (0.2, 0.15, 0.6, 0.3)}
        self.class_of = {}
        self.rules = JLC_2LAYER
        self.layers = 2
        self.outline = []        # [(x0, y0, x1, y1)] segments on Edge.Cuts, board coordinates (mm)
        self.pours = [("F.Cu", "GND"), ("B.Cu", "GND")]
        self.stitch = 4.0
        self.jlc_correction = {} # LCSC number -> (turn, dx, dy), from rotcheck
        self.pad_map = {}        # LCSC number -> {KiCad pad: (JLCPCB pads)}
        self.silk = []           # (text, x, y, size, layer) extra silkscreen text
        self.lib_descr = ""      # what the project's own footprint and symbol library holds
        self.pin_types = {}      # symbol -> {pin name: KiCad pin type} for the project's own symbols
        self.keepouts = []       # [(name, [(x, y)...])] no tracks, vias or pours on any copper layer
        self.edge_keepout = 0.0  # mm along the inside of the outline with no track or via (0: none)
        self.track_rules = None  # extra text for the board's custom design rules (None: none)

    @property
    def ses(self): return os.path.join(self.hw, self.name + ".ses")

    def part(self, ref, sym, value, fp, pins, bom=None, **place):
        self.parts.append((ref, sym, value, fp, pins, place, bom if bom is not None else value))

    def sym_uuid(self, ref): return str(uuid.uuid5(self.ns, "symbol " + ref))

    def supplier(self, key):
        if key in self.lcsc: return self.lcsc[key]
        return ("", "no supplier number")

    # --- symbols -------------------------------------------------------------------------
    _libs = None
    def library_symbol(self, lib, name):
        """The symbol as a schematic stores it: named LIB:NAME, with a derived symbol flattened."""
        if self._libs is None: self._libs = {}
        if lib not in self._libs:
            path = os.path.join(self.hw, self.name + ".kicad_sym") if lib == self.name else "%s/%s.kicad_sym" % (SYMS, lib)
            self._libs[lib] = parse(open(path).read())
        sym = next(s for s in find(self._libs[lib], "symbol") if s[1] == name)
        ext = first(sym, "extends")
        if ext:
            parent = self.library_symbol(lib, str(ext[1]))
            pname = str(parent[1]).split(":")[1]
            own = {p[1]: p for p in find(sym, "property")}
            out = ["symbol", Q("%s:%s" % (lib, name))]
            for item in parent[2:]:
                if item[0] == "property":
                    out.append(own.pop(item[1], item))
                elif item[0] == "symbol":
                    out.append(["symbol", Q(name + item[1][len(pname):])] + item[2:])
                else:
                    out.append(item)
            props = [i for i, x in enumerate(out) if isinstance(x, list) and x and x[0] == "property"]
            at = (props[-1] + 1) if props else 2
            for k, item in enumerate(own.values()): out.insert(at + k, item)
            for item in sym[2:]:              # the child's own flags (pin names hidden and so on) win
                if isinstance(item, list) and item and item[0] in ("pin_names", "pin_numbers", "exclude_from_sim", "in_bom", "on_board"):
                    for i, x in enumerate(out):
                        if isinstance(x, list) and x and x[0] == item[0]: out[i] = item
            return out
        return ["symbol", Q("%s:%s" % (lib, name))] + sym[2:]

    def symbol_def(self, symname):
        lib, name = symname.split(":")
        sdef = self.library_symbol(lib, name)
        types = self.pin_types.get(symname)
        if types:
            for sub in find(sdef, "symbol"):
                for p in find(sub, "pin"):
                    t = types.get(str(first(p, "name")[1]))
                    if t: p[1] = t
        return sdef

    @staticmethod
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

    def resolve(self, ref, sdef, pins):
        """pin number -> net (None = not connected), from a table keyed by pin number or name."""
        out, used = {}, set()
        for unit, n, name, *_ in self.symbol_pins(sdef):
            if n in pins: out[n] = pins[n]; used.add(n)
            elif name in pins: out[n] = pins[name]; used.add(name)
            else: sys.exit("%s: pin %s (%s) has no net" % (ref, n, name))
        extra = set(pins) - used
        if extra: sys.exit("%s: no such pins: %s" % (ref, sorted(extra)))
        return out

    def netlist(self):
        nets, resolved = {}, {}
        for ref, sym, value, fp, pins, place, bom in self.parts:
            r = self.resolve(ref, self.symbol_def(sym), pins)
            resolved[ref] = r
            for n, net in r.items():
                if net is not None: nets.setdefault(net, set()).add((ref, n))
        return nets, resolved

# ------------------------------------------------------------------------------------------
# Schematic
# ------------------------------------------------------------------------------------------
def make_schematic(D, out):
    root = str(uuid.uuid5(D.ns, "root"))
    count = [0]
    def uid():
        count[0] += 1
        return Q(str(uuid.uuid5(D.ns, "sch %d" % count[0])))
    nets, resolved = D.netlist()
    lib_symbols, items, seen = ["lib_symbols"], [], {}
    pos = {"x": 30.0, "y": 40.0, "shelf": 0.0}
    font = ["effects", ["font", ["size", "1.27", "1.27"]]]
    hidden = ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]
    LABEL = {0: (180, "right"), 180: (0, "left"), 90: (270, "right"), 270: (90, "left")}
    WIDTH = 900.0

    def place(ref, symname, value, fp, table, bom, flag_net=None):
        if symname not in seen:
            seen[symname] = D.symbol_def(symname)
            lib_symbols.append(seen[symname])
        sdef = seen[symname]
        sp = D.symbol_pins(sdef)
        units = sorted({u for u, *_ in sp if u != 0}) or [1]
        for unit in units:
            mine = [p for p in sp if p[0] in (0, unit)]
            if not mine: mine_box = [(unit, "", "", 0.0, 0.0, 0)]
            else: mine_box = mine
            horiz = any(p[5] in (0, 180) for p in mine)
            vert = any(p[5] in (90, 270) for p in mine)
            mx, my = (24.0 if horiz else 6.0), (24.0 if vert else 9.0)
            x0, x1 = min(p[3] for p in mine_box) - mx, max(p[3] for p in mine_box) + mx
            y0, y1 = min(-p[4] for p in mine_box) - my, max(-p[4] for p in mine_box) + my
            w, h = x1 - x0, y1 - y0
            if pos["x"] + w > WIDTH: pos["x"], pos["y"], pos["shelf"] = 30.0, pos["y"] + pos["shelf"] + 6.0, 0.0
            sx = round((pos["x"] - x0) / 2.54) * 2.54
            sy = round((pos["y"] - y0) / 2.54) * 2.54
            pos["x"] += w + 4.0
            pos["shelf"] = max(pos["shelf"], h)
            top = min(-p[4] for p in mine_box)
            if horiz:
                ref_at = (["at", num(sx), num(sy + top - 6.35), "0"], ["at", num(sx), num(sy + top - 3.81), "0"])
                ref_font = font
            else:
                ref_at = (["at", num(sx + 2.54), num(sy - 1.27), "0"], ["at", num(sx + 2.54), num(sy + 1.27), "0"])
                ref_font = ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "left"]]
            fitted = not ref.startswith("#") and bom not in D.dnp and bom != ""
            inst = ["symbol", ["lib_id", Q(symname)], ["at", num(sx), num(sy), "0"], ["unit", str(unit)],
                    ["exclude_from_sim", "no"], ["in_bom", "yes" if fitted else "no"], ["on_board", "yes"],
                    ["dnp", "yes" if bom in D.dnp else "no"],
                    ["uuid", Q(str(uuid.uuid5(D.ns, "symbol %s unit %d" % (ref, unit))) if unit > 1 else D.sym_uuid(ref))],
                    ["property", Q("Reference"), Q(ref), ref_at[0], ref_font],
                    ["property", Q("Value"), Q(value), ref_at[1], ref_font],
                    ["property", Q("Footprint"), Q(fp), ["at", num(sx), num(sy), "0"], hidden]]
            if fitted:
                c, note = D.supplier(bom)
                inst += [["property", Q("LCSC"), Q(c), ["at", num(sx), num(sy), "0"], hidden],
                         ["property", Q("LCSC status"), Q(note), ["at", num(sx), num(sy), "0"], hidden]]
            inst.append(["instances", ["project", Q(D.name), ["path", Q("/" + root), ["reference", Q(ref)], ["unit", str(unit)]]]])
            items.append(inst)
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
                    items.append(["global_label", Q(net), ["shape", "passive"], ["at", num(wx), num(wy), str(la)],
                                  ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", just]], ["uuid", uid()],
                                  ["property", Q("Intersheetrefs"), Q("${INTERSHEET_REFS}"), ["at", num(wx), num(wy), "0"],
                                   ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]]])

    for ref, sym, value, fp, pins, _, bom in sorted(D.parts, key=lambda p: nat(p[0])):
        place(ref, sym, value, fp, resolved[ref], bom)
    for i, net in enumerate(D.power_flags):
        place("#FLG%02d" % (i + 1), "power:PWR_FLAG", "PWR_FLAG", "", None, "", flag_net=net)

    paper = ["paper", Q("User"), num(WIDTH + 30.0), num(pos["y"] + pos["shelf"] + 40.0)]
    tb = ["title_block", ["title", Q(D.title)], ["rev", Q(D.rev)], ["company", Q("fujibench.com")]]
    for i, c in enumerate(D.comments[:4]): tb.append(["comment", str(i + 1), Q(c)])
    sch = ["kicad_sch", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")],
           ["uuid", Q(root)], paper, tb, lib_symbols] + items + [["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    open(out, "w").write(dump(sch) + "\n")
    write_project(D, out)
    print("%s: %d parts, %d nets" % (out, len(D.parts), len(nets)))

def write_project(D, path):
    d = os.path.dirname(os.path.abspath(path))
    if D.lib_descr:
        if os.path.isdir(os.path.join(d, D.name + ".pretty")):
            open(os.path.join(d, "fp-lib-table"), "w").write(
                '(fp_lib_table\n  (version 7)\n  (lib (name "%s")(type "KiCad")(uri "${KIPRJMOD}/%s.pretty")(options "")(descr "%s"))\n)\n'
                % (D.name, D.name, D.lib_descr))
        if os.path.exists(os.path.join(d, D.name + ".kicad_sym")):
            open(os.path.join(d, "sym-lib-table"), "w").write(
                '(sym_lib_table\n  (version 7)\n  (lib (name "%s")(type "KiCad")(uri "${KIPRJMOD}/%s.kicad_sym")(options "")(descr "%s"))\n)\n'
                % (D.name, D.name, D.lib_descr))
    pro = {"board": {"design_settings": {"rules": dict(D.rules, min_resolved_spokes=1)}},
           "net_settings": pro_net_settings(D),
           "meta": {"filename": D.name + ".kicad_pro", "version": 3}}
    open(os.path.join(d, D.name + ".kicad_pro"), "w").write(json.dumps(pro, indent=2) + "\n")

def pro_net_settings(D):
    classes = []
    for i, (name, (w, c, vd, vh)) in enumerate(D.classes.items()):
        classes.append({"name": name, "track_width": w, "clearance": c, "via_diameter": vd, "via_drill": vh,
                        "microvia_diameter": 0.3, "microvia_drill": 0.1, "diff_pair_gap": 0.25,
                        "diff_pair_via_gap": 0.25, "diff_pair_width": 0.2, "bus_width": 12, "wire_width": 6,
                        "line_style": 0, "pcb_color": "rgba(0, 0, 0, 0.000)",
                        "schematic_color": "rgba(0, 0, 0, 0.000)",
                        "priority": 2147483647 if name == "Default" else i})
    return {"classes": classes, "meta": {"version": 5}, "net_colors": {}, "netclass_assignments": {},
            "netclass_patterns": [{"netclass": c, "pattern": n} for n, c in sorted(D.class_of.items())]}

# ------------------------------------------------------------------------------------------
# Board
# ------------------------------------------------------------------------------------------
def load_fp(D, fpname):
    import pcbnew
    lib, name = fpname.split(":")
    path = os.path.join(D.hw, D.name + ".pretty") if lib == D.name else "%s/%s.pretty" % (FPS, lib)
    fp = pcbnew.FootprintLoad(path, name)
    if fp is None: sys.exit("footprint %s not found" % fpname)
    fp.SetFPID(pcbnew.LIB_ID(lib, name))
    return fp

def set_place(fp, side, x, y, rot):
    import pcbnew
    fp.SetPosition(pcbnew.VECTOR2I(0, 0))
    fp.SetOrientationDegrees(0)
    if side == "B" and not fp.IsFlipped():
        fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
    fp.SetOrientationDegrees(rot)
    fp.SetPosition(pcbnew.VECTOR2I(pcbnew.FromMM(x), pcbnew.FromMM(y)))

def make_board(D, out, routed=False, extra=None):
    """The board: outline, every footprint where the design puts it, pad nets; with routed=True also the
    session's copper, pours, stitching vias and the stamp. extra(board, pcbnew, netinfo) may add
    generator-specific items before the pours are filled."""
    import pcbnew
    mm = lambda v: pcbnew.FromMM(float(v))
    nets, resolved = D.netlist()
    for ref, sym, value, fp, pins, place, bom in D.parts:
        names = {n: name for unit, n, name, *_ in D.symbol_pins(D.symbol_def(sym))}
        for n, net in list(resolved[ref].items()):
            if net is None:
                nm = names[n]
                net = "unconnected-(%s-%sPad%s)" % (ref, "" if nm in ("", "~", n) else nm + "-", n)
                resolved[ref][n] = net
                nets.setdefault(net, set()).add((ref, n))
    board = pcbnew.BOARD()
    board.SetCopperLayerCount(D.layers)
    ds = board.GetDesignSettings()
    r = D.rules
    ds.m_TrackMinWidth = mm(r["min_track_width"]); ds.m_MinClearance = mm(r["min_clearance"])
    ds.m_ViasMinSize = mm(r["min_via_diameter"]); ds.m_MinThroughDrill = mm(r["min_through_hole_diameter"])
    ds.m_ViasMinAnnularWidth = mm(r["min_via_annular_width"])
    ds.m_CopperEdgeClearance = mm(r["min_copper_edge_clearance"])
    ds.m_HoleClearance = mm(r["min_hole_clearance"]); ds.m_HoleToHoleMin = mm(r["min_hole_to_hole"])
    netinfo = {}
    for name in sorted(nets):
        # a "/" in a net name is written {slash} on the board, as KiCad names it from the schematic
        # ("/" there separates sheets); the router's session may use either spelling
        n = pcbnew.NETINFO_ITEM(board, name.replace("/", "{slash}"))
        board.Add(n)
        netinfo[name] = netinfo[name.replace("/", "{slash}")] = n
    ids = [0]
    def stable_id(item):
        ids[0] += 1
        item.SetUuid(pcbnew.KIID(str(uuid.uuid5(D.ns, "board %d" % ids[0]))))
    for x0, y0, x1, y1 in D.outline:
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(pcbnew.VECTOR2I(mm(x0), mm(y0))); s.SetEnd(pcbnew.VECTOR2I(mm(x1), mm(y1)))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        board.Add(s)
    for ref, sym, value, fpname, pins, place, bom in sorted(D.parts, key=lambda p: nat(p[0])):
        fp = load_fp(D, fpname)
        fp.SetReference(ref); fp.SetValue(value)
        table = resolved[ref]
        numbers = {p.GetNumber() for p in fp.Pads()}
        for pnum in table:
            if pnum not in numbers: sys.exit("%s: footprint %s has no pad %s" % (ref, fpname, pnum))
        for p in fp.Pads():
            net = table.get(p.GetNumber())
            if net is not None: p.SetNet(netinfo[net])
        fp.SetPath(pcbnew.KIID_PATH("/" + D.sym_uuid(ref)))
        board.Add(fp)
        side, x, y, rot = place["at"]
        set_place(fp, side, x, y, rot)
        stable_id(fp)
        fp.Value().SetLayer(pcbnew.B_Fab if side == "B" else pcbnew.F_Fab)
        if bom in D.dnp:
            fp.SetDNP(True); fp.SetExcludedFromBOM(True); fp.SetExcludedFromPosFiles(True)
        c, note = D.supplier(bom)
        for name, text in (("LCSC", c), ("LCSC status", note)):
            fp.SetField(name, text)
            next(f for f in fp.GetFields() if f.GetName() == name).SetVisible(False)
    for name, pts in D.keepouts:
        z = pcbnew.ZONE(board)
        z.SetIsRuleArea(True)
        z.SetDoNotAllowTracks(True); z.SetDoNotAllowVias(True); z.SetDoNotAllowZoneFills(True)
        z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
        z.SetLayerSet(pcbnew.LSET.AllCuMask())
        z.SetZoneName(name)
        o = z.Outline(); o.NewOutline()
        for x, y in pts: o.Append(mm(x), mm(y))
        board.Add(z)
    if D.edge_keepout:
        # a band along the inside of the outline where the router may lay no track or via: Freerouting
        # keeps only its track clearance from the board edge, less than the board's edge clearance
        ring = pcbnew.SHAPE_POLY_SET(); ring.NewOutline()
        inner = pcbnew.SHAPE_POLY_SET(); inner.NewOutline()
        for x, y in board_polygon(D):
            ring.Append(mm(x), mm(y)); inner.Append(mm(x), mm(y))
        ring.Inflate(mm(1.0), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, mm(0.01))
        inner.Deflate(mm(D.edge_keepout), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, mm(0.01))
        ring.BooleanSubtract(inner)
        z = pcbnew.ZONE(board)
        z.SetIsRuleArea(True)
        z.SetDoNotAllowTracks(True); z.SetDoNotAllowVias(True); z.SetDoNotAllowZoneFills(False)
        z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
        z.SetLayerSet(pcbnew.LSET.AllCuMask()); z.SetZoneName("edge")
        z.Outline().Append(ring)
        board.Add(z)
    set_netclasses(D, board, pcbnew)
    tb = board.GetTitleBlock()
    tb.SetTitle(D.title); tb.SetCompany("fujibench.com"); tb.SetRevision(D.rev)
    for i, c in enumerate(D.comments[:4]): tb.SetComment(i, c)
    place_references(board, pcbnew, mm)
    for text, x, y, size, layer in D.silk:
        t = pcbnew.PCB_TEXT(board)
        t.SetText(text); t.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
        t.SetLayer(getattr(pcbnew, layer)); t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
        t.SetTextThickness(mm(size * 0.15))
        if layer.startswith("B"): t.SetMirrored(True)
        stable_id(t); board.Add(t)
    if extra: extra(board, pcbnew, netinfo, stable_id)
    routing = ""
    if routed:
        if not os.path.exists(D.ses): sys.exit("%s: no routing session; run the route step" % D.ses)
        wires, vias = add_routes(board, pcbnew, netinfo, D.ses, stable_id)
        bb = board.GetBoardEdgesBoundingBox()
        n = stitch(D, board, pcbnew, netinfo, stable_id, pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetTop()),
                   pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetBottom()))
        routing = "; routed: %d segments and %d vias from the session, %d ground vias" % (wires, vias, n)
        poly = board_polygon(D)
        for layer, net in D.pours:
            z = pcbnew.ZONE(board)
            z.SetLayer(getattr(pcbnew, layer.replace(".", "_")))
            z.SetNet(netinfo[net]); z.SetZoneName(net)
            z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
            z.SetMinThickness(mm(0.2)); z.SetLocalClearance(mm(0.25))
            o = z.Outline(); o.NewOutline()
            for x, y in poly: o.Append(mm(x), mm(y))
            board.Add(z)
        pcbnew.ZONE_FILLER(board).Fill(board.Zones())
        # a ground via left in no pour on one side (the fill dropped the island it stood in) connects
        # nothing: take it out and fill again, until none is left
        fills = [(z, l) for z in board.Zones() if not z.GetIsRuleArea() and z.GetNetname() == "GND" for l in z.GetLayerSet().Seq()]
        removed = 0
        for _ in range(8):
            board.BuildConnectivity()
            conn = board.GetConnectivity()
            dead = [t for t in board.GetTracks() if isinstance(t, pcbnew.PCB_VIA) and t.GetNetname() == "GND"
                    and not conn.GetConnectedTracks(t)
                    and sum(1 for z, l in fills if z.GetFilledPolysList(l).Contains(t.GetPosition())) < 2]
            if not dead: break
            for v in dead: board.Remove(v)
            removed += len(dead)
            pcbnew.ZONE_FILLER(board).Fill(board.Zones())
        routing = routing.replace("%d ground vias" % n, "%d ground vias" % (n - removed))
    pcbnew.SaveBoard(out, board)
    write_project(D, out)
    subprocess.run([sys.executable, os.path.join(HERE, "stamp_fujibench.py"), "--move", out], check=True)
    count = [0]
    def stable(m):
        count[0] += 1
        return '(uuid "%s")' % uuid.uuid5(D.ns, "pcb %d" % count[0])
    text = re.sub(r'\(uuid "[0-9a-f-]+"\)', stable, open(out).read())
    open(out, "w").write(text)
    print("%s: %d footprints, %d nets%s" % (out, len(board.GetFootprints()), len(nets), routing))
    sys.stdout.flush()
    os._exit(0)

def board_polygon(D):
    """The outline's segments joined end to end into one closed polygon (the pours' outline)."""
    segs = [((round(a, 4), round(b, 4)), (round(c, 4), round(d, 4))) for a, b, c, d in D.outline]
    pts = [segs[0][0], segs[0][1]]
    left = segs[1:]
    while left:
        end = pts[-1]
        k = min(range(len(left)), key=lambda i: min(math.dist(end, left[i][0]), math.dist(end, left[i][1])))
        s = left.pop(k)
        pts.append(s[1] if math.dist(end, s[0]) <= math.dist(end, s[1]) else s[0])
    return pts[:-1]

def set_netclasses(D, board, pcbnew):
    ns = board.GetDesignSettings().m_NetSettings
    for name, (w, c, vd, vh) in D.classes.items():
        nc = ns.GetDefaultNetclass() if name == "Default" else pcbnew.NETCLASS(name)
        nc.SetTrackWidth(pcbnew.FromMM(w)); nc.SetClearance(pcbnew.FromMM(c))
        nc.SetViaDiameter(pcbnew.FromMM(vd)); nc.SetViaDrill(pcbnew.FromMM(vh))
        if name != "Default": ns.SetNetclass(name, nc)
    for net, name in sorted(D.class_of.items()): ns.SetNetclassPatternAssignment(net, name)
    ns.RecomputeEffectiveNetclasses()
    board.SynchronizeNetsAndNetClasses(True)

def place_references(board, pcbnew, mm):
    """Each reference on its part's own side's silkscreen where it covers no pad, no part body and no
    other text; a part with no such place nearby keeps its reference on the fabrication layer only."""
    edge = board.GetBoardEdgesBoundingBox()
    def rect(bb, grow=0.0):
        g = mm(grow)
        return (bb.GetLeft() - g, bb.GetTop() - g, bb.GetRight() + g, bb.GetBottom() + g)
    def hits(a, b): return a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]
    fps = sorted(board.GetFootprints(), key=lambda f: nat(f.GetReference()))
    shown = 0
    for side, silk_layer, crt, fab in ((False, pcbnew.F_SilkS, pcbnew.F_CrtYd, pcbnew.F_Fab),
                                       (True, pcbnew.B_SilkS, pcbnew.B_CrtYd, pcbnew.B_Fab)):
        mine = [f for f in fps if f.IsFlipped() == side]
        bodies = {}
        for f in fps:                    # through-hole parts block both sides
            if f.IsFlipped() != side and not any(p.GetDrillSizeX() > 0 for p in f.Pads()): continue
            f.BuildCourtyardCaches()
            c = f.GetCourtyard(crt).BBox()
            if c.GetWidth() <= 0: c = f.GetCourtyard(pcbnew.B_CrtYd if crt == pcbnew.F_CrtYd else pcbnew.F_CrtYd).BBox()
            bodies[f.GetReference()] = rect(c if c.GetWidth() > 0 else f.GetBoundingBox(False), 0.0)
        pads = [rect(p.GetBoundingBox(), 0.2) for f in fps for p in f.Pads()
                if p.GetDrillSizeX() > 0 or f.IsFlipped() == side]
        silk = [rect(g.GetBoundingBox(), 0.2) for f in fps for g in f.GraphicalItems() if g.GetLayer() == silk_layer]
        texts = [rect(t.GetBoundingBox(), 0.2) for t in board.GetDrawings() if t.GetLayer() == silk_layer]
        for f in mine:
            ref = f.Reference()
            ref.SetLayer(silk_layer); ref.SetVisible(True)
            ref.SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8))); ref.SetTextThickness(mm(0.15))
            ref.SetKeepUpright(True); ref.SetMirrored(side)
            body = bodies.get(f.GetReference()) or rect(f.GetBoundingBox(False), 0.0)
            cx, cy = (body[0] + body[2]) // 2, (body[1] + body[3]) // 2
            best = None
            for ang in (0, 90):
                ref.SetTextAngleDegrees(ang)
                ref.SetPosition(pcbnew.VECTOR2I(cx, cy))
                tb = ref.GetBoundingBox()
                hw, hh = tb.GetWidth() // 2, tb.GetHeight() // 2
                for gap in (0.2, 0.5, 0.9, 1.4, 2.0):
                    g = mm(gap)
                    for x, y in ((cx, body[1] - g - hh), (cx, body[3] + g + hh), (body[0] - g - hw, cy), (body[2] + g + hw, cy)):
                        rr = (x - hw, y - hh, x + hw, y + hh)
                        if rr[0] < edge.GetLeft() + mm(0.5) or rr[2] > edge.GetRight() - mm(0.5): continue
                        if rr[1] < edge.GetTop() + mm(0.5) or rr[3] > edge.GetBottom() - mm(0.5): continue
                        if any(hits(rr, o) for o in pads) or any(hits(rr, o) for o in texts) or any(hits(rr, o) for o in silk): continue
                        if any(hits(rr, o) for k, o in bodies.items() if k != f.GetReference()): continue
                        cost = gap + (0.3 if ang else 0)
                        if not best or cost < best[0]: best = (cost, ang, x, y, rr)
            if best:
                ref.SetTextAngleDegrees(best[1]); ref.SetPosition(pcbnew.VECTOR2I(best[2], best[3]))
                texts.append(best[4]); shown += 1
            else:
                ref.SetTextAngleDegrees(0); ref.SetPosition(pcbnew.VECTOR2I(cx, cy)); ref.SetLayer(fab)
    return shown

# ------------------------------------------------------------------------------------------
# Routing: Freerouting on wetlab, the session read back, ground stitching
# ------------------------------------------------------------------------------------------
def route(D, placed_cmd, jar, host=None, passes=50, work=None):
    """Export the placed board as a Specctra design, run Freerouting (on host, over ssh), keep the session."""
    import shutil
    work = work or tempfile.mkdtemp(prefix="route-%s-" % D.name, dir=os.environ.get("FUJIBENCH_WORK"))
    os.makedirs(work, exist_ok=True)
    placed = os.path.join(work, "placed.kicad_pcb")
    subprocess.run(placed_cmd + [placed], check=True)
    import pcbnew
    board = pcbnew.LoadBoard(placed)
    set_netclasses(D, board, pcbnew)
    dsn = os.path.join(work, "placed.dsn")
    if not pcbnew.ExportSpecctraDSN(board, dsn): sys.exit("Specctra export failed")
    ses = os.path.join(work, "placed.ses")
    cmd = ["java", "-Djava.awt.headless=true", "-jar", "{jar}", "-de", "{dsn}", "-do", "{ses}",
           "-mp", str(passes), "-mt", "1", "--gui.enabled=false"]
    if host:
        remote = "route-" + D.name
        subprocess.run(["ssh", host, "mkdir -p %s" % remote], check=True)
        subprocess.run(["rsync", "-a", jar, dsn, "%s:%s/" % (host, remote)], check=True)
        r = " ".join(c.format(jar=os.path.basename(jar), dsn="placed.dsn", ses="placed.ses") for c in cmd)
        subprocess.run(["ssh", host, "cd %s && rm -f placed.ses && nice %s" % (remote, r)], check=True)
        subprocess.run(["rsync", "-a", "%s:%s/placed.ses" % (host, remote), ses], check=True)
    else:
        subprocess.run([c.format(jar=jar, dsn=dsn, ses=ses) for c in cmd], check=True)
    if not os.path.exists(ses): sys.exit("Freerouting wrote no session")
    shutil.copyfile(ses, D.ses)
    print("%s: written from %s" % (os.path.relpath(D.ses, ROOT), dsn))

def add_routes(board, pcbnew, netinfo, path, stable_id):
    ses = parse(open(path).read())
    routes = first(ses, "routes")
    unit = {"um": 1000.0, "mil": 25400.0, "mm": 1e6}[str(first(routes, "resolution")[1])] / float(first(routes, "resolution")[2])
    pt = lambda x, y: pcbnew.VECTOR2I(int(round(float(x) * unit)), int(round(-float(y) * unit)))
    layers = {"F.Cu": pcbnew.F_Cu, "In1.Cu": pcbnew.In1_Cu, "In2.Cu": pcbnew.In2_Cu, "B.Cu": pcbnew.B_Cu}
    added = [0, 0]
    for net in find(first(routes, "network_out"), "net"):
        ni = netinfo[str(net[1])]
        for w in find(net, "wire"):
            path_ = first(w, "path")
            layer, width, xy = layers[str(path_[1])], int(round(float(path_[2]) * unit)), path_[3:]
            pts = [pt(xy[i], xy[i + 1]) for i in range(0, len(xy), 2)]
            for a, b in zip(pts, pts[1:]):
                if a == b: continue
                t = pcbnew.PCB_TRACK(board)
                t.SetStart(a); t.SetEnd(b); t.SetWidth(width); t.SetLayer(layer); t.SetNet(ni)
                stable_id(t); board.Add(t); added[0] += 1
        for v in find(net, "via"):
            d, h = re.search(r"_(\d+):(\d+)_um", str(v[1])).groups()
            via = pcbnew.PCB_VIA(board)
            via.SetPosition(pt(v[2], v[3])); via.SetWidth(pcbnew.FromMM(int(d) / 1000.0))
            via.SetDrill(pcbnew.FromMM(int(h) / 1000.0)); via.SetNet(ni)
            stable_id(via); board.Add(via); added[1] += 1
    return added

def stitch(D, board, pcbnew, netinfo, stable_id, x0, y0, x1, y1):
    """Ground vias on a grid wherever one fits clear of other copper, holes, keep-outs and silkscreen."""
    d, h, gap = 0.6, 0.3, 0.3
    obstacles = []
    for fp in board.GetFootprints():
        for p in fp.Pads():
            for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
                if p.IsOnLayer(layer): obstacles.append(p.GetEffectiveShape(layer))
            if p.GetDrillSizeX() > 0: obstacles.append(p.GetEffectiveHoleShape())
        for g in list(fp.GraphicalItems()) + list(fp.GetFields()):
            if g.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS) and (g.GetClass() != "PCB_FIELD" or g.IsVisible()):
                obstacles.append(g.GetEffectiveShape(g.GetLayer()))
    for t in board.GetTracks(): obstacles.append(t.GetEffectiveShape(t.GetLayer() if t.GetClass() == "PCB_TRACK" else pcbnew.F_Cu))
    for g in board.GetDrawings():
        if g.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS): obstacles.append(g.GetEffectiveShape(g.GetLayer()))
    edge = [g.GetEffectiveShape(pcbnew.Edge_Cuts) for g in board.GetDrawings() if g.GetLayer() == pcbnew.Edge_Cuts]
    poly = pcbnew.SHAPE_POLY_SET(); poly.NewOutline()
    for x, y in board_polygon(D): poly.Append(pcbnew.FromMM(x), pcbnew.FromMM(y))
    clear = pcbnew.FromMM(d / 2 + gap)
    keepouts = [z for z in board.Zones() if z.GetIsRuleArea()]
    for fp in board.GetFootprints(): keepouts += [z for z in fp.Zones() if z.GetIsRuleArea()]
    n = 0
    y = y0 + 1.5
    while y < y1 - 1.0:
        x = x0 + 1.5
        while x < x1 - 1.0:
            at = pcbnew.VECTOR2I(pcbnew.FromMM(x), pcbnew.FromMM(y))
            if poly.Contains(at) and not any(e.Collide(at, pcbnew.FromMM(D.rules["min_copper_edge_clearance"] + d / 2)) for e in edge) \
                    and not any(o.Collide(at, clear) for o in obstacles) \
                    and not any(z.Outline().Collide(at, clear) for z in keepouts):
                via = pcbnew.PCB_VIA(board)
                via.SetPosition(at); via.SetWidth(pcbnew.FromMM(d)); via.SetDrill(pcbnew.FromMM(h))
                via.SetNet(netinfo["GND"]); stable_id(via); board.Add(via); n += 1
                obstacles.append(via.GetEffectiveShape(pcbnew.F_Cu))
            x += D.stitch
        y += D.stitch
    return n

# ------------------------------------------------------------------------------------------
# Fabrication files
# ------------------------------------------------------------------------------------------
def write_fab(D, out):
    fab = os.path.join(os.path.dirname(os.path.abspath(out)), "fab")
    os.makedirs(fab, exist_ok=True)
    run = lambda *a: subprocess.run(["kicad-cli", "pcb"] + list(a), check=True,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    cu = "F.Cu,B.Cu" if D.layers == 2 else "F.Cu,In1.Cu,In2.Cu,B.Cu"
    run("export", "gerbers", "-l", cu + ",F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts",
        "--no-protel-ext", "-o", fab + "/", out)
    run("export", "drill", "--format", "excellon", "--excellon-units", "mm", "-o", fab + "/", out)
    dated = [(re.compile(r"^%TF\.CreationDate,.*\n", re.M), ""), (re.compile(r"^; #@! TF\.CreationDate,.*\n", re.M), ""),
             (re.compile(r"(G04 Created by KiCad \(PCBNEW [^)]*\)) date [^*]*"), r"\1"),
             (re.compile(r"(; DRILL file KiCad \S+) date \S+"), r"\1"),
             (re.compile(r'\n\s*"CreationDate": "[^"]*",?'), "")]
    for f in sorted(os.listdir(fab)):
        if f.endswith((".gbr", ".gbrjob", ".drl")):
            text = open(os.path.join(fab, f)).read()
            for rx, rep in dated: text = rx.sub(rep, text)
            open(os.path.join(fab, f), "w").write(text)
    b = parse(open(out).read())
    fps = {}
    for fp in find(b, "footprint"):
        props = {str(p[1]): str(p[2]) for p in find(fp, "property")}
        at = first(fp, "at")
        fps[props["Reference"]] = (float(at[1]), float(at[2]), float(at[3]) if len(at) > 3 else 0.0, str(first(fp, "layer")[1]))
    rows, missing = {}, []
    with open(os.path.join(fab, D.name + "-cpl.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for ref, sym, value, fpname, pins, place, bom in sorted(D.parts, key=lambda p: nat(p[0])):
            if bom in D.dnp or bom == "": continue
            c, status = D.supplier(bom)
            rows.setdefault((bom, c), []).append(ref)
            if not c: missing.append(ref); continue
            x, y, rot, layer = fps[ref]
            dr, dx, dy = D.jlc_correction.get(c, (None, 0.0, 0.0))
            if dr is None: sys.exit("%s: part %s has no JLCPCB rotation check (run rotcheck)" % (ref, c))
            bottom = layer == "B.Cu"
            a = math.radians(rot)
            if bottom: dx = -dx                       # the footprint is mirrored left to right on the bottom
            mx = x + dx * math.cos(a) + dy * math.sin(a)
            my = y - dx * math.sin(a) + dy * math.cos(a)
            jr = (rot + dr) % 360 if not bottom else (rot - dr) % 360
            w.writerow([ref, "%.3fmm" % mx, "%.3fmm" % -my, "Bottom" if bottom else "Top", "%g" % jr])
    with open(os.path.join(fab, D.name + "-bom.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for (bom, c), refs in sorted(rows.items(), key=lambda kv: nat(kv[1][0])):
            fpname = next(p[3] for p in D.parts if p[0] == refs[0])
            w.writerow([bom, ",".join(refs), fpname.split(":")[1], c])
    print("%s: Gerbers, drill, %d BOM lines, %d placements%s" % (os.path.relpath(fab, ROOT), len(rows),
          sum(len(r) for r in rows.values()) - len(missing),
          ("; no supplier number, fitted by hand: " + " ".join(missing)) if missing else ""))

def rotcheck(D, cache):
    """Each fitted footprint against the part's footprint in JLCPCB's library (fetched by supplier number
    with easyeda2kicad into cache): the turn and offset that lay our pads on JLCPCB's. Prints the table
    for D.jlc_correction."""
    import pcbnew, time
    os.makedirs(cache, exist_ok=True)
    seen = {}
    for ref, sym, value, fpname, pins, place, bom in D.parts:
        if bom in D.dnp or not D.supplier(bom)[0]: continue
        seen.setdefault(D.supplier(bom)[0], fpname)
    for c, fpname in sorted(seen.items(), key=lambda kv: kv[1]):
        kfp = load_fp(D, fpname)
        out = os.path.join(cache, c)
        for attempt in range(4):
            if os.path.isdir(out + ".pretty"): break
            subprocess.run(["easyeda2kicad", "--footprint", "--lcsc_id=%s" % c, "--output", out, "--overwrite"], capture_output=True)
            if not os.path.isdir(out + ".pretty"): time.sleep(20)
        if not os.path.isdir(out + ".pretty"):
            print("    # %s (%s): JLCPCB footprint not fetched, not checked" % (c, fpname)); continue
        mods = [f for f in os.listdir(out + ".pretty") if f.endswith(".kicad_mod")]
        efp = pcbnew.FootprintLoad(out + ".pretty", mods[0][:-len(".kicad_mod")])
        epads = [(p.GetNumber(), pcbnew.ToMM(p.GetPosition().x), pcbnew.ToMM(p.GetPosition().y)) for p in efp.Pads()]
        pm = D.pad_map.get(c, {})
        best = None
        for r in (0, 90, 180, 270):
            kfp.SetOrientationDegrees(r)
            pairs = []
            for p in kfp.Pads():
                n = p.GetNumber()
                if not n: continue
                same = [(ex, ey) for en, ex, ey in epads if en in pm.get(n, (n,))]
                if same: pairs.append(((pcbnew.ToMM(p.GetPosition().x), pcbnew.ToMM(p.GetPosition().y)), same))
            if not pairs: continue
            (kx, ky), first_same = pairs[0]
            for ex, ey in first_same:
                t = (ex - kx, ey - ky)
                near = [min(s, key=lambda q: math.hypot(x + t[0] - q[0], y + t[1] - q[1])) for (x, y), s in pairs]
                t = (sum(q[0] - x for ((x, y), s), q in zip(pairs, near)) / len(pairs),
                     sum(q[1] - y for ((x, y), s), q in zip(pairs, near)) / len(pairs))
                e = max(min(math.hypot(x + t[0] - sx, y + t[1] - sy) for sx, sy in s) for (x, y), s in pairs)
                if not best or e < best[0] - 1e-9: best = (e, r, t, len(pairs))
        if not best:
            print("    # %s (%s): no pad numbers in common, not checked" % (c, fpname)); continue
        e, r, t, n = best
        a = math.radians(r)
        dx = -(t[0] * math.cos(a) - t[1] * math.sin(a))
        dy = -(t[0] * math.sin(a) + t[1] * math.cos(a))
        print('    "%s": (%d, %.3f, %.3f),   # %s: %d pads within %.3f mm' % (c, (-r) % 360, dx, dy, fpname.split(":")[1], n, e))

# ------------------------------------------------------------------------------------------
# Checks and pictures
# ------------------------------------------------------------------------------------------
def board_pins(pcbfile):
    """{(ref, pad): net or None} from a board file."""
    b = parse(open(pcbfile).read())
    pcb = {}
    for fp in find(b, "footprint"):
        ref = next(str(p[2]) for p in find(fp, "property") if p[1] == "Reference")
        for pad in find(fp, "pad"):
            if not str(pad[1]): continue
            net = first(pad, "net")
            name = str(net[-1]).replace("{slash}", "/") if net else None
            pcb[(ref, str(pad[1]))] = name
    return pcb

def compare_sch_pcb(netfile, pcbfile):
    """The schematic's exported netlist against the board file's pad nets, by part, pin and net."""
    t = parse(open(netfile).read())
    sch = {}
    for net in find(first(t, "nets"), "net"):
        name = str(first(net, "name")[1]).lstrip("/").replace("{slash}", "/")
        for n in find(net, "node"):
            ref, pin = str(first(n, "ref")[1]), str(first(n, "pin")[1])
            if ref.startswith("#"): continue
            sch[(ref, pin)] = name
    pcb = board_pins(pcbfile)
    keys = sorted(set(sch) | set(pcb))
    mech = [k for k in keys if k not in sch and pcb.get(k, "absent") is None]
    bad = [(k, sch.get(k, "absent"), pcb.get(k, "absent")) for k in keys
           if k not in mech and sch.get(k, "absent") != pcb.get(k, "absent")]
    for k, a, c in bad[:40]: print("DIFFERENT %s pin %s: schematic %s, board %s" % (k[0], k[1], a, c))
    named = {k: v for k, v in sch.items() if v and not v.startswith("unconnected-")}
    print("schematic against board: %d pins on %d nets; %d pins different; %d mechanical pads with no pin and no net" % (
        len(named), len(set(named.values())), len(bad), len(mech)))
    return not bad

def render(D, outdir):
    sys.path.insert(0, HERE)
    from render_atari800xl_schematic import theme
    os.makedirs(outdir, exist_ok=True)
    with tempfile.TemporaryDirectory() as cfg:
        colors = os.path.join(cfg, "kicad", "10.0", "colors"); os.makedirs(colors)
        json.dump(theme("dark"), open(os.path.join(colors, "fujibench-dark.json"), "w"), indent=1)
        env = dict(os.environ, KICAD_CONFIG_HOME=os.path.join(cfg, "kicad"), XDG_CONFIG_HOME=cfg)
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(["kicad-cli", "sch", "export", "svg", "--theme", "fujibench-dark", "--exclude-drawing-sheet", "-o", tmp,
                            os.path.join(D.hw, D.name + ".kicad_sch")], env=env, check=True, capture_output=True)
            svg = os.path.join(tmp, sorted(os.listdir(tmp))[0])
            subprocess.run(["rsvg-convert", "-w", "5000", "-b", "#0d1117", "-o", os.path.join(outdir, D.name + "-schematic.png"), svg], check=True)
    pcb = os.path.join(D.hw, D.name + ".kicad_pcb")
    for side, extra in (("top", []), ("bottom", ["--back"])):
        subprocess.run([sys.executable, os.path.join(HERE, "render_board.py"), pcb, os.path.join(outdir, "%s-%s.svg" % (D.name, side))]
                       + extra + ["--png", os.path.join(outdir, "%s-%s.png" % (D.name, side))], check=True)
    print("rendered to", outdir)
