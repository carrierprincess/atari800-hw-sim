# The FujiNet KIM-1 expansion card: address map and registers

The FujiNet for the KIM-1 (code name Ruby, `hardware/fujinet-kim1`, block `fujinet-kim1`) is one
board on the KIM-1's two edge connectors. It does three things, and each works without the others:

1. the teletype: 20 mA current loops on the application connector, run by the ESP32-S3;
2. the cassette: the ESP32-S3 records the monitor's DUMP from AUDIO OUT HIGH (A-P, through an
   LM311) and plays tapes into its LOAD on AUDIO IN (A-L, through a divider), in the monitor's
   own tape format (User Manual Appendix E);
3. the expansion card: memory, a loader ROM, a bank window onto an eMMC, and a mailbox to the
   FujiNet, served on the expansion connector by an RP2354B.

This page is the card's programming reference: what the 6502 sees and where.

## Which addresses the card takes

The KIM-1 decodes only its lowest 8 KB ($0000-$1FFF). Its 74LS145 address decoder (U4) has a
fourth input, DECODE ENABLE, on the application connector at A-K. While A-K is low the KIM-1
answers in every 8 KB block, because it ignores AB13-AB15. While A-K is high it answers nowhere.
The User Manual (chapter 6, figures 6-1 and 6-2) has an expansion drive A-K from AB13-AB15.

The card does that. The RP2354B drives DECODE ENABLE from AB13-AB15 on every cycle:

| AB15-AB13 | Range | DECODE ENABLE | Who answers |
| --- | --- | --- | --- |
| 000 | $0000-$1FFF | low | the KIM-1: RAM, the 6530s, the monitor |
| 001-110 | $2000-$DFFF | high | the card |
| 111 | $E000-$FFFF | low | the KIM-1 again: $FFFA-$FFFF read the monitor's vectors at $1FFA-$1FFF, as on a bare KIM-1 |

The KIM-1's own reset, NMI and IRQ vectors therefore keep working with the card fitted.
$E000-$FFFF is a mirror of $0000-$1FFF, as it is on a bare KIM-1.

A 1K resistor (R7) pulls DECODE ENABLE to ground. This makes it the User Manual's ground strap
whenever the RP2354B is not driving the line: unprogrammed, held in reset, or off. Without the
card's firmware, the KIM-1 runs as if strapped, and the card is invisible.

