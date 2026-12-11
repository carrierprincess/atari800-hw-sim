#!/usr/bin/env python3
"""Build the machine-readable index of the service manuals in docs/manuals/.

    python3 tools/index_manuals.py                 rebuild docs/manuals/index/
    python3 tools/index_manuals.py --images DIR    also render page images into DIR
    python3 tools/index_manuals.py --check         validate the index on disk
    python3 tools/index_manuals.py --cache DIR     keep OCR results between runs

Needs these command-line tools: pdfinfo, pdftotext, pdftoppm (poppler), tesseract with
English data, magick (ImageMagick) and qpdf.  On Arch:

    sudo pacman -S --needed poppler tesseract tesseract-data-eng imagemagick qpdf

The output is described field by field in docs/manuals/index/README.md.
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

SCHEMA_VERSION = 1
OCR_DPI = 300            # chosen by test: 200/300/400 gave the same word counts on clean
                         # pages; 300 found the most confident words on the large schematics
IMAGE_DPI = 150          # page images for --images
IMAGE_QUALITY = 60
TILE = 2048              # tile size for the 800XL schematic picture
TILE_OVERLAP = 256
TILE_SCALE = 2           # tiles are enlarged before OCR; the sheet's lettering is small
MIN_ADD_CONF = 60        # confidence a word needs to be added from a secondary OCR pass
MIN_TILE_CONF = 30       # the same for tiles of large hand-lettered drawings, where a correct
                         # reading rarely scores higher; each reference carries its confidence
ROT_TRIGGER_WORDS = 150  # upright confident words below this: try the page turned
WORKERS = max(4, (os.cpu_count() or 8) - 4)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MANUALS = os.path.join(ROOT, "docs", "manuals")
INDEX = os.path.join(MANUALS, "index")

# text: "layer" = the PDF's own text is real (typeset document), OCR only fills the
# pictures; "ocr" = scan, the page is read again (the embedded layer, where one exists,
# is ignored: see README "How text was obtained").
DOCS = [
    ("atari800", "atari800-field-service-manual", "Atari 400/800 Field Service Manual",
     "atari800/field-service-manual.pdf", "layer"),
    ("atari800", "atari800-field-service-manual-pal", "Atari 400/800 Field Service Manual, PAL",
     "atari800/field-service-manual-pal.pdf", "ocr"),
    ("atari800xl", "atari800xl-field-service-manual-rev2", "Atari 800XL Field Service Manual, Rev 2 (1985)",
     "atari800xl/field-service-manual-rev2.pdf", "ocr"),
    ("atari800xl", "atari800xl-schematic", "Atari 800XL Schematic",
     "atari800xl/schematic.jpg", "ocr-tiles"),
    ("atari800xl", "atari800xl-mmu-co61618a", "Atari 800XL MMU (CO61618A) data",
     "atari800xl/mmu-co61618a.pdf", "ocr"),
    ("atari800xl", "atari800xl-parallel-bus-devices-and-drivers", "Atari 800XL Parallel bus devices and drivers",
     "atari800xl/parallel-bus-devices-and-drivers.pdf", "ocr"),
    ("atari130xe", "atari130xe-field-service-manual", "Atari XE Field Service Manual",
     "atari130xe/field-service-manual.pdf", "layer"),
    ("atari130xe", "atari130xe-freddie-engineering-data", "Atari 130XE FREDDIE engineering data",
     "atari130xe/freddie-engineering-data.pdf", "ocr"),
    ("atari810", "atari810-field-service-manual-rev1", "Atari 810 Field Service Manual, Rev 1",
     "atari810/field-service-manual-rev1.pdf", "ocr"),
    ("atari810", "atari810-service-manual-rev2", "Atari 810 Service Manual, Rev 2",
     "atari810/service-manual-rev2.pdf", "ocr"),
    ("atari810", "atari810-side-board-schematic-1979", "Atari 810 Side board schematic (1979)",
     "atari810/side-board-schematic-1979.pdf", "ocr"),
    ("apple2", "apple2-reference-manual-1979", "Apple II Reference Manual (1979)",
     "apple2/reference-manual-1979.pdf", "ocr"),
]

ENV = dict(os.environ, OMP_THREAD_LIMIT="1", LC_ALL="C")


def run(cmd, **kw):
    return subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=ENV, **kw).stdout


def need_tools():
    missing = [t for t in ("pdfinfo", "pdftotext", "pdftoppm", "tesseract", "magick", "qpdf") if not shutil.which(t)]
    if missing:
        sys.exit("missing command-line tools: %s (see the top of this file)" % ", ".join(missing))


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


# ---------------------------------------------------------------- reading pages

def parse_tess(tsv, W, H, rot=0, off=(0, 0), scale=1.0, full=None):
    """tesseract TSV -> list of lines, each a list of words (text, conf, x0, y0, x1, y1)
    in pixels of the unrotated full image."""
    lines = {}
    for row in tsv.split("\n")[1:]:
        f = row.split("\t")
        if len(f) < 12 or f[0] != "5":
            continue
        text = f[11].strip()
        if not text:
            continue
        conf = float(f[10])
        if conf < 0:
            continue
        l, t, w, h = (int(f[6]) / scale, int(f[7]) / scale, int(f[8]) / scale, int(f[9]) / scale)
        if rot == 90:      # image was turned clockwise before reading
            x0, x1, y0, y1 = t, t + h, H - (l + w), H - l
        elif rot == 270:
            x0, x1, y0, y1 = W - (t + h), W - t, l, l + w
        elif rot == 180:
            x0, x1, y0, y1 = W - (l + w), W - l, H - (t + h), H - t
        else:
            x0, y0, x1, y1 = l, t, l + w, t + h
        x0 += off[0]; x1 += off[0]; y0 += off[1]; y1 += off[1]
        lines.setdefault((int(f[2]), int(f[3]), int(f[4])), []).append((text, conf, x0, y0, x1, y1))
    return [lines[k] for k in sorted(lines)]


def ocr_image(png, psm, cache_file):
    if cache_file and os.path.exists(cache_file):
        with open(cache_file, encoding="utf-8") as f:
            return f.read()
    out = run(["tesseract", png, "stdout", "--psm", str(psm), "-l", "eng", "tsv"]).decode("utf-8", "replace")
    if cache_file:
        tmp = cache_file + ".%d.tmp" % os.getpid()
        with open(tmp, "w", encoding="utf-8") as f:
            f.write(out)
        os.replace(tmp, cache_file)
    return out


def score(lines):
    return sum(1 for ln in lines for w in ln if w[1] >= 70 and sum(c.isalnum() for c in w[0]) >= 3)


def overlaps(w, grid):
    x0, y0, x1, y1 = w[2], w[3], w[4], w[5]
    area = max(1e-9, (x1 - x0) * (y1 - y0))
    for gx in range(int(x0) // 256, int(x1) // 256 + 1):
        for gy in range(int(y0) // 256, int(y1) // 256 + 1):
            for o in grid.get((gx, gy), ()):
                ix = min(x1, o[4]) - max(x0, o[2])
                iy = min(y1, o[5]) - max(y0, o[3])
                if ix > 0 and iy > 0 and ix * iy > 0.25 * min(area, (o[4] - o[2]) * (o[5] - o[3])):
                    return True
    return False


def grid_add(w, grid):
    for gx in range(int(w[2]) // 256, int(w[4]) // 256 + 1):
        for gy in range(int(w[3]) // 256, int(w[5]) // 256 + 1):
            grid.setdefault((gx, gy), []).append(w)


def merge_passes(passes, min_conf_first=0):
    """passes: list of (rot, source, lines).  The first pass is offered whole, later passes only
    their confident words.  The PDF's own text and the confident words of the first pass are
    always kept, so its lines stay whole; where the remaining words cover the same ink, the more
    confident reading is kept and ties go to the earlier pass."""
    cands = []
    for i, (rot, src, lines, *rest) in enumerate(passes):
        floor = rest[0] if rest else MIN_ADD_CONF
        for j, ln in enumerate(lines):
            for k, w in enumerate(ln):
                if src == "ocr" and (i > 0 or min_conf_first):
                    if w[1] < floor or not any(c.isalnum() for c in w[0]):
                        continue
                sure = src != "ocr" or (i == 0 and not min_conf_first and w[1] >= MIN_ADD_CONF)
                cands.append((0 if sure else 1, 0.0 if sure else -w[1], i, j, k, w))
    cands.sort(key=lambda c: c[:5])
    grid, kept = {}, {}
    for _, _, i, j, k, w in cands:
        if overlaps(w, grid):
            continue
        grid_add(w, grid)
        kept.setdefault((i, j), []).append((k, w))
    out = []
    for (i, j) in sorted(kept):
        out.append((passes[i][0], passes[i][1], [w for _, w in sorted(kept[(i, j)], key=lambda t: t[0])]))
    return out


def ocr_page(src, page, W, H, cache, tmpdir, oversize):
    """OCR one PDF page.  Returns (passes, rotations used)."""
    base = os.path.join(tmpdir, "p%04d" % page)
    png = base + ".png"
    ck = (lambda tag: os.path.join(cache, "p%04d-%s.tsv" % (page, tag))) if cache else (lambda tag: None)
    tags = ["0-3", "0-11", "90-11", "270-11"]
    have_all = cache and all(os.path.exists(ck(t)) for t in tags[:2])

    def rendered():
        if not os.path.exists(png):
            run(["pdftoppm", "-r", str(OCR_DPI), "-gray", "-png", "-f", str(page), "-l", str(page), "-singlefile", src, base])
        return png

    if cache and os.path.exists(ck("size")):
        with open(ck("size")) as f:
            pw, ph = map(int, f.read().split())
    else:
        pw, ph = map(int, run(["magick", "identify", "-format", "%w %h", rendered()]).split())
        if cache:
            with open(ck("size"), "w") as f:
                f.write("%d %d" % (pw, ph))
    a = parse_tess(ocr_image(png if have_all else rendered(), 3, ck("0-3")), pw, ph)
    b = parse_tess(ocr_image(png if have_all else rendered(), 11, ck("0-11")), pw, ph)
    passes = [(0, "ocr", a), (0, "ocr", b)]
    rots = [0]
    good = [w[1] for ln in a for w in ln if w[1] >= 80]
    allc = [w[1] for ln in a for w in ln]
    clean_prose = len(good) >= ROT_TRIGGER_WORDS and sum(allc) / len(allc) >= 80
    if not clean_prose or oversize:
        # the page may hold turned text (drawings bound sideways or upside down): read it
        # turned each way and keep what reads well
        cand = []
        for rot in (90, 180, 270):
            cf = ck("%d-11" % rot)
            if cf and os.path.exists(cf):
                tsv = ocr_image(None, 11, cf)
            else:
                rp = "%s-r%d.png" % (base, rot)
                run(["magick", rendered(), "-rotate", str(rot), rp])
                tsv = ocr_image(rp, 11, cf)
                os.remove(rp)
            lines = parse_tess(tsv, pw, ph, rot)
            cand.append((score(lines), rot, lines))
        cand.sort(key=lambda c: (-c[0], c[1]))
        up = max(score(a), score(b))
        best = max(up, cand[0][0])
        for i, (sc, rot, lines) in enumerate(cand):
            if sc >= 12 and sc >= 0.3 * best:
                if i == 0 and sc > 1.3 * up:
                    passes.insert(0, (rot, "ocr", lines))   # the page is mostly turned text
                    rots.insert(0, rot)
                else:
                    passes.append((rot, "ocr", lines))
                    rots.append(rot)
    if oversize:
        # a large drawing: also read it piece by piece, which finds small lettering the
        # whole-page passes lose
        with concurrent.futures.ThreadPoolExecutor(8) as tp:
            for rot, lines in tile_lines(rendered(), pw, ph, cache, tmpdir, tp, 1.5, "p%04d-" % page):
                passes.append((rot, "ocr", lines, MIN_TILE_CONF))
                if rot not in rots:
                    rots.append(rot)
    if os.path.exists(png):
        os.remove(png)
    return passes, rots, (pw, ph)


def tile_lines(image, W, H, cache, tmpdir, pool, scale, prefix):
    """OCR a large picture in overlapping tiles, upright and turned.  Returns [(rot, lines)]."""
    step = TILE - TILE_OVERLAP
    tiles = [(x, y) for y in range(0, max(1, H - TILE_OVERLAP), step) for x in range(0, max(1, W - TILE_OVERLAP), step)]

    def one(x, y, rot):
        tw, th = min(TILE, W - x), min(TILE, H - y)
        name = "%st%05d-%05d-%d" % (prefix, x, y, rot)
        cf = os.path.join(cache, name + ".tsv") if cache else None
        if cf and os.path.exists(cf):
            tsv = ocr_image(None, 11, cf)
        else:
            png = os.path.join(tmpdir, name + ".png")
            run(["magick", image, "-crop", "%dx%d+%d+%d" % (tw, th, x, y), "+repage", "-colorspace", "Gray",
                 "-filter", "Lanczos", "-resize", "%d%%" % round(scale * 100), "-rotate", str(rot), png])
            tsv = ocr_image(png, 11, cf)
            os.remove(png)
        lines = parse_tess(tsv, tw, th, rot, (x, y), float(scale))
        edge = 6
        kept = []
        for ln in lines:   # a word cut by an inner tile edge is whole in the neighboring tile
            ws = [w for w in ln if not ((w[2] - x < edge and x > 0) or (w[3] - y < edge and y > 0) or
                                        (x + tw - w[4] < edge and x + tw < W) or (y + th - w[5] < edge and y + th < H))]
            if ws:
                kept.append(ws)
        return kept
    out = []
    for rot in (0, 270, 90):
        futs = [pool.submit(one, x, y, rot) for x, y in tiles]
        lines = []
        for f in futs:
            lines.extend(f.result())
        out.append((rot, lines))
    return out


def layer_pages(src):
    """The PDF's own text: {page: lines of words in points}."""
    tsv = run(["pdftotext", "-tsv", src, "-"]).decode("utf-8", "replace")
    pages, cur = {}, None
    for row in tsv.split("\n")[1:]:
        f = row.split("\t")
        if len(f) < 12:
            continue
        pg = int(f[1])
        if f[11] == "###LINE###":
            cur = []
            pages.setdefault(pg, []).append(cur)
        elif f[0] == "5" and f[11].strip():
            l, t, w, h = float(f[6]), float(f[7]), float(f[8]), float(f[9])
            if cur is None:
                cur = []
                pages.setdefault(pg, []).append(cur)
            cur.append((f[11].strip(), -1.0, l, t, l + w, t + h))
    return pages


