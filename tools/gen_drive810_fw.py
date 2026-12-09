#!/usr/bin/env python3
"""Assemble the 810 drive firmware and write it as roms/drive810_fw.c.

    python3 tools/gen_drive810_fw.py            # regenerate
    python3 tools/gen_drive810_fw.py --check    # fail if roms/drive810_fw.c is out of date
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from asm6502 import assemble, AsmError  # noqa: E402

SRC = os.path.join(ROOT, "firmware", "drive810", "drive810.asm")
OUT = os.path.join(ROOT, "roms", "drive810_fw.c")


def render(image):
    lines = [
        "/*",
        " * drive810_fw.c - firmware for the Atari 810 disk drive side board (2 KB, $0800-$0FFF).",
        " *",
        " * Generated from firmware/drive810/drive810.asm by tools/gen_drive810_fw.py.",
        " * Do not edit; change the source and regenerate.",
        " */",
        "#include \"atari800_roms.h\"",
        "",
        "const uint8_t rom_drive810_fw[0x800] = {",
    ]
    for i in range(0, len(image), 16):
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in image[i:i + 16]) + ",")
    lines.append("};")
    return "\n".join(lines) + "\n"


def main():
    try:
        image, _, _ = assemble(open(SRC).read(), 0x0800, 0x800)
    except AsmError as e:
        sys.exit(f"{SRC}: {e}")
    text = render(image)
    if "--check" in sys.argv:
        current = open(OUT).read() if os.path.exists(OUT) else ""
        if current != text:
            sys.exit("roms/drive810_fw.c is out of date: run tools/gen_drive810_fw.py")
        print("roms/drive810_fw.c is up to date")
        return
    open(OUT, "w").write(text)
    print(f"wrote {os.path.relpath(OUT, ROOT)}")


if __name__ == "__main__":
    main()
