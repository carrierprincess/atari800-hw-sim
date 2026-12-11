#!/bin/bash
# An Apple II Plus boots DOS 3.3 from the FujiNet on its Disk II card and catalogs the disk
# (tests/core/fujinet_a2_test.c). It needs a real DOS 3.3 System Master image, which is not in
# the repository: set A800HW_A2_DISK to its path, as tests/smoke.sh does. A800HW_A2_WOZ, if set,
# is a WOZ image to boot as well.
cd "$(dirname "$0")/.."
if [ -z "${A800HW_A2_DISK:-}" ] || [ ! -f "${A800HW_A2_DISK:-}" ]; then
    echo "FAIL  Apple II FujiNet test not run: set A800HW_A2_DISK to a real DOS 3.3 System Master image"
    exit 1
fi
OUT=$(mktemp -d /tmp/fujibench-a2fn.XXXXXX)
inc="-Isrc -Ichips -Iroms -Ithird_party -Ifirmware/cart"
SRC="src/net_sim.c src/ic_models.c src/ic_models_xl.c src/ic_models_a2.c src/machine.c src/apple2.c
  src/flux.c src/disk2.c src/paste.c src/analog.c src/atari800.c src/atari800_board_data.c
  src/atari800xl_board_data.c src/atari130xe_board_data.c src/d810_board_data.c
  src/bench.c src/sio_cable.c src/antic.c src/gtia.c src/pokey.c src/pia6520.c src/cartridge.c src/sio_disk.c
  src/drive810.c src/drive810_board.c src/fd1771.c src/riot6532.c src/png_out.c src/chips_impl.c
  src/logic.c roms/altirraos_800.c roms/altirraos_xl.c roms/altirra_basic.c
  roms/fuji_basic.c roms/drive810_fw.c roms/apple2_roms.c src/core/graph.c
  src/bench_cart.c src/blocks/cart/cart.c firmware/cart/mapper.c src/vidout.c
  src/blocks/fujinet_a2/fujiapple.c src/blocks/fujinet_a2/iwm_fw.c src/blocks/fujinet_a2/disk2_port.c
  src/blocks/fujinet_a2/board_data.c"
if gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/test.o" tests/core/fujinet_a2_test.c 2> "$OUT/build.log" &&
   gcc -std=gnu11 -O2 -Wall -Wextra -Werror $inc -c -o "$OUT/fa.o" src/blocks/fujinet_a2/fujiapple.c 2>> "$OUT/build.log" &&
   gcc -std=gnu11 -O2 -w $inc -o "$OUT/test" "$OUT/test.o" $SRC -lm -lpthread 2>> "$OUT/build.log" &&
   "$OUT/test" "$A800HW_A2_DISK" ${A800HW_A2_WOZ:+"$A800HW_A2_WOZ"} > "$OUT/test.out" 2>&1
then echo "PASS  apple2-fujinet   ($(tail -1 "$OUT/test.out"))"
else echo "FAIL  apple2-fujinet   (see $OUT/build.log and $OUT/test.out)"; grep FAIL "$OUT/test.out" | head -8; exit 1; fi
