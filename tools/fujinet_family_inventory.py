#!/usr/bin/env python3
"""Inventory of the FujiNet-family board designs to be remade as fujibench boards.

usage: fujinet_family_inventory.py [--refresh] [--out hardware/fujinet-family]

Reads every design listed in DESIGNS from the local clones (FujiNet's fujinet-hardware and the
community repos under ~/dev/vendor/fujinet-community), collects the LCSC supplier numbers each design
gives (JLCPCB BOM export, the design's own BOM, or the LCSC field of the schematic's symbols),
asks JLCPCB's parts search for the stock and library class of each number, and writes
inventory.json and INVENTORY.md into the output folder. JLCPCB's answers are cached in
jlc_parts.json beside them (--refresh asks again). Nothing is changed in the sources."""
import csv, glob, json, os, re, subprocess, sys, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
VENDOR = os.path.expanduser("~/dev/vendor")
FN = os.path.join(VENDOR, "fujinet-org", "fujinet-hardware")
COM = os.path.join(VENDOR, "fujinet-community")
LOW_STOCK = 100          # fewer than this many in stock at JLCPCB counts as a sourcing problem

# (id, machine, repo folder, path in repo, format, rev, status)
# status: what the design's own README says about it; "superseded" for revisions an "Old" folder keeps.
FUJINET = "FujiNetWIFI/fujinet-hardware"
DESIGNS = [
    ("fn-atari-sio", "Atari 8-bit (SIO)", FN, "ATARI/FN32ROV-1.7.1", "DipTrace + Gerbers + P&P", "FN32ROV 1.7.1", "shipping (OSHWA US000651; the FujiNet sold today)"),
    ("fn-atari-sio-1.7", "Atari 8-bit (SIO)", FN, "ATARI/Old-Versions/FN32ROV-1.7", "DipTrace + Gerbers", "FN32ROV 1.7", "superseded by 1.7.1"),
    ("fn-atari-sio-1.6", "Atari 8-bit (SIO)", FN, "ATARI/Old-Versions/FN32ROV-1.6", "DipTrace + Gerbers", "FN32ROV 1.6", "superseded"),
    ("fn-atari-sio-1.5", "Atari 8-bit (SIO)", FN, "ATARI/Old-Versions/FN32ROV-1.5-Q24", "DipTrace + Gerbers", "FN32ROV 1.5-Q24", "superseded"),
    ("fn-atari-sio-1.3", "Atari 8-bit (SIO)", FN, "ATARI/Old-Versions/FN32ROV-1.3-Q24", "DipTrace + Gerbers", "FN32ROV 1.3-Q24", "superseded"),
    ("fn-atari-sio-1.0", "Atari 8-bit (SIO)", FN, "ATARI/Old-Versions/FN32ROV-1.0", "DipTrace + Gerbers", "FN32ROV 1.0", "superseded"),
    ("fn-atari-576nuc", "Atari 576NUC+ (internal add-on)", FN, "ATARI/FujiNet-576NUC", "Gerbers + PDF schematic + PDF BOM", "V1.6", "released 2022 (add-on for the 576NUC+)"),
    ("fn-atari-devkit-shield", "Atari 8-bit (SIO), DIY", FN, "ATARI/fujinet-devkit-shield", "KiCad (+ legacy .sch)", "shield", "released (THT kit around an Espressif devkit)"),
    ("fn-apple2", "Apple II (SmartPort)", FN, "AppleII/FujiApple-Rev1.1", "DipTrace + Gerbers + P&P", "FujiApple Rev1.1", "shipping"),
    ("fn-apple2-devkit-combo", "Apple II (SmartPort / IDC-20)", FN, "AppleII/FujiApple-DevKit-Combo-Rev1", "KiCad", "DevKit Combo Rev1", "released (DIY)"),
    ("fn-apple2-devkit-idc20", "Apple II (IDC-20 disk card)", FN, "AppleII/FujiApple-DevKit-IDC-20-Rev1", "KiCad", "DevKit IDC-20 Rev1", "released (DIY)"),
    ("fn-apple2-devkit-sp", "Apple II (SmartPort)", FN, "AppleII/FujiApple-DevKit-SmartPort-Rev1", "KiCad", "DevKit SmartPort Rev1", "released (DIY)"),
    ("fn-apple2-db19m", "Apple II adapter DB-19 male to IDC-20", FN, "AppleII/DB-19M-Adapter-Male-Rev1", "KiCad", "Rev1", "released"),
    ("fn-apple2-db19f", "Apple II adapter DB-19 female", FN, "AppleII/DB-19M-Adapter-Female-Rev1.1", "DipTrace", "Rev1.1", "released"),
    ("fn-apple3-idc26", "Apple III adapter IDC-26 to IDC-20", FN, "AppleIII/IDC-26-Adapter-Rev1", "KiCad", "Rev1", "released"),
    ("fn-apple2-rev1", "Apple II (SmartPort)", FN, "AppleII/Old/FujiApple-Rev1", "DipTrace", "FujiApple Rev1", "superseded by Rev1.1"),
    ("fn-apple2-rev00", "Apple II (SmartPort)", FN, "AppleII/Old/FujiApple-Rev00", "DipTrace", "FujiApple Rev00", "superseded (dev board)"),
    ("fn-apple2-rev000", "Apple II (SmartPort)", FN, "AppleII/Old/FujiApple-Rev000", "DipTrace", "FujiApple Rev000", "superseded (dev board)"),
    ("fn-mac68k", "Mac 68k (floppy port)", FN, "Apple-Mac-68k/Apple-68k-FujiNet-Rev0", "KiCad", "Rev0", "prototype"),
    ("fn-lynx", "Atari Lynx (ComLynx)", FN, "ATARI-Lynx/FNLYNX-Rev0", "DipTrace", "FNLYNX Rev0", "prototype (three boards made)"),
    ("fn-lynx-devkit", "Atari Lynx (ComLynx), DIY", FN, "ATARI-Lynx/FNLYNX-MINIMAL-DEVKIT", "DipTrace schematic only", "minimal devkit", "schematic only, no board"),
    ("fn-coco", "Tandy CoCo (cartridge)", FN, "Coco/CoCo-FujiNet-Rev0000", "KiCad", "Rev0000", "current"),
    ("fn-coco-rev000", "Tandy CoCo (cartridge)", FN, "Coco/CoCo-FujiNet-Rev000", "KiCad", "Rev000", "superseded by Rev0000"),
    ("fn-coco-rev00", "Tandy CoCo (serial)", FN, "Coco/Old/CoCo-FujiNet-Rev00", "KiCad", "Rev00", "superseded (needs rework wire)"),
    ("fn-coco-rev0", "Tandy CoCo (serial)", FN, "Coco/Old/CoCo-FujiNet-Rev0", "KiCad", "Rev0", "superseded (needs rework wire)"),
    ("fn-coco-dragon", "Dragon 32/64 adapter for CoCo Rev0000", FN, "Coco/CoCo-FujiNet-Dragon-Adapter", "Gerbers (EasyEDA) + PDF schematic", "adapter", "released"),
    ("fn-adam", "Coleco ADAM (AdamNet)", FN, "Coleco-ADAM/ADAM-FujiNet-v1.0", "DipTrace", "v1.0", "shipping"),
    ("fn-rs232", "RS-232 (PC / MS-DOS)", FN, "RS232/RS232-Rev1b", "DipTrace + Gerbers + P&P", "Rev1b", "released"),
    ("fn-rs232-rev1", "RS-232 (PC / MS-DOS)", FN, "RS232/RS232-Rev1", "DipTrace + Gerbers + P&P", "Rev1", "superseded by Rev1b"),
    ("fn-rs232-rev0", "RS-232", FN, "RS232/Old/RS232-Rev0", "DipTrace", "Rev0", "superseded prototype"),
    ("fn-rs232-rev000", "RS-232", FN, "RS232/Old/RS232-Rev000", "DipTrace", "Rev000", "superseded prototype"),
    ("fn-rc2014", "RC2014 (Z80 bus)", FN, "RC2014/rev-0.3", "Gerbers (EasyEDA) + PDF schematic", "rev 0.3", "early prototype (README: WIP)"),
    ("fn-msx", "MSX (cartridge)", FN, "MSX/Prototype-2", "KiCad schematic only", "Prototype-2", "schematic only, no board"),
    ("fn-h89", "Heathkit H89", FN, "H89", "PDF schematic only", "v1.28", "schematic only, no board"),
    ("fn-2600", "Atari 2600 (cartridge, Fujiversal)", FN, "ATARI-2600/Fujiversal-Atari2600-Rev1", "KiCad", "Rev1", "not built (README)"),
    ("fn-2600-pluscart", "Atari 2600 (FujiPlusCart)", FN, "ATARI-2600/FujiPlusCart-Prototype", "Gerbers + BOM", "proto0", "prototype with bodge wires"),
    ("fn-5200", "Atari 5200 (cartridge, Fujiversal)", FN, "ATARI-5200/FujiNet-5200-Rev0", "KiCad", "Rev0", "built by JLCPCB and working (README 2026-11-30)"),
    ("fn-7800", "Atari 7800 (cartridge, Fujiversal)", FN, "ATARI-7800/FujiNet-7800-Rev0", "KiCad", "Rev0", "not built (README)"),
    ("fn-astrocade", "Bally Astrocade (cartridge, Fujiversal)", FN, "Astrocade/rev0", "KiCad", "Rev0", "not stated"),
    ("fn-coleco", "ColecoVision / ADAM slot (cartridge, Fujiversal)", FN, "ColecoVision/FujiNet-ColecoVision-Rev0", "KiCad", "Rev0", "not built (README)"),
    ("fn-arcadia", "Emerson Arcadia 2001 (cartridge, Fujiversal)", FN, "Emerson-Arcadia/FujiNet-Arcadia-Rev0", "KiCad", "Rev0", "not built (README)"),
    ("fn-channelf", "Fairchild Channel F (cartridge, Fujiversal)", FN, "Fairchild-Channel-F/FujiNet-ChannelF-Rev0", "KiCad", "Rev0", "not built (README)"),
    ("fn-isa", "IBM PC/XT/AT (8-bit ISA, Fujiversal)", FN, "IBM-PC/FujiNet-ISA-Rev0", "KiCad", "Rev0", "designed, not built (README)"),
    ("fn-pcjr", "IBM PCjr (sidecar, Fujiversal)", FN, "IBM-PC/FujiNet-PCjr-Rev0", "KiCad", "Rev0", "not built (README)"),
    ("fn-intv", "Intellivision (Inty-FujiCard)", FN, "INTV/Inty-FujiCard", "KiCad (converted from Yannick Erb's EasyEDA design)", "PCB v1.1", "built (Yannick Erb's production design)"),
    ("fn-intv-rev0", "Intellivision (cartridge, Fujiversal)", FN, "INTV/attic/FujiNet-INTV-Rev0", "KiCad", "Rev0", "attic (replaced by Inty-FujiCard)"),
    ("fn-o2", "Magnavox Odyssey 2 / Videopac (cartridge, Fujiversal)", FN, "Magnavox-Odyssey2/FujiNet-O2-Rev0", "KiCad", "Rev0", "not built (README)"),
    ("fn-nes", "NES (Game Pak, Fujiversal)", FN, "NES/FujiNet-NES-Rev0", "KiCad", "Rev0", "not built (README)"),
    ("fn-c1p", "OSI Challenger 1P (Fujiversal)", FN, "OSI-Challenger-1P/FujiNet-C1P-Rev0", "KiCad", "Rev0", "not built (README)"),
    ("fn-studio2", "RCA Studio II (cartridge, Fujiversal)", FN, "RCA-Studio-II/FujiNet-StudioII-Rev0", "KiCad", "Rev0", "not built (README)"),
    ("fn-sms", "Sega Master System (cartridge, Fujiversal)", FN, "SMS/FujiNet-SMS-Rev0", "KiCad", "Rev0", "not built (README)"),
    ("fn-trs80m1", "TRS-80 Model I (Fujiversal)", FN, "TRS-80-Model-I/FujiNet-TRS80M1-Rev0", "KiCad", "Rev0", "not built (README)"),
    # Community designs
    ("c-devkit-shield", "Atari 8-bit (SIO), DIY", os.path.join(COM, "djtersteegc__fujinet-devkit-shield"), "", "KiCad (+ legacy .sch)", "shield", "released; same design as FujiNet's copy"),
    ("c-apple2-hw", "Apple II (FujiApple DevKits + DB-19 adapter)", os.path.join(COM, "djtersteegc__fujinet-appleii-hardware"), "", "KiCad", "Rev1", "released; same designs as FujiNet's copies"),
    ("c-mac68k", "Mac 68k", os.path.join(COM, "djtersteegc__Apple-68k-FujiNet"), "Apple-68k-FujiNet-Rev0", "KiCad", "Rev0", "prototype; same design as FujiNet's copy"),
    ("c-adam-devkit-mini", "Coleco ADAM, DIY", os.path.join(COM, "djtersteegc__fujinet-adam-hardware"), "fujinet-adam-devkit-mini", "KiCad", "devkit mini", "released (DIY)"),
    ("c-adam-devkit-smd", "Coleco ADAM", os.path.join(COM, "djtersteegc__fujinet-adam-hardware"), "fujinet-adam-devkit-smd", "KiCad", "devkit SMD", "released"),
    ("c-smartportsd-smd", "Apple II SmartPortSD (not FujiNet; sibling device)", os.path.join(COM, "djtersteegc__smartportsd"), "smartport-smd", "KiCad", "SMD", "shipping (community)"),
    ("c-smartportsd-nano", "Apple II SmartPortSD nano shield", os.path.join(COM, "djtersteegc__smartportsd"), "smartportsd-nano-shield", "KiCad (legacy .sch)", "nano shield", "released"),
    ("c-db19m-hexbus", "Apple II adapter DB-19 male", os.path.join(COM, "hexbus__DB-19M-Adapter-Male-Rev1"), "", "KiCad", "Rev1 (fork)", "fork of FujiNet's Rev1"),
    ("c-fujiversal-bus", "Fujiversal bus prototype (generic)", os.path.join(COM, "FozzTexx__fujiversal-pcb-prototype"), "Bus-proto", "KiCad", "v1", "prototype"),
    ("c-fujiversal-coco", "Fujiversal CoCo adapter", os.path.join(COM, "FozzTexx__fujiversal-pcb-prototype"), "CoCo-adapter", "KiCad", "proto", "prototype"),
    ("c-fujiversal-msx", "Fujiversal MSX adapter", os.path.join(COM, "FozzTexx__fujiversal-pcb-prototype"), "MSX-adapter", "KiCad", "proto", "prototype"),
    ("c-xebook-sd", "Atari XEBook FujiNet SD daughter board", os.path.join(COM, "sideburn__fujinet-xebook-sd-kicad"), "", "KiCad + Gerbers", "1.2", "built (as-built 1.0 JLCPCB set kept)"),
    ("c-xebook-led", "Atari XEBook FujiNet LED daughter board", os.path.join(COM, "sideburn__fujinet-xebook-led-kicad"), "", "KiCad + Gerbers", "1.2", "released"),
    ("c-xebook-buttons", "Atari XEBook button bar", os.path.join(COM, "sideburn__xebook-buttonbar-kicad"), "", "KiCad + Gerbers", "1.1", "released"),
    ("c-tfr9-hat-40c", "TFR/9 6809 SBC FujiNet hat", os.path.join(COM, "strickyak__tfr9"), "hat-fuji-40c", "KiCad", "40c", "not stated"),
    ("c-tfr9-hat-41d", "TFR/9 6809 SBC FujiNet hat", os.path.join(COM, "strickyak__tfr9"), "hat-fuji-41d", "KiCad", "41d", "not stated"),
    ("c-fn20k", "FujiNet on Tang Nano 20K (Z80 machines)", os.path.join(COM, "ThatOldNerd__FujiNet_20K"), "Hardware/FujiNet_5.0", "KiCad", "5.0", "draft (README)"),
    ("c-fn20k-msx", "FujiNet 20K MSX adapter", os.path.join(COM, "ThatOldNerd__FujiNet_20K"), "Adapters/MSX Adapter", "KiCad", "-", "draft"),
    ("c-fn20k-trs80", "FujiNet 20K TRS-80 adapter", os.path.join(COM, "ThatOldNerd__FujiNet_20K"), "Adapters/TRS80 Adapter", "KiCad", "-", "draft"),
    ("c-fn20k-ts2068", "FujiNet 20K TS 2068 adapter", os.path.join(COM, "ThatOldNerd__FujiNet_20K"), "Adapters/TS 2068 Adapter", "KiCad", "-", "draft"),
    ("c-fn20k-zx", "FujiNet 20K ZX Spectrum adapter", os.path.join(COM, "ThatOldNerd__FujiNet_20K"), "Adapters/ZX Spectrum Adapter", "KiCad", "-", "draft"),
    ("c-nio-a500-r5", "Amiga 500 (FujiNet NIO, integrated)", os.path.join(COM, "fujinet-nio__fujinet-nio-hardware"), "amiga/integrated-a500-r5", "KiCad", "r5", "in review (candidates in repo)"),
    ("c-nio-a500-r4", "Amiga 500 (FujiNet NIO, integrated)", os.path.join(COM, "fujinet-nio__fujinet-nio-hardware"), "amiga/integrated-a500-r4", "KiCad", "r4", "superseded by r5"),
    ("c-nio-zorro", "Amiga Zorro breakout (NIO prototyping)", os.path.join(COM, "fujinet-nio__fujinet-nio-hardware"), "amiga/prototyping-board/kicad", "KiCad", "-", "prototyping aid"),
    ("c-xebook-main", "Atari XL/XE (FN32ROV board for the XEBook)", os.path.join(COM, "sideburn__fujinet-xebook-kicad"), "", "KiCad + Gerbers + JLCPCB BOM/CPL", "1.2", "prototype (1.0 fabricated; README: not yet tested)"),
    ("c-meatloaf-1.1d", "Commodore IEC (Meatloaf carrier for an ESP32-S3 devkit)", os.path.join(COM, "LeshanDaFo__Meatloaf-Hardware-ClausS"), "Hardware/PCB-v1.1d/KiCad", "KiCad + Gerbers + BOM/positions", "v1.1d", "current (USB-C, W5500 module); not stated as tested"),
    ("c-meatloaf-1.1b", "Commodore IEC (Meatloaf carrier)", os.path.join(COM, "LeshanDaFo__Meatloaf-Hardware-ClausS"), "Hardware/PCB-v1.1b/KiCad", "KiCad + Gerbers + BOM/positions", "v1.1b", "prototype assembled and tested (README)"),
    ("c-meatloaf-1.1a", "Commodore IEC (Meatloaf carrier)", os.path.join(COM, "LeshanDaFo__Meatloaf-Hardware-ClausS"), "Hardware/PCB-v1.1a/KiCad", "KiCad + Gerbers + BOM/positions", "v1.1a", "superseded"),
    ("c-meatloaf-1.0", "Commodore IEC (Meatloaf carrier)", os.path.join(COM, "LeshanDaFo__Meatloaf-Hardware-ClausS"), "Hardware/PCB-v1.0/KiCad", "KiCad + Gerbers + BOM/positions", "v1.0", "superseded (untested per README)"),
    ("c-mecb", "MECB bus (6809/68000/Z80/8088 SBCs)", os.path.join(COM, "epaell__MECB"), "MECB_Fujinet", "KiCad + Gerbers + WinCUPL", "v1.1", "probably built (drivers and boot images ship)"),
    ("c-pirto2", "Intellivision PiRTO II multicart (Minty firmware runs FujiNet on it)", os.path.join(COM, "aotta__PiRTOII"), "PCB", "KiCad", "II", "shipping (community)"),
]

