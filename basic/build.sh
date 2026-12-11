#!/bin/sh
# Assemble the BASIC cartridge image. MADS is expected on PATH or in $MADS.
set -e
cd "$(dirname "$0")"
mkdir -p build
"${MADS:-mads}" src/basic.s -i:src -o:build/basic.rom -l:build/basic.lst -t:build/basic.lab
