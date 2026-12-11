#!/bin/bash
# The Atari 2600's tests: its board of chip blocks with a cartridge, a joystick and a television,
# checked dot for dot against Stella.
#
# Needs, outside the repository (nothing here ships a game or Stella's code):
#   VCS_ROMS    folder of cartridge images (default /home/user/dev/research/references/atari2600/roms);
#               the test uses kibalchish/kibalchish_NTSC.bin (MIT, Ivan Vorontsov)
#   STELLA_REF  the headless Stella referee, a libretro frontend over Stella's own core with a fixed
#               power-on state (default /home/user/dev/temp/fuji-2600/stella_ref/stella_ref)
#   STELLA_SRC  Stella's source, for its NTSC palette (default /home/user/dev/vendor/stella)
#   VCS_SHOTS   where the side-by-side pictures go (default /home/user/dev/temp/fuji-2600)
#   FN2600_FW   the FujiNet 2600 cartridge's firmware source, for the CONFIG image baked into it
#               (default /home/user/dev/vendor/fujinet/fujinet-firmware/pico/atari-2600/firmware);
#               tools/fn2600_firmware_data.sh programs an RP2354A from it (CONFIG, the fonts, the
#               36-column kernel) into a chip record in the test's own folder
#   VCS_ALE     the ALE commercial set (default /home/user/dev/temp/ale-roms/roms), on the build
#               machine only; its bank-switching cases are skipped where it is absent
# Without the referee the comparison cannot run; it is reported as not run, not as a pass or a failure.
cd "$(dirname "$0")/.."
OUT=$(mktemp -d "${TMPDIR:-/tmp}/fujibench-2600.XXXXXX")
ROMS=${VCS_ROMS:-/home/user/dev/research/references/atari2600/roms}
REF=${STELLA_REF:-/home/user/dev/temp/fuji-2600/stella_ref/stella_ref}
SRC_STELLA=${STELLA_SRC:-/home/user/dev/vendor/stella}
SHOTS=${VCS_SHOTS:-/home/user/dev/temp/fuji-2600}
mkdir -p "$SHOTS"
fail=0
VCS_SRC="src/blocks/atari2600/atari2600.c src/blocks/atari2600/board_data.c src/blocks/mos6507/mos6507.c
  src/blocks/mos6532/mos6532.c src/blocks/atari_tia/atari_tia.c src/blocks/cd4050/cd4050.c
  src/blocks/atari2600_cart/atari2600_cart.c src/chips/tia.c src/chips/riot6532.c
  src/blocks/joystick/joystick.c src/blocks/monitor/monitor.c src/tv.c src/png_out.c
  src/net_sim.c src/chips/ic_models.c src/chips/ic_models_xl.c src/chips/ic_models_a2.c src/chips/chips_impl.c src/graph/graph.c src/graph/state.c src/net_sim_state.c"
inc="-Isrc -Isrc/chips -Iroms -Ithird_party"
FN_FW=${FN2600_FW:-/home/user/dev/vendor/fujinet/fujinet-firmware/pico/atari-2600/firmware}
if ! { gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/vcs.o" tests/blocks/atari2600_test.c &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/vcs_test" "$OUT/vcs.o" $VCS_SRC -lm -lpthread &&
       gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/modes.o" tests/blocks/atari2600_modes_test.c &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/modes_test" "$OUT/modes.o" $VCS_SRC -lm -lpthread &&
       gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/fn.o" tests/blocks/fujinet2600_test.c &&
       gcc -std=gnu11 -O2 -w $inc -o "$OUT/fn_test" "$OUT/fn.o" $VCS_SRC src/blocks/fujinet2600/fujinet2600.c src/blocks/rp2350/rp2350.c src/blocks/rp2350/fujisid/fw_fujisid.c firmware/fujisid/slightsid.c firmware/fujisid/litesid.c src/chips/mos6581_waves.c \
           src/blocks/rp2350/fn2600/fw_fn2600.c src/blocks/rp2350/fn2600/display.c src/blocks/rp2350/fn2600/vcs_render.c src/chips/chip_record.c \
           src/blocks/rp2350/coleco/fw_fujicoleco.c src/blocks/rp2350/coleco/colmap.c src/blocks/rp2350/common/fujibus.c src/blocks/rp2350/common/fuji_cfg.c src/blocks/rp2350/kim1card/fw_kim1card.c \
           src/blocks/rp2350/fn5200/fw_fn5200.c src/blocks/rp2350/fn5200/a52map.c src/blocks/rp2350/fn5200/a52map_db.c src/blocks/rp2350/fn5200/fuji_load.c src/blocks/rp2350/fn5200/fuji_crc.c \
           src/blocks/esp32s3/esp32s3.c src/blocks/esp32s3/fw_fujinet_2600.c src/blocks/esp32s3/fw_fujimesh.c src/blocks/esp32s3/meshtastic.c src/blocks/esp32s3/fw_fujinet_kim1.c \
           src/usb_cdc_link.c src/tnfs.c src/fn_netio.c \
           -lm -lpthread; } > "$OUT/build.log" 2>&1; then
    echo "FAIL  build   (see $OUT/build.log)"; exit 1
