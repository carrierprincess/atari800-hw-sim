#!/usr/bin/env python3
"""Netlist extractor for legacy KiCad 4/5 'EESchema Schematic File Version 4' hierarchies.
Usage: python3 -I read_legacy_sch.py <dir> [out.json]     (stdlib only; input is read, never executed)
"""
import sys, os, re, json, shlex
from collections import defaultdict

BUS_RE = re.compile(r'^(.*?)\[(\d+)\.\.(\d+)\]$')
warnings = []
def warn(s):
    warnings.append(s)

class UF:
    def __init__(self): self.p = {}
    def find(self, a):
        p = self.p
        if a not in p:
            p[a] = a; return a
        r = a
        while p[r] != r: r = p[r]
        while p[a] != r: p[a], a = r, p[a]
        return r
    def union(self, a, b):
        ra, rb = self.find(a), self.find(b)
        if ra != rb: self.p[ra] = rb

def bus_members(name):
    m = BUS_RE.match(name)
    if not m: return None
    pre, a, b = m.group(1), int(m.group(2)), int(m.group(3))
    lo, hi = min(a, b), max(a, b)
    return [pre + str(i) for i in range(lo, hi + 1)]

# ---------------------------------------------------------------- library
def parse_lib(path):
    syms = {}      # DEF name -> dict(pins=[...], power=bool, units=int)
    alias = {}     # alias -> DEF name
    cur = None; indraw = False
    with open(path, encoding='utf-8', errors='replace') as f:
        for line in f:
            t = line.split()
            if not t: continue
            if t[0] == 'DEF':
                cur = {'name': t[1], 'pins': [], 'units': int(t[7]) if len(t) > 7 else 1,
                       'power': len(t) > 9 and t[9] == 'P'}
                syms[t[1]] = cur; indraw = False
            elif t[0] == 'ALIAS' and cur:
                for a in t[1:]: alias.setdefault((cur['name'], a), cur['name'])
                cur.setdefault('aliases', []).extend(t[1:])
            elif t[0] == 'DRAW': indraw = True
            elif t[0] == 'ENDDRAW': indraw = False
            elif t[0] == 'ENDDEF': cur = None
            elif t[0] == 'X' and cur and indraw and len(t) >= 12:
                cur['pins'].append({'name': t[1], 'num': t[2], 'x': int(t[3]), 'y': int(t[4]),
                                    'unit': int(t[9]), 'convert': int(t[10]), 'type': t[11],
                                    'shape': t[12] if len(t) > 12 else ''})
    return syms

def find_sym(syms, libname):
    key = libname.replace(':', '_')
    if key in syms: return syms[key]
    if ':' in libname:
        lib, nm = libname.split(':', 1)
        for s in syms.values():
            if nm in s.get('aliases', ()) and s['name'].startswith(lib + '_'): return s
        for s in syms.values():
            if nm in s.get('aliases', ()) or s['name'] == nm: return s
    return None

