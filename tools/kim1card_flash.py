#!/usr/bin/env python3
"""kim1card_flash.py - the FujiNet KIM-1 card's RP2354B flash: the layout blocks/rp2350/rp2350.h
describes, with the loader ROM (assembled from src/blocks/rp2350/kim1card/loader.s) as section
"LDR ". fujibench runs no ARM code: the firmware model (fw_kim1card.c) runs from this layout.

    kim1card_flash.py loader.bin flash.bin

The output is the bytes a debug probe writes from address 0 (the rest of the flash stays erased).
It is built from our own source and never goes into the repository."""
import struct
import sys

MAGIC = b"FB2354B-KIMCARD".ljust(16, b"\0")
LOADER_MAX = 0x1F00
BODY = 0x1000


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    loader = open(sys.argv[1], "rb").read()
    if not loader or len(loader) > LOADER_MAX:
        sys.exit("kim1card_flash: the loader must be 1 to %d bytes, not %d" % (LOADER_MAX, len(loader)))
    head = MAGIC + struct.pack("<II", 1, 1) + b"LDR " + struct.pack("<II", BODY, len(loader))
    open(sys.argv[2], "wb").write(head + b"\xff" * (BODY - len(head)) + loader)
    print("kim1card_flash: %s, loader %d bytes at $C000" % (sys.argv[2], len(loader)))


if __name__ == "__main__":
    main()
