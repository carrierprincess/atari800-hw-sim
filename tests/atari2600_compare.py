#!/usr/bin/env python3
"""atari2600_compare.py - the 2600 block's TIA dots against Stella's, frame by frame.

    atari2600_compare.py OURS_PREFIX STELLA_PREFIX FIRST LAST SHIFT PALETTE_SRC SHOTS NAME [MOVE_A MOVE_B]

OURS_PREFIX_<n+SHIFT>.idx (tests/blocks/atari2600_test.c: lines from VSYNC being set) is compared
with STELLA_PREFIX_<n>.tia.idx (Stella's TIA frame buffer: lines from its ystart) for n from
FIRST to LAST. Stella's picture starts at the 23rd line after VSYNC is cleared and VSYNC lasts
three lines, so its line 0 is our line 26; the offset is searched and reported, not assumed.

Writes into SHOTS, for the last frame: NAME_side_by_side.png (our dots, Stella's picture, our
television's picture), drawn with Stella's own NTSC palette read from its source (PALETTE_SRC,
src/common/PaletteHandler.cxx), and NAME_diff.png if any dot differs. With MOVE_A and MOVE_B
(two of our frames) it also counts the dots that differ between them: the joystick's work.
Exit status 0 only when every frame compared is identical."""
import os
import re
import sys

from PIL import Image


def load(path):
    with open(path, "rb") as f:
        d = f.read()
    nl = d.index(b"\n")
    w, h = map(int, d[:nl].split())
    return w, h, d[nl + 1:]


def palette(src):
    text = open(src).read()
    m = re.search(r"ourNTSCPalette\s*=\s*\{(.*?)\};", text, re.S)
    vals = [int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{6,8})", m.group(1))]
    pal = [0] * 256
    for i, v in enumerate(vals[:128]):
        pal[2 * i] = pal[2 * i + 1] = v & 0xFFFFFF
    return pal


def dots_image(px, w, h, pal):
    img = Image.new("RGB", (w, h))
    img.putdata([(pal[c] >> 16 & 255, pal[c] >> 8 & 255, pal[c] & 255) for c in px])
    return img


def main():
    ours, st, first, last, shift, palsrc, shots, name = sys.argv[1:9]
    first, last, shift = int(first), int(last), int(shift)
    pal = palette(palsrc)
    compared = differ = 0
    offset = None
    last_pair = None
    for n in range(first, last + 1):
        sp, op = "%s_%05d.tia.idx" % (st, n), "%s_%05d.idx" % (ours, n + shift)
        if not (os.path.exists(sp) and os.path.exists(op)):
            print("missing frame %d (%s or %s)" % (n, sp, op))
            differ += 1
            continue
        sw, sh, s = load(sp)
        ow, oh, o = load(op)
        if offset is None:
            best = None
            for off in range(0, oh - sh + 1):
                d = sum(1 for i in range(0, sh * sw, 7) if o[off * ow + i] != s[i])
                if best is None or d < best[0]:
                    best = (d, off)
            offset = best[1]
        if offset + sh > oh:
            print("frame %d: ours has %d lines, Stella's picture needs %d" % (n, oh, offset + sh))
            differ += 1
            continue
        d = sum(1 for i in range(sh * sw) if o[offset * ow + i] != s[i])
        compared += 1
        if d:
            differ += 1
            print("Stella frame %d / ours %d: %d of %d dots differ" % (n, n + shift, d, sh * sw))
        last_pair = (n, sw, sh, s, ow, o)
    print("%d frames compared, Stella's line 0 at our line %s; %d differ" % (compared, offset, differ))
    if last_pair:
        n, sw, sh, s, ow, o = last_pair
        mine = dots_image(o[offset * ow:(offset + sh) * ow], sw, sh, pal)
        theirs = dots_image(s, sw, sh, pal)
        tv_path = "%s_%05d_tv.png" % (ours, n + shift)
        parts = [mine.resize((sw * 3, sh * 2), Image.NEAREST), theirs.resize((sw * 3, sh * 2), Image.NEAREST)]
        if os.path.exists(tv_path):
            tv = Image.open(tv_path).convert("RGB")
            parts.append(tv.resize((sw * 3, sw * 3 * 3 // 4)))  # the set's screen is 4:3
        H = max(p.height for p in parts)
        out = Image.new("RGB", (sum(p.width for p in parts) + 16 * (len(parts) - 1), H))
        x = 0
        for p in parts:
            out.paste(p, (x, 0))
            x += p.width + 16
        out.save(os.path.join(shots, "%s_side_by_side.png" % name))
        bad = [i for i in range(sh * sw) if o[offset * ow + i] != s[i]]
        if bad:
            dimg = theirs.point(lambda v: v // 3)
            for i in bad:
                dimg.putpixel((i % sw, i // sw), (255, 255, 255))
            dimg.resize((sw * 3, sh * 2), Image.NEAREST).save(os.path.join(shots, "%s_diff.png" % name))
    if len(sys.argv) > 10:
        _, _, a = load("%s_%05d.idx" % (ours, int(sys.argv[9])))
        _, _, b = load("%s_%05d.idx" % (ours, int(sys.argv[10])))
        moved = sum(1 for x, y in zip(a, b) if x != y)
        print("joystick: %d dots differ between our frames %s and %s" % (moved, sys.argv[9], sys.argv[10]))
        if moved == 0:
            differ += 1
    return 0 if differ == 0 and compared else 1


if __name__ == "__main__":
    sys.exit(main())