# ---------------------------------------------------------------- schematic
def parse_sch(path):
    d = {'comps': [], 'wires': [], 'buses': [], 'wentries': [], 'junctions': [], 'noconn': [],
         'labels': [], 'sheets': []}
    with open(path, encoding='utf-8', errors='replace') as f:
        lines = f.read().split('\n')
    if not lines or not lines[0].startswith('EESchema Schematic File Version'):
        warn('%s: unexpected header %r' % (os.path.basename(path), lines[0][:60] if lines else ''))
    i = 0; n = len(lines)
    while i < n:
        ln = lines[i]
        if ln.startswith('$Comp'):
            c = {'ar': [], 'fields': {}, 'matrix': None, 'unit': 1, 'convert': 1}
            i += 1
            while i < n and not lines[i].startswith('$EndComp'):
                l = lines[i]
                if l.startswith('L '):
                    t = l.split(); c['lib'] = t[1]; c['ref'] = t[2]
                elif l.startswith('U '):
                    t = l.split(); c['unit'] = int(t[1]); c['convert'] = int(t[2]); c['ts'] = t[3]
                elif l.startswith('P '):
                    t = l.split(); c['pos'] = (int(t[1]), int(t[2]))
                elif l.startswith('AR '):
                    m = dict(re.findall(r'(\w+)="([^"]*)"', l)); c['ar'].append(m)
                elif l.startswith('F '):
                    m = re.match(r'F\s+(\d+)\s+"((?:[^"\\]|\\.)*)"', l)
                    if m: c['fields'][int(m.group(1))] = m.group(2)
                elif l[:1] in ('\t', ' '):
                    t = l.split()
                    if len(t) == 4:
                        try: c['matrix'] = tuple(int(x) for x in t)
                        except ValueError: pass
                i += 1
            if c['matrix'] is None:
                warn('%s: component %s has no orientation matrix; assuming 1 0 0 -1' % (os.path.basename(path), c.get('ref')))
                c['matrix'] = (1, 0, 0, -1)
            d['comps'].append(c)
        elif ln.startswith('$Sheet'):
            s = {'pins': [], 'name': '', 'file': None, 'ts': ''}
            i += 1
            while i < n and not lines[i].startswith('$EndSheet'):
                l = lines[i]
                if l.startswith('U '): s['ts'] = l.split()[1]
                elif l.startswith('S '): s['rect'] = [int(x) for x in l.split()[1:5]]
                else:
                    m = re.match(r'F(\d+)\s+"((?:[^"\\]|\\.)*)"\s*(.*)', l)
                    if m:
                        k = int(m.group(1)); rest = m.group(3).split()
                        if k == 0: s['name'] = m.group(2)
                        elif k == 1: s['file'] = m.group(2)
                        else:
                            s['pins'].append({'name': m.group(2), 'pos': (int(rest[2]), int(rest[3]))})
                i += 1
            d['sheets'].append(s)
        elif ln.startswith('Wire ') or ln.startswith('Entry '):
            t = ln.split()
            c = [int(x) for x in lines[i + 1].split()]; i += 1
            seg = ((c[0], c[1]), (c[2], c[3]))
            if t[0] == 'Wire':
                if t[1] == 'Wire': d['wires'].append(seg)
                elif t[1] == 'Bus': d['buses'].append(seg)
                # 'Wire Notes Line' = graphics, ignored
            else:
                if t[1] == 'Wire': d['wentries'].append(seg)
                else: d['buses'].append(seg)          # Entry Bus Bus joins buses
        elif ln.startswith('Connection '):
            t = ln.split(); d['junctions'].append((int(t[2]), int(t[3])))
        elif ln.startswith('NoConn '):
            t = ln.split(); d['noconn'].append((int(t[2]), int(t[3])))
        elif ln.startswith('Text '):
            t = ln.split(); kind = t[1]
            txt = lines[i + 1].strip(); i += 1
            if kind in ('Label', 'GLabel', 'HLabel'):
                d['labels'].append({'kind': kind, 'pos': (int(t[2]), int(t[3])), 'text': txt})
        i += 1
    return d

def on_seg(p, seg):
    (x1, y1), (x2, y2) = seg; x, y = p
    if x < min(x1, x2) or x > max(x1, x2) or y < min(y1, y2) or y > max(y1, y2): return False
    return (x2 - x1) * (y - y1) == (y2 - y1) * (x - x1)