def page_sizes(src):
    out = run(["pdfinfo", "-l", "100000", src]).decode("utf-8", "replace")
    sizes = {}
    for m in re.finditer(r"Page\s+(\d+) size:\s+([\d.]+) x ([\d.]+) pts", out):
        sizes[int(m.group(1))] = (float(m.group(2)), float(m.group(3)))
    rots = {int(m.group(1)): int(m.group(2)) for m in re.finditer(r"Page\s+(\d+) rot:\s+(\d+)", out)}
    for p, r in rots.items():
        if r in (90, 270) and p in sizes:
            sizes[p] = (sizes[p][1], sizes[p][0])
    return sizes


# ---------------------------------------------------------------- references

DES_PREFIX = ("CR", "RP", "RN", "FB", "TP", "SW", "VR", "JP", "U", "A", "Z", "R", "C", "J", "P", "Q", "L", "Y", "T", "F", "D", "S", "W", "E", "K")
DES_RE = re.compile(r"^(%s)([0-9OoIli]{1,4})([A-H])?$" % "|".join(DES_PREFIX))
PIN_RE = re.compile(r"^((?:J|P|U|A|Z)[0-9]{1,4})-([0-9]{1,2})$")
PART_RE = re.compile(r"^(CA|C|FA)([Oo0][0-9OoIl]{5,6})([A-Z])?(-[0-9]{2,3})?$")
CHIP_RES = [
    re.compile(r"^(?:SN|DM|N|MC|HD|M)?(74(?:LS|S|HCT|HC|ALS|F|C)?[0-9]{2,3})[A-Z]{0,2}$"),
    re.compile(r"^(650[1-7][A-C]?|6510|652[0-2][A-B]?|653[0-2]|6551|68[0-2][0-9][A-B]?|6845)$"),
    re.compile(r"^(1771|1791|1793|179[0-9]|279[37]|4164|4116|41256|4464|4050|4051|4052|4066|4013|2716|2732|2764|27128|27256|2316|2332|2364|2114|6116|9316|3086|8T97|8T28|8304|6331|556[- ]?1)$"),
    re.compile(r"^((?:LM|MC|CA|UA|NE|TL|CD|MPS|MPSA|MPSU|2N|1N|TIP|MJE)[0-9]{3,5}[A-Z]{0,2})$"),
    re.compile(r"^(SALLY|ANTIC|GTIA|CTIA|POKEY|PIA|MMU|EMMU|FREDDIE|RIOT|FDC)$"),
]
SIGNAL_RE = re.compile(
    r"^(PHI[012]|[BF]?[ØO0]?PHI[012]|R/W|HALT|RD[45]|CCTL|S[45]|IRQ|NMI|RNMI|RDY|RESET|RES|RST|REF|RAS|CAS|CASINH|EXTSEL|EXSEL|MPD|"
    r"MAP|LUM[0-3]|COL|CSYNC|SYNC|AN[0-3]|FO0|FPHI0|OSC|D[0-7]|DB[0-7]|A[0-9]|A1[0-5]|MA[0-8]|PA[0-7]|PB[0-7]|CA[12]|CB[12]|KR[12]|K[0-5]|"
    r"POT[0-7]|TRIG[0-3]|SID|SOD|BCLK|OCLK|ACLK|DATAIN|DATAOUT|CLOCKIN|CLOCKOUT|PROCEED|INTERRUPT|VCC|VSS|VDD|VBB|GND|"
    r"CS[0-3]?|CE|WE|OE|DRQ|INTRQ|WG|WD|TG43|DIRC|WPRT|TR00|RCLK|IOSEL|DEVSEL|IOSTROBE|INH|DMA|USER1|KBD|"
    r"BASIC|OS|CI|D1XX|D5XX|CART|PORTB|LP|RW|RWE|MUX|BO2|B02|PH[012]|Q[0-3]|7M|14M|COLOR|LDPS|RDTIME)$")
