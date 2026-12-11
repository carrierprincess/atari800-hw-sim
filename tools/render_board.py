#!/usr/bin/env python3
"""Render a board file in the bench's board colors (data/board-themes.json), front or back.

    tools/render_board.py hardware/<board>/<board>.kicad_pcb out.svg [--back] [--png out.png] [--theme NAME]

Each layer is exported on its own in black and white by kicad-cli, recolored with a theme
color and stacked, so board pictures match the bench's own board view (default theme
"Fujibench Dark")."""
import json, os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
THEMES = os.path.join(HERE, "..", "data", "board-themes.json")

def theme(name):
    d = json.load(open(THEMES))
    name = name or d["default"]
    return next(t for t in d["themes"] if t["name"] == name)

def main():
    args = sys.argv[1:]
    back = "--back" in args
    png = args[args.index("--png") + 1] if "--png" in args else None
    skip = {png, args[args.index("--theme") + 1] if "--theme" in args else None}
    pcb, out = [a for a in args if not a.startswith("--") and a not in skip][:2]
    t = theme(args[args.index("--theme") + 1] if "--theme" in args else None)
    side = "B" if back else "F"
    other = "F" if back else "B"
    # bottom of the stack first
    cu = t["copper"]
    layers = [(f"{other}.Cu", cu["back"] if not back else cu["front"]),
              (f"{side}.Cu", cu["front"] if not back else cu["back"]),
              (f"{side}.Silkscreen", t["silk"]["back" if back else "front"]), ("Edge.Cuts", t["edge"])]
    groups, view = [], None
    with tempfile.TemporaryDirectory() as tmp:
        for name, color in layers:
            f = os.path.join(tmp, name.replace(".", "_") + ".svg")
            cmd = ["kicad-cli", "pcb", "export", "svg", "--mode-single", "--black-and-white",
                   "--exclude-drawing-sheet", "--page-size-mode", "2", "--drill-shape-opt", "2",
                   "-l", name, "-o", f, pcb]
            if back: cmd.insert(4, "--mirror")
            subprocess.run(cmd, check=True, capture_output=True)
            s = open(f).read()
            if view is None:
                view = re.search(r'<svg[^>]*>', s).group(0)
            body = s[s.index(">", s.index("<svg")) + 1: s.rindex("</svg>")]
            body = re.sub(r"#000000", color, body, flags=re.I)
            body = re.sub(r"#FFFFFF", t["padHole"], body, flags=re.I)  # drill holes
            groups.append(f'<g id="{name}">{body}</g>')
    w = re.search(r'viewBox="([^"]+)"', view).group(1).split()
    bg = (f'<rect x="{w[0]}" y="{w[1]}" width="{w[2]}" height="{w[3]}" fill="{t["background"]}"/>')
    svg = view + bg + "".join(groups) + "</svg>\n"
    open(out, "w").write(svg)
    if png:
        subprocess.run(["rsvg-convert", "-w", "2400", "-o", png, out], check=True)

if __name__ == "__main__":
    main()
