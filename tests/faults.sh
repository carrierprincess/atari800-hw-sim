#!/bin/sh
# tests/faults.sh - inject real Atari 800 hardware faults and verify that
# every symptom emerges purely from the 6-board netlist and IC pin models.
#
#   tests/faults.sh [outdir]
#
# The scenarios run in parallel; use a machine with several cores.

set -eu

OUT=${1:-/tmp/atari800-hw-faults}
BIN=${BIN:-./fujibench}
mkdir -p "$OUT"

pass_cnt=0
fail_cnt=0

check_contains() {
    file=$1; needle=$2; label=$3
    if grep -Fq "$needle" "$file"; then
        printf "  [PASS] %-24s -> saw '%s'\n" "$label" "$needle"
        pass_cnt=$((pass_cnt + 1))
    else
        printf "  [FAIL] %-24s -> missing '%s'\n" "$label" "$needle"
        sed 's/^/         | /' "$file"
        fail_cnt=$((fail_cnt + 1))
    fi
}

check_not_contains() {
    file=$1; needle=$2; label=$3
    if ! grep -Fq "$needle" "$file"; then
        printf "  [PASS] %-24s -> confirmed no '%s'\n" "$label" "$needle"
        pass_cnt=$((pass_cnt + 1))
    else
        printf "  [FAIL] %-24s -> unexpectedly saw '%s'\n" "$label" "$needle"
        sed 's/^/         | /' "$file"
        fail_cnt=$((fail_cnt + 1))
    fi
}

echo "Running Atari 800 pin-level hardware fault scenarios into $OUT ..."

# Launch scenarios in parallel
# Note: in /bin/sh, `VAR=$(printf '...\n')` strips trailing newlines in command substitution.
# Appending a space after `\n` preserves the final RETURN keystroke cleanly in every POSIX shell.
A800HW_TYPE=$(printf 'PRINT 6*7\n? FRE(0)\n ') \
    "$BIN" --800 --headless 225 --regs --nets --text --shot "$OUT/01_healthy_48k.png" \
    > "$OUT/01_healthy_48k.txt" 2>&1 &

"$BIN" --800 --headless 110 --nobasic --regs --text --shot "$OUT/02_memo_pad.png" \
    > "$OUT/02_memo_pad.txt" 2>&1 &

"$BIN" --800 --headless 110 --regs --text --shot "$OUT/03_hello_xex.png" carts/hello800.xex \
    > "$OUT/03_hello_xex.txt" 2>&1 &

# Modular RAM Card slot faults (unique to original Atari 800.)
A800HW_TYPE=$(printf '? FRE(0)\n ') \
    "$BIN" --800 --headless 180 --regs --text --shot "$OUT/04_ram3_removed_32k.png" \
    --fault CARD_RAM3:removed > "$OUT/04_ram3_removed_32k.txt" 2>&1 &

A800HW_TYPE=$(printf '? FRE(0)\n ') \
    "$BIN" --800 --headless 180 --regs --text --shot "$OUT/05_ram2_removed_16k.png" \
    --fault CARD_RAM2:removed > "$OUT/05_ram2_removed_16k.txt" 2>&1 &

"$BIN" --800 --headless 110 --regs --text --shot "$OUT/06_ram1_removed_dead.png" \
    --fault CARD_RAM1:removed > "$OUT/06_ram1_removed_dead.txt" 2>&1 &

# Single dead 4116 DRAM chip in Slot 2 ($4000-$7FFF bit 7 = S2_Z505): OS RAM sizing stops at $3FFF.
A800HW_TYPE=$(printf '? FRE(0)\n ') \
    "$BIN" --800 --headless 180 --regs --text --shot "$OUT/07_slot2_4116_removed.png" \
    --fault S2_Z505:removed > "$OUT/07_slot2_4116_removed.txt" 2>&1 &

# Personality Card ROM faults:
# - A402 (2K Math Pack $D800-$DFFF) removed: boots to BASIC Ready, then crashes/errors on FP math.
A800HW_TYPE=$(printf 'PRINT 6*7\n ') \
    "$BIN" --800 --headless 175 --regs --text --shot "$OUT/08_math_rom_removed.png" \
    --fault A402:removed > "$OUT/08_math_rom_removed.txt" 2>&1 &