ADDRESS_LINE = re.compile(r"^A([0-9]|1[0-5])$")
DATA_LINE = re.compile(r"^D[0-7]$")
SPLIT_RE = re.compile(r"[,;()\[\]{}=:\"'`|]+")
STRIP = ".,;:!?*'\"()[]{}<>_~|\\"


def fix_digits(s):
    return s.replace("O", "0").replace("o", "0").replace("I", "1").replace("l", "1").replace("i", "1")


GRID_RE = re.compile(r"^[A-K](1[0-4]|[1-9])$")   # Apple II: parts are named by board position
SPLIT_PART = re.compile(r"^[0-9]{5,6}[A-Z]?(-[0-9]{2,3})?[.,;:)]?$")


def find_refs(word, machine=None):
    """References named by one word of page text.  Returns [(kind, id, raw)]."""
    out = []
    for piece in SPLIT_RE.split(word):
        piece = piece.strip(STRIP)
        if not piece:
            continue
        parts = [piece]
        if "-" in piece or "/" in piece:
            m = PIN_RE.match(piece)
            if m:
                out.append(("pin", "%s-%s" % (m.group(1), m.group(2)), piece))
                parts = [m.group(1)]
            elif not PART_RE.match(piece) and piece != "R/W":
                parts = [p for p in re.split(r"[-/]", piece) if p]
        for p in parts:
            p = p.strip(STRIP + "-+")
            if not p:
                continue
            m = PART_RE.match(p)
            if m:
                ident = m.group(1) + fix_digits(m.group(2)) + (m.group(3) or "") + (m.group(4) or "")
                out.append(("atari_part", ident, p))
                continue
            sig = SIGNAL_RE.match(p)
            if sig and not (len(p) >= 4 and DES_RE.match(p) and not ADDRESS_LINE.match(p)):
                out.append(("signal", p, p))
                if ADDRESS_LINE.match(p) or DATA_LINE.match(p) or p in ("S4", "S5", "K0", "K1", "K2", "K3", "K4", "K5", "Q0", "Q1", "Q2", "Q3"):
                    # also the name of a part on some boards; both readings are recorded
                    if not (ADDRESS_LINE.match(p) or DATA_LINE.match(p)):
                        out.append(("designator", p, p))
                    continue
                if p in ("CA1", "CA2", "CB1", "CB2"):
                    continue
            chip = None
            for cre in CHIP_RES:
                cm = cre.match(p)
                if cm:
                    chip = cm.group(1).replace(" ", "")
                    break
            if chip:
                out.append(("chip", chip, p))
                continue
            if sig:
                continue
            if machine == "apple2" and GRID_RE.match(p):
                out.append(("designator", p, p))
                continue
            m = DES_RE.match(p)
            if m and any(ch.isdigit() for ch in m.group(2)):
                num = fix_digits(m.group(2))
                if num[0] == "0" and len(num) > 1:      # C040, R01: an address or a value, not a part
                    continue
                ident = m.group(1) + num + (m.group(3) or "")
                out.append(("designator", ident, p))
    return out