def git(repo, *args):
    try:
        return subprocess.run(["git", "-C", repo] + list(args), capture_output=True, text=True).stdout.strip()
    except OSError:
        return ""

def repo_name(repo):
    url = git(repo, "remote", "get-url", "origin")
    m = re.search(r"github\.com[/:]([^/]+/[^/.]+)", url)
    return m.group(1) if m else url

CNUM = re.compile(r"\bC\d{3,9}\b")

def bom_from_csv(path):
    """{lcsc: qty} from a BOM file that has an LCSC/JLCPCB column; None if it has none."""
    with open(path, newline="", encoding="utf-8", errors="replace") as f:
        rows = list(csv.reader(f))
    if not rows:
        return None
    head = [h.strip().lower() for h in rows[0]]
    col = next((i for i, h in enumerate(head) if "lcsc" in h or "jlc" in h), None)
    if col is None:
        return None
    qcol = next((i for i, h in enumerate(head) if h in ("qty", "quantity")), None)
    dcol = next((i for i, h in enumerate(head) if h in ("designator", "references", "refdes", "reference")), None)
    out, missing = {}, 0
    for r in rows[1:]:
        if len(r) <= col:
            continue
        nums = CNUM.findall(r[col])
        if qcol is not None and qcol < len(r) and r[qcol].strip().isdigit():
            q = int(r[qcol])
        elif dcol is not None and dcol < len(r):
            q = len([x for x in re.split(r"[,\s]+", r[dcol]) if x])
        else:
            q = 1
        if not nums:
            missing += q
        for n in nums[:1]:
            out[n] = out.get(n, 0) + q
    return out, missing