# - A401 (4K OS ROM F $F000-$FFFF) removed: 6502 fetches floating reset vector -> black screen
"$BIN" --800 --headless 100 --regs --text --shot "$OUT/09_os_rom_f_removed.png" \
    --fault A401:removed > "$OUT/09_os_rom_f_removed.txt" 2>&1 &

# - A403 (4K OS ROM E $E000-$EFFF: CIO + Character Font.) A11 pin 18 lifted
"$BIN" --800 --headless 110 --regs --text --shot "$OUT/10_os_rom_e_removed.png" \
    --fault A403:removed > "$OUT/10_os_rom_e_removed.txt" 2>&1 &

# Clock, Reset & Bus Arbitration faults:
# - X101 3.579545 MHz crystal broken -> GTIA gets no OSC -> no FPHI0 -> 6502B reports "no clock"
"$BIN" --800 --headless 90 --regs --text --shot "$OUT/11_crystal_open.png" \
    --fault X101:open > "$OUT/11_crystal_open.txt" 2>&1 &

# - R155 Power-On Reset pull-up open -> C198 stays discharged -> 6502B & ANTIC stuck "in reset"
"$BIN" --800 --headless 90 --regs --text --shot "$OUT/12_por_resistor_open.png" \
    --fault R155:open > "$OUT/12_por_resistor_open.txt" 2>&1 &

# - Z301 (74LS02 PHI0 & R/W buffer on CPU card) removed -> 6502 PHI0 never toggles -> "no clock"
"$BIN" --800 --headless 90 --regs --text --shot "$OUT/13_z301_nor_removed.png" \
    --fault Z301:removed > "$OUT/13_z301_nor_removed.txt" 2>&1 &

# - Z105 (74LS243 half of D/MD transceiver: D1,D2,D4,D5) removed -> CPU cannot read OS ROM
"$BIN" --800 --headless 90 --regs --text --shot "$OUT/14_z105_ls243_removed.png" \
    --fault Z105:removed > "$OUT/14_z105_ls243_removed.txt" 2>&1 &

# - R403 (Personality PHI2 delay line for RASTIME & /WRITIME) open
"$BIN" --800 --headless 100 --regs --text --shot "$OUT/15_r403_delay_open.png" \
    --fault R403:open > "$OUT/15_r403_delay_open.txt" 2>&1 &

# Video & Keyboard faults:
# - GTIA AN2 pin (A301.20) lifted -> CPU & BASIC still boot and run, but display loses AN2 playfield framing.
"$BIN" --800 --headless 110 --regs --text --shot "$OUT/16_gtia_an2_open.png" \
    --fault A301.20:open > "$OUT/16_gtia_an2_open.txt" 2>&1 &

# - Z104 (Keyboard column CD4051 mux) removed -> machine boots cleanly to Ready, but typed keys never reach /KR1.
A800HW_TYPE=$(printf 'PRINT 6*7\n ') \
    "$BIN" --800 --headless 175 --regs --text --shot "$OUT/17_kb_cd4051_removed.png" \
    --fault Z104:removed > "$OUT/17_kb_cd4051_removed.txt" 2>&1 &

# - 6520 PIA removed (A102:removed) -> machine boots cleanly to BASIC Ready, joystick ports dead.
"$BIN" --800 --headless 110 --regs --text --shot "$OUT/18_pia_removed.png" \
    --fault A102:removed > "$OUT/18_pia_removed.txt" 2>&1 &

# - POKEY removed (A101:removed) -> OS startup waits on POKEY SKSTAT/POT/IRQ ($EB4B), hanging before Ready.
"$BIN" --800 --headless 110 --regs --text --shot "$OUT/19_pokey_removed_hang.png" \
    --fault A101:removed > "$OUT/19_pokey_removed_hang.txt" 2>&1 &

# - Console SYSTEM RESET switch (J114.1 -> /RNMI on ANTIC pin 6) pressed mid-session -> triggers warm NMI reset.
A800HW_TYPE=$(printf 'PRINT 999\n ') \
    "$BIN" --800 --headless 200 --regs --text --shot "$OUT/20_system_reset_nmi.png" \
    --at 175:RESET:pressed --at 179:RESET:released > "$OUT/20_system_reset_nmi.txt" 2>&1 &