The card does not use K1-K4 (the KIM-1's spare 1K selects for $0400-$13FF). They stay free for
other expansion.

## The map

| Range | Size | What |
| --- | --- | --- |
| $2000-$9FFF | 32 KB | RAM (the RP2354B's own SRAM), read and write |
| $A000-$BFFF | 8 KB | the bank window: one 8 KB bank of the eMMC's bank store |
| $C000-$DEFF | 7.75 KB | the loader ROM (FujiOS loader), read only |
| $DF00-$DF7F | 128 bytes | registers |
| $DF80-$DFFF | 128 bytes | the mailbox buffer, read and write |

The card's RAM reads $00 after power-on, because the firmware clears it before serving the bus.
Writes to the loader ROM are ignored. Reads of a register the table below does not list return
$00.

## Registers

| Address | Name | Access | Meaning |
| --- | --- | --- | --- |
| $DF00 | CMD | W | a write starts a mailbox command: STATUS.BUSY sets until it ends |
| $DF01 | STATUS | R | bit 7 BUSY, bit 6 ERROR (the last command or bank operation failed), bit 5 STORAGE (the eMMC answered at start-up), bit 4 WINDOW (the window holds the bank BANK names) |
| $DF02 | DEVICE | R/W | the command's device: $00 the card itself; other devices answer ERROR $02 for now |
| $DF03-$DF06 | AUX1-AUX4 | R/W | the command's arguments |
| $DF07-$DF08 | LEN | R/W | bytes in the buffer: what a command sends, then what its answer holds (low byte first) |
| $DF09 | ERRCODE | R | why ERROR is set: $01 unknown command, $02 no such device, $03 no storage, $04 bank out of range, $05 storage error, $06 window not writable |
| $DF10-$DF12 | BANK | R/W | the bank number, 24 bits, low byte at $DF10. A write to $DF10 loads that bank into the window |
| $DF13 | BANKCTL | R/W | bit 0 WE (the window takes writes). Writing a value with bit 7 set writes the window back to its bank, and reads give bit 7 clear |
| $DF14-$DF17 | ID | R | "FUJI" (ASCII) |
| $DF18-$DF19 | VERSION | R | the interface version, major then minor: 1, 0 |

To load a bank, write BANK's high bytes ($DF12, $DF11) first and the low byte ($DF10) last. Then
poll STATUS until BUSY clears. ERROR set with ERRCODE $04 means the bank is past the end of the
bank store. Bank loads take the eMMC's time, about 0.5 ms for 8 KB at the card's bus clock. The
window keeps its old bytes until a load succeeds.

To change a bank, set BANKCTL.WE and write into the window. Then write $81 to BANKCTL to store
the window and poll STATUS. With WE clear, writes to the window are ignored. Storing with WE clear
sets ERROR with ERRCODE $06.

## Mailbox commands

Put the device in DEVICE, the arguments in AUX1-AUX4 and LEN, and any payload in the buffer.
Then write the command to CMD and poll STATUS until BUSY clears. The answer is in the buffer,
LEN bytes long.

Commands of device $00, the card:

| CMD | Name | Answer |
| --- | --- | --- |
| $01 | IDENT | the card's name and firmware version as text ending in $0D: "FUJINET KIM-1 CARD 1.0" |
| $02 | STORAGE | 10 bytes: the eMMC's sector count (4 bytes), the bank store's size in banks (3 bytes), the first sector of FujiDOS (3 bytes); all low byte first. ERROR $03 without storage |

The network and FujiDOS devices go through the ESP32-S3, over the UART between the two chips
(RP2354B GPIO44/45 to ESP32-S3 IO4/IO5). They are not served yet, and they answer ERROR $02.

## The eMMC

The FORESEE FEMDRW008G-88A39 (8 GB, 15,269,888 sectors of 512 bytes) sits on the RP2354B's
GPIO30-GPIO36 (CLK, CMD, DAT0-DAT3, RST_n). The firmware runs it as a 4-bit eMMC host in PIO.
Sectors are laid out like this:

| Sectors | What |
| --- | --- |
| 0-2047 | reserved (1 MB): the card's own settings |
| 2048-526335 | the bank store: banks 0-32767, 16 sectors (8 KB) each, bank n from sector 2048 + 16n |
| 526336-end | FujiDOS: local storage for when there is no network (served through the mailbox, to come) |

A new eMMC reads $00 everywhere, so every bank of a new card is zero.

## The loader ROM

The loader ROM is the FujiOS loader, our own 6502 program (`src/blocks/rp2350/kim1card/loader.s`,
ca65). It is built into the RP2354B's flash beside the firmware. Start it from the monitor at
$C000 (`C000 G` on the teletype). It asks the card who it is and what storage it has, and prints
the answers over the teletype through the monitor's OUTCH.

## The RP2354B's pins

| GPIO | Signal | Connector contact |
| --- | --- | --- |
| 0-7 | D0-D7 | E-15 to E-8 (D0 at E-15) |
| 8-23 | A0-A15 | E-A to E-T (A0 at E-A, A15 at E-T) |
| 24 | PHI2 (O2) | E-U |
| 25 | R/W | E-V |
| 26 | /RES | E-7 |
| 27 | DECODE ENABLE | A-K (with R7, 1K to ground) |
| 30-36 | eMMC CLK, CMD, DAT0-DAT3, RST_n | |
| 44, 45 | UART to the ESP32-S3 (TX, RX) | |

The RP2354B's GPIOs take 5 V while IOVDD is up. It reads the KIM-1's TTL levels directly and
drives 3.3 V highs, which TTL and NMOS inputs take as high.
