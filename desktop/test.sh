#!/usr/bin/env bash
# test.sh - runs the packaged application under Xvfb (never on the desktop) through its start-up
# check (test.js): recipe table, "130XE + TV" in NTSC to BASIC's READY, figures, F11, a dropped
# bench file. Pictures and result.json go to OUT.
#   desktop/test.sh [OUT]      default /home/user/dev/temp/fuji-desktop/run
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="$(realpath -m "${1:-/home/user/dev/temp/fuji-desktop/run}")"
mkdir -p "$out"; rm -f "$out"/*.png "$out"/result.json
app="$(ls "$here"/dist/*.AppImage | head -1)"
profile="$out/profile"; rm -rf "$profile"; mkdir -p "$profile/fujibench"
# a remembered window place, to see it come back
echo '{"x":100,"y":50,"width":1280,"height":800,"maximized":false}' > "$profile/fujibench/window.json"
t0=$(date +%s%3N)
env -u WAYLAND_DISPLAY -u XDG_SESSION_TYPE XDG_CONFIG_HOME="$profile" FUJIBENCH_TEST="$out/result.json" \
  FUJIBENCH_TEST_DROP="$here/../ui/recipes/130xe-tv-pal.json" \
  timeout 180 xvfb-run -a -s "-screen 0 1920x1080x24" "$app" --ozone-platform=x11 > "$out/app.log" 2>&1 || true
node -e '
const r = require(process.argv[1]); const t0 = +process.argv[2];
r.launchToPageLoadedMs = r.loadedAtEpochMs - t0; r.launchToRecipeTableMs = r.recipeTableAtEpochMs - t0;
require("fs").writeFileSync(process.argv[1], JSON.stringify(r, null, 2) + "\n");
console.log(JSON.stringify({ error: r.error, launchToRecipeTableMs: r.launchToRecipeTableMs, loadToReadyMs: r.loadToReadyMs,
  page: r.page, pct: r.pacing && r.pacing.percentOfRealTime, memoryMb: r.memoryMb, f11: r.f11, escape: r.escape,
  window: r.window, droppedBench: r.droppedBench, fujiCartServed: r.fujiCartServed }, null, 1));' "$out/result.json" "$t0"
ls -l "$app"
