#!/bin/sh
# Assemble the files served by tnfs.fujibench.com into OUT (default: build/tnfs).
#
#   FUJI_BASIC=<fuji-basic checkout> MADS=<mads> tools/tnfs-server/make_content.sh [OUT]
#
# Only our own software goes in: the demos in carts/, and FujiOS / Fuji BASIC built from a
# clean export of the fuji-basic checkout's HEAD (local changes are not included). Never add
# ROMs, games or anything else written by other people.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
OUT=${1:-$REPO/build/tnfs}
: "${FUJI_BASIC:?set FUJI_BASIC to the fuji-basic checkout}"
: "${MADS:?set MADS to the MADS assembler}"
export MADS

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# FujiOS and Fuji BASIC from a clean export of fuji-basic's HEAD.
FB_COMMIT=$(git -C "$FUJI_BASIC" rev-parse --short HEAD)
git -C "$FUJI_BASIC" archive HEAD | tar -x -C "$TMP"
(cd "$TMP" && ./build.sh >/dev/null && python3 tools/build_c64.py >/dev/null)
FB_DEMO_COMMIT=$(git -C "$REPO" log -1 --format=%h -- carts/fuji_demo.xex)
HELLO_COMMIT=$(git -C "$REPO" log -1 --format=%h -- carts/hello800.xex)

rm -rf "$OUT"
mkdir -p "$OUT/ATARI/DEMOS" "$OUT/ATARI/FUJIOS" "$OUT/ATARI/FUJIBASIC/EXAMPLES" "$OUT/C64"
: > "$TMP/sources"
put() {  # put <source file> <path under OUT> <source description>
    cp "$1" "$OUT/$2"
    printf '%s\t%s\n' "$2" "$3" >> "$TMP/sources"
}
put "$REPO/carts/fuji_demo.xex" ATARI/DEMOS/FUJIDEMO.XEX "fujibench $FB_DEMO_COMMIT carts/fuji_demo.xex"
put "$REPO/carts/hello800.xex" ATARI/DEMOS/HELLO800.XEX "fujibench $HELLO_COMMIT carts/hello800.xex"
put "$TMP/build/fuji.car" ATARI/FUJIOS/FUJIOS.CAR "fuji-basic $FB_COMMIT build.sh"
put "$TMP/build/fujios-c64.crt" C64/FUJIOS-C64.CRT "fuji-basic $FB_COMMIT tools/build_c64.py"
for pair in \
    fuji/01-entry-comments-names.bas:01-NAMES.BAS \
    fuji/02-block-if.bas:02-BLOCKIF.BAS \
    fuji/03-loops.bas:03-LOOPS.BAS \
    fuji/04-select-case.bas:04-SELECT.BAS \
    procs/01-recursion.bas:05-RECURSE.BAS \
    procs/02-locals-exit.bas:06-LOCALS.BAS \
    procs/06-byref.bas:07-BYREF.BAS \
    procs/07-shared.bas:08-SHARED.BAS; do
    put "$TMP/tests/${pair%%:*}" "ATARI/FUJIBASIC/EXAMPLES/${pair#*:}" "fuji-basic $FB_COMMIT tests/${pair%%:*}"
done
cp "$HERE/README.TXT" "$OUT/README.TXT"

# MANIFEST.TXT: path, size, SHA-256 and source of every file.
{
    echo "tnfs.fujibench.com manifest, made $(date -u +%Y-%m-%dT%H:%MZ)"
    echo
    printf '%-40s %8s  %-64s  %s\n' PATH BYTES SHA-256 SOURCE
    sort "$TMP/sources" | while IFS="$(printf '\t')" read -r path src; do
        printf '%-40s %8s  %-64s  %s\n' "$path" "$(stat -c %s "$OUT/$path")" \
            "$(sha256sum "$OUT/$path" | cut -d' ' -f1)" "$src"
    done
} > "$OUT/MANIFEST.TXT"
chmod -R u=rwX,go=rX "$OUT"
echo "content in $OUT"
