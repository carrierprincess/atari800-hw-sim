#!/bin/sh
# Builds the Ultimate1MB BIOS and a flash image to load into the u1mb block ("flash" parameter).
#   firmware/u1mb/build.sh OUTDIR     ->  OUTDIR/bios.bin, OUTDIR/u1mb.rom
# The image holds ROM contents, so it stays out of the repository: give a directory outside it.
set -eu
cd "$(dirname "$0")/../.."
out=${1:?usage: firmware/u1mb/build.sh OUTDIR}
mkdir -p "$out"
ca65 -o "$out/bios.o" -l "$out/bios.lst" firmware/u1mb/bios.s
ld65 -C firmware/u1mb/bios.cfg -o "$out/bios.bin" "$out/bios.o"
gcc -std=c11 -Wall -Wextra -Werror -Iroms -o "$out/mkflash" firmware/u1mb/mkflash.c roms/altirraos_xl.c roms/altirra_basic.c
"$out/mkflash" "$out/bios.bin" "$out/u1mb.rom"