def bom_from_sch(folder):
    """{lcsc: qty} from the LCSC fields of the schematic symbols in folder (designators de-duplicated)."""
    seen, out, missing = {}, {}, 0
    for path in glob.glob(os.path.join(folder, "*.kicad_sch")):
        text = open(path, encoding="utf-8", errors="replace").read()
        for blk in re.split(r"\n\t\(symbol\n", text)[1:]:
            ref = re.search(r'\(property "Reference" "([^"]+)"', blk)
            if not ref or ref.group(1).startswith("#"):
                continue
            if re.search(r"\(in_bom no\)|\(dnp yes\)", blk):
                continue
            m = re.search(r'\(property "LCSC[^"]*" "([^"]*)"', blk) or re.search(r'\(property "JLC[^"]*" "([^"]*)"', blk)
            seen[ref.group(1)] = CNUM.findall(m.group(1)) if m else []
    for ref, nums in seen.items():
        if nums:
            out[nums[0]] = out.get(nums[0], 0) + 1
        elif not re.match(r"^(TP|H|MH|FID|LOGO|G|JP|NT)\d", ref):
            missing += 1
    return (out, missing) if seen else None

def bom_for(folder):
    cands = sorted(glob.glob(os.path.join(folder, "exports", "jlcpcb", "BOM-JLCPCB.csv")))
    cands += sorted(p for p in glob.glob(os.path.join(folder, "*.csv")) if "bom" in os.path.basename(p).lower())
    for p in cands:
        r = bom_from_csv(p)
        if r is not None:
            return r + (os.path.relpath(p, folder),)
    r = bom_from_sch(folder)
    if r is not None:
        return r + ("schematic LCSC fields",)
    return {}, None, None