# ---------------------------------------------------------------- structure

BOARD_RES = [
    ("motherboard", re.compile(r"MOTHER\s?BOARD")),
    ("cpu", re.compile(r"CPU\s+(BOARD|MODULE|PCB|PCBA|CARD)")),
    ("ram", re.compile(r"RAM\s+(BOARD|MODULE|PCB|PCBA|CARD)|\b(8K|16K)\s+RAM")),
    ("rom", re.compile(r"ROM\s+(BOARD|MODULE|PCB|PCBA|CARD)|PERSONALITY")),
    ("power-supply", re.compile(r"POWER\s+SUPPLY\s+(BOARD|PCB|PCBA|ASSEMBLY|SCHEMATIC)|POWER\s+BOARD")),
    ("keyboard", re.compile(r"KEYBOARD\s+(ASSEMBLY|PCB|PCBA|SCHEMATIC|BOARD)")),
    ("side", re.compile(r"SIDE\s+(BOARD|PCB|PCBA)")),
    ("rear", re.compile(r"REAR\s+(BOARD|PCB|PCBA)")),
    ("data-separator", re.compile(r"DATA\s+SEPARATOR")),
]
KIND_WORDS = [
    ("schematic", re.compile(r"SCHEMATIC|CIRCUIT DIAGRAM|LOGIC DIAGRAM")),
    ("parts_list", re.compile(r"PARTS? LIST|LIST OF PARTS|PARTS LISTING|BILL OF MATERIAL")),
    ("component_location", re.compile(r"COMPONENT LOCATION|PARTS? LOCATION|COMPONENT LAYOUT|SILKSCREEN|SILK SCREEN|ASSEMBLY DRAWING|PARTS LAYOUT|IC LOCATION|COMPONENT SIDE")),
    ("flowchart", re.compile(r"FLOW\s?CHART|FLOW DIAGRAM|TROUBLESHOOTING (TREE|FLOW|CHART|DIAGRAM)")),
    ("waveform", re.compile(r"WAVEFORM|TIMING DIAGRAM|TIMING CHART|OSCILLOSCOPE|V/DIV|SEC/DIV|VOLTS/DIV")),
]
TOC_LINE = re.compile(r"(\.{3,}|\. \. \.).*\d\s*$|[A-Za-z]{3,}.*\s\d{1,2}-\d{1,3}\s*$")
LISTED = re.compile(r"^\d{1,3}\s+[A-Za-z]{3,}.*[A-Za-z]{3,}|[A-Za-z]{3,}.*[A-Za-z]{3,}\s+\d{1,3}$")
HEAD1 = re.compile(r"^(SECTION|CHAPTER|APPENDIX|Section|Chapter|Appendix)\s+([0-9]{1,2}|[IVX]{1,4}|[A-H])\b[\s.:\-]*(.{0,70})$")
CAPTION = re.compile(r"^(FIGURE|Figure|FIG\.?|Fig\.?|TABLE|Table)\s+([A-Z]?[0-9]{1,2}(?:[-.][0-9]{1,3})?[A-Za-z]?)\b[\s.:\-]*(.{0,120})$")


def classify(lines, refs, size, rots, layer_share):
    """Kind of page from evidence.  Returns (kind, how, evidence)."""
    words = sum(len(ln[2]) for ln in lines)
    main_rot = rots[0] if rots else 0
    prose = sum(len(ln[2]) for ln in lines if is_prose(ln, main_rot))
    prose_share = round(prose / words, 3) if words else 0.0
    texts = [" ".join(w[0] for w in ln[2]) for ln in lines]
    upper = " ".join(texts).upper()
    n_des = sum(1 for r in refs if r[0] == "designator")
    n_part = sum(1 for r in refs if r[0] == "atari_part")
    yesno = len(re.findall(r"\b(YES|NO)\b", upper))
    toc = sum(1 for t in texts if TOC_LINE.search(t))
    found = [k for k, rx in KIND_WORDS if rx.search(upper)]
    caps = [t for t in texts if CAPTION.match(t.strip()) and len(t.split()) <= 16]
    ev = {"words": words, "prose_share": prose_share, "designators": n_des, "atari_parts": n_part,
          "yes_no": yesno, "aspect": round(size[0] / size[1], 3), "keywords": found, "captions": len(caps)}
    turned = bool(main_rot)
    drawing = prose_share < 0.35
    if words < 8:
        return "unknown", "fewer than 8 words read", ev
    if "parts_list" in found and (n_part >= 4 or n_des >= 10):
        return "parts_list", "keyword PARTS LIST and %d part numbers, %d designators" % (n_part, n_des), ev
    if n_part >= 10:
        return "parts_list", "%d Atari part numbers on the page, no keyword" % n_part, ev
    if re.search(r"INTENTIONALLY\s+(LEFT\s+)?BLANK", upper) and words < 30:
        return "blank", "the page says it is intentionally blank", ev
    pagenums = sum(1 for t in texts if re.match(r"^\d{1,2}-\d{1,3}$", t.strip()))
    if toc >= 6 or pagenums >= 6 or (re.search(r"TABLE OF CONTENTS|LIST OF ILLUSTRATIONS", upper) and prose_share < 0.2):
        return "contents", "%d lines end in a page number, %d lines are only a page number%s" % (
            toc, pagenums, ", heading TABLE OF CONTENTS" if "TABLE OF CONTENTS" in upper else ""), ev
    if "flowchart" in found and drawing:
        return "flowchart", "keyword and prose share %.2f" % prose_share, ev
    start = re.search(r"\bSTART\b", upper)
    if (yesno >= 4 and start) or (prose_share < 0.5 and (yesno >= 4 or (yesno >= 2 and start))):
        return "flowchart", "%d YES/NO labels%s and prose share %.2f, no keyword" % (
            yesno, " with START" if re.search(r"\bSTART\b", upper) else "", prose_share), ev
    if "component_location" in found and drawing:
        return "component_location", "keyword and prose share %.2f" % prose_share, ev
    if "schematic" in found and drawing and (n_des >= 5 or turned or size[0] > size[1]):
        return "schematic", "keyword, prose share %.2f, %d designators%s" % (prose_share, n_des, ", turned text" if turned else ""), ev
    if "waveform" in found and drawing:
        return "waveform", "keyword and prose share %.2f" % prose_share, ev
    if drawing and n_des >= 25:
        return "schematic", "%d designators and prose share %.2f, no keyword" % (n_des, prose_share), ev
    if drawing and size[0] > 1.3 * size[1] and n_des >= 8 and words >= 300:
        return "schematic", "landscape drawing sheet, %d designators, prose share %.2f, no keyword" % (n_des, prose_share), ev
    if prose_share >= 0.5:
        return "text", "prose share %.2f" % prose_share, ev
    if caps and drawing:
        what = "table" if all(c.strip().upper().startswith("TAB") for c in caps) else "figure"
        return what, "caption %r and prose share %.2f; no keyword says what it shows" % (caps[0].strip()[:40], prose_share), ev
    return "unknown", "no rule matched", ev