fi

# kibalchish: the fire button starts the game at frames 60-64, the stick is held right for frames
# 150-209. Our frames count from the first VSYNC, Stella's from its first partial frame, so ours
# are one less for the same moment; the holds are given in each one's own count.
ROM=$ROMS/kibalchish/kibalchish_NTSC.bin
name=kibalchish
if [ ! -f "$ROM" ]; then
    echo "FAIL  $name   (no image at $ROM)"; fail=$((fail + 1))
else
    if VCS_ROM="$ROM" VCS_FRAMES=216 VCS_HOLD="fire:59-63,right:149-208" VCS_DUMP="$(seq -s, 130 214)" \
       VCS_OUT="$OUT/ours" "$OUT/vcs_test" > "$OUT/$name.out" 2>&1
    then echo "PASS  $name-tv   ($(grep 'real time' "$OUT/$name.out"); $(grep '^set:' "$OUT/$name.out"))"
    else echo "FAIL  $name-tv   (see $OUT/$name.out)"; fail=$((fail + 1)); fi
    if [ ! -x "$REF" ]; then echo "SKIP  $name-stella   (not run: no Stella referee at $REF)"
    elif "$REF" --frames 216 --hold fire:60-64 --hold right:150-209 --dump "$(seq -s, 140 215)" \
              --out "$OUT/stella" "$ROM" > "$OUT/stella.log" 2>&1 &&
       python3 -I tests/atari2600_compare.py "$OUT/ours" "$OUT/stella" 140 215 -1 \
              "$SRC_STELLA/src/common/PaletteHandler.cxx" "$SHOTS" "$name" 148 208 > "$OUT/$name.cmp" 2>&1
    then echo "PASS  $name-stella   ($(grep 'frames compared' "$OUT/$name.cmp"); $(grep 'joystick' "$OUT/$name.cmp"))"
    else echo "FAIL  $name-stella   (see $OUT/$name.cmp and $OUT/stella.log)"; fail=$((fail + 1)); fi
    # the closed box against the open box: open all the way, closed all the way and switched every
    # 37 lines, compared through the fire button's start and the stick held right
    if VCS_ROM="$ROM" VCS_FRAMES=150 VCS_HOLD="fire:59-63,right:100-149" "$OUT/modes_test" > "$OUT/modes.out" 2>&1
    then echo "PASS  $name-closed-box   ($(grep '^compared' "$OUT/modes.out" | cut -d';' -f1); $(grep '^speed' "$OUT/modes.out"))"
    else echo "FAIL  $name-closed-box   (see $OUT/modes.out)"; fail=$((fail + 1)); fi
    # COL's pad lifted off the board: the set gets no burst and no chroma, so it shows the picture
    # in black and white, as a real console with that fault does
    if VCS_ROM="$ROM" VCS_FRAMES=40 VCS_FAULT=VCS_A201.9:open VCS_COLOR=off VCS_DUMP=39 VCS_OUT="$OUT/col_open" \
       "$OUT/vcs_test" > "$OUT/col_open.out" 2>&1
    then echo "PASS  $name-col-open   ($(grep '^set:' "$OUT/col_open.out"))"
    else echo "FAIL  $name-col-open   (see $OUT/col_open.out)"; fail=$((fail + 1)); fi
    # the power switch: off, the set loses the console; on, it starts from cold and draws its frame as
    # it did the first time
    if VCS_ROM="$ROM" VCS_FRAMES=40 VCS_POWER_CYCLE=1 VCS_OUT="$OUT/power" "$OUT/vcs_test" > "$OUT/power.out" 2>&1
    then echo "PASS  $name-power   ($(grep '^switched off' "$OUT/power.out"); $(grep '^switched on' "$OUT/power.out" | cut -d';' -f1))"
    else echo "FAIL  $name-power   (see $OUT/power.out)"; fail=$((fail + 1)); fi
