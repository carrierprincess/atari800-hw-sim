#!/usr/bin/env bash
# build_webcore.sh - builds the bench without its window (src/webcore) as WebAssembly for the
# Next.js interface in ui/.
#
#   tools/build_webcore.sh            writes ui/public/core/webcore.mjs and webcore.wasm
#   WEBCORE_ENV=node WEBCORE_THREADS=0 WEBCORE_OUT=DIR tools/build_webcore.sh
#                                     a build for node, for tools/webcore_check.mjs
#
# This is its own build: it does not go through CMakeLists.txt and does not touch build/ or
# build-web/. Objects go to a scratch directory (WEBCORE_BUILD, default ui/.webcore-build/, which ui/.gitignore leaves out).
#
# Threads: by default it is built with threads, so that every television set decodes on a thread
# of its own while the computer runs on another. One thread is not enough for real time: measured
# on the build machine, the 800XL on the fast path takes about 6 ms of a 16.7 ms frame and one
# set on the monitor jack another 9.5 ms (20 ms on the RF jack, 26 ms scanning noise). Threads
# need SharedArrayBuffer, so the page must be cross-origin isolated: ui/next.config.ts sends the
# Cross-Origin-Opener-Policy and Cross-Origin-Embedder-Policy headers.
# WEBCORE_THREADS=0 builds it single-threaded (the sets then run inside wc_run).
#
# A source file that does not compile as it stands in the working tree (someone may be half way
# through an edit) can be taken from the last commit instead: list such paths in WEBCORE_FROM_HEAD,
# separated by spaces. They are exported with `git show HEAD:path` into the scratch directory and
# used only as compiler input.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
out="${WEBCORE_OUT:-$root/ui/public/core}"
bld="${WEBCORE_BUILD:-$root/ui/.webcore-build}"
jobs="${JOBS:-$(nproc)}"

if command -v emcc >/dev/null 2>&1; then EMCC=emcc
elif [ -x /usr/lib/emscripten/emcc ]; then EMCC=/usr/lib/emscripten/emcc
elif [ -x "$HOME/emsdk/upstream/emscripten/emcc" ]; then EMCC="$HOME/emsdk/upstream/emscripten/emcc"
else echo "emcc not found (install the Emscripten SDK)" >&2; exit 1; fi

# The simulator and the bench, without main.c, ui.c or anything that draws.
SRC="
src/webcore/webcore.c
src/net_sim.c src/ic_models.c src/ic_models_xl.c src/flux.c src/paste.c src/analog.c
src/atari800.c src/atari800_board_data.c src/atari800xl_board_data.c src/atari130xe_board_data.c
src/d810_board_data.c src/bench.c src/sio_cable.c
src/antic.c src/gtia.c src/pokey.c src/pia6520.c
src/cartridge.c src/sio_disk.c src/drive810.c src/drive810_board.c src/fd1771.c src/riot6532.c
src/chips_impl.c src/logic.c
src/tv.c src/vidout.c src/core/graph.c src/blocks/cart/cart.c firmware/cart/mapper.c
src/bench_cart.c src/blocks/monitor/monitor.c src/blocks/joystick/joystick.c src/bench_joystick.c
src/blocks/apple2/apple2.c src/blocks/disk2_card/disk2_card.c src/blocks/disk2_drive/disk2_drive.c roms/apple2_roms.c
roms/altirraos_800.c roms/altirraos_xl.c roms/altirra_basic.c roms/fuji_basic.c roms/drive810_fw.c
${WEBCORE_EXTRA_SRC:-}
"

threads=()
if [ "${WEBCORE_THREADS:-1}" != 0 ]; then threads=(-pthread); fi
CFLAGS="${threads[*]} -O3 -DNDEBUG -msimd128 -flto -Wall -Wextra -Wno-unused-parameter -Wno-unused-but-set-variable -Wno-sign-compare -Wno-unused-variable"
INC="-I$root/src -I$root/chips -I$root/roms -I$root/firmware/cart"

mkdir -p "$out" "$bld/obj" "$bld/head"

from_head=" ${WEBCORE_FROM_HEAD:-} "
objs=()
pids=()
for s in $SRC; do
  in="$root/$s"
  inc="$INC"
  if [[ "$from_head" == *" $s "* ]]; then
    mkdir -p "$bld/head/$(dirname "$s")"
    git -C "$root" show "HEAD:$s" > "$bld/head/$s"
    in="$bld/head/$s"
    inc="-I$root/$(dirname "$s") $INC"
    echo "from the last commit: $s"
  fi
  o="$bld/obj/$(echo "$s" | tr '/' '_').o"
  objs+=("$o")
  "$EMCC" $CFLAGS $inc -c "$in" -o "$o" &
  pids+=($!)
  while [ "$(jobs -rp | wc -l)" -ge "$jobs" ]; do wait -n || true; done
done
fail=0
for p in "${pids[@]}"; do wait "$p" || fail=1; done
[ "$fail" = 0 ] || { echo "compile failed" >&2; exit 1; }

"$EMCC" $CFLAGS "${objs[@]}" -o "$out/webcore.mjs" \
  -sMODULARIZE=1 -sEXPORT_ES6=1 -sENVIRONMENT="${WEBCORE_ENV:-worker}" \
  -sINITIAL_MEMORY=134217728 -sALLOW_MEMORY_GROWTH=0 -sSTACK_SIZE=2097152 \
  -sFILESYSTEM=1 -sEXIT_RUNTIME=0 \
  $( [ "${WEBCORE_THREADS:-1}" != 0 ] && echo "-sPTHREAD_POOL_SIZE=4" ) \
  '-sEXPORTED_FUNCTIONS=["_malloc","_free"]' \
  '-sEXPORTED_RUNTIME_METHODS=["HEAPU8","UTF8ToString","stringToUTF8","lengthBytesUTF8"]'

# The cartridge the page shows, when its own project has built it. A copy for the page to fetch;
# ui/public/core/ is not committed.
car="${FUJI_CAR:-$root/../fuji-basic/build/fuji.car}"
if [ -f "$car" ]; then cp "$car" "$out/fuji.car"; else echo "no cartridge image at $car: the page starts with an empty slot" >&2; fi

ls -l "$out/webcore.mjs" "$out/webcore.wasm"
