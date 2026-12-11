#!/usr/bin/env python3
"""Each footprint of a board's assembled parts against JLCPCB's footprint for the part number.

JLCPCB places a part by its own footprint (EasyEDA's library), whose origin and zero turn are not
always KiCad's. check() fetches that footprint by supplier number with easyeda2kicad (into a cache
folder) and finds the turn and offset that lay the KiCad pads on JLCPCB's pads; it prints the lines
of a board generator's JLC_CORRECTION table, with the worst pad's distance, and says which parts it
could not check. placement() applies a line to a row of KiCad's placement file.

The method is the one tools/make_fujimesh.py uses. Board generators call it as

    make_<board>.py rotcheck <cache folder>
"""
import math, os, subprocess, time


def check(parts, cache, pad_map=None):
    """parts: [(supplier number, library folder or a footprint taken from the board, footprint name)],
    one per number. pad_map: supplier number -> {KiCad pad: (JLCPCB pads it may lie on)}, for pads
    the two libraries number apart."""
    import pcbnew
    pad_map = pad_map or {}
    os.makedirs(cache, exist_ok=True)
    unchecked = []
    for c, libdir, name in sorted(parts, key=lambda p: p[2]):
        if isinstance(libdir, str): kfp = pcbnew.FootprintLoad(libdir, name)
        else:                                         # a placed footprint: back to the origin, unturned
            kfp = libdir
            kfp.SetOrientationDegrees(0)
            kfp.SetPosition(pcbnew.VECTOR2I(0, 0))
        out = os.path.join(cache, c)
        for attempt in range(4):                     # EasyEDA's API turns away quick runs of requests for a while
            if os.path.isdir(out + ".pretty"): break
            subprocess.run(["easyeda2kicad", "--footprint", "--lcsc_id=%s" % c, "--output", out, "--overwrite"],
                           capture_output=True)
            if not os.path.isdir(out + ".pretty"): time.sleep(20)
        mods = [f for f in os.listdir(out + ".pretty") if f.endswith(".kicad_mod")] if os.path.isdir(out + ".pretty") else []
        if not mods:
            print("    # %s (%s): JLCPCB footprint not fetched, not checked" % (c, name)); unchecked.append(c); continue
        efp = pcbnew.FootprintLoad(out + ".pretty", mods[0][:-len(".kicad_mod")])
        epads = [(p.GetNumber(), pcbnew.ToMM(p.GetPosition().x), pcbnew.ToMM(p.GetPosition().y)) for p in efp.Pads()]
        pm = pad_map.get(c, {})
        missing = sorted({p.GetNumber() for p in kfp.Pads() if p.GetNumber()
                          and not any(en in pm.get(p.GetNumber(), (p.GetNumber(),)) for en, ex, ey in epads)})
        best = None
        for r in (0, 90, 180, 270):
            kfp.SetOrientationDegrees(r)
            groups = {}                               # pad number -> (KiCad pad centers, JLCPCB pad centers)
            for p in kfp.Pads():
                n = p.GetNumber()
                if not n: continue
                same = [(ex, ey) for en, ex, ey in epads if en in pm.get(n, (n,))]
                if same: groups.setdefault(n, ([], same))[0].append((pcbnew.ToMM(p.GetPosition().x), pcbnew.ToMM(p.GetPosition().y)))
            if not groups: continue
            # the offset: where at least three pads have a number of their own, those pads on
            # JLCPCB's on average; otherwise the middle of all the pads on the middle of JLCPCB's.
            # A pad split into pieces (a module's ground pad) or doubled (a tab numbered as a pin) is
            # drawn differently by each library and is left out of the average.
            own = [(ks[0], js[0]) for ks, js in groups.values() if len(ks) == 1 and len(js) == 1]
            if len(own) >= 3:
                t = (sum(j[0] - k[0] for k, j in own) / len(own), sum(j[1] - k[1] for k, j in own) / len(own))
            else:
                box = lambda pts: ((min(q[0] for q in pts) + max(q[0] for q in pts)) / 2,
                                   (min(q[1] for q in pts) + max(q[1] for q in pts)) / 2)
                kb = box([q for ks, js in groups.values() for q in ks])
                jb = box([q for ks, js in groups.values() for q in js])
                t = (jb[0] - kb[0], jb[1] - kb[1])
            dist = lambda x, y, js: min(math.hypot(x + t[0] - sx, y + t[1] - sy) for sx, sy in js)
            e = max(dist(x, y, js) for ks, js in groups.values() if len(ks) == 1 for x, y in ks) if any(
                len(ks) == 1 for ks, js in groups.values()) else 0.0
            eg = max([dist(x, y, js) for ks, js in groups.values() if len(ks) > 1 for x, y in ks] or [0.0])
            n1 = sum(len(ks) for ks, js in groups.values() if len(ks) == 1)
            ng = sum(len(ks) for ks, js in groups.values() if len(ks) > 1)
            if not best or max(e, eg) < max(best[0], best[4]) - 1e-9: best = (e, r, t, n1, eg, ng)
        if best is None:
            print("    # %s (%s): no pad numbers in common with JLCPCB's footprint, not checked" % (c, name))
            unchecked.append(c); continue
        e, r, t, n, eg, ng = best
        a = math.radians(r)                           # where JLCPCB's origin is in the KiCad footprint's own frame
        dx = -(t[0] * math.cos(a) - t[1] * math.sin(a))
        dy = -(t[0] * math.sin(a) + t[1] * math.cos(a))
        note = "; %d shared-number pads within %.3f mm" % (ng, eg) if ng else ""
        if missing: note += "; not in JLCPCB's footprint: %s" % " ".join(missing)
        print('    "%s": (%d, %.3f, %.3f),   # %s: %d pads within %.3f mm%s' % (c, (-r) % 360, dx, dy, name, n, e, note))
    return unchecked


def board_parts(pcb, lcsc_of_ref):
    """[(supplier number, footprint, footprint name)] for check(), the footprints taken from a board
    file: lcsc_of_ref maps each assembled part's reference to its supplier number."""
    import pcbnew
    board = pcbnew.LoadBoard(pcb)
    seen = {}
    for fp in board.GetFootprints():
        c = lcsc_of_ref.get(fp.GetReference())
        if c and c not in seen:
            if fp.IsFlipped(): raise SystemExit("%s: on the back; the check is for the front" % fp.GetReference())
            seen[c] = (c, fp, fp.GetFPID().GetLibItemName().wx_str())
    return list(seen.values()), board              # the board is returned too: its footprints live in it


def placement(x, y, rot, correction):
    """A front-side row of KiCad's placement file (mm, y up, degrees) moved and turned onto JLCPCB's
    footprint by a JLC_CORRECTION line (turn, dx, dy in the footprint's own frame, y down)."""
    dr, dx, dy = correction
    a = math.radians(rot)
    return x + dx * math.cos(a) + dy * math.sin(a), y + dx * math.sin(a) - dy * math.cos(a), (rot + dr) % 360
