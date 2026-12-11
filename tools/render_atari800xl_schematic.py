#!/usr/bin/env python3
"""Render the Atari 800XL schematic sheets in fujibench's own colors.

usage: render_atari800xl_schematic.py [--style dark|blueprint|paper] [--out DIR] [--png WIDTH] [--pages N,N]

Writes one SVG per sheet (and a PNG beside it with --png) to docs/media/atari800xl-schematic/ unless
--out says otherwise. The colors are ours: a color theme is written to a private settings directory
for the run and the sheets are exported with it, so no stock palette and no settings of the person
running it are used. The page frame and title block are hardware/atari800xl/fujibench.kicad_wks."""
import json, os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
SCH = os.path.join(ROOT, "hardware", "atari800xl", "atari800xl.kicad_sch")

#            background  wire       outline    body fill  text       pin text   flags      supply     notes      frame      junction   bus accent
STYLES = {
    "dark":      ("#0d1117", "#58a6ff", "#f0a35e", "#161b22", "#d7dde5", "#9aa7b4", "#7ee0c3", "#ff7b72", "#8b949e", "#3d4856", "#58a6ff", "#d2a8ff"),
    "blueprint": ("#0b2a5b", "#ffffff", "#ffffff", "#0b2a5b", "#e8f0ff", "#c5d6f5", "#ffffff", "#ffe08a", "#a9c4f2", "#7fa3df", "#ffffff", "#ffe08a"),
    "paper":     ("#f6f3ea", "#111111", "#111111", "#f6f3ea", "#111111", "#333333", "#b3261e", "#111111", "#555555", "#111111", "#111111", "#b3261e"),
}

def theme(name):
    bg, wire, outline, body, text, pintext, flag, supply, note, frame, junction, bus = STYLES[name]
    s = {"anchor": wire, "aux_items": frame, "background": bg, "brightened": flag, "bus": bus, "bus_junction": bus,
         "component_body": body, "component_outline": outline, "cursor": text, "dnp_marker": supply, "erc_error": supply,
         "erc_exclusion": note, "erc_warning": supply, "excluded_from_sim": note, "fields": text, "grid": frame, "grid_axes": frame,
         "hidden": note, "hovered": flag, "junction": junction, "label_global": flag, "label_hier": flag, "label_local": text,
         "netclass_flag": note, "no_connect": wire, "note": note, "note_background": bg, "op_currents": note, "op_voltages": note,
         "page_limits": frame, "pin": outline, "pin_name": pintext, "pin_number": pintext, "private_note": note, "reference": text,
         "rule_area": note, "shadow": bg, "sheet": outline, "sheet_background": body, "sheet_fields": text, "sheet_filename": note,
         "sheet_label": flag, "sheet_name": text, "value": pintext, "wire": wire, "worksheet": pintext if name != "paper" else frame, "power": supply,
         "override_item_colors": True}
    return {"meta": {"name": "fujibench-" + name, "version": 5}, "schematic": s}

def main():
    a = sys.argv[1:]
    opt = lambda k, d=None: a[a.index(k) + 1] if k in a else d
    style = opt("--style", "dark")
    out = os.path.abspath(opt("--out", os.path.join(ROOT, "docs", "media", "atari800xl-schematic")))
    os.makedirs(out, exist_ok=True)
    with tempfile.TemporaryDirectory() as cfg:
        colors = os.path.join(cfg, "kicad", "10.0", "colors"); os.makedirs(colors)
        json.dump(theme(style), open(os.path.join(colors, "fujibench-%s.json" % style), "w"), indent=1)
        env = dict(os.environ, KICAD_CONFIG_HOME=os.path.join(cfg, "kicad"), XDG_CONFIG_HOME=cfg)
        with tempfile.TemporaryDirectory() as tmp:
            cmd = ["kicad-cli", "sch", "export", "svg", "--theme", "fujibench-" + style, "-o", tmp, SCH]
            if opt("--pages"): cmd[4:4] = ["--pages", opt("--pages")]
            r = subprocess.run(cmd, env=env, capture_output=True, text=True)
            names = sorted(os.listdir(tmp))
            if not names: sys.exit("export failed: " + r.stdout + r.stderr)
            for n in names:
                # file names: atari800xl-<sheet>.svg, lower case, words joined by "-"
                stem = re.sub(r"[^a-z0-9]+", "-", n[:-4].lower()).strip("-")
                if stem == "atari800xl": stem = "atari800xl-index"
                svg = open(os.path.join(tmp, n)).read()
                svg = re.sub(r"<title>.*?</title>", "<title>ATARI 800XL MAIN BOARD (C061852) - fujibench.com</title>", svg, flags=re.S)
                svg = re.sub(r"<desc>.*?</desc>", "<desc>fujibench.com</desc>", svg, flags=re.S)
                svg = re.sub(r"<!--.*?-->", "", svg, flags=re.S)
                dst = os.path.join(out, stem + ".svg")
                open(dst, "w").write(svg)
                if opt("--png"):
                    subprocess.run(["rsvg-convert", "-w", opt("--png"), "-b", STYLES[style][0], dst, "-o", dst[:-4] + ".png"], check=True)
                print(dst)

if __name__ == "__main__":
    main()
