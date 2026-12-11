#!/bin/bash
# fujinet_pc_build.sh - builds FujiNet-PC, the FujiNet project's own PC build of the stock
# firmware, for the "FujiNet (stock firmware)" block (src/blocks/fujinet_stock/). It runs as a
# separate process beside the bench; none of its code is in this repository.
#
#   tools/fujinet_pc_build.sh [FIRMWARE_CHECKOUT] [OUT_DIR]
#
# FIRMWARE_CHECKOUT  a clone of github.com/FujiNetWIFI/fujinet-firmware
#                    (default ~/dev/vendor/fujinet-org/fujinet-firmware)
# OUT_DIR            where to build (default ~/dev/temp/fujinet-pc): a clone at the pinned commit
#                    in OUT_DIR/src, the build in OUT_DIR/build, the program in
#                    OUT_DIR/build/dist/fujinet. Point the block at it with
#                    FUJIBENCH_FUJINET_PC=OUT_DIR/build/dist/fujinet.
#
# Pinned commit (2026-12-11): a1e381289f71b4dfef4f135ca7135de4f381096c
#   "[iwm] Mount Disk II images through FluxMedia (#2666)", 2026-12-10; the program reports
#   "FujiNet-PC v1.6-a1e38128", target ATARI.
# Its CONFIG disk (data/autorun.atr) is byte for byte the one in roms/fujinet_autorun.c.
#
# Needs cmake, a C++20 compiler, Mbed TLS 3.x (Arch: mbedtls3, in /usr/include/mbedtls3 and
# /usr/lib/mbedtls3), python3 with jinja2 and yaml. It is built from a git clone, not an archive:
# its build_version_pc.py runs git describe. Their build.sh is not used: it sets up a PlatformIO
# venv and builds inside the checkout.
set -euo pipefail
PIN=a1e381289f71b4dfef4f135ca7135de4f381096c
SRC_REPO=${1:-$HOME/dev/vendor/fujinet-org/fujinet-firmware}
OUT=${2:-$HOME/dev/temp/fujinet-pc}
JOBS=${JOBS:-6}

mkdir -p "$OUT"
if [ ! -d "$OUT/src/.git" ]; then
    git clone -q --no-checkout "$SRC_REPO" "$OUT/src"
fi
git -C "$OUT/src" checkout -q "$PIN"
echo "$PIN" > "$OUT/COMMIT"

MBED=()
if [ -d /usr/include/mbedtls3 ]; then
    MBED=(-DMBEDTLS_INCLUDE_DIR=/usr/include/mbedtls3 -DMBEDTLS_LIBRARY_DIR=/usr/lib/mbedtls3)
fi
nice -n 19 cmake -S "$OUT/src" -B "$OUT/build" -DFUJINET_TARGET=ATARI -DCMAKE_BUILD_TYPE=Release "${MBED[@]}" \
    > "$OUT/configure.log" 2>&1
nice -n 19 cmake --build "$OUT/build" --target dist -j"$JOBS" > "$OUT/build.log" 2>&1
"$OUT/build/dist/fujinet" -V
echo "FUJIBENCH_FUJINET_PC=$OUT/build/dist/fujinet"
