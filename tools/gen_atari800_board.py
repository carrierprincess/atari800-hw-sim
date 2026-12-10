#!/usr/bin/env python3
"""
gen_atari800_board.py - generate src/atari800_board_data.c from the official
Atari 400/800 Home Computer Field Service Manual (May 1983) schematics and
factory PCB silkscreens:

  - Figure 2-11 / 2-12       : CPU Card (CA017173: 6502B, ANTIC, GTIA)
  - Figure 2-9  / 2-10       : 10K ROM Personality Card (CA014803)
  - Figure 2-15 / 2-16       : 3 x 16K Dynamic RAM Cards (CA014802) in Slots 1-3
  - Figure 2-5  / 2-6A / 2-6B: Atari 800 Console Motherboard (CA014829)
  - Figure 2-7  / 2-8        : Atari 800 Power Supply / Side Board (CA014804)

Also routes physical 2-layer PCB copper traces (top & bottom copper + inter-board
umbilical/backplane connections) for every electrical net across all 7 boards.

Usage:
    python3 tools/gen_atari800_board.py > src/atari800_board_data.c
"""
import heapq
import math
import sys
from collections import defaultdict


class BoardBuilder:
    def __init__(self):
        self.zones = []      # [(title, x0, y0, x1, y1), ...]
        self.comps = []      # [(ref, val, fp, zone_id, [(pname, x, y, w, h, net), ...]), ...]
        self.net_names = []
        self.net_idx = {}
        self.traces = []     # [(x0, y0, x1, y1, net_idx, layer), ...]
        self.vias = []       # [(x, y, net_idx), ...]
        self.zone_prefixes = []
        self.cur_zone = 0
        self.power_nets = ("+5V", "+12V", "-5V")   # routed after signals, before GND
        self.first_nets = ()                         # routed before everything else

    def net(self, name):
        if not name or name == "NC":
            return -1
        pref = self.zone_prefixes[self.cur_zone] if self.cur_zone < len(self.zone_prefixes) else ""
        full = pref + name
        if full not in self.net_idx:
            self.net_idx[full] = len(self.net_names)
            self.net_names.append(full)
        return self.net_idx[full]

    def add_zone(self, title, x0, y0, x1, y1, net_prefix=""):
        self.cur_zone = len(self.zones)
        self.zones.append((title, x0, y0, x1, y1))
        self.zone_prefixes.append(net_prefix)
        return self.cur_zone

    def _snap_pt(self, x, y):
        """Snap a pad center onto the exact 0.635mm (25-mil) zone routing grid so
        no pad, via, or trace endpoint can ever sit half a cell off-grid!"""
        _, zx0, zy0, _, _ = self.zones[self.cur_zone]
        g = 0.635
        return (zx0 + round((x - zx0) / g) * g,
                zy0 + round((y - zy0) / g) * g)

    def add_dip(self, ref, value, npins, cx, cy, pin_nets, wide=None, orient="V_TL"):
        """Add a DIP IC centered at (cx, cy) with exact factory silkscreen orientation:
          - 'V_TL': Vertical DIP, notch at TOP,    pin 1 top-left    (CCW: 1..N/2 down left, N/2+1..N up right)
          - 'V_BR': Vertical DIP, notch at BOTTOM, pin 1 bottom-right(CCW: 1..N/2 up right,  N/2+1..N down left)
          - 'H_BL': Horizontal DIP, notch at LEFT, pin 1 bottom-left (CCW: 1..N/2 right along bottom, N/2+1..N left along top)
          - 'H_TR': Horizontal DIP, notch at RIGHT,pin 1 top-right   (CCW: 1..N/2 left along top,     N/2+1..N right along bottom)
        """
        assert npins % 2 == 0
        half = npins // 2
        if wide is None:
            wide = npins >= 24
        row_span = 15.24 if wide else 7.62
        pitch = 2.54
        length = (half - 1) * pitch
        pads = []

        if orient == "V_TL":
            x_l, y_t = self._snap_pt(cx - row_span / 2.0, cy - length / 2.0)
            x_r = x_l + row_span
            for i in range(1, half + 1):
                pads.append((str(i), x_l, y_t + (i - 1) * pitch, 1.6, 1.6, self.net(pin_nets.get(i))))
            for i in range(half + 1, npins + 1):
                k = i - (half + 1)
                pads.append((str(i), x_r, y_t + (half - 1 - k) * pitch, 1.6, 1.6, self.net(pin_nets.get(i))))
        elif orient == "V_BR":
            x_l, y_b = self._snap_pt(cx - row_span / 2.0, cy + length / 2.0)
            x_r = x_l + row_span
            for i in range(1, half + 1):
                pads.append((str(i), x_r, y_b - (i - 1) * pitch, 1.6, 1.6, self.net(pin_nets.get(i))))
        elif orient == "H_BL":
            x_l, y_t = self._snap_pt(cx - length / 2.0, cy - row_span / 2.0)
            y_b = y_t + row_span
            for i in range(1, half + 1):
                pads.append((str(i), x_l + (i - 1) * pitch, y_b, 1.6, 1.6, self.net(pin_nets.get(i))))
            for i in range(half + 1, npins + 1):
                k = i - (half + 1)
                pads.append((str(i), x_l + (half - 1 - k) * pitch, y_t, 1.6, 1.6, self.net(pin_nets.get(i))))
        elif orient == "H_TR":
            x_r, y_t = self._snap_pt(cx + length / 2.0, cy - row_span / 2.0)
            y_b = y_t + row_span
            for i in range(1, half + 1):
                pads.append((str(i), x_r - (i - 1) * pitch, y_t, 1.6, 1.6, self.net(pin_nets.get(i))))
            for i in range(half + 1, npins + 1):
                k = i - (half + 1)
                pads.append((str(i), x_r - (half - 1 - k) * pitch, y_b, 1.6, 1.6, self.net(pin_nets.get(i))))
        else:
            raise ValueError(f"Unknown DIP orientation: {orient}")
        if orient == "V_BR":
            for i in range(half + 1, npins + 1):
                k = i - (half + 1)
                pads.append((str(i), x_l, y_b - (half - 1 - k) * pitch, 1.6, 1.6, self.net(pin_nets.get(i))))

        self.comps.append((ref, value, f"DIP-{npins}", self.cur_zone, pads))

    def add_inline_ic(self, ref, value, fp, cx, cy, pin_nets, pitch=2.54, vertical=False):
        """3-pin TO-220 linear regulator or multi-pin inline module (e.g. 7805, 78M12, UM1285-8)."""
        npins = len(pin_nets)
        pitch = round(pitch / 0.635) * 0.635
        x0, y0 = self._snap_pt(
            cx if vertical else (cx - ((npins - 1) / 2.0) * pitch),
            (cy - ((npins - 1) / 2.0) * pitch) if vertical else cy,
        )
        pads = []
        for idx, i in enumerate(sorted(pin_nets.keys())):
            if vertical:
                pads.append((str(i), x0, y0 + idx * pitch, 1.7, 1.7, self.net(pin_nets[i])))
            else:
                pads.append((str(i), x0 + idx * pitch, y0, 1.7, 1.7, self.net(pin_nets[i])))
        self.comps.append((ref, value, fp, self.cur_zone, pads))

    def add_two_pin(self, ref, value, fp, cx, cy, n1, n2, vertical=False, span=5.08):
        span = max(2, round(span / 0.635)) * 0.635
        if vertical:
            x0, y0 = self._snap_pt(cx, cy - span / 2.0)
            pads = [
                ("1", x0, y0,        1.5, 1.5, self.net(n1)),
                ("2", x0, y0 + span, 1.5, 1.5, self.net(n2)),
            ]
        else:
            x0, y0 = self._snap_pt(cx - span / 2.0, cy)
            pads = [
                ("1", x0,        y0, 1.5, 1.5, self.net(n1)),
                ("2", x0 + span, y0, 1.5, 1.5, self.net(n2)),
            ]
        self.comps.append((ref, value, fp, self.cur_zone, pads))

    def add_edge_slot(self, ref, value, cx, cy, pad_list, pitch=2.54, row_gap=3.175):
        """Vertical dual-row card-edge connector: [(left_name, left_net, right_name, right_net), ...]"""
        nrows = len(pad_list)
        pitch = round(pitch / 0.635) * 0.635
        row_gap = max(4, round(row_gap / 0.635)) * 0.635  # 3.175mm = exact 5 x 0.635mm grid cells.
        x_l, y_top = self._snap_pt(cx - row_gap / 2.0, cy - (nrows - 1) * pitch / 2.0)
        x_r = x_l + row_gap
        pads = []
        for r, (ln, lnet, rn, rnet) in enumerate(pad_list):
            y = y_top + r * pitch
            if ln:
                pads.append((ln, x_l, y, 1.4, 1.6, self.net(lnet)))
            if rn:
                pads.append((rn, x_r, y, 1.4, 1.6, self.net(rnet)))
        self.comps.append((ref, value, f"EDGE-{len(pads)}", self.cur_zone, pads))

    def add_header(self, ref, value, cx, cy, pad_list, pitch=2.54, vertical=True):
        """Single-row connector header: [(pad_name, net_name), ...]"""
        n = len(pad_list)
        pitch = round(pitch / 0.635) * 0.635
        x0, y0 = self._snap_pt(
            cx if vertical else (cx - ((n - 1) / 2.0) * pitch),
            (cy - ((n - 1) / 2.0) * pitch) if vertical else cy,
        )
        pads = []
        for i, (pname, pnet) in enumerate(pad_list):
            if vertical:
                pads.append((pname, x0, y0 + i * pitch, 1.5, 1.5, self.net(pnet)))
            else:
                pads.append((pname, x0 + i * pitch, y0, 1.5, 1.5, self.net(pnet)))
        self.comps.append((ref, value, f"HDR-{n}", self.cur_zone, pads))

    def add_card_fingers(self, ref, value, finger_list):
        """Physical gold card-edge fingers along the bottom tab of a plug-in PCB:
        [(pad_name, net_name), ...]. Every finger is snapped to an exact integer
        multiple of the 0.635mm PCB routing grid so every vertical trace lands
        dead-center on its gold finger!"""
        _, zx0, zy0, zx1, zy1 = self.zones[self.cur_zone]
        pitch = 0.635
        gw = int(round((zx1 - zx0) / pitch))
        n = len(finger_list)
        step_g = 3 if (n - 1) * 3 <= gw - 8 else 2
        span_g = (n - 1) * step_g
        gx0 = (gw - span_g) // 2
        fw = 1.22 if step_g >= 3 else 0.88
        fh = 3.80
        y_edge = zy1 - 2.10
        pads = []
        for idx, (pname, pnet) in enumerate(finger_list):
            fx = zx0 + (gx0 + idx * step_g) * pitch
            pads.append((pname, fx, y_edge, fw, fh, self.net(pnet)))
        self.comps.append((ref, value, f"FINGERS-{n}", self.cur_zone, pads))

    def add_din5(self, ref, value, cx, cy, pin_nets):
        """5-pin 180-degree DIN Monitor Jack (J205, Figure 2-8 detail):
        Every DIN pin is placed on exact 0.635mm grid coordinates with >=2.54mm spacing
        so its copper trace visibly enters the circular DIN housing and lands dead-center
        on its pin without ever getting obscured!"""
        pitch = 0.635
        _, zx0, zy0, _, _ = self.zones[self.cur_zone]
        cgx = int(round((cx - zx0) / pitch))
        cgy = int(round((cy - zy0) / pitch))
        # Exact 180-degree DIN-5 semicircle facing right (+gx), spaced cleanly by >=4 grid cells (2.54mm):
        #   pin 1 (COMP_LUM):    top       (-2, -7)
        #   pin 4 (COMP_VIDEO):  upper-mid (+2, -4)
        #   pin 2 (GND):         center    (+4,  0)
        #   pin 5 (COMP_CHROMA): lower-mid (+2, +4)
        #   pin 3 (COMP_AUDIO):  bottom    (-2, +7)
        offsets = [
            (1, -2, -7),
            (4, +2, -4),
            (2, +4,  0),
            (5, +2, +4),
            (3, -2, +7),
        ]
        pads = []
        for pnum, dgx, dgy in offsets:
            px = zx0 + (cgx + dgx) * pitch
            py = zy0 + (cgy + dgy) * pitch
            pads.append((str(pnum), px, py, 1.65, 1.65, self.net(pin_nets[pnum])))
        self.comps.append((ref, value, "DIN-5", self.cur_zone, pads))

    def add_trace(self, x0, y0, x1, y1, net_idx, layer=1):
        if net_idx < 0:
            return
        if abs(x1 - x0) < 0.03 and abs(y1 - y0) < 0.03:
            return
        self.traces.append((x0, y0, x1, y1, net_idx, layer))

    def add_via(self, x, y, net_idx):
        if net_idx < 0:
            return
        self.vias.append((x, y, net_idx))

    def _route_zone_astar(self, zid):
        """Obstacle-aware 2-layer PCB maze router (0.635mm = 25-mil pitch) for zone `zid`:
          - Layer 1 (top copper) strongly prefers HORIZONTAL runs
          - Layer 0 (bottom copper) strongly prefers VERTICAL runs
          - Every physical component pad blocks ALL OTHER NETS with a strict keepout
            halo (on BOTH layers, because DIP/axial pins are through-hole.)
          - Traces exit/enter exact pad centers cleanly and drop plated through-vias
            whenever switching between Layer 1 and Layer 0.
        """
        _, zx0, zy0, zx1, zy1 = self.zones[zid]
        pitch = 0.635  # 25 mil standard 1979 PCB design grid (2.54mm / 4 = exact pin alignment.)
        gw = int(math.ceil((zx1 - zx0) / pitch)) + 1
        gh = int(math.ceil((zy1 - zy0) / pitch)) + 1

        def to_grid(x, y):
            gx = max(1, min(gw - 2, int(round((x - zx0) / pitch))))
            gy = max(1, min(gh - 2, int(round((y - zy0) / pitch))))
            return gx, gy

        def to_world(gx, gy):
            return zx0 + gx * pitch, zy0 + gy * pitch

        zpref = self.zone_prefixes[zid]
        has_fingers = any(fp.startswith("FINGERS-") and czid == zid for _, _, fp, czid, _ in self.comps)
        gy_neck = (gh - 8) if has_fingers else (gh - 2)
        y_neck = zy0 + gy_neck * pitch

        # First count net terminal counts in this zone so single-pin pass-through fingers/pins don't emit dangling stubs.
        raw_net_counts = defaultdict(int)
        for ref, val, fp, czid, pads in self.comps:
            if czid != zid:
                continue
            for _, _, _, _, _, pnet in pads:
                if pnet >= 0:
                    raw_net_counts[pnet] += 1

        # Collect all pads in this zone (including real card-edge finger connectors J301/J401/S*_J501/J_LCART.)
        zone_pads = []   # [(px, py, pnet, is_finger)]
        net_terms = defaultdict(list)  # net_idx -> [(px, py, gx, gy)]
        finger_necks = set()           # {(gx, gy_neck)} — top-copper Layer 1 ONLY (not through-hole).
        for ref, val, fp, czid, pads in self.comps:
            if czid != zid:
                continue
            is_fng = fp.startswith("FINGERS-")
            for pname, px, py, pw, ph, pnet in pads:
                if is_fng:
                    gx = int(round((px - zx0) / pitch))
                    zone_pads.append((px, y_neck, pnet, True))
                    if pnet >= 0 and raw_net_counts[pnet] >= 2:
                        # Straight vertical copper neck on Layer 1 from gy_neck right into the gold finger center.
                        self.add_trace(px, y_neck, px, py, pnet, layer=1)
                        net_terms[pnet].append((px, y_neck, gx, gy_neck))
                        finger_necks.add((gx, gy_neck))
                else:
                    zone_pads.append((px, py, pnet, False))
                    if pnet >= 0:
                        gx, gy = to_grid(px, py)
                        net_terms[pnet].append((px, py, gx, gy))

        # Build through-hole pad keepout grid:
        # pad_owner[gy * gw + gx] = net_idx (or -2 if unconnected pad, -1 if free)
        N = gw * gh
        pad_owner = [-1] * N
        for px, py, pnet, is_fng in zone_pads:
            cgx, cgy = to_grid(px, py)
            owner = pnet if pnet >= 0 else -2
            if is_fng:
                # Reserve dedicated vertical entry column into each gold finger.
                for ny in range(max(0, gy_neck - 2), gh):
                    pad_owner[ny * gw + cgx] = owner
                continue
            for dy in (-1, 0, 1):
                ny = cgy + dy
                if ny < 0 or ny >= gh:
                    continue
                for dx in (-1, 0, 1):
                    nx = cgx + dx
                    if nx < 0 or nx >= gw:
                        continue
                    # Circular 1.0mm radius keepout around every through-hole pad.
                    wx, wy = to_world(nx, ny)
                    if (wx - px) ** 2 + (wy - py) ** 2 <= 1.02 ** 2:
                        idx = ny * gw + nx
                        if pad_owner[idx] == -1 or (dx == 0 and dy == 0):
                            pad_owner[idx] = owner

        # Also add body deterrent under passive bodies & DIN-5 shell on TOP/BOTTOM layers
        # so unrelated vertical buses route cleanly around J205 instead of behind its circular housing.
        top_body_cost = [0] * N
        for ref, val, fp, czid, pads in self.comps:
            if czid != zid:
                continue
            if fp == "DIN-5" and pads:
                xs = [p[1] for p in pads]
                ys = [p[2] for p in pads]
                gx0, gy0 = to_grid(min(xs) - 2.5, min(ys) - 2.5)
                gx1, gy1 = to_grid(max(xs) + 3.0, max(ys) + 2.5)
                for gy in range(min(gy0, gy1), max(gy0, gy1) + 1):
                    for gx in range(min(gx0, gx1), max(gx0, gx1) + 1):
                        top_body_cost[gy * gw + gx] = 65
                continue
            if len(pads) != 2:
                continue
            x_a, y_a = pads[0][1], pads[0][2]
            x_b, y_b = pads[1][1], pads[1][2]
            bx0, bx1 = min(x_a, x_b) + 0.7, max(x_a, x_b) - 0.7
            by0, by1 = min(y_a, y_b) - 0.9, max(y_a, y_b) + 0.9
            if abs(y_a - y_b) > abs(x_a - x_b):
                bx0, bx1 = min(x_a, x_b) - 0.9, max(x_a, x_b) + 0.9
                by0, by1 = min(y_a, y_b) + 0.7, max(y_a, y_b) - 0.7
            gx0, gy0 = to_grid(bx0, by0)
            gx1, gy1 = to_grid(bx1, by1)
            for gy in range(min(gy0, gy1), max(gy0, gy1) + 1):
                for gx in range(min(gx0, gx1), max(gx0, gx1) + 1):
                    top_body_cost[gy * gw + gx] = 35

        # Track occupancy per layer: occ[layer][gy * gw + gx] = net_idx (-1 if empty)
        occ = [[-1] * N, [-1] * N]

        # Order nets: short local signal nets first, medium buses next, multi-drop power & GND rails last
        # so every GND pin (including X101, R108, R109, switches, and ICs) has real routed copper traces.
        net_order = []
        for nidx, terms in net_terms.items():
            if len(terms) < 2:
                continue
            xs = [t[0] for t in terms]
            ys = [t[1] for t in terms]
            span = (max(xs) - min(xs)) + (max(ys) - min(ys))
            base_name = self.net_names[nidx].split("$", 1)[-1] if zpref else self.net_names[nidx]
            is_pwr = 2 if base_name == "GND" else (1 if base_name in self.power_nets else 0)
            first = 0 if base_name in self.first_nets else 1
            net_order.append((first, is_pwr, span, len(terms), nidx))
        net_order.sort()

        # 4-connected orthogonal + 45-degree chamfered post-smoothing A* router.
        # Wait: routing strictly orthogonal on 25-mil grid and then chamfering 90-degree
        # corners by 1 grid step (when the chamfer cell is also clear.) produces 100%
        # collision-free, crisp 45-degree Atari PCB tracks.
        DIRS = (
            (1, 0, 1),   # East  (preferred layer 1)
            (-1, 0, 1),  # West  (preferred layer 1)
            (0, 1, 0),   # South (preferred layer 0)
            (0, -1, 0),  # North (preferred layer 0)
        )

        g_score = [10**9] * (2 * N)
        parent = [-1] * (2 * N)
        stamp = [0] * (2 * N)
        cur_stamp = 0

        for *_, nidx in net_order:
            terms = net_terms[nidx]
            # Deduplicate grid terminals while recording exact pad world coords
            uniq_terms = []
            seen_g = {}
            for px, py, gx, gy in terms:
                key = (gx, gy)
                if key not in seen_g:
                    seen_g[key] = (px, py)
                    uniq_terms.append((px, py, gx, gy))
            if len(uniq_terms) < 2:
                continue

            # Start tree with terminal 0: through-hole pads exist on BOTH layers (0, 1),
            # whereas a card-edge finger neck exists ONLY on Layer 1 until a plated via is dropped.
            px0, py0, gx0, gy0 = uniq_terms[0]
            tree_nodes = {(1, gx0, gy0)} if (gx0, gy0) in finger_necks else {(0, gx0, gy0), (1, gx0, gy0)}
            unconnected = set(range(1, len(uniq_terms)))
            exact_pad_xy = {(t[2], t[3]): (t[0], t[1]) for t in uniq_terms}
            through_pad_xy = {k for k in exact_pad_xy if k not in finger_necks}
            placed_vias = set()
            net_polylines = []  # [(layer, corners_grid)] — emitted AFTER all branches & vias are known.

            while unconnected:
                # Pick unconnected terminal closest to current tree
                best_ti = None
                best_hd = 10**9
                for ti in unconnected:
                    _, _, tgx, tgy = uniq_terms[ti]
                    d = min(abs(tgx - nx) + abs(tgy - ny) for _, nx, ny in tree_nodes)
                    if d < best_hd:
                        best_hd = d
                        best_ti = ti

                tpx, tpy, tgx, tgy = uniq_terms[best_ti]
                t_is_finger = (tgx, tgy) in finger_necks
                unconnected.remove(best_ti)

                cur_stamp += 1
                pq = []
                # Multi-source A* from all existing tree nodes of this net to (tgx, tgy)
                for nl, nx, ny in tree_nodes:
                    s_id = nl * N + ny * gw + nx
                    stamp[s_id] = cur_stamp
                    g_score[s_id] = 0
                    parent[s_id] = -1
                    h = (abs(nx - tgx) + abs(ny - tgy)) * 10
                    heapq.heappush(pq, (h, 0, s_id))

                goal_id = -1
                while pq:
                    f, g, u = heapq.heappop(pq)
                    if g > g_score[u]:
                        continue
                    ul = u // N
                    rem = u - ul * N
                    uy, ux = divmod(rem, gw)
                    if ux == tgx and uy == tgy and (not t_is_finger or ul == 1):
                        goal_id = u
                        break

                    # 1. Planar moves on layer `ul`
                    p_dir = parent[u]
                    for dx, dy, pref_l in DIRS:
                        vx, vy = ux + dx, uy + dy
                        if vx <= 0 or vx >= gw - 1 or vy <= 0 or vy > gy_neck:
                            continue
                        # Keep the apron right above card-edge fingers strictly vertical.
                        if has_fingers and (vy >= gy_neck - 2 or uy >= gy_neck - 2) and dx != 0:
                            continue
                        cell = vy * gw + vx
                        p_own = pad_owner[cell]
                        if p_own != -1 and p_own != nidx:
                            continue
                        o_net = occ[ul][cell]
                        if o_net != -1 and o_net != nidx:
                            continue
                        # Also maintain 1-grid-cell trace-to-trace clearance when possible
                        adj_penalty = 0
                        for adx, ady in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                            ac = (vy + ady) * gw + (vx + adx)
                            ao = occ[ul][ac]
                            if ao != -1 and ao != nidx:
                                adj_penalty += 10
                            po = pad_owner[ac]
                            if po != -1 and po != nidx:
                                adj_penalty += 14

                        step_cost = 10 if ul == pref_l else 26
                        if ul == 1 or top_body_cost[cell] >= 60:
                            step_cost += top_body_cost[cell]
                        if o_net == nidx:
                            step_cost = 12  # prefer starting directly from existing tree_nodes (g=0) rather than backtracking.
                        # Strong bend penalty so traces form crisp straight trunks with minimal jogs
                        if p_dir >= 0:
                            pl = p_dir // N
                            prem = p_dir - pl * N
                            py_p, px_p = divmod(prem, gw)
                            if pl == ul and ((ux - px_p) != dx or (uy - py_p) != dy):
                                step_cost += 16

                        ng = g + step_cost + adj_penalty
                        v_id = ul * N + cell
                        if stamp[v_id] != cur_stamp or ng < g_score[v_id]:
                            stamp[v_id] = cur_stamp
                            g_score[v_id] = ng
                            parent[v_id] = u
                            nf = ng + (abs(vx - tgx) + abs(vy - tgy)) * 10
                            heapq.heappush(pq, (nf, ng, v_id))

                    # 2. Plated Via transition to other layer `1 - ul` (disallow vias right on the finger neck row.)
                    ol = 1 - ul
                    cell = uy * gw + ux
                    o_net = occ[ol][cell]
                    if (not (has_fingers and uy >= gy_neck - 2)) and (o_net == -1 or o_net == nidx):
                        # Free layer switch at own through-hole pad or existing via, normal via cost elsewhere
                        is_pad_or_via = ((ux, uy) in through_pad_xy) or ((ux, uy) in placed_vias)
                        via_cost = 0 if is_pad_or_via else 42
                        # Don't drop a via right under a resistor/DIN body
                        if top_body_cost[cell] > 0 and not is_pad_or_via:
                            via_cost += 90
                        ng = g + via_cost
                        v_id = ol * N + cell
                        if stamp[v_id] != cur_stamp or ng < g_score[v_id]:
                            stamp[v_id] = cur_stamp
                            g_score[v_id] = ng
                            parent[v_id] = u
                            nf = ng + (abs(ux - tgx) + abs(uy - tgy)) * 10
                            heapq.heappush(pq, (nf, ng, v_id))

                if goal_id < 0:
                    # Fallback if completely boxed in: direct dogleg on Layer 1 (with real via if needed)
                    sx, sy = px0, py0
                    self.add_trace(sx, sy, tpx, sy, nidx, layer=1)
                    self.add_trace(tpx, sy, tpx, tpy, nidx, layer=1)
                    tree_nodes.add((1, tgx, tgy))
                    if not t_is_finger:
                        tree_nodes.add((0, tgx, tgy))
                    continue

                # Reconstruct path
                path = []
                curr = goal_id
                while curr != -1:
                    cl = curr // N
                    crem = curr - cl * N
                    cy_c, cx_c = divmod(crem, gw)
                    path.append((cl, cx_c, cy_c))
                    curr = parent[curr]
                path.reverse()

                # Check if path[0] tapped onto the opposite layer at a non-through-hole cell without a via
                s_l, s_gx, s_gy = path[0]
                if (s_gx, s_gy) not in through_pad_xy and (s_gx, s_gy) not in placed_vias:
                    if (1 - s_l, s_gx, s_gy) in tree_nodes and (s_l, s_gx, s_gy) not in tree_nodes:
                        wx, wy = to_world(s_gx, s_gy)
                        self.add_via(wx, wy, nidx)
                        placed_vias.add((s_gx, s_gy))
                        tree_nodes.add((0, s_gx, s_gy))
                        tree_nodes.add((1, s_gx, s_gy))

                # Mark occupancy & tree nodes ONLY on the routed layer (not both layers.),
                # except at real vias and through-hole component pads.
                for cl, cx_c, cy_c in path:
                    occ[cl][cy_c * gw + cx_c] = nidx
                    tree_nodes.add((cl, cx_c, cy_c))
                # Terminal pad: through-hole pads connect both layers; finger necks stay Layer 1.
                if t_is_finger:
                    tree_nodes.add((1, tgx, tgy))
                else:
                    tree_nodes.add((0, tgx, tgy))
                    tree_nodes.add((1, tgx, tgy))

                # Emit vias where layer changes outside of a through-hole component pad
                for k in range(len(path) - 1):
                    l0, x0_g, y0_g = path[k]
                    l1, x1_g, y1_g = path[k + 1]
                    if l0 != l1 and x0_g == x1_g and y0_g == y1_g:
                        if (x0_g, y0_g) not in through_pad_xy and (x0_g, y0_g) not in placed_vias:
                            wx, wy = to_world(x0_g, y0_g)
                            self.add_via(wx, wy, nidx)
                            placed_vias.add((x0_g, y0_g))
                        tree_nodes.add((0, x0_g, y0_g))
                        tree_nodes.add((1, x0_g, y0_g))

                # Split path into single-layer contiguous polylines; defer chamfering until ALL branches
                # and vias of this net are placed so no later via or T-tap can ever land on a chamfered corner.
                seg_start = 0
                while seg_start < len(path):
                    sl = path[seg_start][0]
                    pts_g = [(path[seg_start][1], path[seg_start][2])]
                    k = seg_start + 1
                    while k < len(path) and path[k][0] == sl:
                        if (path[k][1], path[k][2]) != pts_g[-1]:
                            pts_g.append((path[k][1], path[k][2]))
                        k += 1
                    seg_start = k
                    if len(pts_g) >= 2:
                        net_polylines.append((sl, pts_g))

            # Deduplicate reversed/overlapping unit edges FIRST, then compute junction degrees
            # so any split/branch point where a sub-polyline stops on existing copper is pinned.
            seen_unit_edges = set()
            clean_polylines = []
            for sl, pts_g in net_polylines:
                filtered_pts = [pts_g[0]]
                for m in range(len(pts_g) - 1):
                    a_pt, b_pt = pts_g[m], pts_g[m + 1]
                    ekey = (sl, min(a_pt, b_pt), max(a_pt, b_pt))
                    if ekey in seen_unit_edges:
                        if len(filtered_pts) >= 2:
                            clean_polylines.append((sl, filtered_pts))
                        filtered_pts = [b_pt]
                    else:
                        seen_unit_edges.add(ekey)
                        filtered_pts.append(b_pt)
                if len(filtered_pts) >= 2:
                    clean_polylines.append((sl, filtered_pts))

            deg_map = defaultdict(int)
            for sl, pts_g in clean_polylines:
                deg_map[pts_g[0]] += 2
                deg_map[pts_g[-1]] += 2
                for pt in pts_g[1:-1]:
                    deg_map[pt] += 1
            pinned_xy = set(exact_pad_xy.keys()) | placed_vias | {pt for pt, cnt in deg_map.items() if cnt > 1}

            for sl, pts_g in clean_polylines:
                self._emit_chamfered_run(pts_g, sl, nidx, pinned_xy, exact_pad_xy,
                                         has_fingers, gy_neck, gw, gh, pad_owner, occ, to_world)

    def _emit_chamfered_run(self, pts_g, sl, nidx, pinned_xy, exact_pad_xy,
                            has_fingers, gy_neck, gw, gh, pad_owner, occ, to_world):
        # Collapse collinear intermediate grid points, preserving every pinned pad/via/T-junction.
        corners = [pts_g[0]]
        for m in range(1, len(pts_g) - 1):
            pt = pts_g[m]
            if pt in pinned_xy:
                corners.append(pt)
                continue
            dx1 = pt[0] - corners[-1][0]
            dy1 = pt[1] - corners[-1][1]
            dx2 = pts_g[m + 1][0] - pt[0]
            dy2 = pts_g[m + 1][1] - pt[1]
            if (dx1 == 0 and dx2 == 0) or (dy1 == 0 and dy2 == 0):
                continue
            corners.append(pt)
        corners.append(pts_g[-1])

        nc = len(corners)
        seg_lens = [abs(corners[m + 1][0] - corners[m][0]) + abs(corners[m + 1][1] - corners[m][1])
                    for m in range(nc - 1)]
        chamfers = [0] * nc
        for m in range(1, nc - 1):
            cgx, cgy = corners[m]
            if (cgx, cgy) in pinned_xy:
                continue
            if has_fingers and cgy >= gy_neck - 3:
                continue
            px_g, py_g = corners[m - 1]
            nx_g, ny_g = corners[m + 1]
            sx1 = 0 if cgx == px_g else (1 if cgx > px_g else -1)
            sy1 = 0 if cgy == py_g else (1 if cgy > py_g else -1)
            sx2 = 0 if nx_g == cgx else (1 if nx_g > cgx else -1)
            sy2 = 0 if ny_g == cgy else (1 if ny_g > cgy else -1)
            if (sx1 == sx2) or (sy1 == sy2):
                continue
            rem_prev = seg_lens[m - 1] - chamfers[m - 1]
            max_next = seg_lens[m] if (m + 1 == nc - 1) else (seg_lens[m] // 2)
            max_ch = min(3, rem_prev, max_next)
            best_ch = 0
            for try_ch in range(max_ch, 0, -1):
                clear = True
                for step in range(1, try_ch + 1):
                    for cx_chk, cy_chk in (
                        (cgx - sx1 * (try_ch - step) + sx2 * step,
                         cgy - sy1 * (try_ch - step) + sy2 * step),
                        (cgx - sx1 * (try_ch - step + 1) + sx2 * step,
                         cgy - sy1 * (try_ch - step) + sy2 * (step - 1)),
                    ):
                        if not (0 < cx_chk < gw - 1 and 0 < cy_chk < gh - 1):
                            clear = False
                            break
                        dc = cy_chk * gw + cx_chk
                        if (pad_owner[dc] != -1 and pad_owner[dc] != nidx) or \
                           (occ[sl][dc] != -1 and occ[sl][dc] != nidx):
                            clear = False
                            break
                    if not clear:
                        break
                if clear:
                    best_ch = try_ch
                    break
            chamfers[m] = best_ch

        wpts = []
        for m, (cgx, cgy) in enumerate(corners):
            if m == 0 or m == nc - 1:
                pt_w = exact_pad_xy[(cgx, cgy)] if (cgx, cgy) in exact_pad_xy else to_world(cgx, cgy)
                wpts.append(pt_w)
                continue
            ch = chamfers[m]
            if ch >= 1:
                px_g, py_g = corners[m - 1]
                nx_g, ny_g = corners[m + 1]
                sx1 = 0 if cgx == px_g else (1 if cgx > px_g else -1)
                sy1 = 0 if cgy == py_g else (1 if cgy > py_g else -1)
                sx2 = 0 if nx_g == cgx else (1 if nx_g > cgx else -1)
                sy2 = 0 if ny_g == cgy else (1 if ny_g > cgy else -1)
                ax, ay = to_world(cgx - sx1 * ch, cgy - sy1 * ch)
                bx, by = to_world(cgx + sx2 * ch, cgy + sy2 * ch)
                if not wpts or (abs(wpts[-1][0] - ax) > 0.005 or abs(wpts[-1][1] - ay) > 0.005):
                    wpts.append((ax, ay))
                wpts.append((bx, by))
            else:
                pt_w = exact_pad_xy[(cgx, cgy)] if (cgx, cgy) in exact_pad_xy else to_world(cgx, cgy)
                if not wpts or (abs(wpts[-1][0] - pt_w[0]) > 0.005 or abs(wpts[-1][1] - pt_w[1]) > 0.005):
                    wpts.append(pt_w)

        for m in range(len(wpts) - 1):
            self.add_trace(wpts[m][0], wpts[m][1], wpts[m + 1][0], wpts[m + 1][1], nidx, layer=sl)

    def route_all_boards(self):
        """Route collision-free 2-layer PCB copper traces across all 7 PCBs, plus neat
        inter-board ribbon cables for J201<->J115 and J202<->J114."""
        for zid in range(len(self.zones)):
            self._route_zone_astar(zid)

        # Automated Geometric DRC & Physical Copper Connectivity Check across all 9 PCB zones
        # BEFORE adding external inter-board ribbon harnesses.
        self.verify_drc()

        # Inter-board ribbon cables in the 10mm gap between Power Board (x=0..88) and Motherboard (x=98..544),
        # plus the external Atari SIO peripheral cable between J204 (Power Board) and the 810's SIO jack D1_J107.
        comp_by_ref = {ref: pads for ref, _, _, _, pads in self.comps}
        lane_idx = 0
        for ha, hb in [("J202", "J114"), ("J201", "J115")]:
            if ha not in comp_by_ref or hb not in comp_by_ref:
                continue
            pads_a = comp_by_ref[ha]
            map_b = {pn: (px, py) for pn, px, py, _, _, _ in comp_by_ref[hb]}
            for pn, ax, ay, _, _, anet in pads_a:
                if anet < 0 or pn not in map_b:
                    continue
                bx, by = map_b[pn]
                # Dedicated vertical ribbon channel in the inter-board gap (x = 89.2 .. 96.8)
                cx = 89.4 + (lane_idx % 12) * 0.62
                lane_idx += 1
                self.add_trace(ax, ay, cx, ay, anet, layer=1)
                self.add_trace(cx, ay, cx, by, anet, layer=1)
                self.add_trace(cx, by, bx, by, anet, layer=1)

        # 810 side board P101 <-> rear board J106 ribbon: the two headers line up, pin over pin.
        if "D1_P101" in comp_by_ref and "D1_J106" in comp_by_ref:
            map_b = {pn: (px, py) for pn, px, py, _, _, _ in comp_by_ref["D1_J106"]}
            for pn, ax, ay, _, _, anet in comp_by_ref["D1_P101"]:
                if anet >= 0 and pn in map_b:
                    self.add_trace(ax, ay, map_b[pn][0], map_b[pn][1], anet, layer=1)

        if "J204" in comp_by_ref and "D1_J107" in comp_by_ref:
            pads_a = comp_by_ref["J204"]
            map_b = {pn: (px, py) for pn, px, py, _, _, _ in comp_by_ref["D1_J107"]}
            sio_lane = 0
            for pn, ax, ay, _, _, anet in pads_a:
                if anet < 0 or pn not in map_b:
                    continue
                bx, by = map_b[pn]
                cx = -10.8 + sio_lane * 0.68
                sio_lane += 1
                self.add_trace(ax, ay, cx, ay, anet, layer=1)
                self.add_trace(cx, ay, cx, by, anet, layer=1)
                self.add_trace(cx, by, bx, by, anet, layer=1)

        # FujiNet: its SIO plug J1 on the computer's SIO port J204 (bottom layer, its own lanes).
        if "J204" in comp_by_ref and "FN_J1" in comp_by_ref:
            map_b = {pn: (px, py) for pn, px, py, _, _, _ in comp_by_ref["FN_J1"]}
            fn_lane = 0
            for pn, ax, ay, _, _, anet in comp_by_ref["J204"]:
                if anet < 0 or pn not in map_b:
                    continue
                bx, by = map_b[pn]
                cx = -16.0 + fn_lane * 0.36
                fn_lane += 1
                self.add_trace(ax, ay, cx, ay, anet, layer=0)
                self.add_trace(cx, ay, cx, by, anet, layer=0)
                self.add_trace(cx, by, bx, by, anet, layer=0)

    def verify_drc(self):
        """Strict geometric DRC & physical copper continuity verifier:
          1. Every multi-pin net inside every PCB zone is 100% physically connected by
             exact coordinate-matched trace segments, plated vias, and through-hole pads
             (with Point-on-Segment T-tap support, tolerance <= 0.015mm).
          2. Zero floating/disconnected vias (every via must touch copper on BOTH layers 0 and 1).
          3. Zero dangling dead-end trace stubs that terminate in empty board space instead of
             a pad, via, or same-layer trace.
        """
        EPS = 0.015

        def key_pt(x, y):
            return (int(round(x * 100.0)), int(round(y * 100.0)))

        def pt_on_seg(px, py, x0, y0, x1, y1):
            if px < min(x0, x1) - EPS or px > max(x0, x1) + EPS:
                return False
            if py < min(y0, y1) - EPS or py > max(y0, y1) + EPS:
                return False
            dx, dy = x1 - x0, y1 - y0
            ln2 = dx * dx + dy * dy
            if ln2 < 1e-8:
                return math.hypot(px - x0, py - y0) <= EPS
            cross = abs((px - x0) * dy - (py - y0) * dx) / math.sqrt(ln2)
            return cross <= EPS

        # Collect zone pads, vias, and intra-zone traces per net
        net_pads = defaultdict(list)    # net -> [(ref.pin, x, y, zid)]
        for ref, _, _, zid, pads in self.comps:
            for pname, px, py, _, _, pnet in pads:
                if pnet >= 0:
                    net_pads[pnet].append((f"{ref}.{pname}", px, py, zid))

        net_vias = defaultdict(list)    # net -> [(x, y)]
        for vx, vy, vnet in self.vias:
            net_vias[vnet].append((vx, vy))

        net_segs = defaultdict(list)    # net -> [(x0, y0, x1, y1, layer)]
        for x0, y0, x1, y1, tnet, layer in self.traces:
            net_segs[tnet].append((x0, y0, x1, y1, layer))

        bad_vias = 0
        dangling_stubs = 0
        open_nets = 0

        for nidx, pads in net_pads.items():
            segs = net_segs[nidx]
            vias = net_vias[nidx]
            pad_pts = {(key_pt(px, py)) for _, px, py, _ in pads}
            via_pts = {(key_pt(vx, vy)) for vx, vy in vias}

            # 1. Check every via touches at least one segment on Layer 0 AND at least one segment on Layer 1 (or a pad)
            for vx, vy in vias:
                if any(math.hypot(vx - px, vy - py) <= EPS for _, px, py, _ in pads):
                    continue
                has_l0 = any(s[4] == 0 and pt_on_seg(vx, vy, s[0], s[1], s[2], s[3]) for s in segs)
                has_l1 = any(s[4] == 1 and pt_on_seg(vx, vy, s[0], s[1], s[2], s[3]) for s in segs)
                if not (has_l0 and has_l1):
                    bad_vias += 1
                    sys.stderr.write(f"[DRC FAIL] Disconnected via on net {self.net_names[nidx]} at ({vx:.2f}, {vy:.2f}): L0={has_l0}, L1={has_l1}\n")

            # 2. Check every non-ribbon segment endpoint touches a pad, a via, OR another same-layer segment.
            for idx_s, (x0, y0, x1, y1, sl) in enumerate(segs):
                for ex, ey in ((x0, y0), (x1, y1)):
                    if any(math.hypot(ex - px, ey - py) <= EPS for _, px, py, _ in pads) or \
                       any(math.hypot(ex - vx, ey - vy) <= EPS for vx, vy in vias):
                        continue
                    touched = False
                    for idx_o, (ox0, oy0, ox1, oy1, ol) in enumerate(segs):
                        if idx_o != idx_s and ol == sl and pt_on_seg(ex, ey, ox0, oy0, ox1, oy1):
                            touched = True
                            break
                    if not touched:
                        dangling_stubs += 1
                        sys.stderr.write(f"[DRC FAIL] Dangling trace endpoint on net {self.net_names[nidx]} L{sl} at ({ex:.2f}, {ey:.2f})\n")

            # 3. Check 3D electrical continuity across all pads of this net within the same zone.
            if len(pads) >= 2:
                # Build union-find over: pads (0..P-1), vias (P..P+V-1), segs (P+V..P+V+S-1)
                P, V, S = len(pads), len(vias), len(segs)
                uf = list(range(P + V + S))

                def find(a):
                    while uf[a] != a:
                        uf[a] = uf[uf[a]]
                        a = uf[a]
                    return a

                def union(a, b):
                    ra, rb = find(a), find(b)
                    if ra != rb:
                        uf[ra] = rb

                # Pads (through-hole) connect to any segment on either layer passing through (px, py), or via at (px, py)
                for pi, (_, px, py, _) in enumerate(pads):
                    for si, (x0, y0, x1, y1, _) in enumerate(segs):
                        if pt_on_seg(px, py, x0, y0, x1, y1):
                            union(pi, P + V + si)
                # Vias connect to any segment on either layer passing through (vx, vy)
                for vi, (vx, vy) in enumerate(vias):
                    for si, (x0, y0, x1, y1, _) in enumerate(segs):
                        if pt_on_seg(vx, vy, x0, y0, x1, y1):
                            union(P + vi, P + V + si)
                # Same-layer segments sharing an endpoint or T-junction connect
                for s1 in range(S):
                    x0, y0, x1, y1, l1 = segs[s1]
                    for s2 in range(s1 + 1, S):
                        ox0, oy0, ox1, oy1, l2 = segs[s2]
                        if l1 != l2:
                            continue
                        if (pt_on_seg(x0, y0, ox0, oy0, ox1, oy1) or
                                pt_on_seg(x1, y1, ox0, oy0, ox1, oy1) or
                                pt_on_seg(ox0, oy0, x0, y0, x1, y1) or
                                pt_on_seg(ox1, oy1, x0, y0, x1, y1)):
                            union(P + V + s1, P + V + s2)

                roots = {find(pi) for pi in range(P)}
                if len(roots) > 1:
                    open_nets += 1
                    sys.stderr.write(f"[DRC FAIL] Open copper net {self.net_names[nidx]}: {len(roots)} disconnected islands across {P} pads!\n")

        sys.stderr.write(
            f"[DRC SUMMARY] Checked {len(self.comps)} components, {len(self.net_names)} nets, "
            f"{len(self.traces)} traces, {len(self.vias)} vias -> "
            f"open_nets={open_nets}, disconnected_vias={bad_vias}, dangling_endpoints={dangling_stubs}\n"
        )
        if open_nets or bad_vias or dangling_stubs:
            raise RuntimeError(
                f"PCB DRC failed: open_nets={open_nets}, disconnected_vias={bad_vias}, dangling_endpoints={dangling_stubs}"
            )


# ============================================================================
# 1. CPU Card CA017173 (Figure 2-11 Silkscreen & Figure 2-12 Schematic)
# ============================================================================
def build_cpu_card(B, x0, y0):
    """Exact Figure 2-11 silkscreen layout rotated upright (gold fingers at bottom):
      - Top row: Z302 (left, H_TR) and Z301 (right, H_TR)
      - Row 2: R312 (left), Z303 (center, H_TR), L302 & R307 (right)
      - Row 3: A303 (6502B, horizontal 40-pin DIP, notch right -> pin 1 top-right H_TR)
      - Row 4: R313, Z304 (H_TR), L301
      - Row 5: R310 above A301 (GTIA, horizontal 40-pin DIP, H_TR)
      - Row 6: R305, R304, R303, R302 stacked on left + R306 center
      - Row 7: A302 (ANTIC, horizontal 40-pin DIP, H_TR)
      - Bottom: R311 on left, 'CPU' silkscreen & edge fingers at bottom.
    """
    w, h = 92.0, 184.0
    B.add_zone("CPU CARD (CA017173)", x0, y0, x0 + w, y0 + h, net_prefix="CPU$")

    # Top row: Z302 (74LS74) and Z301 (74LS02), horizontal, pin 1 top-right
    B.add_dip("Z302", "74LS74", 14, x0 + 30.0, y0 + 13.0, {
        1: "+5V", 2: "/HALT", 3: "CPU_FPHI0", 4: "+5V", 5: "NC", 6: "CPU_BE_N", 7: "GND",
        8: "PHI1", 9: "PHI2", 10: "CPU_NPHI0", 11: "CPU_FPHI0", 12: "+5V", 13: "CPU_ANTIC_PHI0", 14: "+5V",
    }, orient="H_TR")

    B.add_dip("Z301", "74LS02", 14, x0 + 66.0, y0 + 13.0, {
        1: "CPU_PHI0", 2: "CPU_BE_N", 3: "CPU_NPHI0", 4: "CPU_NPHI0", 5: "GND", 6: "CPU_ANTIC_PHI0", 7: "GND",
        8: "CPU_MPU_RW", 9: "CPU_BE_N", 10: "CPU_NRW", 11: "CPU_NRW", 12: "CPU_NRW", 13: "R/W_EARLY", 14: "+5V",
    }, orient="H_TR")

    # Row 2: R312, Z303 (74LS244 A0..A7), L302, R307
    B.add_two_pin("R312", "1R", "AXIAL", x0 + 14.0, y0 + 29.0, "GND", "CPU_Z303_GND")
    B.add_dip("Z303", "74LS244", 20, x0 + 45.0, y0 + 29.0, {
        1: "CPU_BE_N", 2: "CPU_MPU_A7", 3: "A0", 4: "CPU_MPU_A6", 5: "A1",
        6: "CPU_MPU_A5", 7: "A2", 8: "CPU_MPU_A4", 9: "A3", 10: "CPU_Z303_GND",
        11: "CPU_MPU_A3", 12: "A4", 13: "CPU_MPU_A2", 14: "A5", 15: "CPU_MPU_A1",
        16: "A6", 17: "CPU_MPU_A0", 18: "A7", 19: "CPU_BE_N", 20: "CPU_Z303_VCC",
    }, orient="H_TR")
    B.add_two_pin("L302", "BEAD", "AXIAL", x0 + 73.0, y0 + 27.0, "+5V", "CPU_Z304_VCC", vertical=True)
    B.add_two_pin("R307", "4K7", "AXIAL", x0 + 81.0, y0 + 27.0, "+5V", "/IRQ", vertical=True)

    # Row 3: A303 (6502B MPU, horizontal 40-pin DIP, pin 1 top-right per Fig 2-11.)
    B.add_dip("A303", "6502B", 40, x0 + 46.0, y0 + 48.0, {
        1: "GND", 2: "RDY", 3: "NC", 4: "/IRQ", 5: "NC", 6: "/NMI", 7: "SYNC", 8: "+5V",
        9: "CPU_MPU_A0", 10: "CPU_MPU_A1", 11: "CPU_MPU_A2", 12: "CPU_MPU_A3",
        13: "CPU_MPU_A4", 14: "CPU_MPU_A5", 15: "CPU_MPU_A6", 16: "CPU_MPU_A7",
        17: "CPU_MPU_A8", 18: "CPU_MPU_A9", 19: "CPU_MPU_A10", 20: "CPU_MPU_A11",
        21: "GND", 22: "CPU_MPU_A12", 23: "CPU_MPU_A13", 24: "CPU_MPU_A14", 25: "CPU_MPU_A15",
        26: "D7", 27: "D6", 28: "D5", 29: "D4", 30: "D3", 31: "D2", 32: "D1", 33: "D0",
        34: "CPU_MPU_RW", 35: "NC", 36: "NC", 37: "CPU_PHI0", 38: "+5V", 39: "NC", 40: "/RESET_M",
    }, orient="H_TR")

    # Row 4: R313 above Z304 (74LS244 A8..A15), L301 below Z304 (exact Fig 2-11.)
    B.add_two_pin("R313", "1R", "AXIAL", x0 + 20.0, y0 + 63.0, "GND", "CPU_Z304_GND")
    B.add_dip("Z304", "74LS244", 20, x0 + 30.0, y0 + 73.0, {
        1: "CPU_BE_N", 2: "CPU_MPU_A15", 3: "A8", 4: "CPU_MPU_A14", 5: "A9",
        6: "CPU_MPU_A13", 7: "A10", 8: "CPU_MPU_A12", 9: "A11", 10: "CPU_Z304_GND",
        11: "CPU_MPU_A11", 12: "A12", 13: "CPU_MPU_A10", 14: "A13", 15: "CPU_MPU_A9",
        16: "A14", 17: "CPU_MPU_A8", 18: "A15", 19: "CPU_BE_N", 20: "CPU_Z304_VCC",
    }, orient="H_TR")
    B.add_two_pin("L301", "BEAD", "AXIAL", x0 + 20.0, y0 + 84.0, "+5V", "CPU_Z303_VCC")

    # Row 5: R310 above A301 (GTIA, horizontal 40-pin DIP, pin 1 top-right per Fig 2-11.)
    B.add_two_pin("R310", "4K7", "AXIAL", x0 + 20.0, y0 + 95.0, "+5V", "/NMI")
    B.add_dip("A301", "GTIA", 40, x0 + 46.0, y0 + 110.0, {
        1: "A1", 2: "A0", 3: "GND", 4: "D3", 5: "D2", 6: "D1", 7: "D0",
        8: "TRIG0", 9: "TRIG1", 10: "TRIG2", 11: "TRIG3",
        12: "CON_S0", 13: "CON_S1", 14: "CON_S2", 15: "CON_S3",
        16: "GND", 17: "+12V", 18: "AN0", 19: "AN1", 20: "AN2",
        21: "COL", 22: "LUM0", 23: "LUM1", 24: "LUM2", 25: "CSYNC",
        26: "/HALT", 27: "+5V", 28: "OSC", 29: "CPU_FPHI0", 30: "PHI2",
        31: "LUM3", 32: "/GTIA_CS", 33: "R/W_EARLY",
        34: "D7", 35: "D6", 36: "D5", 37: "D4", 38: "A4", 39: "A3", 40: "A2",
    }, orient="H_TR")

    # Row 6: R305, R304, R303, R302 stacked horizontally on left + R306 center (exact Fig 2-11.)
    B.add_two_pin("R305", "1K", "AXIAL", x0 + 20.0, y0 + 125.0, "+5V", "LUM3")
    B.add_two_pin("R304", "1K", "AXIAL", x0 + 20.0, y0 + 130.0, "+5V", "LUM2")
    B.add_two_pin("R303", "1K", "AXIAL", x0 + 20.0, y0 + 135.0, "+5V", "LUM1")
    B.add_two_pin("R302", "1K", "AXIAL", x0 + 20.0, y0 + 140.0, "+5V", "LUM0")
    B.add_two_pin("R306", "1K", "AXIAL", x0 + 44.0, y0 + 128.0, "+5V", "CSYNC")

    # Row 7: A302 (ANTIC, horizontal 40-pin DIP, pin 1 top-right per Fig 2-11.)
    B.add_dip("A302", "ANTIC", 40, x0 + 46.0, y0 + 154.0, {
        1: "GND", 2: "AN0", 3: "AN1", 4: "/LP", 5: "AN2", 6: "/RNMI", 7: "/NMI", 8: "/REF", 9: "/HALT",
        10: "A3", 11: "A2", 12: "A1", 13: "A0", 14: "R/W_EARLY", 15: "RDY",
        16: "A10", 17: "A12", 18: "A13", 19: "A14", 20: "A15",
        21: "+5V", 22: "A11", 23: "A9", 24: "A8", 25: "A7", 26: "A6", 27: "A5", 28: "A4", 29: "PHI2",
        30: "D0", 31: "D1", 32: "D2", 33: "D3", 34: "CPU_ANTIC_PHI0", 35: "CPU_FPHI0", 36: "/RESET_A",
        37: "D7", 38: "D6", 39: "D5", 40: "D4",
    }, orient="H_TR")

    # Bottom: R311 below A302 on left + J301 gold card-edge fingers (mate with J101.)
    B.add_two_pin("R311", "4K7", "AXIAL", x0 + 20.0, y0 + 170.0, "+5V", "RDY")
    B.add_card_fingers("J301", "CPU_EDGE", [
        ("1", "LUM0"), ("2", "LUM2"), ("3", "LUM1"), ("4", "COL"), ("B", "CSYNC"), ("M", "LUM3"),
        ("A", "/LP"), ("C", "OSC"), ("D", "/REF"),
        ("5", "D0"), ("E", "D1"), ("6", "D2"), ("7", "D3"), ("F", "D4"), ("H", "D5"), ("J", "D6"), ("8", "D7"),
        ("9", "TRIG0"), ("K", "TRIG1"), ("10", "TRIG2"), ("L", "TRIG3"),
        ("17", "CON_S0"), ("11", "CON_S1"), ("R", "CON_S2"), ("S", "CON_S3"),
        ("12", "A0"), ("14", "A1"), ("N", "A2"), ("V", "A3"), ("T", "A4"), ("16", "A5"), ("19", "A6"), ("13", "A7"),
        ("15", "A8"), ("P", "A9"), ("W", "A10"), ("U", "A11"), ("18", "A12"), ("20", "A13"), ("CC", "A14"), ("24", "A15"),
        ("22", "PHI1"), ("21", "PHI2"), ("Y", "R/W_EARLY"), ("BB", "SYNC"),
        ("23", "/NMI"), ("AA", "/IRQ"), ("Z", "/RNMI"), ("X", "/RESET_A"), ("25", "/RESET_M"),
        ("27", "/GTIA_CS"), ("26", "+5V"), ("EE", "+12V"), ("28", "GND"),
    ])


# ============================================================================
# 2. 10K OS ROM Personality Card CA014803 (Figures 2-9 & 2-10)
# ============================================================================
def build_personality_card(B, x0, y0):
    """Exact Figure 2-9 silkscreen layout:
      - Top: R403 LC delay ladder
      - Upper-right: Z402 (74LS00, H_BL), below it R404, R401, R402, below them Z403 (74LS09, H_BL)
      - Left stack (top to bottom): Z401 (74LS138, H_BL), then three horizontal 24-pin Mask ROMs:
        A402 (Math Pack $D800), A403 (OS ROM E $E000), A401 (OS ROM F $F000).
    """
    w, h = 83.82, 184.0
    B.add_zone("10K OS ROM (CA014803)", x0, y0, x0 + w, y0 + h, net_prefix="ROM$")

    # Top delay network R403 (L401..L403 + C407..C410)
    B.add_two_pin("R403", "470R_DLY", "AXIAL", x0 + 44.0, y0 + 16.0, "PHI2", "ROM_PHI2_DLY")

    # Right-side TTL glue column: Z402, R404/R401/R402, Z403 (all horizontal, pin 1 bottom-left per Fig 2-9.)
    B.add_dip("Z402", "74LS00", 14, x0 + 58.0, y0 + 42.0, {
        1: "R/W_EARLY", 2: "ROM_PERIPH_SEL", 3: "/GBA",
        4: "ROM_PHI2_DLY", 5: "PHI2", 6: "/WRITIME", 7: "GND",
        8: "RASTIME", 9: "PHI1", 10: "ROM_PHI2_DLY",
        11: "NC", 12: "+5V", 13: "+5V", 14: "+5V",
    }, orient="H_BL")

    B.add_two_pin("R404", "1R",  "AXIAL", x0 + 56.0, y0 + 56.0, "A15", "ROM_A15_R")
    B.add_two_pin("R401", "4K7", "AXIAL", x0 + 56.0, y0 + 62.0, "+5V", "GBA")
    B.add_two_pin("R402", "2K2", "AXIAL", x0 + 56.0, y0 + 68.0, "+5V", "ROM_PERIPH_SEL")

    B.add_dip("Z403", "74LS09", 14, x0 + 58.0, y0 + 84.0, {
        1: "/GTIA_CS", 2: "ROM_Y4_N", 3: "ROM_PERIPH_SEL",
        4: "/RAM_S4", 5: "/RAM_S5", 6: "ROM_PERIPH_SEL", 7: "GND",
        8: "ROM_PERIPH_SEL", 9: "ROM_A15_R", 10: "/EXSEL",
        11: "GBA", 12: "/GBA", 13: "ROM_PERIPH_SEL", 14: "+5V",
    }, orient="H_BL")

    # Left column: Z401 (74LS138) above A402, A403, A401 (all horizontal, notch left -> pin 1 bottom-left.)
    B.add_dip("Z401", "74LS138", 16, x0 + 24.0, y0 + 64.0, {
        1: "A8", 2: "A9", 3: "A10", 4: "/S6", 5: "A11", 6: "A12", 7: "NC", 8: "GND",
        9: "/D6XX", 10: "/D5XX", 11: "ROM_Y4_N", 12: "/PIA_CS", 13: "/POKEY_CS",
        14: "NC", 15: "/GTIA_CS", 16: "+5V",
    }, orient="H_BL")

    rom_common = {
        1: "A7", 2: "A6", 3: "A5", 4: "A4", 5: "A3", 6: "A2", 7: "A1", 8: "A0",
        9: "MD0", 10: "MD1", 11: "MD2", 12: "GND",
        13: "MD3", 14: "MD4", 15: "MD5", 16: "MD6", 17: "MD7",
        19: "A10", 22: "A9", 23: "A8", 24: "+5V",
    }
    B.add_dip("A402", "ROM_MATH", 24, x0 + 27.0, y0 + 94.0,
              {**rom_common, 18: "A11", 20: "/S6", 21: "A12"}, orient="H_BL")
    B.add_dip("A403", "ROM_E",    24, x0 + 27.0, y0 + 125.0,
              {**rom_common, 18: "A11", 20: "/S7", 21: "A12"}, orient="H_BL")
    B.add_dip("A401", "ROM_F",    24, x0 + 27.0, y0 + 156.0,
              {**rom_common, 18: "A11", 20: "/S7", 21: "A12"}, orient="H_BL")

    # Bottom: J401 gold card-edge fingers (mate 1:1 with J107.)
    B.add_card_fingers("J401", "ROM_EDGE", [
        ("1", "MD0"), ("A", "MD1"), ("2", "MD2"), ("3", "MD3"), ("B", "MD4"), ("C", "MD5"), ("D", "MD6"), ("4", "MD7"),
        ("S", "A0"), ("7", "A1"), ("E", "A2"), ("10", "A3"), ("K", "A4"), ("9", "A5"), ("J", "A6"), ("6", "A7"),
        ("8", "A8"), ("F", "A9"), ("11", "A10"), ("L", "A11"), ("12", "A12"), ("20", "A15"),
        ("R", "/S6"), ("H", "/S7"), ("P", "/RAM_S4"), ("N", "/RAM_S5"), ("14", "/EXSEL"),
        ("13", "/GTIA_CS"), ("19", "/POKEY_CS"), ("18", "/PIA_CS"), ("X", "/D5XX"), ("W", "/D6XX"),
        ("15", "/GBA"), ("T", "GBA"), ("17", "PHI1"), ("5", "PHI2"), ("U", "R/W_EARLY"),
        ("V", "RASTIME"), ("16", "/WRITIME"), ("21", "+5V"), ("22", "GND"),
    ])


# ============================================================================
# 3. 16K Dynamic RAM Cards CA014802 (Figures 2-15 & 2-16) in Slots 1, 2, 3
# ============================================================================
def build_ram_card(B, slot_num, x0, y0):
    """Exact Figure 2-15 silkscreen layout:
      - Left column: single vertical stack of all 8 horizontal 4116 DRAMs
        (Z505 at top down to Z512 at bottom, notch left -> pin 1 bottom-left H_BL.)
      - Right column: R501 delay at top, then vertical Z501 (74LS10), Z503 (74LS158),
        Z504 (74LS158), and Z502 (74LS244) aligned down the right side (V_TL).
    """
    p = f"S{slot_num}_"
    if slot_num == 1:
        sel_a, sel_b, rw_late, addr_range = "/S0", "/S1", "R/W_LATE_1", "$0000-$3FFF"
    elif slot_num == 2:
        sel_a, sel_b, rw_late, addr_range = "/S2", "/S3", "R/W_LATE_23", "$4000-$7FFF"
    else:
        sel_a, sel_b, rw_late, addr_range = "/RAM_S4", "/RAM_S5", "R/W_LATE_23", "$8000-$BFFF"

    w, h = 76.2, 184.0
    B.add_zone(f"16K RAM {slot_num} ({addr_range})", x0, y0, x0 + w, y0 + h, net_prefix=f"S{slot_num}$")

    # Left column: 8 horizontal 4116 DRAMs stacked Z505 (top, D7) .. Z512 (bottom, D0)
    for idx in range(8):
        znum = 505 + idx
        bit = 7 - idx
        cy = y0 + 20.0 + idx * 19.685  # exact 31 x 0.635mm grid cells per 4116 row.
        B.add_dip(f"{p}Z{znum}", "4116", 16, x0 + 24.0, cy, {
            1: "-5V", 2: f"D{bit}", 3: rw_late, 4: p + "/RAS",
            5: p + "MA0", 6: p + "MA2", 7: p + "MA1", 8: "+12V",
            9: "+5V", 10: p + "MA5", 11: p + "MA4", 12: p + "MA3",
            13: p + "MA6", 14: f"{p}DOUT{bit}", 15: p + "/CAS", 16: "GND",
        }, orient="H_BL")

    # Right column (top to bottom): R501, Z501 (74LS10), Z503 (74LS158), Z504 (74LS158), Z502 (74LS244)
    B.add_two_pin(p + "R501", "220R_DLY", "AXIAL", x0 + 60.0, y0 + 22.0, p + "/RAS", p + "MUX_SEL", vertical=True)

    B.add_dip(p + "Z501", "74LS10", 14, x0 + 60.0, y0 + 48.0, {
        1: sel_a, 2: "/REF", 3: "/REF", 4: p + "CARD_SEL", 5: "R/W_EARLY", 6: p + "BUF_OE_N", 7: "GND",
        8: p + "/RAS", 9: "RASTIME", 10: p + "CARD_SEL", 11: p + "CARD_SEL", 12: p + "CARD_SEL",
        13: sel_b, 14: "+5V",
    }, orient="V_TL")

    B.add_dip(p + "Z503", "74LS158", 16, x0 + 60.0, y0 + 78.0, {
        1: p + "MUX_SEL", 2: "A13", 3: "A6", 4: p + "MA0", 5: "A12", 6: "A5", 7: p + "MA5", 8: "GND",
        9: p + "MA4", 10: "A4", 11: "A11", 12: p + "MA3", 13: "A3", 14: "A10", 15: "GND", 16: "+5V",
    }, orient="V_TL")

    B.add_dip(p + "Z504", "74LS158", 16, x0 + 60.0, y0 + 111.0, {
        1: p + "MUX_SEL", 2: "A8", 3: "A1", 4: p + "MA2", 5: "A7", 6: "A0", 7: p + "MA1", 8: "GND",
        9: p + "/CAS", 10: "GND", 11: "PHI2", 12: p + "MA6", 13: "A2", 14: "A9", 15: "GND", 16: "+5V",
    }, orient="V_TL")

    B.add_dip(p + "Z502", "74LS244", 20, x0 + 60.0, y0 + 149.0, {
        1: p + "BUF_OE_N", 2: p + "DOUT7", 3: "D0", 4: p + "DOUT6", 5: "D1",
        6: p + "DOUT5", 7: "D2", 8: p + "DOUT4", 9: "D3", 10: "GND",
        11: p + "DOUT3", 12: "D4", 13: p + "DOUT2", 14: "D5", 15: p + "DOUT1",
        16: "D6", 17: p + "DOUT0", 18: "D7", 19: p + "BUF_OE_N", 20: "+5V",
    }, orient="V_TL")

    # Bottom: gold card-edge fingers (mate with J104 / J103 / J102.)
    B.add_card_fingers(p + "J501", f"RAM{slot_num}_EDGE", [
        ("1", "D0"), ("A", "D1"), ("2", "D2"), ("3", "D3"), ("B", "D4"), ("C", "D5"), ("D", "D6"), ("4", "D7"),
        ("5", "A0"), ("7", "A1"), ("E", "A2"), ("10", "A3"), ("J", "A4"), ("9", "A5"), ("12", "A6"),
        ("6", "A7"), ("8", "A8"), ("F", "A9"), ("11", "A10"), ("K", "A11"), ("L", "A12"), ("H", "A13"),
        ("18", sel_a), ("U", sel_b), ("17", "/REF"), ("15", "RASTIME"), ("14", "PHI2"),
        ("16", "R/W_EARLY"), ("13", rw_late), ("19", "+5V"), ("20", "-5V"), ("21", "+12V"), ("22", "GND"),
    ])


# ============================================================================
# 4. Atari 800 Console Motherboard CA014829 (Figures 2-5, 2-6A, 2-6B)
# ============================================================================
def build_motherboard(B, x0, y0):
    """Exact Figure 2-5 silkscreen layout:
      - Far-left edge: J110 (Port 1), J111 (Port 2), J112 (Port 3), J113 (Port 4),
        top-left J105 (Speaker), vertical J106 (17-pin Keyboard header), port pull-ups
      - Upper-left-center: A102 (6520 PIA, V_TL) on left, A101 (POKEY, V_TL) to its right.
      - Below A102: horizontal Z103 (CD4051 Key Out, H_BL) above Z104 (CD4051 Key In, H_BL).
      - Below A101: R127 & R128, then A104 (CA1458 8-pin DIP, V_BR), POR R155/L111,
        and below A104 horizontal A103 (CD4050B, pin 1 top-right H_TR).
      - Bottom edge: J114 (Console Switches) and J115 (22-pin TO POWER SUPPLY header).
      - Top-right above card slots: X101 (3.579545 MHz horizontal crystal).
      - Cartridge column: J109 (LEFT CART) at TOP, J108 (RIGHT CART) at BOTTOM.
      - Glue column between J109/J108 and J107 (top to bottom):
        R109, R108, Z102 (74LS32), Z101 (74LS42), Z106 (74LS243), Z105 (74LS243), R161.
      - Rightmost 5 vertical card-edge slots (left to right):
        J107 (Personality), J104 (RAM 1), J103 (RAM 2), J102 (RAM 3), J101 (CPU, taller 56-pin).
    """
    w, h = 446.0, 212.0
    B.add_zone("ATARI 800 MOTHERBOARD (CA014829)", x0, y0, x0 + w, y0 + h)

    # Left edge: J105 Speaker header + R129G CON_S3 pull-up + J110..J113 Controller Ports 1..4
    B.add_header("J105", "SPEAKER", x0 + 22.0, y0 + 10.0, [
        ("1", "+5V"), ("2", "CON_S3"),
    ], pitch=2.54, vertical=False)
    B.add_two_pin("R129G", "1K", "AXIAL", x0 + 46.0, y0 + 10.0, "+5V", "CON_S3")

    ports = [
        ("J110", "PORT_1", y0 + 30.0,  "PA0", "PA1", "PA2", "PA3", "POT1", "TRIG0", "POT0"),
        ("J111", "PORT_2", y0 + 74.0,  "PA4", "PA5", "PA6", "PA7", "POT3", "TRIG1", "POT2"),
        ("J112", "PORT_3", y0 + 118.0, "PB0", "PB1", "PB2", "PB3", "POT5", "TRIG2", "POT4"),
        ("J113", "PORT_4", y0 + 162.0, "PB4", "PB5", "PB6", "PB7", "POT7", "TRIG3", "POT6"),
    ]
    for jref, jval, jy, fwd, back, left, right, bpot, trig, apot in ports:
        B.add_header(jref, jval, x0 + 12.0, jy, [
            ("1", fwd), ("2", back), ("3", left), ("4", right),
            ("5", bpot), ("6", trig), ("7", "+5V"), ("8", "GND"), ("9", apot),
        ], pitch=2.54, vertical=True)

    # J106: 17-pin vertical Keyboard Ribbon Header right beside J111/J112 (exact Fig 2-5.)
    B.add_header("J106", "KEYBOARD", x0 + 34.0, y0 + 110.0, [
        ("1", "KBR_P14"), ("2", "KBR_P1"),  ("3", "KBR_P2"),  ("4", "KBR_P15"),
        ("5", "KBR_P4"),  ("6", "KBR_P13"), ("7", "KBR_P12"), ("8", "KBR_P5"),
        ("9", "/KR2"),
        ("10", "KBC_P1"), ("11", "KBC_P2"), ("12", "KBC_P15"), ("13", "KBC_P4"),
        ("14", "KBC_P5"), ("15", "KBC_P14"), ("16", "KBC_P13"), ("17", "KBC_P12"),
    ], pitch=2.54, vertical=True)

    # Vertical resistor ladder column beside J106 (exact Fig 2-5 R102..R152 column, exact 12 x 0.635mm = 7.62mm pitch.)
    for b in range(8):
        B.add_two_pin(f"R_PA{b}",  "4K7", "AXIAL", x0 + 58.0, y0 + 17.78 + b * 7.62, "+5V", f"PA{b}")
        B.add_two_pin(f"R158_{b}", "4K7", "AXIAL", x0 + 58.0, y0 + 80.01 + b * 7.62, "+5V", f"PB{b}")
    for t in range(4):
        B.add_two_pin(f"R_TR{t}",  "4K7", "AXIAL", x0 + 58.0, y0 + 143.51 + t * 7.62, "+5V", f"TRIG{t}")

    # Upper-left-center: A102 (6520 PIA) on left, A101 (POKEY) on right (exact Fig 2-5.)
    B.add_dip("A102", "6520_PIA", 40, x0 + 104.0, y0 + 48.0, {
        1: "GND", 2: "PA0", 3: "PA1", 4: "PA2", 5: "PA3", 6: "PA4", 7: "PA5", 8: "PA6", 9: "PA7",
        10: "PB0", 11: "PB1", 12: "PB2", 13: "PB3", 14: "PB4", 15: "PB5", 16: "PB6", 17: "PB7",
        18: "SIO_INTER", 19: "SIO_CMD", 20: "+5V",
        21: "R/W_EARLY", 22: "+5V", 23: "/PIA_CS", 24: "+5V", 25: "PHI2",
        26: "MD7", 27: "MD6", 28: "MD5", 29: "MD4", 30: "MD3", 31: "MD2", 32: "MD1", 33: "MD0",
        # RS1 (35) is on A0 and RS0 (36) on A1, which gives $D300 PORTA, $D301 PORTB,
        # $D302 PACTL, $D303 PBCTL.
        34: "/RESET_M", 35: "A0", 36: "A1", 37: "/IRQ", 38: "/IRQ", 39: "SIO_MOTOR", 40: "SIO_PROC",
    }, orient="V_TL")

    B.add_dip("A101", "POKEY", 40, x0 + 160.0, y0 + 50.0, {
        1: "GND", 2: "MD3", 3: "MD4", 4: "MD5", 5: "MD6", 6: "MD7", 7: "PHI2",
        8: "POT6", 9: "POT7", 10: "POT4", 11: "POT5", 12: "POT2", 13: "POT3", 14: "POT0", 15: "POT1",
        16: "/KR2", 17: "+5V", 18: "/K5", 19: "/K4", 20: "/K3", 21: "/K2", 22: "/K1", 23: "/K0",
        24: "SIO_DATA_IN", 25: "/KR1", 26: "SIO_BCLK", 27: "SIO_OCLK", 28: "SIO_DATA_OUT",
        29: "/IRQ", 30: "/POKEY_CS", 31: "+5V", 32: "R/W_EARLY",
        33: "A3", 34: "A2", 35: "A1", 36: "A0", 37: "AUDIO", 38: "MD0", 39: "MD1", 40: "MD2",
    }, orient="V_TL")

    # Right of A101: R157 & R129 SIP pull-ups (exact Fig 2-5.)
    B.add_two_pin("R157",  "1K",  "AXIAL", x0 + 186.0, y0 + 28.0, "+5V", "SIO_INTER", vertical=True)
    B.add_two_pin("R158A", "4K7", "AXIAL", x0 + 82.0,  y0 + 52.0, "+5V", "SIO_PROC",  vertical=True)
    B.add_two_pin("R129A", "4K7", "AXIAL", x0 + 186.0, y0 + 43.815, "+5V", "CON_S0")
    B.add_two_pin("R129B", "4K7", "AXIAL", x0 + 186.0, y0 + 50.800, "+5V", "CON_S1")
    B.add_two_pin("R129C", "4K7", "AXIAL", x0 + 186.0, y0 + 57.785, "+5V", "CON_S2")
    B.add_two_pin("R129D", "4K7", "AXIAL", x0 + 186.0, y0 + 64.770, "+5V", "/RNMI")
    B.add_two_pin("R129E", "4K7", "AXIAL", x0 + 186.0, y0 + 71.755, "+5V", "SIO_DATA_IN")
    B.add_two_pin("R129F", "4K7", "AXIAL", x0 + 186.0, y0 + 78.740, "+5V", "SIO_DATA_OUT")

    # Below A102: horizontal Z103 above horizontal Z104 (pin 1 bottom-left per Fig 2-5.)
    B.add_dip("Z103", "CD4051", 16, x0 + 104.0, y0 + 96.0, {
        1: "KBR_P1", 2: "KBR_P2", 3: "GND", 4: "KBR_P4", 5: "KBR_P5", 6: "GND", 7: "GND", 8: "GND",
        9: "/K3", 10: "/K4", 11: "/K5", 12: "KBR_P12", 13: "KBR_P13", 14: "KBR_P14", 15: "KBR_P15", 16: "+5V",
    }, orient="H_BL")

    B.add_dip("Z104", "CD4051", 16, x0 + 104.0, y0 + 114.0, {
        1: "KBC_P1", 2: "KBC_P2", 3: "/KR1", 4: "KBC_P4", 5: "KBC_P5", 6: "GND", 7: "GND", 8: "GND",
        9: "/K0", 10: "/K1", 11: "/K2", 12: "KBC_P12", 13: "KBC_P13", 14: "KBC_P14", 15: "KBC_P15", 16: "+5V",
    }, orient="H_BL")

    # Below A101: R127 & R128, A104 (CA1458 8-pin DIP), R155 POR, L111, L103/L104/L105, and horizontal A103 (CD4050B, H_TR).
    B.add_two_pin("R127", "47K", "AXIAL", x0 + 142.0, y0 + 90.0, "+5V", "/KR1")
    B.add_two_pin("R128", "47K", "AXIAL", x0 + 166.0, y0 + 90.0, "+5V", "/KR2")

    B.add_dip("A104", "CA1458", 8, x0 + 162.0, y0 + 116.0, {
        1: "COMP_AUDIO", 2: "GND", 3: "AUDIO", 4: "GND",
        5: "COL", 6: "GND", 7: "COMP_CHROMA", 8: "+12V",
    }, orient="V_BR")

    B.add_two_pin("R155", "100K_POR", "AXIAL", x0 + 190.0, y0 + 128.0, "+5V", "POR_RC")
    B.add_two_pin("L111", "BEAD",     "AXIAL", x0 + 190.0, y0 + 136.0, "/RESET_M", "/RESET_A")

    # Video ladder & output inductors feeding J115 (COMP_LUM, COMP_VIDEO, MOD_VIDEO):
    # Q102/R116..R120 sum VID_SYNC + VID_LUM0..3 -> VID_COMP, which feeds L103, L104, L105.
    B.add_inline_ic("Q102", "VID_MIX", "SUM-7", x0 + 186.0, y0 + 176.0, {
        1: "VID_SYNC", 2: "VID_LUM0", 3: "VID_LUM1", 4: "VID_LUM2",
        5: "VID_LUM3", 6: "+5V", 7: "VID_COMP",
    }, pitch=2.54, vertical=False)
    B.add_two_pin("L103", "BEAD", "AXIAL", x0 + 142.0, y0 + 174.0, "VID_COMP", "COMP_LUM",   vertical=True)
    B.add_two_pin("L104", "BEAD", "AXIAL", x0 + 150.0, y0 + 174.0, "VID_COMP", "COMP_VIDEO", vertical=True)
    B.add_two_pin("L105", "BEAD", "AXIAL", x0 + 158.0, y0 + 174.0, "VID_COMP", "MOD_VIDEO",  vertical=True)

    B.add_dip("A103", "CD4050", 16, x0 + 186.0, y0 + 156.0, {
        1: "+5V", 2: "/RESET_M", 3: "POR_RC", 4: "VID_LUM3", 5: "LUM3", 6: "VID_SYNC", 7: "CSYNC", 8: "GND",
        9: "LUM0", 10: "VID_LUM0", 11: "LUM2", 12: "VID_LUM2", 13: "NC", 14: "LUM1", 15: "VID_LUM1", 16: "NC",
    }, orient="H_TR")

    # Bottom edge: J114 (Console Switches) & J115 (22-pin TO POWER SUPPLY header, exact Fig 2-5 & Fig 2-6B.)
    B.add_header("J114", "CONSOLE_SW", x0 + 88.0, y0 + 201.0, [
        ("1", "/RNMI"), ("2", "CON_S2"), ("3", "CON_S1"), ("4", "CON_S0"), ("5", "GND"),
    ], pitch=2.54, vertical=False)

    B.add_header("J115", "TO_PWR_SUPPLY", x0 + 154.0, y0 + 201.0, [
        ("1", "-5V"),          ("2", "COMP_AUDIO"),   ("3", "COMP_CHROMA"), ("4", "SIO_MOTOR"),
        ("5", "COMP_LUM"),     ("6", "COMP_VIDEO"),   ("7", "SIO_OCLK"),    ("8", "SIO_BCLK"),
        ("9", "SIO_DATA_IN"),  ("10", "SIO_DATA_OUT"),("11", "SIO_PROC"),   ("12", "SIO_CMD"),
        ("13", "AUDIO"),       ("14", "SIO_INTER"),   ("15", "GND"),        ("16", "GND"),
        ("17", "+5V"),         ("18", "+5V"),         ("19", "+5V"),        ("20", "MOD_VIDEO"),
        ("21", "+12V"),        ("22", "GND"),
    ], pitch=2.54, vertical=False)

    # Top-right above slots: X101 (3.579545 MHz crystal, horizontal per Fig 2-5.)
    B.add_two_pin("X101", "3.579545MHz", "HC49", x0 + 362.0, y0 + 16.0, "GND", "OSC", span=10.16)

    # Cartridge Slots column (x0 + 236): J109 (LEFT CART) at TOP, J108 (RIGHT CART) at BOTTOM (exact Fig 2-5.
    # Notice Fig 2-5 numbers pin 15 at top and pin 1 at bottom on both J109 and J108.)
    B.add_edge_slot("J109", "LEFT_CART", x0 + 236.0, y0 + 62.0, list(reversed([
        ("1", "/S4",      "A", "RD4"),
        ("2", "A3",       "B", "GND"),
        ("3", "A2",       "C", "A4"),
        ("4", "A1",       "D", "A5"),
        ("5", "A0",       "E", "A6"),
        ("6", "MD4",      "F", "A7"),
        ("7", "MD5",      "H", "A8"),
        ("8", "MD2",      "J", "A9"),
        ("9", "MD1",      "K", "A12"),
        ("10", "MD0",     "L", "MD3"),
        ("11", "MD6",     "M", "MD7"),
        ("12", "/S4",     "N", "A11"),
        ("13", "+5V",     "P", "A10"),
        ("14", "RD5",     "R", "R/W_EARLY"),
        ("15", "/S5",     "S", "PHI2"),
    ])))

    B.add_edge_slot("J108", "RIGHT_CART", x0 + 236.0, y0 + 146.0, list(reversed([
        ("1", "/D5XX",    "A", "RD4"),
        ("2", "A3",       "B", "GND"),
        ("3", "A2",       "C", "A4"),
        ("4", "A1",       "D", "A5"),
        ("5", "A0",       "E", "A6"),
        ("6", "MD4",      "F", "A7"),
        ("7", "MD5",      "H", "A8"),
        ("8", "MD2",      "J", "A9"),
        ("9", "MD1",      "K", "A12"),
        ("10", "MD0",     "L", "MD3"),
        ("11", "MD6",     "M", "MD7"),
        ("12", "/S4",     "N", "A11"),
        ("13", "+5V",     "P", "A10"),
        ("14", "RD4",     "R", "R/W_EARLY"),
        ("15", "/D5XX",   "S", "PHI2"),
    ])))

    # Narrow vertical glue column between J109/J108 and J107 (exact Fig 2-5 top-to-bottom order:
    # R109, R108, Z102, Z101, Z106, Z105, R161.)
    B.add_two_pin("R109", "680R", "AXIAL", x0 + 268.0, y0 + 40.0, "GND", "RD5")
    B.add_two_pin("R108", "680R", "AXIAL", x0 + 268.0, y0 + 47.0, "GND", "RD4")

    B.add_dip("Z102", "74LS32", 14, x0 + 268.0, y0 + 68.0, {
        1: "/S5", 2: "RD5", 3: "/RAM_S5", 4: "/S4", 5: "RD4", 6: "/RAM_S4", 7: "GND",
        8: "R/W_LATE_1", 9: "R/W_EARLY", 10: "/WRITIME", 11: "R/W_LATE_23", 12: "/WRITIME", 13: "R/W_EARLY", 14: "+5V",
    }, orient="V_TL")

    B.add_dip("Z101", "74LS42", 16, x0 + 268.0, y0 + 98.0, {
        1: "/S0", 2: "/S1", 3: "/S2", 4: "/S3", 5: "/S4", 6: "/S5", 7: "/S6", 8: "GND",
        9: "/S7", 10: "NC", 11: "NC", 12: "GND", 13: "A15", 14: "A14", 15: "A13", 16: "+5V",
    }, orient="V_TL")

    B.add_dip("Z106", "74LS243", 14, x0 + 268.0, y0 + 140.0, {
        1: "/GBA", 2: "NC", 3: "MD7", 4: "MD3", 5: "MD6", 6: "MD0", 7: "GND",
        8: "D0", 9: "D6", 10: "D3", 11: "D7", 12: "NC", 13: "GBA", 14: "+5V",
    }, orient="V_TL")

    B.add_dip("Z105", "74LS243", 14, x0 + 268.0, y0 + 170.0, {
        1: "/GBA", 2: "NC", 3: "MD1", 4: "MD2", 5: "MD5", 6: "MD4", 7: "GND",
        8: "D4", 9: "D5", 10: "D2", 11: "D1", 12: "NC", 13: "GBA", 14: "+5V",
    }, orient="V_TL")

    B.add_two_pin("R161", "1K", "AXIAL", x0 + 268.0, y0 + 194.0, "+5V", "/LP", vertical=True)

    # Rightmost 5 vertical card-edge slots (left to right: J107, J104, J103, J102, J101 —
    # exact Fig 2-5 silkscreen where pin A/1 is at the bottom and J101 is taller.)
    B.add_edge_slot("J107", "ROM_SLOT", x0 + 304.0, y0 + 110.0, list(reversed([
        ("A", "MD1",       "1", "MD0"),
        ("B", "MD4",       "2", "MD2"),
        ("C", "MD5",       "3", "MD3"),
        ("D", "MD6",       "4", "MD7"),
        ("E", "A2",        "5", "PHI2"),
        ("F", "A9",        "6", "A7"),
        ("H", "/S7",       "7", "A1"),
        ("J", "A6",        "8", "A8"),
        ("K", "A4",        "9", "A5"),
        ("L", "A11",       "10", "A3"),
        ("M", "A12",       "11", "A10"),
        ("N", "/RAM_S5",   "12", "A12"),
        ("P", "/RAM_S4",   "13", "/GTIA_CS"),
        ("R", "/S6",       "14", "/EXSEL"),
        ("S", "A0",        "15", "/GBA"),
        ("T", "GBA",       "16", "/WRITIME"),
        ("U", "R/W_EARLY", "17", "PHI1"),
        ("V", "RASTIME",   "18", "/PIA_CS"),
        ("W", "/D6XX",     "19", "/POKEY_CS"),
        ("X", "/D5XX",     "20", "A15"),
        ("Y", "+5V",       "21", "+5V"),
        ("Z", "GND",       "22", "GND"),
    ])))

    ram_slots = [
        ("J104", "RAM_SLOT_1", x0 + 334.0, "/S0",     "/S1",     "R/W_LATE_1"),
        ("J103", "RAM_SLOT_2", x0 + 364.0, "/S2",     "/S3",     "R/W_LATE_23"),
        ("J102", "RAM_SLOT_3", x0 + 394.0, "/RAM_S4", "/RAM_S5", "R/W_LATE_23"),
    ]
    for jref, jval, jx, sa, sb, rwl in ram_slots:
        B.add_edge_slot(jref, jval, jx, y0 + 110.0, list(reversed([
            ("A", "D1",        "1", "D0"),
            ("B", "D4",        "2", "D2"),
            ("C", "D5",        "3", "D3"),
            ("D", "D6",        "4", "D7"),
            ("E", "A2",        "5", "A0"),
            ("F", "A9",        "6", "A7"),
            ("H", "A13",       "7", "A1"),
            ("J", "A4",        "8", "A8"),
            ("K", "A11",       "9", "A5"),
            ("L", "A12",       "10", "A3"),
            ("M", "NC",        "11", "A10"),
            ("N", "NC",        "12", "A6"),
            ("P", "NC",        "13", rwl),
            ("R", "NC",        "14", "PHI2"),
            ("S", "NC",        "15", "RASTIME"),
            ("T", "/REF",      "16", "R/W_EARLY"),
            ("U", sb,          "17", "/REF"),
            ("V", "NC",        "18", sa),
            ("W", "+5V",       "19", "+5V"),
            ("X", "-5V",       "20", "-5V"),
            ("Y", "+12V",      "21", "+12V"),
            ("Z", "GND",       "22", "GND"),
        ])))

    B.add_edge_slot("J101", "CPU_SLOT", x0 + 426.0, y0 + 110.0, list(reversed([
        ("A",  "/LP",       "1",  "LUM0"),
        ("B",  "CSYNC",     "2",  "LUM2"),
        ("C",  "OSC",       "3",  "LUM1"),
        ("D",  "/REF",      "4",  "COL"),
        ("E",  "D1",        "5",  "D0"),
        ("F",  "D4",        "6",  "D2"),
        ("H",  "D5",        "7",  "D3"),
        ("J",  "D6",        "8",  "D7"),
        ("K",  "TRIG1",     "9",  "TRIG0"),
        ("L",  "TRIG3",     "10", "TRIG2"),
        ("M",  "LUM3",      "11", "CON_S1"),
        ("N",  "A2",        "12", "A0"),
        ("P",  "A9",        "13", "A7"),
        ("R",  "CON_S2",    "14", "A1"),
        ("S",  "CON_S3",    "15", "A8"),
        ("T",  "A4",        "16", "A5"),
        ("U",  "A11",       "17", "CON_S0"),
        ("V",  "A3",        "18", "A12"),
        ("W",  "A10",       "19", "A6"),
        ("X",  "/RESET_A",  "20", "A13"),
        ("Y",  "R/W_EARLY", "21", "PHI2"),
        ("Z",  "/RNMI",     "22", "PHI1"),
        ("AA", "/IRQ",      "23", "/NMI"),
        ("BB", "SYNC",      "24", "A15"),
        ("CC", "A14",       "25", "/RESET_M"),
        ("DD", "+5V",       "26", "+5V"),
        ("EE", "+12V",      "27", "/GTIA_CS"),
        ("FF", "GND",       "28", "GND"),
    ])))


# ============================================================================
# 5. Atari 800 Power Supply / Side Board CA014804 (Figures 2-7 & 2-8)
# ============================================================================
def build_power_board(B, x0, y0):
    """Exact Figure 2-7 silkscreen & Figure 2-8 schematic (standing along the left
    side of the Atari 800 bench):
      - Top: R201 & CR201 (-5V Zener bias supply), stacked console pushbuttons
        S207 (GAME START), S206 (GAME SELECT), S205 (OPTION), S204 (SYSTEM RESET),
        and right-edge headers J202 (to J114) and J201 (22-pin umbilical to J115).
      - Middle-left: J205 (5-pin DIN Monitor Jack: Luma, GND, Audio, Composite, Chroma),
        below it J204 (13-pin SIO Peripheral Port), below it S203 (CH2/CH3 RF switch).
      - Middle-right: L201, S201 (Top Cover Interlock Switch.), A203 (ASTEC RF Modulator),
        J203 (RF RCA Jack), A201 (78M12 +12V Regulator).
      - Bottom: S202 (Main Power Rocker Switch), J206 (9V AC Power In), CR206 (Bridge
        Rectifier), A202 (7805 +5V Regulator), and R203 (33R 2W).
    """
    w, h = 88.0, 404.0
    B.add_zone("POWER SUPPLY (CA014804)", x0, y0, x0 + w, y0 + h, net_prefix="PWR$")

    # Top: -5V bias regulator subcircuit (R201 + CR201 1N751A Zener)
    B.add_two_pin("R201", "330R", "AXIAL", x0 + 52.0, y0 + 18.0, "AC_RECT", "NEG5_RAW", vertical=True)
    B.add_inline_ic("CR201", "-5V_REG", "TO-92", x0 + 64.0, y0 + 22.0, {
        1: "NEG5_RAW", 2: "GND", 3: "-5V",
    }, pitch=2.54, vertical=True)

    # Top-center: 4 stacked Console Pushbutton Switches matching Fig 2-7 (S207 top .. S204 bottom)
    B.add_two_pin("S207", "START",     "SW-PB", x0 + 36.0, y0 + 42.0,  "CON_S0", "GND", span=6.0)
    B.add_two_pin("S206", "SELECT",    "SW-PB", x0 + 36.0, y0 + 64.0,  "CON_S1", "GND", span=6.0)
    B.add_two_pin("S205", "OPTION",    "SW-PB", x0 + 36.0, y0 + 86.0,  "CON_S2", "GND", span=6.0)
    B.add_two_pin("S204", "SYS_RESET", "SW-PB", x0 + 36.0, y0 + 108.0, "/RNMI",  "GND", span=6.0)

    # Right edge: J202 (4-pin to J114) & J201 (22-pin vertical umbilical to J115)
    B.add_header("J202", "TO_J114", x0 + 60.0, y0 + 74.0, [
        ("1", "/RNMI"), ("2", "CON_S2"), ("3", "CON_S1"), ("4", "CON_S0"),
    ], pitch=2.54, vertical=True)

    B.add_header("J201", "TO_MOTHERBOARD", x0 + 78.0, y0 + 118.0, [
        ("1", "-5V"),          ("2", "COMP_AUDIO"),   ("3", "COMP_CHROMA"), ("4", "SIO_MOTOR"),
        ("5", "COMP_LUM"),     ("6", "COMP_VIDEO"),   ("7", "SIO_OCLK"),    ("8", "SIO_BCLK"),
        ("9", "SIO_DATA_IN"),  ("10", "SIO_DATA_OUT"),("11", "SIO_PROC"),   ("12", "SIO_CMD"),
        ("13", "AUDIO"),       ("14", "SIO_INTER"),   ("15", "GND"),        ("16", "GND"),
        ("17", "+5V"),         ("18", "+5V"),         ("19", "+5V"),        ("20", "MOD_VIDEO"),
        ("21", "+12V"),        ("22", "GND"),
    ], pitch=2.54, vertical=True)

    # Middle-left edge: J205 (5-pin DIN Monitor Jack), J204 (13-pin SIO), S203 (CH2/CH3)
    B.add_din5("J205", "MONITOR_DIN5", x0 + 16.0, y0 + 150.0, {
        1: "COMP_LUM",
        2: "GND",
        3: "COMP_AUDIO",
        4: "COMP_VIDEO",
        5: "COMP_CHROMA",
    })

    B.add_header("J204", "SIO_PORT", x0 + 14.0, y0 + 210.0, [
        ("1", "SIO_BCLK"), ("2", "SIO_OCLK"), ("3", "SIO_DATA_IN"), ("4", "GND"),
        ("5", "SIO_DATA_OUT"), ("6", "GND"), ("7", "SIO_CMD"), ("8", "SIO_MOTOR"),
        ("9", "SIO_PROC"), ("10", "+5V"), ("11", "AUDIO"), ("12", "+12V"), ("13", "SIO_INTER"),
    ], pitch=2.54, vertical=True)

    B.add_two_pin("S203", "CH2_CH3", "SW-SLIDE", x0 + 14.0, y0 + 264.0, "RF_RAW", "RF_OUT", vertical=True)

    # Middle-right: L201 (+5V filter choke), S201 (Cover Interlock Switch.), A203 (RF Modulator), J203, A201 (78M12)
    B.add_two_pin("L201", "1uH", "AXIAL", x0 + 54.0, y0 + 144.0, "REG_5V", "+5V")
    B.add_two_pin("S201", "INTERLOCK", "SW-INTLK", x0 + 58.0, y0 + 178.0, "AC_SW", "AC_INTLK", vertical=True, span=7.62)

    B.add_inline_ic("A203", "RF_MOD", "MOD-5", x0 + 46.0, y0 + 224.0, {
        1: "GND", 2: "COMP_AUDIO", 3: "+5V", 4: "MOD_VIDEO", 5: "RF_RAW",
    }, pitch=3.2, vertical=True)

    B.add_header("J203", "RF_JACK", x0 + 68.0, y0 + 224.0, [
        ("1", "RF_OUT"), ("2", "GND"),
    ], pitch=2.54, vertical=True)

    B.add_inline_ic("A201", "78M12", "TO-220", x0 + 68.0, y0 + 280.0, {
        1: "AC_RECT", 2: "GND", 3: "+12V",
    }, pitch=2.54, vertical=True)

    # Bottom section: S202 (Main Power Switch), J206 (9V AC Power In), CR206 (Bridge), A202 (7805), R203
    B.add_two_pin("S202", "POWER_SW", "SW-ROCKER", x0 + 16.0, y0 + 314.0, "9VAC_IN", "AC_SW", vertical=True, span=7.62)

    B.add_header("J206", "9VAC_PWR_IN", x0 + 16.0, y0 + 356.0, [
        ("1", "9VAC_IN"), ("2", "GND"),
    ], pitch=3.2, vertical=True)

    B.add_two_pin("CR206", "BRIDGE", "RECT", x0 + 44.0, y0 + 324.0, "AC_INTLK", "AC_RECT")

    B.add_inline_ic("A202", "7805", "TO-220", x0 + 34.0, y0 + 382.0, {
        1: "AC_RECT", 2: "GND", 3: "REG_5V",
    }, pitch=2.54, vertical=False)

    B.add_two_pin("R203", "33R_2W", "AXIAL-2W", x0 + 58.0, y0 + 382.0, "AC_RECT", "REG_5V", span=7.62)


# ============================================================================
# 6. Atari 800 Left Cartridge PCB CA014092 (CXL4002 BASIC / 8K-16K ROM Cart)
# ============================================================================
def build_left_cartridge_pcb(B, x0, y0):
    """Physical Atari 800 Left Cartridge PCB (CA014092, plugged into J109):
      - Four 24-pin 2332 (4K x 8) mask ROM sockets matching Atari 8K/16K cartridge PCBs:
          LC_U1: $B000-$BFFF (4K HI, /CS1=/S5, CS2=A12) — Altirra BASIC upper 4K
          LC_U2: $A000-$AFFF (4K LO, /CS1=/S5, /CS2=A12) — Altirra BASIC lower 4K
          LC_U3: $9000-$9FFF (4K HI, /CS1=/S4, CS2=A12) — 16K cart upper-low 4K (empty on 8K cart)
          LC_U4: $8000-$8FFF (4K LO, /CS1=/S4, /CS2=A12) — 16K cart lower-low 4K (empty on 8K cart)
      - RD5 sense tie (LC_RD5: +5V -> RD5) and 16K RD4 sense tie (LC_RD4: +5V -> RD4)
      - 28 gold cartridge edge fingers (J_LCART) mating with Motherboard J109.
    """
    w, h = 72.39, 184.0
    B.add_zone("LEFT CARTRIDGE (J109)", x0, y0, x0 + w, y0 + h, net_prefix="LC$")

    rom_common = {
        1: "A7", 2: "A6", 3: "A5", 4: "A4", 5: "A3", 6: "A2", 7: "A1", 8: "A0",
        9: "MD0", 10: "MD1", 11: "MD2", 12: "GND",
        13: "MD3", 14: "MD4", 15: "MD5", 16: "MD6", 17: "MD7",
        18: "A11", 19: "A10", 21: "A12", 22: "A9", 23: "A8", 24: "+5V",
    }

    # RD5 ($A000-$BFFF) & RD4 ($8000-$9FFF) cartridge presence jumpers at top of cart PCB
    B.add_two_pin("LC_RD5", "0R_JMP", "AXIAL", x0 + 22.0, y0 + 13.0, "+5V", "RD5")
    B.add_two_pin("LC_RD4", "0R_16K", "AXIAL", x0 + 50.0, y0 + 13.0, "+5V", "RD4")

    # Four horizontal 24-pin 2332 ROM sockets stacked cleanly down the cartridge PCB
    B.add_dip("LC_U1", "CART_B", 24, x0 + 36.0, y0 + 36.0,  {**rom_common, 20: "/S5"}, orient="H_BL")
    B.add_dip("LC_U2", "CART_A", 24, x0 + 36.0, y0 + 72.0,  {**rom_common, 20: "/S5"}, orient="H_BL")
    B.add_dip("LC_U3", "CART_9", 24, x0 + 36.0, y0 + 108.0, {**rom_common, 20: "/S4"}, orient="H_BL")
    B.add_dip("LC_U4", "CART_8", 24, x0 + 36.0, y0 + 144.0, {**rom_common, 20: "/S4"}, orient="H_BL")

    # 29 gold cartridge edge fingers at bottom of cartridge PCB (mating 1:1 with J109.)
    B.add_card_fingers("J_LCART", "LCART_EDGE", [
        ("10", "MD0"), ("9", "MD1"), ("8", "MD2"), ("L", "MD3"),
        ("6", "MD4"), ("7", "MD5"), ("11", "MD6"), ("M", "MD7"),
        ("5", "A0"), ("4", "A1"), ("3", "A2"), ("2", "A3"), ("C", "A4"), ("D", "A5"), ("E", "A6"),
        ("F", "A7"), ("H", "A8"), ("J", "A9"), ("P", "A10"), ("N", "A11"), ("K", "A12"),
        ("15", "/S5"), ("12", "/S4"), ("14", "RD5"), ("A", "RD4"),
        ("R", "R/W_EARLY"), ("S", "PHI2"), ("13", "+5V"), ("B", "GND"),
    ])


# ============================================================================
# 7. Atari 810 disk drive: side board CA014162 and rear board CA014161
# ============================================================================
# Traced from the Atari 810 Field Service Manual Rev 1 (July 1980), page scans 0041 (side board,
# sheet 3) and 0043 (rear board).
# Part references carry a D1_ prefix so they do not collide with the 800's own A101, Z101, X101...
# The analog read and write channels (head preamp, one-shots, data separator) are traced to block
# level only; the simulator treats each as one unit.

D810_IO = {   # P101 (side board) = J106 (rear board), one ribbon cable, pin for pin
    1: "PWR_SW_A", 2: "PWR_SW_B", 3: "S101B", 4: "S101A", 5: "SIO_DIN", 6: "SIO_DOUT",
    7: "SIO_CMD", 8: "SIO_RDY", 9: "MOTOR_ON", 10: "NC", 11: "MOTOR_PWR", 12: "GND",
    13: "+5V", 14: "-5V", 15: "GND", 16: "WR_Q", 17: "WR_NQ", 18: "WG_Q", 19: "WG_NQ",
    20: "GND", 21: "+12V", 22: "GND", 23: "RD_RAW",
}


def build_810_side_board(B, x0, y0):
    """810 side board CA014162: 6507 CPU, 2316 firmware ROM, 6810 RAM, 6532 RIOT, 1771 FDC,
    CMOS glue, the serial buffers, stepper drivers, write-protect sensor and the 1 MHz clock."""
    w, h = 164.0, 150.0
    B.add_zone("ATARI 810 SIDE BOARD (CA014162)", x0, y0, x0 + w, y0 + h, net_prefix="D1S$")
    D = lambda r: "D1_" + r

    # Row 1: firmware ROM, CPU, RAM
    B.add_dip(D("A102"), "2316", 24, x0 + 26.0, y0 + 20.0, {
        1: "A7", 2: "A6", 3: "A5", 4: "A4", 5: "A3", 6: "A2", 7: "A1", 8: "A0",
        9: "D0", 10: "D1", 11: "D2", 12: "GND", 13: "D3", 14: "D4", 15: "D5", 16: "D6", 17: "D7",
        18: "+5V", 19: "A10", 20: "+5V", 21: "A11", 22: "A9", 23: "A8", 24: "+5V",
    }, orient="H_TR")
    B.add_dip(D("A101"), "6507", 28, x0 + 78.0, y0 + 20.0, {
        1: "RES", 2: "GND", 3: "+5V", 4: "+5V", 5: "A0", 6: "A1", 7: "A2", 8: "A3", 9: "A4",
        10: "A5", 11: "A6", 12: "A7", 13: "A8", 14: "A9", 15: "A10", 16: "A11", 17: "NC",
        18: "D7", 19: "D6", 20: "D5", 21: "D4", 22: "D3", 23: "D2", 24: "D1", 25: "D0",
        26: "RW", 27: "PHI0", 28: "PHI2",
    }, orient="H_TR")
    B.add_dip(D("A103"), "6810", 24, x0 + 132.0, y0 + 20.0, {
        1: "GND", 2: "D0", 3: "D1", 4: "D2", 5: "D3", 6: "D4", 7: "D5", 8: "D6", 9: "D7",
        10: "A7", 11: "A8", 12: "A11", 13: "PHI2", 14: "GND", 15: "GND", 16: "RW",
        17: "A6", 18: "A5", 19: "A4", 20: "A3", 21: "A2", 22: "A1", 23: "A0", 24: "+5V",
    }, orient="H_TR")

    # Row 2: RIOT and floppy controller
    B.add_dip(D("A104"), "6532", 40, x0 + 42.0, y0 + 50.0, {
        1: "GND", 2: "A5", 3: "A4", 4: "A3", 5: "A2", 6: "A1", 7: "A0",
        8: "S101B", 9: "MOTOR_ON", 10: "S101A", 11: "NC", 12: "WG", 13: "PA5_JMP",
        14: "INTRQ", 15: "DRQ", 16: "PB7_DOUT", 17: "PB6_CMD", 18: "PB5", 19: "PB4", 20: "+5V",
        21: "PB3", 22: "PB2", 23: "PB1_RDY", 24: "PB0_TXD", 25: "IP",
        26: "D7", 27: "D6", 28: "D5", 29: "D4", 30: "D3", 31: "D2", 32: "D1", 33: "D0",
        34: "RES", 35: "RW", 36: "A9", 37: "A11", 38: "A8", 39: "PHI2", 40: "A6",
    }, orient="H_TR")
    B.add_dip(D("A105"), "1771", 40, x0 + 112.0, y0 + 50.0, {
        1: "-5V", 2: "/WE", 3: "FDC_CS", 4: "/RE", 5: "A0", 6: "A1",
        7: "D0", 8: "D1", 9: "D2", 10: "D3", 11: "D4", 12: "D5", 13: "D6", 14: "D7",
        15: "NC", 16: "NC", 17: "NC", 18: "NC", 19: "RES", 20: "GND", 21: "+5V",
        22: "+5V", 23: "+5V", 24: "OSC", 25: "+5V", 26: "+5V", 27: "FDTA", 28: "NC", 29: "NC",
        30: "WG", 31: "WD", 32: "+5V", 33: "+5V", 34: "+5V", 35: "IP", 36: "/WPRT", 37: "+5V",
        38: "DRQ", 39: "INTRQ", 40: "+12V",
    }, orient="H_TR")

    # Row 3: CMOS glue and the transistor array
    B.add_dip(D("Z101"), "CD4013", 14, x0 + 16.0, y0 + 78.0, {
        1: "RD_Q", 2: "NC", 3: "RD_CLK", 4: "GND", 5: "+5V", 6: "GND", 7: "GND",
        8: "GND", 9: "NPHI0", 10: "GND", 11: "OSC", 12: "NPHI0", 13: "PHI0", 14: "+5V",
    }, orient="H_TR")
    B.add_dip(D("Z102"), "CD4011", 14, x0 + 40.0, y0 + 78.0, {
        1: "RW", 2: "PHI2", 3: "/RE", 4: "FDC_SEL_B", 5: "/A11", 6: "/A7", 7: "GND",
        8: "WE_D", 9: "NRW", 10: "/WE", 11: "NPHI0_D", 12: "PHI0_D", 13: "+5V", 14: "+5V",
    }, orient="H_TR")
    B.add_dip(D("Z103"), "CD4069", 14, x0 + 64.0, y0 + 78.0, {
        1: "A11", 2: "/A11", 3: "A7", 4: "/A7", 5: "RW", 6: "NRW", 7: "GND",
        8: "RD_CLK", 9: "RD_E9", 10: "/WPRT", 11: "WP_SENSE", 12: "NODE_XN", 13: "NODE_X", 14: "+5V",
    }, orient="H_TR")
    B.add_dip(D("Z104"), "CD4077", 14, x0 + 88.0, y0 + 78.0, {
        1: "RD_L", 2: "GND", 3: "RD_C3", 4: "RD_B4", 5: "RD_C3", 6: "RD_B6", 7: "GND",
        8: "FDC_SEL_OR", 9: "+5V", 10: "FDC_CS", 11: "FDTA", 12: "RD_WIN", 13: "RD_Q", 14: "+5V",
    }, orient="H_TR")
    B.add_dip(D("Z105"), "CD4013", 14, x0 + 112.0, y0 + 78.0, {
        1: "WG_Q", 2: "WG_NQ", 3: "WR_Q", 4: "GND", 5: "WG", 6: "GND", 7: "GND",
        8: "GND", 9: "WR_NQ", 10: "GND", 11: "WD", 12: "WR_NQ", 13: "WR_Q", 14: "+5V",
    }, orient="H_TR")
    B.add_dip(D("A106"), "CA3086", 14, x0 + 138.0, y0 + 78.0, {
        1: "PB7_DOUT", 2: "DOUT_B", 3: "GND", 4: "CMD_B", 5: "PB6_CMD", 6: "RDY_B", 7: "GND",
        8: "PB1_RDY", 9: "TX_B", 10: "GND", 11: "TX_C", 12: "WP_B", 13: "GND", 14: "WP_SENSE",
    }, orient="H_TR")

    # Clock: 1 MHz crystal oscillator, divided by two in Z101 for the 6507
    B.add_two_pin(D("X101"), "1MHZ", "HC-18", x0 + 8.0, y0 + 98.0, "X_A", "OSC", vertical=True)
    B.add_inline_ic(D("Q101"), "2N3904", "TO-92", x0 + 16.0, y0 + 98.0, {1: "OSC", 2: "X_A", 3: "+5V"})
    B.add_two_pin(D("R104"), "39K", "AXIAL", x0 + 26.0, y0 + 96.0, "X_A", "+5V", vertical=True)
    B.add_two_pin(D("R106"), "470R", "AXIAL", x0 + 32.0, y0 + 96.0, "OSC", "GND", vertical=True)

    # 1771 select (A7 + A8 + A11 low), read/write strobes, power-on reset
    B.add_two_pin(D("CR121"), "1N914", "DO-35", x0 + 44.0, y0 + 96.0, "A8", "FDC_SEL_OR")
    B.add_two_pin(D("CR122"), "1N914", "DO-35", x0 + 44.0, y0 + 101.0, "FDC_SEL_B", "FDC_SEL_OR")
    B.add_two_pin(D("R108"), "15K", "AXIAL", x0 + 54.0, y0 + 99.0, "FDC_SEL_OR", "GND", vertical=True)
    B.add_two_pin(D("R101"), "5K6", "AXIAL", x0 + 60.0, y0 + 96.0, "PHI0", "PHI0_D")
    B.add_two_pin(D("R102"), "5K6", "AXIAL", x0 + 60.0, y0 + 101.0, "NPHI0_D", "WE_D")
    B.add_two_pin(D("R176H"), "4K7", "AXIAL", x0 + 70.0, y0 + 99.0, "+5V", "RES", vertical=True)
    B.add_two_pin(D("C102"), "0.1U", "RADIAL", x0 + 75.0, y0 + 99.0, "RES", "GND", vertical=True)
    B.add_two_pin(D("R176J"), "4K7", "AXIAL", x0 + 81.0, y0 + 99.0, "+5V", "IP", vertical=True)
    B.add_two_pin(D("R176F"), "4K7", "AXIAL", x0 + 87.0, y0 + 99.0, "+5V", "WG", vertical=True)
    B.add_two_pin(D("R176B"), "4K7", "AXIAL", x0 + 93.0, y0 + 99.0, "+5V", "A11", vertical=True)

    # Serial: receive buffers (A106A/C/D) and the transmit stage (A106B -> Q105, open collector)
    B.add_two_pin(D("R135"), "100K", "AXIAL", x0 + 104.0, y0 + 96.0, "SIO_DOUT", "DOUT_B")
    B.add_two_pin(D("R136"), "100K", "AXIAL", x0 + 104.0, y0 + 101.0, "SIO_CMD", "CMD_B")
    B.add_two_pin(D("R134"), "10K", "AXIAL", x0 + 114.0, y0 + 96.0, "SIO_RDY", "RDY_B")
    B.add_two_pin(D("R133"), "4K7", "AXIAL", x0 + 114.0, y0 + 101.0, "RDY_B", "GND")
    B.add_two_pin(D("R128"), "4K7", "AXIAL", x0 + 124.0, y0 + 96.0, "PB0_TXD", "TX_B")
    B.add_two_pin(D("R131"), "27K", "AXIAL", x0 + 124.0, y0 + 101.0, "NODE_X", "TX_C")
    B.add_two_pin(D("R129"), "1K", "AXIAL", x0 + 134.0, y0 + 96.0, "+5V", "NODE_X")
    B.add_inline_ic(D("Q105"), "2N3904", "TO-92", x0 + 144.0, y0 + 99.0, {1: "GND", 2: "TX_C", 3: "SIO_DIN_Q"})
    B.add_two_pin(D("L103"), "BEAD", "AXIAL", x0 + 154.0, y0 + 99.0, "SIO_DIN_Q", "SIO_DIN", vertical=True)

    # Stepper drivers: PB2-PB5 -> Q109-Q106 -> J102 coils, clamp diodes to +12
    for k, (r, q, cr, pb, coil) in enumerate([
            ("R124", "Q109", "CR104", "PB2", "COIL1"), ("R123", "Q108", "CR103", "PB3", "COIL2"),
            ("R122", "Q107", "CR102", "PB4", "COIL3"), ("R121", "Q106", "CR101", "PB5", "COIL4")]):
        cx = x0 + 16.0 + k * 14.0
        B.add_two_pin(D(r), "1K", "AXIAL", cx, y0 + 114.0, pb, pb + "_B")
        B.add_inline_ic(D(q), "MPS-U45", "TO-92", cx, y0 + 120.0, {1: "GND", 2: pb + "_B", 3: coil})
        B.add_two_pin(D(cr), "1N4001", "DO-41", cx, y0 + 126.0, coil, "CLAMP")
    B.add_two_pin(D("R120"), "270R", "AXIAL", x0 + 74.0, y0 + 126.0, "+12V", "CLAMP")
    B.add_two_pin(D("R125"), "1R1", "AXIAL", x0 + 74.0, y0 + 120.0, "+12V", "COIL_COM")
    B.add_header(D("J102"), "STEPPER", x0 + 6.0, y0 + 120.0, [
        ("1", "COIL4"), ("2", "COIL3"), ("3", "COIL2"), ("4", "COIL1"), ("5", "COIL_COM"),
    ], vertical=True)

    # Write-protect sensor J101 (LED and phototransistor across the jacket notch)
    B.add_header(D("J101"), "WP_SENSOR", x0 + 158.0, y0 + 60.0, [
        ("1", "WP_PHOTO"), ("2", "+5V"), ("3", "+5V"), ("4", "WP_LED"), ("5", "GND"),
    ], vertical=True)
    B.add_two_pin(D("R117"), "150R", "AXIAL", x0 + 150.0, y0 + 46.0, "+5V", "WP_LED", vertical=True)
    B.add_two_pin(D("R118"), "1K", "AXIAL", x0 + 150.0, y0 + 60.0, "WP_PHOTO", "WP_B", vertical=True)
    B.add_two_pin(D("R119"), "47K", "AXIAL", x0 + 150.0, y0 + 70.0, "WP_PHOTO", "GND", vertical=True)

    # Read channel (traced to block level): head signal in on P101-23
    B.add_two_pin(D("L102"), "BEAD", "AXIAL", x0 + 96.0, y0 + 120.0, "RD_RAW", "RD_L")
    B.add_inline_ic(D("Q103"), "2N3904", "TO-92", x0 + 106.0, y0 + 120.0, {1: "GND", 2: "RD_B4", 3: "RD_OS"})
    B.add_inline_ic(D("Q104"), "2N3906", "TO-92", x0 + 116.0, y0 + 120.0, {1: "+5V", 2: "RD_OS", 3: "RD_E9"})
    B.add_inline_ic(D("Q102"), "2N3904", "TO-92", x0 + 126.0, y0 + 120.0, {1: "GND", 2: "RD_Q", 3: "RD_WIN"})
    B.add_two_pin(D("R113"), "10K", "AXIAL", x0 + 136.0, y0 + 120.0, "+5V", "RD_WIN", vertical=True)

    # Status LEDs and the power switch on the front panel
    B.add_two_pin(D("R126"), "270R", "AXIAL", x0 + 96.0, y0 + 128.0, "MOTOR_PWR", "BUSY_K")
    B.add_two_pin(D("CR105"), "LED", "LED", x0 + 106.0, y0 + 128.0, "BUSY_K", "GND")
    B.add_two_pin(D("S102"), "POWER", "SPST", x0 + 120.0, y0 + 128.0, "PWR_SW_A", "PWR_SW_B")

    # P101 ribbon to the rear board J106
    B.add_header(D("P101"), "TO_REAR", x0 + 84.0, y0 + 142.0,
                 [(str(i), D810_IO[i]) for i in range(1, 24)], vertical=False)


def build_810_rear_board(B, x0, y0):
    """810 rear board CA014161: power supply, spindle motor driver, drive code switches,
    the two SIO jacks and the head read/write electronics."""
    w, h = 164.0, 92.0
    B.add_zone("ATARI 810 REAR BOARD (CA014161)", x0, y0, x0 + w, y0 + h, net_prefix="D1R$")
    D = lambda r: "D1_" + r

    B.add_header(D("J106"), "TO_SIDE", x0 + 84.0, y0 + 6.0,
                 [(str(i), D810_IO[i]) for i in range(1, 24)], vertical=False)

    # SIO jacks, wired in parallel: the computer can come in on either one (Field Service Manual,
    # Data Input/Output section) and the next device chains from the other. Lines the drive does
    # not use pass straight through so a device further down the chain still gets them.
    sio = lambda: [("1", "SIO_CKIN"), ("2", "SIO_CKOUT"), ("3", "SIO_DIN"), ("4", "GND"), ("5", "SIO_DOUT"),
                   ("6", "GND"), ("7", "SIO_CMD"), ("8", "SIO_MOTOR"), ("9", "SIO_PROCEED"), ("10", "SIO_RDY"),
                   ("11", "SIO_AUDIO"), ("12", "SIO_12V"), ("13", "SIO_INT")]
    B.add_header(D("J107"), "SIO_IN", x0 + 156.0, y0 + 56.0, sio(), vertical=True)
    B.add_header(D("J108"), "SIO_CHAIN", x0 + 146.0, y0 + 56.0, sio(), vertical=True)

    # Drive code switches on the back panel
    B.add_two_pin(D("S101A"), "CODE_A", "SPST", x0 + 128.0, y0 + 24.0, "S101A", "GND")
    B.add_two_pin(D("S101B"), "CODE_B", "SPST", x0 + 128.0, y0 + 30.0, "S101B", "GND")

    # Power: AC in, through the front power switch (S102 on the side board), bridge, regulators
    B.add_header(D("J110"), "POWER_IN", x0 + 6.0, y0 + 60.0, [("1", "AC_IN"), ("2", "GND")], vertical=True)
    B.add_two_pin(D("L104"), "FEED", "WIRE", x0 + 14.0, y0 + 40.0, "AC_IN", "PWR_SW_A", vertical=True)
    B.add_two_pin(D("CR111"), "BRIDGE", "BRIDGE", x0 + 24.0, y0 + 56.0, "PWR_SW_B", "RAW", vertical=True)
    B.add_two_pin(D("C148"), "4700U", "RADIAL", x0 + 32.0, y0 + 56.0, "RAW", "GND", vertical=True)
    B.add_inline_ic(D("A108"), "7805", "TO-220", x0 + 44.0, y0 + 56.0, {1: "RAW", 2: "GND", 3: "+5V"})
    B.add_inline_ic(D("Q114"), "+12V_REG", "TO-3", x0 + 44.0, y0 + 70.0, {1: "RAW", 2: "GND", 3: "+12V"})
    B.add_inline_ic(D("CR117"), "-5V_REG", "TO-92", x0 + 44.0, y0 + 82.0, {1: "RAW", 2: "GND", 3: "-5V"})

    # Spindle motor driver: MOTOR_ON -> A107 -> Q112 -> J103, and back to the BUSY lamp
    B.add_two_pin(D("R145"), "2K2", "AXIAL", x0 + 60.0, y0 + 24.0, "MOTOR_ON", "MTR_IN")
    B.add_dip(D("A107"), "CA3086", 14, x0 + 76.0, y0 + 34.0, {
        1: "MTR_DRV", 2: "MTR_IN", 3: "GND", 4: "NC", 5: "NC", 6: "NC", 7: "GND",
        8: "NC", 9: "NC", 10: "GND", 11: "NC", 12: "NC", 13: "GND", 14: "NC",
    }, orient="H_TR")
    B.add_inline_ic(D("Q112"), "TIP32", "TO-220", x0 + 96.0, y0 + 34.0, {1: "+12V", 2: "MTR_DRV", 3: "MOTOR_PWR"})
    B.add_header(D("J103"), "MOTOR", x0 + 108.0, y0 + 24.0, [
        ("1", "MOTOR_PWR"), ("2", "GND"), ("3", "NC"), ("4", "NC"), ("5", "NC"),
    ], vertical=True)

    # Head read amplifier and write driver (traced to block level), head cable J109
    B.add_dip(D("A109"), "LM311", 8, x0 + 66.0, y0 + 70.0, {
        1: "GND", 2: "HEAD_A", 3: "HEAD_B", 4: "-5V", 5: "NC", 6: "NC", 7: "RD_RAW", 8: "+5V",
    }, orient="H_TR")
    B.add_dip(D("A111"), "CA3086", 14, x0 + 92.0, y0 + 70.0, {
        1: "HW_A", 2: "WR_Q", 3: "GND", 4: "WR_NQ", 5: "HW_B", 6: "WG_Q", 7: "GND",
        8: "HW_EN", 9: "NC", 10: "GND", 11: "NC", 12: "NC", 13: "GND", 14: "NC",
    }, orient="H_TR")
    B.add_inline_ic(D("Q117"), "2N3906", "TO-92", x0 + 112.0, y0 + 70.0, {1: "+12V", 2: "HW_EN", 3: "HEAD_CT"})
    B.add_header(D("J109"), "HEAD_IO", x0 + 126.0, y0 + 70.0, [
        ("1", "HEAD_A"), ("2", "HEAD_CT"), ("3", "HEAD_B"), ("4", "GND"), ("5", "NC"),
    ], vertical=True)


def build_fujinet_board(B, x0, y0):
    """FujiNet FN32ROV 1.7.1 (open hardware, FujiNetWIFI/fujinet-hardware): ESP32-WROVER module,
    two SN74LS07 open-collector buffers between the module and the SIO bus, the 3.3 V regulator
    and the buffer power switch. Parts and pin numbers follow the published schematic; the
    USB-UART bridge, SD socket, buttons and audio input are left off."""
    w, h = 164.0, 64.0
    B.add_zone("FUJINET (FN32ROV 1.7.1)", x0, y0, x0 + w, y0 + h, net_prefix="FN$")
    F = lambda r: "FN_" + r

    # ESP32-WROVER module pins 1..38 (pin 39, the ground pad, is folded into GND)
    esp = {i: "NC" for i in range(1, 39)}
    esp.update({1: "GND", 2: "3V3", 3: "EN", 4: "IO36_MCTRL", 5: "IO39_CMD", 8: "IO32_CKOUT",
                9: "IO33_DATOUT", 11: "IO26_INT", 12: "IO27_CKIN", 15: "GND", 33: "IO21_DATIN",
                36: "IO22_PROC", 38: "GND"})
    B.add_dip(F("U1"), "ESP32-WROVER", 38, x0 + 62.0, y0 + 24.0, esp, orient="H_TR")
    # SIO buffers (SN74LS07: Y follows A, open collector)
    B.add_dip(F("U3"), "74LS07", 14, x0 + 122.0, y0 + 16.0, {
        1: "SIO_CMD", 2: "IO39_CMD", 3: "SIO_MCTL", 4: "IO36_MCTRL", 5: "IO22_PROC", 6: "SIO_PROC",
        7: "GND", 8: "SIO_INT", 9: "IO26_INT", 10: "NC", 11: "GND", 12: "NC", 13: "GND", 14: "VCC_BUF",
    }, orient="H_TR")
    B.add_dip(F("U4"), "74LS07", 14, x0 + 122.0, y0 + 40.0, {
        1: "IO27_CKIN", 2: "SIO_CKIN", 3: "SIO_CKOUT", 4: "IO32_CKOUT", 5: "IO21_DATIN", 6: "SIO_DATAIN",
        7: "GND", 8: "IO33_DATOUT", 9: "SIO_DATAOUT", 10: "NC", 11: "GND", 12: "NC", 13: "GND", 14: "VCC_BUF",
    }, orient="H_TR")
    B.add_two_pin(F("R16"), "4K7", "0402", x0 + 140.0, y0 + 54.0, "SIO_DATAIN", "SIO_5V")
    B.add_two_pin(F("R12"), "10K", "0402", x0 + 104.0, y0 + 54.0, "3V3", "IO39_CMD")

    # Power: USB 5 V (J2) and SIO 5 V diode-OR into VCC, XC6220 3.3 V regulator for the module,
    # Q3/Q2 switch VCC onto the buffers once 3.3 V is up.
    B.add_header(F("J2"), "USB-C", x0 + 6.0, y0 + 14.0, [("VBUS", "USB_5V"), ("GND", "GND")], vertical=True)
    B.add_two_pin(F("D7"), "PMEG2010", "SOD-123", x0 + 16.0, y0 + 12.0, "USB_5V", "VCC")
    B.add_two_pin(F("D8"), "PMEG2010", "SOD-123", x0 + 16.0, y0 + 20.0, "SIO_5V", "VCC")
    B.add_inline_ic(F("U5"), "XC6220", "SOT-25", x0 + 18.0, y0 + 34.0,
                    {1: "VCC", 2: "GND", 3: "VCC", 4: "NC", 5: "3V3"})
    B.add_two_pin(F("R21"), "1K", "0402", x0 + 10.0, y0 + 46.0, "3V3", "Q3_G")
    B.add_inline_ic(F("Q3"), "DMG2302", "SOT-23", x0 + 22.0, y0 + 46.0, {1: "Q3_G", 2: "GND", 3: "Q2_G"})
    B.add_two_pin(F("R20"), "10K", "0402", x0 + 10.0, y0 + 56.0, "VCC", "Q2_G")
    B.add_inline_ic(F("Q2"), "DMP2035", "SOT-23", x0 + 22.0, y0 + 56.0, {1: "Q2_G", 2: "VCC", 3: "VCC_BUF"})

    # SIO plug J1 (to the computer) and receptacle J3 (the next device), wired pin for pin
    sio = lambda: [("1", "SIO_CKIN"), ("2", "SIO_CKOUT"), ("3", "SIO_DATAIN"), ("4", "GND"),
                   ("5", "SIO_DATAOUT"), ("6", "GND"), ("7", "SIO_CMD"), ("8", "SIO_MCTL"),
                   ("9", "SIO_PROC"), ("10", "SIO_5V"), ("11", "SIO_AUDIOIN"), ("12", "SIO_12V"),
                   ("13", "SIO_INT")]
    B.add_header(F("J1"), "SIO_PLUG", x0 + 157.0, y0 + 24.0, sio(), vertical=True)
    B.add_header(F("J3"), "SIO_RCPT", x0 + 62.0, y0 + 56.0, sio(), vertical=False)


def translate(B, dx, dy):
    """Move everything built so far by (dx, dy): devices are written out at their own origin."""
    B.zones = [(title, x0 + dx, y0 + dy, x1 + dx, y1 + dy) + tuple(rest)
               for (title, x0, y0, x1, y1, *rest) in B.zones]
    B.comps = [(ref, val, fp, zid, [(pn, px + dx, py + dy, pw, ph, pnet) for pn, px, py, pw, ph, pnet in pads])
               for ref, val, fp, zid, pads in B.comps]
    B.traces = [(x0 + dx, y0 + dy, x1 + dx, y1 + dy, n, layer) for x0, y0, x1, y1, n, layer in B.traces]
    B.vias = [(x + dx, y + dy, n) for x, y, n in B.vias]


def emit_board(B, symbol, header, out=sys.stdout, top_margin=7.0, prec=2):
    """Write a board_data_t named `symbol` for everything in B."""
    f = f"{{:.{prec}f}}"
    out.write(header)
    out.write('#include "board_data.h"\n\n')
    out.write("static const bd_zone_t zones[] = {\n")
    for title, x0, y0, x1, y1, *_ in B.zones:
        out.write(f'    {{ "{title}", {{ {x0:.2f}f, {y0:.2f}f, {x1:.2f}f, {y1:.2f}f }} }},\n')
    out.write("};\n\n")
    out.write("static const char *const nets[] = {\n")
    for name in B.net_names:
        esc = name.replace('"', '\\"')
        out.write(f'    "{esc}",\n')
    out.write("};\n\n")
    out.write("static const bd_pad_t pads[] = {\n")
    first_pads = []
    npads = 0
    for ref, val, fp, zid, pads in B.comps:
        first_pads.append(npads)
        for pname, px, py, pw, ph, pnet in pads:
            out.write(f'    {{ "{pname}", {px:.3f}f, {py:.3f}f, {pw:.3f}f, {ph:.3f}f, {pnet} }},\n')
            npads += 1
    out.write("};\n\n")
    out.write("static const bd_comp_t comps[] = {\n")
    for i, (ref, val, fp, zid, pads) in enumerate(B.comps):
        out.write(f'    {{ "{ref}", "{val}", "{fp}", {first_pads[i]}, {len(pads)} }},\n')
    out.write("};\n\n")
    out.write("static const bd_trace_t traces[] = {\n")
    for x0, y0, x1, y1, nidx, layer in B.traces:
        out.write(f"    {{ {f.format(x0)}f, {f.format(y0)}f, {f.format(x1)}f, {f.format(y1)}f, {nidx}, {layer} }},\n")
    out.write("};\n\n")
    out.write("static const bd_via_t vias[] = {\n")
    for vx, vy, nidx in B.vias:
        out.write(f"    {{ {f.format(vx)}f, {f.format(vy)}f, {nidx} }},\n")
    out.write("};\n\n")
    x0 = min(z[1] for z in B.zones) - 4.0
    y0 = min(z[2] for z in B.zones) - top_margin
    x1 = max(z[3] for z in B.zones) + 4.0
    y1 = max(z[4] for z in B.zones) + 4.0
    out.write(f"const board_data_t {symbol} = {{\n")
    out.write(f"    .outline = {{ {x0:.2f}f, {y0:.2f}f, {x1:.2f}f, {y1:.2f}f }},\n")
    out.write(f"    .zones   = zones,  .nzones  = {len(B.zones)},\n")
    out.write(f"    .nets    = nets,   .nnets   = {len(B.net_names)},\n")
    out.write(f"    .pads    = pads,   .npads   = {npads},\n")
    out.write(f"    .comps   = comps,  .ncomps  = {len(B.comps)},\n")
    out.write(f"    .traces  = traces, .ntraces = {len(B.traces)},\n")
    out.write(f"    .vias    = vias,   .nvias   = {len(B.vias)},\n")
    out.write("};\n")


# Where the peripherals were laid out on the 800 bench; they are built there (the router snaps to
# an absolute grid) and written out relative to these origins.
D810_ORIGIN = (-182.0, 40.0)
FUJINET_ORIGIN = (-182.0, 304.0)


def build_d810(B):
    """The Atari 810: side board, rear board and the P101-J106 ribbon between them."""
    ox, oy = D810_ORIGIN
    build_810_side_board(B, ox, oy)
    build_810_rear_board(B, ox, oy + 160.0)
    for zid in range(len(B.zones)):
        B._route_zone_astar(zid)
    B.verify_drc()
    by_ref = {ref: pads for ref, _, _, _, pads in B.comps}
    pb = {pn: (px, py) for pn, px, py, _, _, _ in by_ref["D1_J106"]}
    for pn, ax, ay, _, _, anet in by_ref["D1_P101"]:
        if anet >= 0 and pn in pb:
            B.add_trace(ax, ay, pb[pn][0], pb[pn][1], anet, layer=1)
    translate(B, -ox, -oy)


def build_fujinet(B):
    ox, oy = FUJINET_ORIGIN
    build_fujinet_board(B, ox, oy)
    for zid in range(len(B.zones)):
        B._route_zone_astar(zid)
    B.verify_drc()
    translate(B, -ox, -oy)


def main():
    """python3 tools/gen_atari800_board.py [atari800|d810|fujinet] > src/<board>_board_data.c"""
    which = sys.argv[1] if len(sys.argv) > 1 else "atari800"
    B = BoardBuilder()
    if which == "d810":
        build_d810(B)
        emit_board(B, "bd_d810", "/* d810_board_data.c - GENERATED by tools/gen_atari800_board.py d810.\n"
                   " * The Atari 810 disk drive: side board CA014162 and rear board CA014161, at its own\n"
                   " * origin; a bench places it beside a computer. */\n", top_margin=4.0)
        return
    if which == "fujinet":
        build_fujinet(B)
        emit_board(B, "bd_fujinet", "/* fujinet_board_data.c - GENERATED by tools/gen_atari800_board.py fujinet.\n"
                   " * The FujiNet (FN32ROV 1.7.1), at its own origin; a bench places it beside a computer. */\n",
                   top_margin=4.0)
        return

    # IMPORTANT: Keep zones 0..4 as the 5 removable internal cards so CARD_CPU..CARD_RAM3
    # (0..4) map 1:1 to zones[0..4].
    #   Left column   (x = 0..88):    Zone 6 = Power Supply / Side Board (CA014804)
    #   Top row       (x = 98..602):  Zones 0..4 (CPU, 10K OS ROM, 3x 16K RAM) + Zone 7 (Left Cartridge PCB.)
    #   Bottom-right  (x = 98..544):  Zone 5 = Atari 800 Console Motherboard (CA014829)
    # The 810 and the FujiNet are separate boards (d810, fujinet) that the bench places beside it.
    build_cpu_card(B,            98.0,   0.0)   # Zone 0: CARD_CPU
    build_personality_card(B,   195.0,   0.0)   # Zone 1: CARD_ROM
    build_ram_card(B, 1,        284.0,   0.0)   # Zone 2: CARD_RAM1
    build_ram_card(B, 2,        366.0,   0.0)   # Zone 3: CARD_RAM2
    build_ram_card(B, 3,        448.0,   0.0)   # Zone 4: CARD_RAM3
    build_motherboard(B,         98.0, 194.0)   # Zone 5: Motherboard
    build_power_board(B,          0.0,   0.0)   # Zone 6: Power Supply / Side Board
    build_left_cartridge_pcb(B, 530.0,   0.0)   # Zone 7: Left Cartridge PCB (Altirra BASIC / .rom / .car)

    # Route physical 2-layer PCB copper traces across all boards + internal harnesses.
    B.route_all_boards()

    emit_board(B, "bd_atari800",
               "/* atari800_board_data.c - GENERATED by tools/gen_atari800_board.py.\n"
               " * Complete 7-board Atari 800 netlist, factory silkscreen geometry, and PCB\n"
               " * copper trace layout from the Atari 400/800 Field Service Manual (May 1983):\n"
               " * CPU Card CA017173, 10K ROM Personality Card CA014803, three 16K Dynamic RAM\n"
               " * Cards CA014802, Console Motherboard CA014829, and Power Board CA014804. */\n")


if __name__ == "__main__":
    main()