def is_prose(ln, main_rot):
    """A line of running text: in the page's main direction, 5 or more words, mostly real words."""
    rot, src, words = ln
    if rot != main_rot or len(words) < 5:
        return False
    real = sum(1 for w in words if re.match(r"^([A-Za-z][A-Za-z'/\-]*|[0-9][0-9.,/\-]*)$", w[0].strip(STRIP)) and (src != "ocr" or w[1] >= 50))
    return real >= 0.6 * len(words)


def r4(v):
    return round(min(1.0, max(0.0, v)), 4)


def build_page(n, size_pt, wh, merged, rots, policy, machine):
    """merged: list of (rot, source, words in pixel or point units of a wh-sized page)."""
    W, H = wh
    lines, refs, seen = [], [], set()
    confs, layer_words, sane = [], 0, 0
    for rot, src, words in merged:
        x0 = min(w[2] for w in words); y0 = min(w[3] for w in words)
        x1 = max(w[4] for w in words); y1 = max(w[5] for w in words)
        text = " ".join(w[0] for w in words)
        ln = {"t": text, "b": [r4(x0 / W), r4(y0 / H), r4(x1 / W), r4(y1 / H)]}
        if src == "ocr":
            c = sum(w[1] for w in words) / len(words)
            ln["c"] = int(round(c))
            confs.extend(w[1] for w in words)
        else:
            layer_words += len(words)
            sane += sum(1 for w in words if re.match(r"^[\x21-\x7e]+$", w[0]) and re.search(r"[A-Za-z0-9]", w[0]))
        if rot:
            ln["r"] = rot
        if policy == "layer":
            ln["s"] = "layer" if src == "layer" else "ocr"
        lines.append(ln)
        for wi, w in enumerate(words):
            found = find_refs(w[0], machine)
            if w[0] in ("CO", "C0", "CAO", "CA0") and wi + 1 < len(words) and SPLIT_PART.match(words[wi + 1][0]):
                # a part number printed with a gap after its prefix: "CO 12296"
                nx = words[wi + 1]
                found = [(k, i, w[0] + " " + nx[0]) for k, i, _ in find_refs(w[0] + nx[0], machine) if k == "atari_part"]
                w = (w[0], min(w[1], nx[1]), min(w[2], nx[2]), min(w[3], nx[3]), max(w[4], nx[4]), max(w[5], nx[5]))
            for kind, ident, raw in found:
                box = [r4(w[2] / W), r4(w[3] / H), r4(w[4] / W), r4(w[5] / H)]
                key = (kind, ident, tuple(box))
                if key in seen:
                    continue
                seen.add(key)
                ref = {"k": kind, "id": ident, "b": box}
                if raw != ident:
                    ref["raw"] = raw
                if src == "ocr":
                    ref["c"] = int(round(w[1]))
                refs.append(ref)
    n_words = sum(len(m[2]) for m in merged)
    if policy == "layer" and layer_words:
        source = "text-layer+ocr" if confs else "text-layer"
        conf, conf_kind = round(100.0 * sane / layer_words, 1), "text-layer-sanity"
    else:
        source = "ocr" if confs else "none"
        conf, conf_kind = (round(sum(confs) / len(confs), 1) if confs else 0.0), "ocr-mean-word-confidence"
    kind, how, ev = classify(merged, [(r["k"],) for r in refs], size_pt, rots, layer_words / n_words if n_words else 0)
    upper = " ".join(l["t"] for l in lines).upper()
    boards = sorted(name for name, rx in BOARD_RES if rx.search(upper))
    page = {"n": n, "size": [round(size_pt[0], 1), round(size_pt[1], 1)], "source": source, "conf": conf,
            "conf_kind": conf_kind, "words": n_words, "rot": rots, "kind": kind, "kind_by": how, "kind_evidence": ev,
            "boards": boards, "lines": lines, "refs": refs}
    return page


def outline_from_bookmarks(src):
    try:
        data = json.loads(run(["qpdf", "--json", "--json-key=outlines", src]).decode("utf-8", "replace"))
    except (subprocess.CalledProcessError, ValueError):
        return []
    out = []

    def walk(items, level):
        for it in items:
            if it.get("destpageposfrom1"):
                out.append({"title": it.get("title", ""), "level": level, "page": it["destpageposfrom1"], "by": "bookmark"})
            walk(it.get("kids", []), level + 1)
    walk(data.get("outlines", []), 1)
    return out


def detect_headings(pages):
    """SECTION / CHAPTER / APPENDIX lines.  A page that names two or more of them, or that is a
    contents page, is a list of headings and not a heading; running heads repeat, so the first
    remaining page that names a heading is taken as its start."""
    out, seen = [], set()
    for pg in pages:
        if pg["kind"] == "contents":
            continue
        main = pg["rot"][0] if pg["rot"] else 0
        hits = []
        for i, ln in enumerate(pg["lines"]):
            if ln.get("r", 0) != main:
                continue
            m = HEAD1.match(ln["t"].strip())
            if m and len(ln["t"].split()) <= 10:
                hits.append((i, ln, m))
        if len(set((m.group(1).upper(), m.group(2)) for _, _, m in hits)) != 1:
            continue
        listed = sum(1 for ln in pg["lines"] if LISTED.search(ln["t"].strip()))
        if listed >= 4:      # entries with page numbers: a list of contents
            continue
        i, ln, m = hits[0]
        key = (m.group(1).upper(), m.group(2))
        if key in seen:
            continue
        seen.add(key)
        entry = {"title": ln["t"].strip(), "level": 1, "page": pg["n"], "by": "detected", "b": ln["b"]}
        if not m.group(3).strip() and i + 1 < len(pg["lines"]):
            nxt = pg["lines"][i + 1]["t"].strip()
            if nxt and nxt == nxt.upper() and len(nxt.split()) <= 8 and re.search(r"[A-Z]{3}", nxt):
                entry["next_line"] = nxt
        out.append(entry)
    return out


def with_ranges(entries, n_pages):
    for by in ("bookmark", "detected"):
        group = sorted([e for e in entries if e["by"] == by], key=lambda e: e["page"])
        for i, e in enumerate(group):
            end = n_pages
            for later in group[i + 1:]:
                if later["level"] <= e["level"]:
                    end = max(e["page"], later["page"] - 1) if later["page"] > e["page"] else e["page"]
                    break
            e["pages"] = [e["page"], end]
    return entries


