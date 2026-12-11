#!/bin/sh
# Builds the Ultimate1MB BIOS and composes a flash image for the board's SST39SF040.
#   firmware/u1mb/build.sh OUTDIR ATARI_BASIC_REVC.rom   ->  OUTDIR/bios.bin, OUTDIR/u1mb.rom
# The image holds ROM contents, so it stays out of the repository: give a directory outside it.
# It is burned onto the flash chip with the bench's EPROM programmer; until that is in, tests
# load it with the u1mb block's "flash" parameter.
set -eu
cd "$(dirname "$0")/../.."
out=${1:?usage: firmware/u1mb/build.sh OUTDIR ATARI_BASIC_REVC.rom}
basic=${2:?usage: firmware/u1mb/build.sh OUTDIR ATARI_BASIC_REVC.rom}
mkdir -p "$out"
ca65 -o "$out/bios.o" -l "$out/bios.lst" firmware/u1mb/bios.s
ld65 -C firmware/u1mb/bios.cfg -o "$out/bios.bin" "$out/bios.o"
gcc -std=c11 -Wall -Wextra -Werror -Iroms -o "$out/mkflash" firmware/u1mb/mkflash.c roms/altirraos_xl.c roms/altirra_basic.c
"$out/mkflash" "$out/bios.bin" "$basic" "$out/u1mb.rom"