def main():
    if len(sys.argv) < 2:
        print(__doc__); sys.exit(2)
    d = sys.argv[1]
    here = os.path.dirname(os.path.abspath(__file__))
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(here, 'bp_netlist.json')
    libs = [f for f in sorted(os.listdir(d)) if f.endswith('-cache.lib')]
    syms = {}
    for l in libs: syms.update(parse_lib(os.path.join(d, l)))
    root = None
    for f in sorted(os.listdir(d)):
        if f.endswith('.pro') and os.path.exists(os.path.join(d, f[:-4] + '.sch')): root = f[:-4] + '.sch'
    if root is None:
        root = libs[0].replace('-cache.lib', '.sch')
    cache = {}
    def get(fn):
        if fn not in cache: cache[fn] = parse_sch(os.path.join(d, fn))
        return cache[fn]

    uf = UF()      # electrical
    geo = UF()     # purely geometric wire connectivity (per sheet instance)
    buf = UF()     # bus graph
    pins = []      # dict(ref,num,name,type,node,inst,pos,hidden)
    names = []     # (node, rank, depth, name, sheetlabel)
    parts = {}
    part_units = defaultdict(set)
    noconn_nodes = set()
    label_checks = []   # (inst, sheetname, kind, text, pos, attached)
    dangling = []
    stats = defaultdict(int)
    bus_assume = []
    unlabeled_bus = []; noflag = []; crossings = set(); bus_tees = set(); bus_info = []; byname_only = []
    deferred_bus = []   # closures run after the bus graph is complete

    def do_sheet(fn, path, sheetname, depth, stack):
        if fn in stack:
            warn('recursive sheet %s skipped' % fn); return
        try: s = get(fn)
        except OSError as e:
            warn('cannot read sheet file %s: %s' % (fn, e)); return
        inst = path or '/'
        P = lambda p: ('p', inst, p[0], p[1])
        B = lambda p: ('b', inst, p[0], p[1])
        wires = s['wires'] + s['wentries']
        for a, b in wires:
            uf.union(P(a), P(b)); geo.union(P(a), P(b))
        for a, b in s['buses']: buf.union(B(a), B(b))
        def attach(p, all_=False, need=True):
            """join point p to wire segments containing it; returns number of touching segments"""
            k = 0
            for seg in wires:
                if on_seg(p, seg):
                    uf.union(P(p), P(seg[0])); geo.union(P(p), P(seg[0])); k += 1
            return k
        def bus_attach(p):
            k = 0
            for seg in s['buses']:
                if on_seg(p, seg): buf.union(B(p), B(seg[0])); k += 1
            return k
        for j in s['junctions']:
            kw = attach(j); kb = bus_attach(j)
            if kw + kb == 0: warn('%s: junction at %s touches no wire' % (sheetname, j))
        # wire ends on the interior of another wire with no junction: not connected (old KiCad rule)
        jset = set(s['junctions'])
        endcount = defaultdict(int)
        for a, b in wires:
            endcount[a] += 1; endcount[b] += 1
        for seg in s['wires']:
            for e in seg:
                if e in jset: continue
                for o in s['wires']:
                    if o is not seg and e not in o and on_seg(e, o):
                        crossings.add('%s %s' % (sheetname, e))
        for seg in s['buses']:
            for e in seg:
                if e in jset: continue
                for o in s['buses']:
                    if o is not seg and e not in o and on_seg(e, o):
                        bus_tees.add('%s %s' % (sheetname, e))
        for p in s['noconn']: noconn_nodes.add(P(p))
        touch = defaultdict(int)   # things other than wire ends at a point
        # ---- components
        for c in s['comps']:
            ref = c['ref']; unit = c['unit']
            want = path + '/' + c.get('ts', '')
            hit = [a for a in c['ar'] if a.get('Path') == want]
            if hit:
                ref = hit[-1].get('Ref', ref)
                try: unit = int(hit[-1].get('Part', unit))
                except ValueError: pass
            elif c['ar']:
                warn('%s: %s has AR lines but none for path %s; using L-line ref %s' % (sheetname, c['ref'], want, ref))
            sym = find_sym(syms, c['lib'])
            value = c['fields'].get(1, ''); fp = c['fields'].get(2, '')
            ispwr = ref.startswith('#')
            if sym is None:
                warn('%s: no library symbol for %s (%s); its pins are missing' % (sheetname, ref, c['lib'])); plist = []
            else: plist = sym['pins']
            if not ispwr:
                if ref.endswith('?'): warn('%s: unannotated reference %s' % (sheetname, ref))
                if ref in parts:
                    o = parts[ref]
                    if o['lib'] != c['lib'] or unit in part_units[ref]:
                        warn('duplicate reference %s: %s unit %d in %s and %s in %s' % (ref, c['lib'], unit, sheetname, o['lib'], o['sheet']))
                    elif o['value'] != value:
                        warn('%s: units carry different values %r / %r' % (ref, o['value'], value))
                else:
                    parts[ref] = {'value': value, 'lib': c['lib'], 'sheet': sheetname, 'footprint': fp}
                part_units[ref].add(unit)
                if sym and sym['units'] > 1: parts[ref].setdefault('_nunits', sym['units'])
            a, b, cc, dd = c['matrix']; px, py = c['pos']
            for pin in plist:
                if pin['unit'] not in (0, unit) or pin['convert'] not in (0, c['convert']): continue
                pos = (px + a * pin['x'] + b * pin['y'], py + cc * pin['x'] + dd * pin['y'])
                node = P(pos); uf.find(node); geo.find(node)
                attach(pos); touch[pos] += 1
                hidden = pin['shape'].startswith('N')
                if ispwr:
                    stats['power_symbol_pins'] += 1
                    if pin['type'] == 'W':
                        uf.union(node, ('G', value)); names.append((('G', value), 0, 0, value, ''))
                        if pin['name'] != value:
                            warn('%s: power symbol %s value %r differs from its pin name %r (value used)' % (sheetname, ref, value, pin['name']))
                    continue
                if pin['type'] == 'W' and hidden:
                    uf.union(node, ('G', pin['name'])); names.append((('G', pin['name']), 0, 0, pin['name'], ''))
                    stats['hidden_power_pins'] += 1
                pins.append({'ref': ref, 'num': pin['num'], 'name': pin['name'], 'type': pin['type'],
                             'node': node, 'pos': pos, 'sheet': sheetname, 'hidden': hidden})
        # ---- labels
        buslabels = []   # (members, kind, pos)
        for L in s['labels']:
            p = L['pos']; txt = L['text']; kind = L['kind']
            mem = bus_members(txt)
            if mem is not None:
                k = bus_attach(p)
                if k == 0:
                    kw = attach(p)
                    warn('%s: bus-style %s %r at %s is not on a bus%s' % (sheetname, kind, txt, p, ' (it is on a wire; ignored)' if kw else ''))
                    label_checks.append((sheetname, kind, txt, p, False)); continue
                buslabels.append((mem, kind, p, txt))
                label_checks.append((sheetname, kind, txt, p, True)); continue
            k = attach(p)
            ok = k > 0 or touch.get(p, 0) > 0
            if not ok and bus_attach(p):
                warn('%s: scalar %s %r at %s sits on a bus; ignored' % (sheetname, kind, txt, p))
            label_checks.append((sheetname, kind, txt, p, ok))
            touch[p] += 1
            if kind == 'Label':
                uf.union(P(p), ('L', inst, txt)); names.append((('L', inst, txt), 2, depth, txt, sheetname))
            elif kind == 'HLabel':
                uf.union(P(p), ('H', inst, txt)); names.append((('H', inst, txt), 1, depth, txt, sheetname))
                if depth == 0: warn('root sheet has hierarchical label %r' % txt)
            else:
                uf.union(P(p), ('G', txt)); names.append((('G', txt), 0, 0, txt, ''))
        # ---- sub-sheets and sheet pins
        for sh in s['sheets']:
            cinst = path + '/' + sh['ts']
            for sp in sh['pins']:
                p = sp['pos']; mem = bus_members(sp['name'])
                if mem is not None:
                    k = bus_attach(p)
                    if k == 0:
                        warn('%s: bus sheet pin %r of sheet %r at %s is not on a bus' % (sheetname, sp['name'], sh['name'], p))
                    buslabels.append((mem, 'SheetPin', p, sp['name'], cinst))
                else:
                    k = attach(p); touch[p] += 1
                    if k == 0 and touch[p] == 1:
                        warn('%s: sheet pin %r of sheet %r at %s is not wired' % (sheetname, sp['name'], sh['name'], p))
                    uf.union(P(p), ('H', cinst, sp['name']))
                    names.append((('H', cinst, sp['name']), 1, depth, sp['name'], sheetname))
            if sh['file']:
                do_sheet(sh['file'], cinst, sh['name'] or sh['file'], depth + 1, stack + [fn])
                # check pin/hlabel name agreement
                try:
                    child = get(sh['file'])
                    hl = set(l['text'] for l in child['labels'] if l['kind'] == 'HLabel')
                    spn = set(x['name'] for x in sh['pins'])
                    for x in sorted(spn - hl): warn('sheet %r: sheet pin %r has no hierarchical label in %s' % (sh['name'], x, sh['file']))
                    for x in sorted(hl - spn): warn('sheet %r: hierarchical label %r in %s has no sheet pin' % (sh['name'], x, sh['file']))
                except OSError: pass
        # ---- dangling wire ends
        entry_pts = set()
        for a, b in s['wentries']: entry_pts.add(a); entry_pts.add(b)
        for seg in s['wires']:
            for e in seg:
                if endcount[e] > 1 or touch.get(e, 0) or e in jset or e in s['noconn']: continue
                if any(o is not seg and on_seg(e, o) for o in s['wires']): continue   # reported above
                if any(on_seg(e, o) for o in s['buses']):
                    dangling.append('%s: wire end %s touches a bus directly with no bus entry (no connection)' % (sheetname, e)); continue
                dangling.append('%s: wire end %s' % (sheetname, e))
        for a, b in s['wentries']:
            na = any(on_seg(a, o) for o in s['buses']); nb = any(on_seg(b, o) for o in s['buses'])
            if na == nb: warn('%s: bus entry %s-%s has %s end on a bus' % (sheetname, a, b, 'both' if na else 'neither'))
        # ---- bus members (deferred until this sheet's bus graph is final: it is, all unions done above)
        def finish(buslabels=buslabels, s=s, inst=inst, sheetname=sheetname, depth=depth, wires=wires):
            comp_members = defaultdict(dict)   # bus root -> member -> set(kinds)
            comp_prefix = defaultdict(set)
            for bl in buslabels:
                mem, kind, p, txt = bl[:4]
                r = buf.find(B(p))
                comp_prefix[r].add(BUS_RE.match(txt).group(1))
                for m in mem:
                    comp_members[r].setdefault(m, set()).add(kind)
                    bm = ('BM', r, m)
                    if kind == 'Label':
                        uf.union(bm, ('L', inst, m)); names.append((('L', inst, m), 2, depth, m, sheetname))
                    elif kind == 'HLabel':
                        uf.union(bm, ('H', inst, m)); names.append((('H', inst, m), 1, depth, m, sheetname))
                        uf.union(bm, ('L', inst, m))     # hier bus member joins same-named local labels of its sheet
                    elif kind == 'GLabel':
                        uf.union(bm, ('G', m)); names.append((('G', m), 0, 0, m, ''))
                    else:
                        uf.union(bm, ('H', bl[4], m)); names.append((('H', bl[4], m), 1, depth, m, sheetname))
            for r, pre in comp_prefix.items():
                if len(pre) > 1:
                    warn('%s: one bus carries differently named ranges %s; members joined by NAME only (old KiCad would join them by index)' % (sheetname, sorted(pre)))
            # bus roots with no label at all
            roots = set(buf.find(B(e)) for seg in s['buses'] for e in seg)
            for r in roots - set(comp_members):
                bus_info.append('%s: bus piece through %s has no bus label/sheet pin of its own' % (sheetname, r[2:]))
            for r, mem in comp_members.items():
                kinds = sorted(set(k for v in mem.values() for k in v))
                bus_info.append('%s: bus %s members %s..%s (%d) named by %s' % (sheetname, r[2:], sorted(mem)[0], sorted(mem)[-1], len(mem), kinds))
                if kinds == ['SheetPin'] and len([b for b in buslabels if buf.find(B(b[2])) == r]) == 1:
                    warn('%s: bus at %s is attached to one bus sheet pin only and nothing else names it' % (sheetname, r[2:]))
            sheet_members = set(m for bl in buslabels if bl[1] in ('Label', 'HLabel') for m in bl[0])
            # wire-to-bus entries
            loc = defaultdict(set)
            for L in s['labels']:
                if L['kind'] == 'Label' and bus_members(L['text']) is None:
                    loc[geo.find(P(L['pos']))].add(L['text'])
            for a, b in s['wentries']:
                for busend, wend in ((a, b), (b, a)):
                    if not any(on_seg(busend, o) for o in s['buses']): continue
                    for o in s['buses']:
                        if on_seg(busend, o): r = buf.find(B(o[0])); break
                    labs = loc.get(geo.find(P(wend)), set())
                    mem = comp_members.get(r, {})
                    hits = [l for l in labs if l in mem]
                    stats['wire_bus_entries'] += 1
                    if not hits and labs and all(l in sheet_members for l in labs):
                        byname_only.append('%s: %s' % (sheetname, ','.join(sorted(labs))))
                    elif not hits and labs and not mem:
                        unlabeled_bus.append('%s: %s' % (sheetname, ','.join(sorted(labs))))
                    elif not hits:
                        warn('%s: bus entry at %s: wire labels %s match no member of the bus (%s)' % (sheetname, wend, sorted(labs) or 'none', ','.join(sorted(mem))[:60]))
                    for l in hits:
                        if 'Label' not in mem[l] and 'HLabel' not in mem[l]:
                            uf.union(('BM', r, l), ('L', inst, l))
                            bus_assume.append('%s: %s' % (sheetname, l))
                        else: stats['entries_joined_by_kicad_rule'] += 1
        deferred_bus.append(finish)

    do_sheet(root, '', 'root', 0, [])
    for f in deferred_bus: f()

    # ---------------------------------------------------------------- nets
    bypin = {}
    for p in pins:
        k = p['ref'] + '.' + p['num']
        if k in bypin:
            uf.union(bypin[k]['node'], p['node'])   # same pin drawn in several placed units
            stats['pins_repeated_across_units'] += 1
            if bypin[k]['name'] != p['name']: warn('pin %s has two names %r/%r' % (k, bypin[k]['name'], p['name']))
        else: bypin[k] = p
    groups = defaultdict(list)
    for k, p in bypin.items(): groups[uf.find(p['node'])].append(k)
    nm = defaultdict(list)
    for node, rank, depth, name, sh in names: nm[uf.find(node)].append((rank, depth, name, sh))
    ncroots = set(uf.find(x) for x in noconn_nodes)
    def natkey(s): return [int(t) if t.isdigit() else t for t in re.split(r'(\d+)', s)]
    nets = []; unconnected = []; used = {}
    one_pin_labelled = []; nopin_labelled = []; multi = []
    for r in sorted(set(groups) | set(nm), key=repr):
        ps = sorted(groups.get(r, []), key=natkey)
        cand = sorted(set(nm.get(r, [])))
        name = cand[0][2] if cand else ''
        if not ps:
            nopin_labelled.append(name); continue
        if len(ps) == 1 and not cand:
            unconnected.append(ps[0])
            if r not in ncroots: stats['unconnected_without_noconn_flag'] += 1; noflag.append(ps[0])
            continue
        if r in ncroots and len(ps) > 1:
            warn('no-connect flag sits on a connected net (%s: %s)' % (name, ','.join(ps[:6])))
        if len(ps) == 1: one_pin_labelled.append('%s (%s)' % (name, ps[0]))
        top = cand[0][0] if cand else 9
        same = sorted(set(c[2] for c in cand if c[0] == top))
        if len(same) > 1 and top == 0:
            warn('net joins several global/power names %s' % same)
        alln = sorted(set(c[2] for c in cand))
        if len(alln) > 1: multi.append('%s: %s' % (name, alln))
        nets.append({'name': name, 'pins': ps, 'pin_names': {k: bypin[k]['name'] for k in ps}, '_c': cand})
    cnt = defaultdict(int)
    for n in nets:
        if n['name']: cnt[n['name']] += 1
    allfirst = set(cnt)
    for n in nets:
        name = n['name']; cand = n.pop('_c')
        if name and cnt[name] > 1:
            alt = [c[2] for c in cand if c[2] not in allfirst and c[2] not in used]
            if alt: new = alt[0]
            else:
                sh = sorted(c[3] for c in cand if c[2] == name)[-1] or 'x'
                new = '/%s/%s' % (sh, name); j = 2
                while new in used: new = '/%s/%s_%d' % (sh, name, j); j += 1
            warn('name %r is carried by %d separate nets (same label text in different sheets); this one is output as %r (pins %s)' % (name, cnt[name], new, ','.join(n['pins'][:5])))
            n['name'] = new
        if n['name']: used[n['name']] = 1
    nets.sort(key=lambda n: (n['name'] == '', natkey(n['name']), n['pins']))
    unconnected.sort(key=natkey)
    for ref, units in sorted(part_units.items()):
        nu = parts[ref].pop('_nunits', None)
        if nu and len(units) < nu:
            warn('%s (%s): only units %s of %d placed; pins of the missing units are not in the netlist' % (ref, parts[ref]['value'], sorted(units), nu))
    unatt = ['%s: %s %r at %s' % (a, b, c, e) for a, b, c, e, ok in label_checks if not ok]
    for x in unatt: warn('label attached to nothing: ' + x)
    for x in dangling: warn('dangling ' + x)
    if crossings:
        warn('%d wire vertices lie on the middle of another wire with no junction; treated as crossings, NOT connected: %s' % (len(crossings), '; '.join(sorted(crossings))))
    if bus_tees:
        warn('%d bus ends meet the middle of another bus with no junction; bus pieces not merged (harmless where members join by label name): %s' % (len(bus_tees), '; '.join(sorted(bus_tees))))
    if unlabeled_bus:
        warn('%d wire-to-bus entries land on a bus that has no bus label at all (drawn only as graphics); those wires join solely through their same-named local labels: %s' % (len(unlabeled_bus), '; '.join(sorted(set(unlabeled_bus)))))
    if noflag:
        warn('%d pins are unconnected and carry no no-connect flag: %s' % (len(noflag), ' '.join(sorted(noflag, key=natkey))))
    if byname_only:
        warn('%d wire-to-bus entries land on a bus piece that has no label of its own; their wires still join by label name because the sheet has a bus label or hierarchical bus label with that member: %s' % (len(byname_only), '; '.join(sorted(set(byname_only)))))
    if bus_assume:
        warn('ASSUMPTION used %d times: wire with local label entering (bus entry) a bus that is named only by bus sheet pins is joined to the same-named member (%s)' % (len(bus_assume), ', '.join(bus_assume[:400])))
    checks = {'parts': len(parts), 'nets': len(nets), 'pins_total': len(bypin),
              'pins_in_nets': sum(len(n['pins']) for n in nets), 'unconnected': len(unconnected),
              'labelled_nets_with_one_pin': one_pin_labelled, 'labels_with_no_pins': sorted(set(nopin_labelled)),
              'labels_unattached': unatt, 'dangling_wire_ends': dangling,
              'nets_with_several_label_names': multi, 'stats': dict(stats),
              'sheets': sorted(cache), 'unconnected_without_noconn_flag': sorted(noflag, key=natkey), 'bus_info': bus_info}
    res = {'parts': {k: parts[k] for k in sorted(parts, key=natkey)}, 'nets': nets,
           'unconnected': unconnected, 'warnings': warnings, 'checks': checks}
    with open(out, 'w') as f: json.dump(res, f, indent=1)
    assert checks['pins_in_nets'] + len(unconnected) == len(bypin)
    print('wrote', out)
    print('parts %d  nets %d  pins %d (in nets %d, unconnected %d)  warnings %d' % (
        len(parts), len(nets), len(bypin), checks['pins_in_nets'], len(unconnected), len(warnings)))
    print('stats', dict(stats))

if __name__ == '__main__':
    main()