# Power Supply Board (CA014804) & Multi-Rail (+5V, +12V, -5V) + Monitor DIN-5 (J205) faults:
# - A202 (7805 +5V regulator) pulled -> entire +5V rail unpowered -> 6502B reports "unpowered".
"$BIN" --800 --headless 60 --regs --text --shot "$OUT/21_a202_7805_removed.png" \
    --fault A202:removed > "$OUT/21_a202_7805_removed.txt" 2>&1 &

# - S201 (top cover interlock switch) open -> cuts AC to bridge rectifier -> 6502B "unpowered".
"$BIN" --800 --headless 60 --regs --text --shot "$OUT/22_s201_interlock_open.png" \
    --fault S201:open > "$OUT/22_s201_interlock_open.txt" 2>&1 &

# - A201 (78M12 +12V regulator) pulled -> 6502B (+5V) still runs, but all 24x 4116 DRAMs lose VDD -> no boot.
"$BIN" --800 --headless 110 --regs --text --shot "$OUT/23_a201_78m12_removed.png" \
    --fault A201:removed > "$OUT/23_a201_78m12_removed.txt" 2>&1 &

# - CR201 (-5V Zener bias supply) pulled -> 6502B (+5V) still runs, but all 24x 4116 DRAMs lose VBB -> no boot.
"$BIN" --800 --headless 110 --regs --text --shot "$OUT/24_cr201_neg5v_removed.png" \
    --fault CR201:removed > "$OUT/24_cr201_neg5v_removed.txt" 2>&1 &

# - A104 (CA1458 audio/chroma op-amp on motherboard) pulled -> boots to Ready in crisp monochrome B&W.
"$BIN" --800 --headless 110 --regs --text --shot "$OUT/25_a104_opamp_removed_bw.png" \
    --fault A104:removed > "$OUT/25_a104_opamp_removed_bw.txt" 2>&1 &

# - J205 Monitor DIN-5 ground pin (J205.2) open -> CPU runs, monitor loses composite sync (CRT snow).
"$BIN" --800 --headless 110 --regs --text --shot "$OUT/26_j205_mon_gnd_open.png" \
    --fault J205.2:open > "$OUT/26_j205_mon_gnd_open.txt" 2>&1 &

# - Dirty/oxidized gold card-edge finger 1 (D0) on RAM Slot 2 card (S2_J501.1:open) -> OS RAM check stops at 16K.
A800HW_TYPE=$(printf '? FRE(0)\n ') \
    "$BIN" --800 --headless 180 --regs --text --shot "$OUT/27_ram2_finger_open.png" \
    --fault S2_J501.1:open > "$OUT/27_ram2_finger_open.txt" 2>&1 &

# - FujiNet alone on the SIO port: it answers D1: from its CONFIG image and CONFIG starts.
"$BIN" --800 --headless 1500 --nobasic --no-drive --fujinet --regs --text \
    > "$OUT/38_fujinet_config.txt" 2>&1 &

# - The FujiNet's DATA IN buffer output (U4 pin 6) lifted: its replies never reach POKEY.
"$BIN" --800 --headless 1500 --nobasic --no-drive --fujinet --regs --text --fault FN_U4.6:open \
    > "$OUT/39_fujinet_datain_open.txt" 2>&1 &

# - Joysticks: switches close PIA lines and TRIG to ground on J110-J113; BASIC reads them back.
A800HW_JOY=1:RF A800HW_TYPE=$(printf '?STICK(0);"/";STRIG(0);"/";PEEK(54018)\n ') \
    "$BIN" --800 --headless 700 --text > "$OUT/41_stick_port1.txt" 2>&1 &
A800HW_JOY=4:UR A800HW_TYPE=$(printf '?STICK(3);"/";STICK(0)\n ') \
    "$BIN" --800 --headless 700 --text > "$OUT/42_stick_port4.txt" 2>&1 &
# - Port 1's UP contact (J110 pin 1) lifted: pushing up no longer reaches PA0.
A800HW_JOY=1:U A800HW_TYPE=$(printf '?STICK(0);"/";PEEK(54018)\n ') \
    "$BIN" --800 --headless 700 --text --fault J110.1:open > "$OUT/43_stick_up_open.txt" 2>&1 &
# - The same stick read through the full wiring path.
A800HW_JOY=1:RF A800HW_TYPE=$(printf '?STICK(0);"/";STRIG(0);"/";PEEK(54018)\n ') \
    "$BIN" --800 --headless 700 --text --no-fast > "$OUT/44_stick_port1_wiring.txt" 2>&1 &