def find_figures(pages):
    out = []
    for pg in pages:
        caps = []
        if pg["kind"] != "contents":
            for ln in pg["lines"]:
                m = CAPTION.match(ln["t"].strip())
                if m and len(ln["t"].split()) <= 16:
                    caps.append(ln)
        prose = sorted([l for l in pg["lines"] if not l.get("r") and len(l["t"].split()) >= 7 and len(re.findall(r"[A-Za-z]{2,}", l["t"])) >= 5 and not CAPTION.match(l["t"].strip())],
                       key=lambda l: l["b"][1])
        for ln in caps:
            if ln.get("r"):
                out.append({"page": pg["n"], "b": [0.0, 0.0, 1.0, 1.0], "caption": ln["t"].strip(), "caption_b": ln["b"],
                            "box_by": "whole page: the caption is turned"})
                continue
            top = 0.03
            for p in prose:
                if p["b"][3] <= ln["b"][1]:
                    top = max(top, p["b"][3])
            for other in caps:
                if other is not ln and not other.get("r") and other["b"][3] <= ln["b"][1]:
                    top = max(top, other["b"][3])
            kind = "table" if ln["t"].strip().upper().startswith("TAB") else "figure"
            if ln["b"][1] - top < 0.04:      # nothing above the caption: the picture is below it
                bottom = 0.97
                for p in prose:
                    if p["b"][1] >= ln["b"][3]:
                        bottom = min(bottom, p["b"][1])
                box, how = [0.03, ln["b"][3], 0.97, r4(bottom)], "caption to next prose line below"
            else:
                box, how = [0.03, r4(top), 0.97, ln["b"][1]], "last prose line above to caption"
            out.append({"page": pg["n"], "b": box, "caption": ln["t"].strip(), "caption_b": ln["b"], "box_by": how, "what": kind})
        if not caps and pg["kind"] in ("schematic", "component_location", "flowchart", "waveform", "figure"):
            out.append({"page": pg["n"], "b": [0.0, 0.0, 1.0, 1.0], "caption": None, "box_by": "whole page: page kind " + pg["kind"]})
    return out


# ---------------------------------------------------------------- documents

def index_pdf(doc, cache_root, tmp_root, pool):
    machine, doc_id, title, rel, policy = doc
    src = os.path.join(MANUALS, rel)
    digest = sha256(src)
    sizes = page_sizes(src)
    n_pages = len(sizes)
    cache = None
    if cache_root:
        cache = os.path.join(cache_root, "%s-%s-%d" % (doc_id, digest[:16], OCR_DPI))
        os.makedirs(cache, exist_ok=True)
    tmpdir = os.path.join(tmp_root, doc_id)
    os.makedirs(tmpdir, exist_ok=True)
    layer = layer_pages(src) if policy == "layer" else {}
    futs = {p: pool.submit(ocr_page, src, p, sizes[p][0], sizes[p][1], cache, tmpdir, sizes[p][0] > 800) for p in range(1, n_pages + 1)}
    pages = []
    for p in range(1, n_pages + 1):
        passes, rots, (pw, ph) = futs[p].result()
        if policy == "layer" and layer.get(p):
            sx, sy = pw / sizes[p][0], ph / sizes[p][1]
            lw = [[(w[0], w[1], w[2] * sx, w[3] * sy, w[4] * sx, w[5] * sy) for w in ln] for ln in layer[p]]
            merged = merge_passes([(0, "layer", lw)] + passes)
        else:
            merged = merge_passes(passes)
        pg = build_page(p, sizes[p], (pw, ph), merged, rots, policy, machine)
        pg["image"] = "%s/p%04d.jpg" % (doc_id, p)
        pages.append(pg)
    outline = with_ranges(outline_from_bookmarks(src) + detect_headings(pages), n_pages)
    return finish_doc(doc, digest, pages, outline)


def index_picture(doc, cache_root, tmp_root, pool):
    machine, doc_id, title, rel, policy = doc
    src = os.path.join(MANUALS, rel)
    digest = sha256(src)
    W, H = map(int, run(["magick", "identify", "-format", "%w %h", src]).split())
    cache = None
    if cache_root:
        cache = os.path.join(cache_root, "%s-%s-t%d-s%d" % (doc_id, digest[:16], TILE, TILE_SCALE))
        os.makedirs(cache, exist_ok=True)
    tmpdir = os.path.join(tmp_root, doc_id)
    os.makedirs(tmpdir, exist_ok=True)
    passes = [(rot, "ocr", lines, MIN_TILE_CONF) for rot, lines in tile_lines(src, W, H, cache, tmpdir, pool, TILE_SCALE, "")]
    merged = merge_passes(passes, min_conf_first=1)
    pg = build_page(1, (float(W), float(H)), (W, H), merged, [0, 270, 90], policy, machine)
    pg["size_unit"] = "pixels"
    if pg["kind"] == "unknown":
        pg["kind"], pg["kind_by"] = "schematic", "the document is the schematic sheet (README title)"
    pg["image"] = "%s/p0001.jpg" % doc_id
    return finish_doc(doc, digest, [pg], [])


def finish_doc(doc, digest, pages, outline):
    machine, doc_id, title, rel, policy = doc
    figures = find_figures(pages)
    kinds = {}
    for pg in pages:
        kinds.setdefault(pg["kind"], []).append(pg["n"])
    sources = {}
    for pg in pages:
        sources[pg["source"]] = sources.get(pg["source"], 0) + 1
    confs = [pg["conf"] for pg in pages if pg["source"] != "none"]
    head = {"schema": SCHEMA_VERSION, "id": doc_id, "machine": machine, "title": title, "file": rel, "sha256": digest,
            "pages_count": len(pages),
            "text": {"policy": policy, "ocr_dpi": OCR_DPI if policy != "ocr-tiles" else None, "page_sources": dict(sorted(sources.items())),
                     "mean_conf": round(sum(confs) / len(confs), 1) if confs else 0.0},
            "page_kinds": {k: kinds[k] for k in sorted(kinds)}, "outline": outline, "figures": figures}
    return head, pages


def dumps(o):
    return json.dumps(o, ensure_ascii=False, separators=(",", ":"), sort_keys=False)


def write_doc(path, head, pages):
    parts = ["{"]
    for k, v in head.items():
        if k in ("outline", "figures"):
            parts.append('"%s":[\n%s\n],' % (k, ",\n".join(dumps(e) for e in v)) if v else '"%s":[],' % k)
        else:
            parts.append('"%s":%s,' % (k, dumps(v)))
    parts.append('"pages":[\n%s\n]\n}\n' % ",\n".join(dumps(p) for p in pages))
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(parts))


def natural(s):
    return [int(t) if t.isdigit() else t for t in re.split(r"(\d+)", s)]


