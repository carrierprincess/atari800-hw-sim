#!/usr/bin/env bash
# build.sh - builds the fujibench desktop application for Linux: the simulator core
# (tools/build_webcore.sh), the page as a static export (ui/out/), and an AppImage in desktop/dist/.
#
#   desktop/build.sh                      everything
#   SKIP_CORE=1 desktop/build.sh          reuse ui/public/core/ as it is
#   FUJIBENCH_INCLUDE_FUJIOS=1 desktop/build.sh
#                                         put the private FujiOS cartridge (fuji.car) in the package;
#                                         without it the package has none
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/.." && pwd)"

if [ "${SKIP_CORE:-0}" != 1 ]; then
  echo "== core"
  "$root/tools/build_webcore.sh"
fi

echo "== page"
( cd "$root/ui" && { [ -d node_modules ] || npm ci; } && FUJIBENCH_EXPORT=1 npx next build )
for f in index.html worker/bench-worker.js core/webcore.mjs core/webcore.wasm; do
  [ -f "$root/ui/out/$f" ] || { echo "the export has no $f" >&2; exit 1; }
done

echo "== application"
cd "$here"
[ -x node_modules/.bin/electron-builder ] || npm ci
[ -x node_modules/electron/dist/electron ] || node node_modules/electron/install.js
mkdir -p build
if command -v rsvg-convert >/dev/null; then rsvg-convert -w 512 -h 512 "$root/icons/fujibench.svg" -o build/icon.png
else magick -background none -density 768 "$root/icons/fujibench.svg" -resize 512x512 build/icon.png; fi
rm -rf dist
npx electron-builder --config electron-builder.config.js --linux AppImage

app="$(ls dist/*.AppImage)"
if [ -f dist/linux-unpacked/resources/page/core/fuji.car ]; then echo "FujiOS cartridge: included"; else echo "FujiOS cartridge: not included"; fi
ls -l "$app"