# Disk tests need a real Atari disk image (kept outside the repo), booted with no cartridge:
#   A800HW_DISK=/path/to/dos20s.atr A800HW_DISK_EXPECT='SELECT ITEM OR RETURN FOR MENU'
DISK="${A800HW_DISK:-}"
if [ -n "$DISK" ] && [ -f "$DISK" ]; then
    # - External Atari 810 Disk Drive D1: booting "$DISK" over physical 19.2 kbaud SIO (J204 <-> D1_J107),
    #   the drive running its own firmware on its 6507, 6532 and 1771.
    "$BIN" --800 --headless 1400 --nobasic --regs --text --shot "$OUT/28_sio_disk_boot.png" \
        "$DISK" > "$OUT/28_sio_disk_boot.txt" 2>&1 &

    # - Logic analyzer on the SIO cable at pin level, triggered on COMMAND falling: it decodes the
    #   boot's first command frames from DATA OUT and the drive's ACK/COMPLETE from DATA IN.
    A800HW_LA=J204.7,J204.5,J204.3 "$BIN" --800 --headless 200 --nobasic --no-fast \
        "$DISK" > "$OUT/45_logic_sio_decode.txt" 2>&1 &

    # - Lifting J204 pin 3 (SIO DATA IN) breaks disk boot over SIO -> the disk never loads.
    "$BIN" --800 --headless 1400 --nobasic --regs --text --shot "$OUT/29_sio_datain_open.png" \
        --fault J204.3:open "$DISK" > "$OUT/29_sio_datain_open.txt" 2>&1 &

    # - The same boot answered by the protocol model instead of the drive's chips.
    "$BIN" --800 --headless 1400 --nobasic --regs --text --simple-drive \
        "$DISK" > "$OUT/30_sio_simple_drive_boot.txt" 2>&1 &

    # - The drive taken off the SIO cable: the diskette is never read.
    "$BIN" --800 --headless 1400 --nobasic --regs --text --no-drive \
        "$DISK" > "$OUT/31_sio_no_drive.txt" 2>&1 &

    # - The whole machine at pin level, the drive running from its side and rear boards.
    "$BIN" --800 --headless 1300 --nobasic --regs --text --no-fast \
        "$DISK" > "$OUT/32_drive_boards_boot.txt" 2>&1 &

    # - The 810's 1 MHz clock lifted off the Z101 divider (pin 11): the drive's 6507 never runs.
    "$BIN" --800 --headless 1300 --nobasic --regs --text --fault D1_Z101.11:open \
        "$DISK" > "$OUT/33_drive_clock_open.txt" 2>&1 &

    # - R125 open: the stepper coils lose +12V, the head cannot leave its track.
    "$BIN" --800 --headless 1300 --nobasic --regs --text --fault D1_R125:open \
        "$DISK" > "$OUT/34_drive_stepper_open.txt" 2>&1 &

    # - The drive-code switches set to D2: at pin level (S101B closes PA0 to ground): no D1: boots.
    "$BIN" --800 --headless 1300 --nobasic --regs --text --no-fast --fault DRIVE_CODE:1 \
        "$DISK" > "$OUT/35_drive_code_d2.txt" 2>&1 &

    # - DOS up from D1:, then the switches moved to D2:: DOS lists the same diskette as D2:.
    A800HW_TYPE_AT=1450 A800HW_TYPE=$'~~A\n~~D2:\n~' \
    "$BIN" --800 --headless 2300 --nobasic --regs --text --at 1400:DRIVE_CODE:1 \
        "$DISK" > "$OUT/36_drive_code_d2_dir.txt" 2>&1 &

    # - Mixed mode as the UI runs it: the first 2000 cycles of each frame at pin level, the rest
    #   fast, so the drive hands over between its boards and its fast model every frame.
    A800HW_PIN_SLICE=2000 "$BIN" --800 --headless 1400 --nobasic --regs --text \
        "$DISK" > "$OUT/37_drive_mixed_slice.txt" 2>&1 &

    # - The 810 and a FujiNet on the same bus: the FujiNet ignores the first STATUS frames to D1:
    #   so a real drive answers, sees the READ and stands its CONFIG disk down.
    "$BIN" --800 --headless 1400 --nobasic --regs --text --fujinet \
        "$DISK" > "$OUT/40_fujinet_and_810.txt" 2>&1 &