def write_refs(machine, docs):
    groups = {"designator": {}, "chip": {}, "atari_part": {}, "signal": {}, "pin": {}}
    for head, pages in docs:
        for pg in pages:
            for r in pg["refs"]:
                e = {"doc": head["id"], "page": pg["n"], "b": r["b"], "kind": pg["kind"]}
                if pg["boards"]:
                    e["boards"] = pg["boards"]
                if "raw" in r:
                    e["raw"] = r["raw"]
                groups[r["k"]].setdefault(r["id"], []).append(e)
    path = os.path.join(INDEX, machine, "refs.json")
    names = [("designator", "designators"), ("chip", "chips"), ("atari_part", "atari_parts"), ("signal", "signals"), ("pin", "pins")]
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write('{"schema":%d,"machine":%s,"documents":%s,\n' % (SCHEMA_VERSION, dumps(machine), dumps([h["id"] for h, _ in docs])))
        for gi, (k, name) in enumerate(names):
            f.write('"%s":{\n' % name)
            keys = sorted(groups[k], key=natural)
            f.write(",\n".join("%s:%s" % (dumps(key), dumps(groups[k][key])) for key in keys))
            f.write("\n}%s\n" % ("," if gi < len(names) - 1 else ""))
        f.write("}\n")
    return {name: len(groups[k]) for k, name in names}


def build(args):
    need_tools()
    tmp_root = tempfile.mkdtemp(prefix="manual-index-")
    by_machine, manifest_docs = {}, []
    try:
        with concurrent.futures.ThreadPoolExecutor(WORKERS) as pool, concurrent.futures.ThreadPoolExecutor(len(DOCS)) as docpool:
            futs = [docpool.submit(index_picture if d[4] == "ocr-tiles" else index_pdf, d, args.cache, tmp_root, pool) for d in DOCS]
            results = [f.result() for f in futs]
    finally:
        shutil.rmtree(tmp_root, ignore_errors=True)
    for doc, (head, pages) in zip(DOCS, results):
        machine = doc[0]
        os.makedirs(os.path.join(INDEX, machine), exist_ok=True)
        write_doc(os.path.join(INDEX, machine, doc[1] + ".json"), head, pages)
        by_machine.setdefault(machine, []).append((head, pages))
        manifest_docs.append({"id": head["id"], "machine": machine, "title": head["title"], "file": head["file"],
                              "index": "%s/%s.json" % (machine, doc[1]), "pages": head["pages_count"], "sha256": head["sha256"],
                              "text": head["text"], "page_kinds": {k: len(v) for k, v in head["page_kinds"].items()},
                              "image_pattern": "%s/p%%04d.jpg" % doc[1]})
        print("%-48s %4d pages  conf %5.1f  %s" % (doc[1], head["pages_count"], head["text"]["mean_conf"],
                                                  " ".join("%s=%d" % (k, len(v)) for k, v in head["page_kinds"].items())))
    machines = {}
    for machine in sorted(by_machine):
        machines[machine] = {"refs": "%s/refs.json" % machine, "counts": write_refs(machine, by_machine[machine])}
    with open(os.path.join(INDEX, "manifest.json"), "w", encoding="utf-8", newline="\n") as f:
        f.write('{"schema":%d,"ocr_dpi":%d,"image_dpi":%d,\n"machines":%s,\n"documents":[\n%s\n]}\n' % (
            SCHEMA_VERSION, OCR_DPI, IMAGE_DPI, dumps(machines), ",\n".join(dumps(d) for d in manifest_docs)))
    total = sum(os.path.getsize(os.path.join(dp, fn)) for dp, _, fns in os.walk(INDEX) for fn in fns if fn.endswith(".json"))
    print("index: %.2f MB of JSON in %s" % (total / 1e6, INDEX))
    if args.images:
        render_images(args.images)


def render_images(dest):
    os.makedirs(dest, exist_ok=True)

    def one(doc):
        machine, doc_id, title, rel, policy = doc
        src = os.path.join(MANUALS, rel)
        out = os.path.join(dest, doc_id)
        os.makedirs(out, exist_ok=True)
        if policy == "ocr-tiles":
            shutil.copyfile(src, os.path.join(out, "p0001.jpg"))
            return
        n = len(page_sizes(src))
        tmp = os.path.join(out, ".render")
        run(["pdftoppm", "-r", str(IMAGE_DPI), "-jpeg", "-jpegopt", "quality=%d,progressive=y,optimize=y" % IMAGE_QUALITY, src, tmp])
        width = len(str(n))
        for p in range(1, n + 1):
            os.replace("%s-%0*d.jpg" % (tmp, width, p), os.path.join(out, "p%04d.jpg" % p))
    with concurrent.futures.ThreadPoolExecutor(len(DOCS)) as pool:
        list(pool.map(one, DOCS))
    total = n = 0
    for dp, _, fns in os.walk(dest):
        for fn in fns:
            total += os.path.getsize(os.path.join(dp, fn)); n += 1
    print("images: %d files, %.1f MB, %.0f kB per page on average, in %s" % (n, total / 1e6, total / 1e3 / max(1, n), dest))


# ---------------------------------------------------------------- checker

# Facts read by eye from the rendered pages (see README "Checked facts").  Each is
# (document id, page, kind of reference, id) and must be present in the index.
FACTS = [
    ("atari800xl-schematic", 1, "designator", "U7"),                       # lettered beside the ANTIC symbol
    ("atari800xl-field-service-manual-rev2", 38, "designator", "J4"),      # Connector, Cartridge (30 pin)
    ("atari800xl-field-service-manual-rev2", 38, "atari_part", "C061793"), # J8 keyboard header
    ("atari800xl-field-service-manual-rev2", 39, "atari_part", "C061618"), # IC Mem Mngt Unit
    ("atari800xl-field-service-manual-rev2", 39, "chip", "LM358"),
    ("atari800xl-field-service-manual-rev2", 39, "kind", "parts_list"),
    ("atari800xl-mmu-co61618a", 1, "atari_part", "C061618A"),              # drawing number in the title block
    ("atari800-field-service-manual-pal", 200, "designator", "S203"),      # SWITCH POWER
    ("atari800-field-service-manual-pal", 200, "atari_part", "C014777"),   # LED DIODE, CR210
    ("atari800-field-service-manual-pal", 200, "kind", "parts_list"),
    ("atari800-field-service-manual-pal", 110, "designator", "CR206"),     # 400 power-up flowchart
    ("atari800-field-service-manual-pal", 110, "designator", "A302"),
    ("atari800-field-service-manual-pal", 110, "kind", "flowchart"),
    ("atari800-field-service-manual-pal", 49, "text", "400 Motherboard"),  # caption printed sideways
    ("atari800-field-service-manual", 124, "atari_part", "C014377"),       # 6502 MPU
    ("atari800-field-service-manual", 124, "atari_part", "C012296"),       # ANTIC, printed "CO 12296"
    ("atari130xe-field-service-manual", 9, "atari_part", "C025953"),       # MMU2 block of the block diagram
    ("atari130xe-freddie-engineering-data", 4, "chip", "4164"),
    ("atari810-field-service-manual-rev1", 40, "text", "BLOCK DIAGRAM"),   # page bound sideways
    ("atari810-field-service-manual-rev1", 136, "atari_part", "C014757"),  # PRODUCT CARTON
    ("atari810-service-manual-rev2", 115, "chip", "1771"),                 # IC FDC 1771, A203
    ("atari810-service-manual-rev2", 115, "designator", "A203"),
    ("atari810-side-board-schematic-1979", 1, "atari_part", "C014328"),    # beside A103
    ("apple2-reference-manual-1979", 107, "chip", "4116"),                 # Figure 14. RAM Pinouts
]


