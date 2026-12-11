#!/bin/bash
# The AI stick on a 2600: the console's RF lead through a TV splitter to a set and to the stick,
# the stick in the left jack playing Pong from the picture against the game's own AI.
#
# Needs, outside the repository (nothing here ships a game or a model):
#   VCS_ROMS     folder of cartridge images (default /home/user/dev/research/references/atari2600/roms);
#                the test uses pong-miertink-ai/pong-ai.bin (MIT, Alessandro Miertschink, built
#                from the game's source; see its SOURCE.txt)
#   STICK_MODEL  a stick model file for that game (default /home/user/dev/projects/fujirl/models/Destinee.stick,
#                written by fujirl's export_stick.py)
#   STICK_SHOTS  where the pictures go (default /home/user/dev/temp/fujirl)
# Without them the test cannot run, and that is reported as a failure.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-stick.XXXXXX")
ROMS=${VCS_ROMS:-/home/user/dev/research/references/atari2600/roms}
MODEL=${STICK_MODEL:-/home/user/dev/projects/fujirl/models/Destinee.stick}
SHOTS=${STICK_SHOTS:-/home/user/dev/temp/fujirl}
mkdir -p "$SHOTS"
fail=0
VCS_SRC="src/blocks/atari2600/atari2600.c src/blocks/atari2600/board_data.c src/blocks/mos6507/mos6507.c
  src/blocks/mos6532/mos6532.c src/blocks/atari_tia/atari_tia.c src/blocks/cd4050/cd4050.c
  src/blocks/atari2600_cart/atari2600_cart.c src/chips/tia.c src/chips/riot6532.c
  src/blocks/joystick/joystick.c src/blocks/monitor/monitor.c src/tv.c src/png_out.c
  src/net_sim.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/chips/chips_impl.c src/graph/graph.c src/graph/state.c src/net_sim_state.c"
inc="-Isrc -Isrc/chips -Iroms -Ithird_party"
if ! { gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/stick.o" src/blocks/ai_stick/ai_stick.c &&
       gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/split.o" src/blocks/rf_splitter/rf_splitter.c &&
       gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/demo.o" tools/rl/ai_stick_demo.c &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/demo" "$OUT/demo.o" "$OUT/stick.o" "$OUT/split.o" $VCS_SRC -lm -lpthread; } > "$OUT/build.log" 2>&1; then
    echo "FAIL  build   (see $OUT/build.log)"; exit 1
fi
ROM=$ROMS/pong-miertink-ai/pong-ai.bin
run() {
    STICK_ROM="$ROM" STICK_MODEL="$MODEL" STICK_SETUP="select:30-89,reset:100-103" STICK_DONE=a0=2 \
    STICK_SCORE=0x8b,0x8c STICK_SHOT_EVERY=0 "$@" "$OUT/demo"
}
if [ ! -f "$ROM" ] || [ ! -f "$MODEL" ]; then
    echo "FAIL  ai-stick   (no image at $ROM or no model at $MODEL)"; exit 1
fi
# with a picture: it wins a point from the game's AI within 1000 frames
if STICK_FRAMES=1000 STICK_OUT="$OUT/play" run > "$OUT/play.out" 2>&1 && grep -qE 'score [1-9] ' "$OUT/play.out"; then
    cp "$OUT/play_last.png" "$SHOTS/ai-stick-pong.png"
    echo "PASS  ai-stick-pong   ($(grep '^player' "$OUT/play.out"); $(grep -E 'score [1-9] ' "$OUT/play.out" | head -1 | cut -d' ' -f1-5); picture $SHOTS/ai-stick-pong.png)"
else echo "FAIL  ai-stick-pong   (see $OUT/play.out)"; fail=$((fail + 1)); fi
# its antenna cable pulled at frame 200: it keeps deciding, on noise
if STICK_FRAMES=600 STICK_UNPLUG=200 STICK_OUT="$OUT/unplug" run > "$OUT/unplug.out" 2>&1; then
    echo "PASS  ai-stick-unplugged   ($(grep 'pulled out' "$OUT/unplug.out" | cut -d: -f2-); $(grep '^ran' "$OUT/unplug.out" | sed 's/.*; //'))"
else echo "FAIL  ai-stick-unplugged   (see $OUT/unplug.out)"; fail=$((fail + 1)); fi
rm -f "$OUT"/*.rgb
exit $fail
