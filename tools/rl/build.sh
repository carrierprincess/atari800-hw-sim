#!/bin/sh
# Builds libse.so (se.c, the Stella core loader) into tools/rl/build/.
# Needs libretro.h from Stella's source (STELLA_SRC, default /home/user/dev/vendor/stella or
# ~/dev/vendor/stella); the core itself is loaded at run time from STELLA_CORE.
set -eu
cd "$(dirname "$0")"
STELLA_SRC=${STELLA_SRC:-$HOME/dev/vendor/stella}
mkdir -p build
cc -std=gnu11 -O2 -Wall -Wextra -fPIC -shared -I"$STELLA_SRC/src/os/libretro" -o build/libse.so se.c -ldl
echo "built $(pwd)/build/libse.so"