def check(args):
    errors = []

    def err(msg):
        errors.append(msg)
        if len(errors) <= 40:
            print("FAIL " + msg)

    def box_ok(b):
        return (isinstance(b, list) and len(b) == 4 and all(isinstance(v, (int, float)) for v in b)
                and 0 <= b[0] <= b[2] <= 1 and 0 <= b[1] <= b[3] <= 1)
    try:
        with open(os.path.join(INDEX, "manifest.json"), encoding="utf-8") as f:
            man = json.load(f)
    except (OSError, ValueError) as e:
        sys.exit("manifest.json: %s" % e)
    if man.get("schema") != SCHEMA_VERSION:
        err("manifest schema is %r, expected %d" % (man.get("schema"), SCHEMA_VERSION))
    if [d["id"] for d in man["documents"]] != [d[1] for d in DOCS]:
        err("manifest documents differ from the list in this tool")
    docs, n_refs, n_lines = {}, 0, 0
    kinds_ok = {"schematic", "parts_list", "component_location", "flowchart", "waveform", "text", "contents", "figure", "table", "blank", "unknown"}
    for d in man["documents"]:
        for key in ("id", "machine", "title", "file", "index", "pages", "sha256", "text", "image_pattern"):
            if key not in d:
                err("%s: manifest entry lacks %s" % (d.get("id"), key))
        src = os.path.join(MANUALS, d["file"])
        if not os.path.exists(src):
            err("%s: source file missing" % d["file"])
        elif sha256(src) != d["sha256"]:
            err("%s: sha256 differs from the manifest; rebuild the index" % d["file"])
        with open(os.path.join(INDEX, d["index"]), encoding="utf-8") as f:
            doc = json.load(f)
        docs[d["id"]] = doc
        for key in ("schema", "id", "machine", "title", "file", "sha256", "pages_count", "text", "page_kinds", "outline", "figures", "pages"):
            if key not in doc:
                err("%s: lacks %s" % (d["id"], key))
        if doc["sha256"] != d["sha256"] or doc["pages_count"] != d["pages"] or len(doc["pages"]) != d["pages"]:
            err("%s: page count or sha256 disagrees with the manifest" % d["id"])
        for i, pg in enumerate(doc["pages"]):
            where = "%s p%d" % (d["id"], i + 1)
            if pg.get("n") != i + 1:
                err("%s: page number is %r" % (where, pg.get("n")))
            if pg.get("kind") not in kinds_ok or not pg.get("kind_by"):
                err("%s: bad kind %r" % (where, pg.get("kind")))
            if pg.get("source") not in ("ocr", "text-layer", "text-layer+ocr", "none"):
                err("%s: bad source %r" % (where, pg.get("source")))
            if not (0 <= pg.get("conf", -1) <= 100):
                err("%s: confidence out of range" % where)
            if pg.get("image") != d["image_pattern"] % (i + 1):
                err("%s: image name %r" % (where, pg.get("image")))
            for ln in pg["lines"]:
                n_lines += 1
                if not isinstance(ln.get("t"), str) or not box_ok(ln.get("b")):
                    err("%s: bad line %r" % (where, ln)); break
            for r in pg["refs"]:
                n_refs += 1
                if r.get("k") not in ("designator", "chip", "atari_part", "signal", "pin") or not r.get("id") or not box_ok(r.get("b")):
                    err("%s: bad reference %r" % (where, r)); break
        for e in doc["outline"]:
            if not (1 <= e["pages"][0] <= e["pages"][1] <= doc["pages_count"]) or e["by"] not in ("bookmark", "detected"):
                err("%s: bad outline entry %r" % (d["id"], e))
        for fg in doc["figures"]:
            if not (1 <= fg["page"] <= doc["pages_count"]) or not box_ok(fg["b"]):
                err("%s: bad figure %r" % (d["id"], fg))
    for machine, m in man["machines"].items():
        with open(os.path.join(INDEX, m["refs"]), encoding="utf-8") as f:
            refs = json.load(f)
        n_inv = 0
        for group in ("designators", "chips", "atari_parts", "signals", "pins"):
            for ident, entries in refs[group].items():
                for e in entries:
                    n_inv += 1
                    doc = docs.get(e["doc"])
                    if not doc or doc["machine"] != machine or not box_ok(e["b"]) or not (1 <= e["page"] <= doc["pages_count"]):
                        err("%s refs: bad entry for %s: %r" % (machine, ident, e)); continue
                    pg = doc["pages"][e["page"] - 1]
                    if e["kind"] != pg["kind"] or not any(r["id"] == ident and r["b"] == e["b"] for r in pg["refs"]):
                        err("%s refs: %s on %s p%d is not in the page record" % (machine, ident, e["doc"], e["page"]))
        n_page = sum(len(pg["refs"]) for d in docs.values() if d["machine"] == machine for pg in d["pages"])
        if n_inv != n_page:
            err("%s refs: %d entries but the pages hold %d references" % (machine, n_inv, n_page))
    for doc_id, page, kind, ident in FACTS:
        pg = docs[doc_id]["pages"][page - 1]
        if kind == "kind":
            if pg["kind"] != ident:
                err("fact: %s p%d should be of kind %s, is %s" % (doc_id, page, ident, pg["kind"]))
        elif kind == "text":
            if not any(ident in ln["t"] for ln in pg["lines"]):
                err("fact: %s p%d should contain the text %r" % (doc_id, page, ident))
        elif not any(r["k"] == kind and r["id"] == ident for r in pg["refs"]):
            err("fact: %s p%d should contain %s %s" % (doc_id, page, kind, ident))
    print("checked %d documents, %d lines, %d references, %d facts: %s" % (
        len(docs), n_lines, n_refs, len(FACTS), "%d errors" % len(errors) if errors else "ok"))
    sys.exit(1 if errors else 0)


def main():
    ap = argparse.ArgumentParser(description="Index the service manuals in docs/manuals/ as JSON.")
    ap.add_argument("--check", action="store_true", help="validate the index on disk and exit")
    ap.add_argument("--images", metavar="DIR", help="also render every page to DIR/<doc-id>/pNNNN.jpg")
    ap.add_argument("--images-only", action="store_true", help="with --images: do not rebuild the index")
    ap.add_argument("--cache", metavar="DIR", help="keep OCR results in DIR and reuse them")
    args = ap.parse_args()
    if args.check:
        check(args)
    elif args.images and args.images_only:
        need_tools()
        render_images(args.images)
    else:
        build(args)


if __name__ == "__main__":
    main()