def jlc_lookup(num):
    req = urllib.request.Request(
        "https://jlcpcb.com/api/overseas-pcb-order/v1/shoppingCart/smtGood/selectSmtComponentList",
        data=json.dumps({"keyword": num, "currentPage": 1, "pageSize": 10}).encode(),
        headers={"Content-Type": "application/json", "User-Agent": "Mozilla/5.0"})
    with urllib.request.urlopen(req, timeout=30) as r:
        data = json.load(r)
    for c in ((data.get("data") or {}).get("componentPageInfo") or {}).get("list") or []:
        if c.get("componentCode") == num:
            price = (c.get("componentPrices") or [{}])[0].get("productPrice")
            return {"found": True, "stock": c.get("stockCount", 0), "class": c.get("componentLibraryType"),
                    "model": c.get("componentModelEn"), "package": c.get("componentSpecificationEn"),
                    "price1": price, "preferred": bool(c.get("preferredComponentFlag"))}
    return {"found": False}

def main():
    out = os.path.join(ROOT, "hardware", "fujinet-family")
    args = sys.argv[1:]
    refresh = "--refresh" in args
    if "--out" in args:
        out = args[args.index("--out") + 1]
    os.makedirs(out, exist_ok=True)
    cache_path = os.path.join(out, "jlc_parts.json")
    cache = json.load(open(cache_path)) if os.path.exists(cache_path) and not refresh else {"parts": {}}
    rows = []
    for did, machine, repo, sub, fmt, rev, status in DESIGNS:
        folder = os.path.join(repo, sub) if sub else repo
        if not os.path.isdir(folder):
            rows.append(dict(id=did, machine=machine, missing_folder=True, path=sub))
            continue
        commit = git(repo, "log", "-1", "--format=%h %cs", "--", sub or ".")
        boards = sorted(os.path.relpath(p, folder) for p in glob.glob(os.path.join(folder, "*.kicad_pcb")))
        kver = ""
        for p in boards[:1]:
            m = re.search(r"\(version (\d+)\)", open(os.path.join(folder, p), errors="replace").read(400))
            kver = m.group(1) if m else ""
        parts, missing, bomsrc = bom_for(folder)
        rows.append(dict(id=did, machine=machine, repo=repo_name(repo), path=sub, commit=commit, format=fmt,
                         kicad_file_version=kver, boards=boards, rev=rev, status=status,
                         lcsc=parts, parts_without_lcsc=missing, bom_source=bomsrc))
    nums = sorted({n for r in rows for n in r.get("lcsc", {})})
    todo = [n for n in nums if n not in cache["parts"]]
    for i, n in enumerate(todo):
        try:
            cache["parts"][n] = jlc_lookup(n)
        except Exception as e:  # network trouble: leave it unknown and say so
            cache["parts"][n] = {"found": None, "error": str(e)[:120]}
        if i % 20 == 19:
            json.dump(cache, open(cache_path, "w"), indent=1, sort_keys=True)
        time.sleep(0.25)
    if todo:
        cache["read"] = time.strftime("%Y-%m-%d", time.gmtime())
    json.dump(cache, open(cache_path, "w"), indent=1, sort_keys=True)
    for r in rows:
        probs = []
        for n, q in sorted(r.get("lcsc", {}).items()):
            p = cache["parts"].get(n, {})
            if p.get("found") is False:
                probs.append(f"{n} not listed")
            elif p.get("found") is None:
                probs.append(f"{n} unknown")
            elif p["stock"] < max(LOW_STOCK, 5 * q):
                probs.append(f"{n} ({p.get('model')}) stock {p['stock']}")
        r["sourcing_problems"] = probs
        r["extended_parts"] = sum(1 for n in r.get("lcsc", {}) if cache["parts"].get(n, {}).get("class") == "expand")
    json.dump({"stock_read": cache.get("read"), "designs": rows}, open(os.path.join(out, "inventory.json"), "w"), indent=1)
    write_md(out, rows, cache.get("read"))