fi

# Sound through the board's audio net: flappy (BSD-2, flappy-bird/flappy_NTSC.bin) sounds once fire
# starts it; with both of the TIA's audio pads lifted it is silent
ROM=$ROMS/flappy-bird/flappy_NTSC.bin
for case in "on:" "off:VCS_A201.12:open,VCS_A201.13:open"; do
    want=${case%%:*} fault=${case#*:}
    if [ -f "$ROM" ] && VCS_ROM="$ROM" VCS_FRAMES=200 VCS_HOLD="fire:59-63" VCS_SOUND=$want VCS_FAULT="$fault" \
       "$OUT/vcs_test" > "$OUT/sound_$want.out" 2>&1
    then echo "PASS  flappy-sound-$want   ($(grep '^sound' "$OUT/sound_$want.out")${fault:+, $fault})"
    else echo "FAIL  flappy-sound-$want   (see $OUT/sound_$want.out)"; fail=$((fail + 1)); fi
done

# The FujiNet 2600 cartridge running CONFIG: the gate opened, the USB channel up (a launch waits up
# to 3 s for it, as the firmware's does), requests answered by the ESP32-S3, the screens drawn by
# the 36-column kernel. The ESP32-S3 reports its network up, so CONFIG goes to its host list.
mkdir -p "$OUT/chips"
if tools/fn2600_firmware_data.sh "$FN_FW" "$OUT/chips" > "$OUT/fn.out" 2>&1 &&
   FN2600_U1=$(ls "$OUT"/chips/rp2354a-*.chip) FN2600_OUT="$SHOTS/fn2600-config" \
   FN2600_FRAMES=720 FN2600_EXPECT_TITLE="FN HOSTS" \
   "$OUT/fn_test" >> "$OUT/fn.out" 2>&1
then echo "PASS  fujinet2600-config   ($(grep '^fn2600_chip' "$OUT/fn.out" | sed 's/, record .*//'); $(grep '^k36:' "$OUT/fn.out"); $(grep '^cartridge' "$OUT/fn.out"); $(grep '^kernel' "$OUT/fn.out"); picture $SHOTS/fn2600-config_tv.png)"
else echo "FAIL  fujinet2600-config   (see $OUT/fn.out)"; fail=$((fail + 1)); fi

# The cartridge booting a game: kibalchish in the ESP32-S3's SD folder. FIRE opens the SD host in
# CONFIG's list, FIRE again mounts the game: the ESP32-S3 pushes it to the RP (MOUNT_IMAGE), CONFIG
# arms the swap, and the RP serves it on its board (FujiNet's vcsmap.h) with the mailbox gone.
ROM=$ROMS/kibalchish/kibalchish_NTSC.bin
mkdir -p "$OUT/sd"
if [ -f "$ROM" ] && cp "$ROM" "$OUT/sd/" &&
   FN2600_U1=$(ls "$OUT"/chips/rp2354a-*.chip) FN2600_SD="$OUT/sd" FN2600_OUT="$SHOTS/fn2600-boot" \
   FN2600_FIRE=300-306,450-456 FN2600_FRAMES=900 FN2600_EXPECT_BOOT=FLAT FN2600_EXPECT_CFG=10 "$OUT/fn_test" > "$OUT/boot.out" 2>&1
then echo "PASS  fujinet2600-boot   ($(grep '^boot:' "$OUT/boot.out"); picture $SHOTS/fn2600-boot_tv.png)"
else echo "FAIL  fujinet2600-boot   (see $OUT/boot.out)"; fail=$((fail + 1)); fi

# The same boot with games that bank switch (8K E0, FE, F8 and F8SC, 16K F6 and F6SC, and
# Pitfall II on its DPC chip), each with no .cfg beside it: the ESP32-S3 reads the
# board off the image's code (a2600_mapper.h) and pushes "mapper=<board>" with it. The images are
# commercial games from the ALE set and are read where they lie (VCS_ALE, default
# /home/user/dev/temp/ale-roms/roms on the build machine); each case is skipped when its file is
# absent. The SD folder holds a link to the image, not a copy.
ALE=${VCS_ALE:-/home/user/dev/temp/ale-roms/roms}
for c in "montezuma_revenge.bin E0 E0" "robotank.bin FE FE" "ms_pacman.bin F8 F8" "elevator_action.bin F8SC F8" \
         "solaris.bin F6 F6" "darkchambers.bin F6SC F6" "pitfall2.bin DPC DPC"; do
    set -- $c
    game=$1 mapper=$2 board=$3
    line="mapper=$mapper"
    if [ ! -f "$ALE/$game" ]; then echo "SKIP  fujinet2600-$mapper   (no $ALE/$game)"; continue; fi
    rm -rf "$OUT/sd_$mapper"; mkdir -p "$OUT/sd_$mapper"
    if ln -s "$ALE/$game" "$OUT/sd_$mapper/$game" &&
       FN2600_U1=$(ls "$OUT"/chips/rp2354a-*.chip) FN2600_SD="$OUT/sd_$mapper" FN2600_OUT="$SHOTS/fn2600-$mapper" \
       FN2600_FIRE=300-306,450-456 FN2600_FRAMES=900 FN2600_EXPECT_BOOT=$board FN2600_EXPECT_CFG=$(( ${#line} + 1 )) \
       "$OUT/fn_test" > "$OUT/boot_$mapper.out" 2>&1
    then echo "PASS  fujinet2600-$mapper   ($game: $(grep '^boot:' "$OUT/boot_$mapper.out"))"
    else echo "FAIL  fujinet2600-$mapper   (see $OUT/boot_$mapper.out)"; fail=$((fail + 1)); fi
done

# The cartridge's ESP32-S3 alone on its USB channel: FujiBus packets, the Fuji device, N1 over TCP
if gcc -std=gnu11 -O1 -Wall -Wextra -Werror -Isrc -c -o "$OUT/esp.o" tests/blocks/esp32s3_fn2600_test.c &&
   gcc -std=gnu11 -O1 -Wall -Wextra -Werror -Isrc -c -o "$OUT/esp_blk.o" src/blocks/esp32s3/esp32s3.c &&
   gcc -std=gnu11 -O1 -Wall -Wextra -Werror -Isrc -c -o "$OUT/esp_fw.o" src/blocks/esp32s3/fw_fujinet_2600.c &&
   gcc -std=gnu11 -O1 -Wall -Wextra -Werror -Isrc -c -o "$OUT/esp_kim.o" src/blocks/esp32s3/fw_fujinet_kim1.c &&
   gcc -std=gnu11 -O1 -w -Isrc -o "$OUT/esp_test" "$OUT/esp.o" "$OUT/esp_blk.o" "$OUT/esp_fw.o" "$OUT/esp_kim.o" src/blocks/esp32s3/fw_fujimesh.c src/blocks/esp32s3/meshtastic.c src/usb_cdc_link.c src/tnfs.c \
       src/fn_netio.c src/graph/graph.c src/graph/state.c -lm -lpthread &&
   timeout 60 "$OUT/esp_test" > "$OUT/esp.out" 2>&1
then echo "PASS  esp32s3-fn2600   ($(grep '^ESP32-S3' "$OUT/esp.out"))"
else echo "FAIL  esp32s3-fn2600   (see $OUT/esp.out)"; fail=$((fail + 1)); fi
exit $fail
