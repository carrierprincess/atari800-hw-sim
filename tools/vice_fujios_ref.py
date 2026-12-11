#!/usr/bin/env python3
"""VICE's references for a FujiOS cartridge image (fujios-c64.crt), for tests/blocks/c64_cart_test.c.

usage: vice_fujios_ref.py image.crt labels.lab palette.vpl outdir [boot_cycles]

Writes into outdir:
  entry.txt     the reset entry (the address in bank 0's reset vector) and VICE's clock at its first
                fetch, "ADDR CLOCK" in hex and decimal; then the console's KEY_GET, in hex
  boot.dots     VICE's picture boot_cycles (default 3000000) after that fetch, as VIC-II color
                numbers (tools/vice_shot_to_dots.py: colodore palette, no video filter)
  console.bin   screen memory $8000-$83E7 at the console's last wait for a key (KEY_GET) after
                CTRL-T on the hub and "PRINT 6*7" RETURN, given to the image through its own paste
                path (the keys under the KERNAL at $E000, the pointers at $24, put there by
                tracepoints at C64_GO, as the image's own tests/c64.py does)
  done          last, once all of them are there

The labels are the image's own (build/c64/common.lab beside it): C64_GO and KEY_GET."""
import os
import re
import subprocess
import sys

CYCLES_PER_SECOND = 985248
VICE = ["xvfb-run", "-a", "x64sc", "-default", "-silent", "+sound", "-sounddev", "dummy", "-warp"]


def labels(path):
    lab = {}
    for line in open(path):
        m = re.match(r"^00\t([0-9A-F]{4})\t([\w.]+)$", line.rstrip())
        if m:
            lab[m.group(2).lower()] = int(m.group(1), 16)
    return lab


def reset_vector(crt):
    """The reset vector in bank 0's high ROM: the EasyFlash starts in Ultimax mode, so $FFFC-$FFFD
    is read from ROMH, bank 0."""
    d = open(crt, "rb").read()
    if d[:16] != b"C64 CARTRIDGE   ":
        sys.exit("not a .crt image: " + crt)
    p = int.from_bytes(d[16:20], "big")
    while p + 16 <= len(d):
        if d[p:p + 4] != b"CHIP":
            sys.exit("bad CHIP packet at %d" % p)
        n = int.from_bytes(d[p + 4:p + 8], "big")
        bank = int.from_bytes(d[p + 10:p + 12], "big")
        load = int.from_bytes(d[p + 12:p + 14], "big")
        size = int.from_bytes(d[p + 14:p + 16], "big")
        if bank == 0 and load in (0xA000, 0xE000) and size == 0x2000:
            rom = d[p + 16:p + 16 + size]
            return rom[0x1FFC] | rom[0x1FFD] << 8
        p += n
    sys.exit("no bank 0 high ROM in " + crt)


def vice(crt, out, mon, cycles, shot=None):
    monfile = os.path.join(out, "mon.txt")
    with open(monfile, "w") as f:
        f.write("\n".join(mon) + "\n")
    log = os.path.join(out, "mon.log")
    if os.path.exists(log):
        os.remove(log)
    cmd = VICE + ["-cartcrt", crt, "-moncommands", monfile, "-monlog", "-monlogname", log,
                  "-limitcycles", str(cycles)]
    if shot:
        cmd += ["+VICIIvcache", "-VICIIfilter", "0", "-VICIIextpal", "-VICIIpalette", "colodore.vpl",
                "-VICIIsaturation", "1000", "-VICIIcontrast", "1000", "-VICIIbrightness", "1000",
                "-VICIIgamma", "1000", "-VICIItint", "1000", "-exitscreenshot", shot]
    subprocess.run(cmd, capture_output=True, timeout=600, stdin=subprocess.DEVNULL)
    return open(log).read() if os.path.exists(log) else ""


def main():
    if len(sys.argv) not in (5, 6):
        sys.exit(__doc__)
    crt, lab_path, palette, out = (os.path.abspath(a) for a in sys.argv[1:5])
    boot_cycles = int(sys.argv[5]) if len(sys.argv) == 6 else 3000000
    os.makedirs(out, exist_ok=True)
    lab = labels(lab_path)
    entry = reset_vector(crt)

    # the clock at the reset entry's first fetch
    log = vice(crt, out, ["tr exec %04x" % entry], 20000)
    m = re.search(r"\.C:%04x .* (\d+)\s*$" % entry, log, re.M | re.I)
    if not m:
        sys.exit("VICE never fetched the reset entry $%04X" % entry)
    clock = int(m.group(1))
    with open(os.path.join(out, "entry.txt"), "w") as f:
        f.write("%04X %d\n%04X\n" % (entry, clock, lab["key_get"]))

    # the picture boot_cycles after it
    shot = os.path.join(out, "boot.png")
    vice(crt, out, [], clock + boot_cycles, shot)
    here = os.path.dirname(os.path.abspath(__file__))
    subprocess.run([sys.executable, "-I", os.path.join(here, "vice_shot_to_dots.py"), shot, palette,
                    os.path.join(out, "boot.dots")], check=True)

    # the console's screen after CTRL-T and PRINT 6*7
    keys = b"\x14PRINT 6*7\n"
    k = bytes(0x9B if ch == 0x0A else ch for ch in keys)
    text, ptrs = os.path.join(out, "keys.bin"), os.path.join(out, "ptrs.bin")
    open(text, "wb").write(k)
    end = 0xE000 + len(k)
    open(ptrs, "wb").write(bytes([0x00, 0xE0, end & 255, end >> 8]))
    dump = os.path.join(out, "console.prg")
    if os.path.exists(dump):
        os.remove(dump)
    vice(crt, out, ["tr exec %04x" % lab["c64_go"], 'command 1 "bload \\"%s\\" 0 e000"' % text,
                    "cond 1 if @cpu:$0008 == $00",
                    "tr exec %04x" % (lab["c64_go"] + 1), 'command 2 "bload \\"%s\\" 0 0024"' % ptrs,
                    "cond 2 if @cpu:$0008 == $00",
                    "tr exec %04x" % lab["key_get"], 'command 3 "save \\"%s\\" 0 8000 83e7"' % dump],
         6 * CYCLES_PER_SECOND)
    if not os.path.exists(dump):
        sys.exit("VICE's console never waited for a key")
    with open(os.path.join(out, "console.bin"), "wb") as f:
        f.write(open(dump, "rb").read()[2:])
    open(os.path.join(out, "done"), "w").write("")


if __name__ == "__main__":
    main()