fi

wait

echo ""
echo "Verifying emergent fault outcomes:"
check_contains     "$OUT/01_healthy_48k.txt"       "42"                              "01_healthy_48k (math)"
check_contains     "$OUT/01_healthy_48k.txt"       "37902"                           "01_healthy_48k (48K FRE)"
check_not_contains "$OUT/01_healthy_48k.txt"       "contention on net D"             "01_healthy_48k (D0..D7 clean)"
check_contains     "$OUT/02_memo_pad.txt"          "memo pad"                        "02_memo_pad"
check_contains     "$OUT/03_hello_xex.txt"         "HELLO FROM 48K ATARI 800 DRAM!"  "03_hello_xex"
check_contains     "$OUT/04_ram3_removed_32k.txt"  "29710"                           "04_ram3_removed (32K RAM)"
check_contains     "$OUT/05_ram2_removed_16k.txt"  "13326"                           "05_ram2_removed (16K RAM)"
check_not_contains "$OUT/06_ram1_removed_dead.txt" "Ready"                           "06_ram1_removed (no ZP/stack)"
check_contains     "$OUT/07_slot2_4116_removed.txt" "13326"                          "07_slot2_4116_removed (stops @16K)"
check_not_contains "$OUT/08_math_rom_removed.txt"  "42"                              "08_math_rom_removed (FP broken)"
check_not_contains "$OUT/09_os_rom_f_removed.txt"  "Ready"                           "09_os_rom_f_removed (dead)"
check_not_contains "$OUT/10_os_rom_e_removed.txt"  "Ready"                           "10_os_rom_e_removed (dead)"
check_contains     "$OUT/11_crystal_open.txt"      "CPU: no clock"                   "11_crystal_open"
check_contains     "$OUT/12_por_resistor_open.txt" "CPU: in reset"                   "12_por_resistor_open"
check_contains     "$OUT/13_z301_nor_removed.txt"  "CPU: no clock"                   "13_z301_nor_removed"
check_not_contains "$OUT/14_z105_ls243_removed.txt" "Ready"                          "14_z105_ls243_removed"
check_contains     "$OUT/16_gtia_an2_open.txt"     "CPU: running"                    "16_gtia_an2_open (CPU runs)"
check_not_contains "$OUT/16_gtia_an2_open.txt"     "Ready"                           "16_gtia_an2_open (video corrupt)"
check_contains     "$OUT/17_kb_cd4051_removed.txt" "Ready"                           "17_kb_cd4051_removed (boots)"
check_not_contains "$OUT/17_kb_cd4051_removed.txt" "PRINT"                           "17_kb_cd4051_removed (keys dead)"
check_contains     "$OUT/18_pia_removed.txt"       "Ready"                           "18_pia_removed (boots)"
check_not_contains "$OUT/19_pokey_removed_hang.txt" "Ready"                          '19_pokey_removed (OS hangs @ $EB4B)'
check_contains     "$OUT/20_system_reset_nmi.txt"  "Ready"                           "20_system_reset_nmi (warm reset)"
check_not_contains "$OUT/20_system_reset_nmi.txt"  "999"                             "20_system_reset_nmi (screen cleared)"
check_contains     "$OUT/21_a202_7805_removed.txt" "CPU: unpowered"                  "21_a202_7805_removed (+5V dead)"
check_contains     "$OUT/22_s201_interlock_open.txt" "CPU: unpowered"                "22_s201_interlock_open (AC cut)"
check_contains     "$OUT/23_a201_78m12_removed.txt" "CPU: running"                   "23_a201_78m12_removed (CPU +5V ok)"
check_not_contains "$OUT/23_a201_78m12_removed.txt" "Ready"                          "23_a201_78m12_removed (4116 VDD dead)"
check_contains     "$OUT/24_cr201_neg5v_removed.txt" "CPU: running"                  "24_cr201_neg5v_removed (CPU +5V ok)"
check_not_contains "$OUT/24_cr201_neg5v_removed.txt" "Ready"                         "24_cr201_neg5v_removed (4116 VBB dead)"
check_contains     "$OUT/25_a104_opamp_removed_bw.txt" "Ready"                       "25_a104_opamp_removed (B&W Ready)"
check_contains     "$OUT/26_j205_mon_gnd_open.txt" "CPU: running"                    "26_j205_mon_gnd_open (CPU runs)"
check_not_contains "$OUT/26_j205_mon_gnd_open.txt" "Ready"                           "26_j205_mon_gnd_open (CRT snow)"
check_contains     "$OUT/27_ram2_finger_open.txt"  "13326"                           "27_ram2_finger_open (edge finger D0)"
check_contains     "$OUT/38_fujinet_config.txt"    "fujinet.atari8bit.net"           "38_fujinet_config (CONFIG from FujiNet)"
check_not_contains "$OUT/39_fujinet_datain_open.txt" "fujinet.atari8bit.net"         "39_fujinet_datain_open (FN_U4.6 lifted)"
check_contains     "$OUT/41_stick_port1.txt"       "7/0/60"                          "41_stick_port1 (right + fire, PACTL)"
check_contains     "$OUT/42_stick_port4.txt"       "6/15"                            "42_stick_port4 (up-right on PB4-7)"
check_contains     "$OUT/43_stick_up_open.txt"     "15/60"                           "43_stick_up_open (J110.1 lifted)"
check_contains     "$OUT/44_stick_port1_wiring.txt" "7/0/60"                         "44_stick_port1_wiring (no fast path)"
if [ -n "$DISK" ] && [ -f "$DISK" ] && [ -n "${A800HW_DISK_EXPECT:-}" ]; then
    EXP="$A800HW_DISK_EXPECT"
    check_contains     "$OUT/28_sio_disk_boot.txt" "$EXP"                      "28_sio_disk_boot (810 SIO boot)"
    check_not_contains "$OUT/29_sio_datain_open.txt"   "$EXP"                        "29_sio_datain_open (SIO pin 3 lifted)"
    check_contains     "$OUT/30_sio_simple_drive_boot.txt" "$EXP"                    "30_sio_simple_drive_boot (protocol model)"
    check_not_contains "$OUT/31_sio_no_drive.txt"      "$EXP"                        "31_sio_no_drive (drive unplugged)"
    check_contains     "$OUT/32_drive_boards_boot.txt" "$EXP"                        "32_drive_boards_boot (810 at pin level)"
    check_not_contains "$OUT/33_drive_clock_open.txt"  "$EXP"                        "33_drive_clock_open (Z101 pin 11)"
    check_contains     "$OUT/33_drive_clock_open.txt"  "memo pad"                    "33_drive_clock_open (no drive answers)"
    check_not_contains "$OUT/34_drive_stepper_open.txt" "$EXP"                       "34_drive_stepper_open (R125)"
    check_contains     "$OUT/35_drive_code_d2.txt"     "memo pad"                    "35_drive_code_d2 (no D1: answers)"
    check_contains     "$OUT/36_drive_code_d2_dir.txt" "FREE SECTORS"                "36_drive_code_d2_dir (answers as D2:)"
    check_contains     "$OUT/37_drive_mixed_slice.txt" "$EXP"                        "37_drive_mixed_slice (UI's mixed mode)"
    check_contains     "$OUT/40_fujinet_and_810.txt"   "$EXP"                        "40_fujinet_and_810 (real D1: wins)"
    check_contains     "$OUT/45_logic_sio_decode.txt"  "LA: command D1: STATUS [checksum ok]"      "45_logic_sio_decode (command frame)"
    check_contains     "$OUT/45_logic_sio_decode.txt"  "LA: command D1: READ SECTOR 1 [checksum ok]" "45_logic_sio_decode (boot sector read)"
    check_contains     "$OUT/45_logic_sio_decode.txt"  "LA: first bytes in: 41 43"                "45_logic_sio_decode (ACK, COMPLETE)"
else
    # Not run is not a pass: the disk tests need a real image, and going without one fails the suite.
    echo "  [FAIL] 28-37, 40 disk tests not run: set A800HW_DISK to a real disk image and A800HW_DISK_EXPECT to text it shows"
    fail_cnt=$((fail_cnt + 1))
fi

echo ""
printf "Summary: %d passed, %d failed (artifacts in %s)\n" "$pass_cnt" "$fail_cnt" "$OUT"
[ "$fail_cnt" -eq 0 ]