def write_md(out, rows, read):
    L = ["# FujiNet-family board designs", "",
         "Generated by `tools/fujinet_family_inventory.py` from the local clones. One row per board design.",
         f"JLCPCB stock read {read}. A sourcing problem is a supplier number JLCPCB does not list, or",
         f"with fewer than {LOW_STOCK} (or five boards' worth) in stock. \"No supplier numbers\" means the design names",
         "none, so every part needs choosing.", "",
         "| Id | Machine | Source (repo / path, commit) | Format | Rev | Status | LCSC lines | Without LCSC | Sourcing problems |",
         "| --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
    for r in rows:
        if r.get("missing_folder"):
            L.append(f"| {r['id']} | {r['machine']} | (folder missing: {r['path']}) | | | | | | |")
            continue
        src = f"{r['repo']} / `{r['path'] or '.'}`, {r['commit']}"
        fmt = r["format"] + (f" (file v{r['kicad_file_version']})" if r["kicad_file_version"] else "")
        n = len(r["lcsc"])
        miss = "-" if r["bom_source"] is None else str(r["parts_without_lcsc"])
        probs = "; ".join(r["sourcing_problems"]) or ("no supplier numbers" if r["bom_source"] is None else "none")
        L.append(f"| {r['id']} | {r['machine']} | {src} | {fmt} | {r['rev']} | {r['status']} | {n} | {miss} | {probs} |")
    open(os.path.join(out, "INVENTORY.md"), "w").write("\n".join(L) + "\n")

if __name__ == "__main__":
    main()
