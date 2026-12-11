# Jezebel

Our 130XE-compatible main board: the five large chips in sockets, the 130XE's own video, keyboard,
controller, SIO, cartridge and ECI circuits, and an FPGA module in place of the RAM, ROM, decoding
and clock parts. This file is written by `tools/make_jezebel.py`; do not edit it by hand.

Stage 3 holds the schematic only (`jezebel.kicad_sch` and one file per sheet). There is no board yet.

**This is the E-ATX main board** (305 x 330 mm, a PC case and a PC power supply), complete on its own: the Atari
core, three FPGAs, the Zynq module, the service controller, storage, USB with the on-board FujiNet and the
ESP32-C6 radio, video in and out, sound, serial ports and the level bank, the cellular socket, the telephone
line and modem, the headers, lights, sensors and receiver, the prototype area, two compute sockets and the
headers a PC case plugs into. The six card slots (`SLOTS.md`) and the PC card slot are for expansion only. The first FPGA (U60)
has the Atari side, the module link, the slots, storage and the compute sockets; the second, Cleo (U62), has
the outside world. They are joined by six 2.5 V lines and one transceiver lane, and share one JTAG chain and
the 10 MHz reference. Not on this board: the instrument network ports and SFP cage (cut from the Serial
sheet by net prefix; they are the card **Lacey**), and the card-only modules (cards).
`python3 tools/make_jezebel.py sch <file> --all` still builds the earlier everything-on-one-board
schematic with its own DC inputs, kept so that nothing is deleted. **This board is a PC motherboard: its
only power input is the PC supply** (the 24-pin connector and two 8-pin 12 V connectors).

Sheet modules cut down for the main board (parts left out): comms 76, io 49, store 13, usb 5. The rules are `MAIN_RULES` in the generator.

## Sheets

| Sheet | File | Parts | Nets |
| --- | --- | --- | --- |
| Atari core | `jezebel-core.kicad_sch` | 325 | 271 |
| Venus module | `jezebel-venus.kicad_sch` | 8 | 93 |
| Bus bridge | `jezebel-bridge.kicad_sch` | 35 | 117 |
| Board FPGA | `jezebel-fpga.kicad_sch` | 102 | 350 |
| Second FPGA (Cleo) and reference clock | `jezebel-cleo.kicad_sch` | 203 | 405 |
| Third FPGA | `jezebel-f3.kicad_sch` | 103 | 340 |
| Power (PC supply) | `jezebel-power.kicad_sch` | 160 | 88 |
| Service controller | `jezebel-svc.kicad_sch` | 237 | 223 |
| Sound sockets and audio | `jezebel-audio.kicad_sch` | 343 | 365 |
| Cellular | `jezebel-cell.kicad_sch` | 57 | 47 |
| Serial, network and level bank | `jezebel-comms.kicad_sch` | 336 | 308 |
| Compute module sockets | `jezebel-compute.kicad_sch` | 291 | 473 |
| Headers, lights, sensors and receiver | `jezebel-io.kicad_sch` | 516 | 403 |
| Telephone line and modem | `jezebel-modem.kicad_sch` | 136 | 108 |
| Case headers and fans | `jezebel-panel.kicad_sch` | 132 | 102 |
| Glue and prototype area | `jezebel-proto.kicad_sch` | 160 | 291 |
| Card slots | `jezebel-slots.kicad_sch` | 524 | 686 |
| Storage | `jezebel-store.kicad_sch` | 66 | 55 |
| USB and radios | `jezebel-usb.kicad_sch` | 261 | 254 |
| Video in and out | `jezebel-video.kicad_sch` | 204 | 232 |

## 130XE parts left out

The netlist is `data/atari130xe_board.json` (C070067).

| Parts | Why |
| --- | --- |
| A1 (~) | RF modulator (replaced by header J9 with its five signals) |
| C9 (1nF), C12 (1nF), C14 (1nF), C32 (18pF), C33 (10pF), C105 (100nF), L2 (FB), L37 (FB or 470R), Q4 (2N3904), Q5 (2N3904), R18 (220R), R26 (2k2), R27 (220R), R28 (910k), R29 (1M), YA1 (See Note), YB1 (See Note) | main oscillator and its +5B supply (clocks come from the 3.3 V logic) |
| C29 (100nF), L103 (100uH), U6 (C061991/FREDDIE) | FREDDIE and its supply filter |
| C34 (100nF), C35 (100nF), C36 (100nF), C37 (100nF), C38 (100nF), C39 (100nF), C40 (100nF), C41 (100nF), C113 (100nF), C114 (100nF), C115 (100nF), C116 (100nF), C117 (100nF), C118 (100nF), C119 (100nF), C120 (100nF) | RAM decoupling |
| C59 (22pF), C60 (56pF), C61 (100nF), C111 (820pF), C206 (27pF), L8 (15uH), Q6 (2N3904), R69 (6k8), R70 (10k), R71 (470R), R72 (1k), R73 (1k), U21 (74LS74), W2 (Jumper_2_Open), Y2 (4.33618MHz) | PAL color oscillator (the color clock comes from the 3.3 V logic) |
| J7 (DIN-7), SW1 (SW_SPDT) | power jack and switch (power input is a later sheet) |
| R12 (3k), U2 (74LS138) | address decoder (chip selects come from the 3.3 V logic) |
| R110 (33R), R111 (33R), U3 (MMU), U34 (MMMU) | MMU and EMMU (address decoding and bank select move to the 3.3 V logic) |
| U4 (BASIC), U5 (OS ROM) | OS and BASIC ROM sockets (ROMs load from files) |
| U9 (4164), U10 (4164), U11 (4164), U12 (4164), U13 (4164), U14 (4164), U15 (4164), U16 (4164), U26 (4164), U27 (4164), U28 (4164), U29 (4164), U30 (4164), U31 (4164), U32 (4164), U33 (4164) | RAM: served on the bus by the 3.3 V logic |
| U35 (74LS95) | HALT delay for the EMMU |

## 130XE parts kept

259 parts, with the 130XE's reference numbers and nets: C1, C2, C3, C4, C5, C6, C7, C8, C10, C11, C13, C15, C16, C17, C18, C19, C20, C21, C22, C23, C24, C25, C26, C27, C28, C30, C31, C42, C43, C44, C45, C46, C47, C48, C50, C51, C58, C62, C63, C64, C65, C66, C68, C69, C70, C71, C72, C73, C74, C75, C76, C77, C78, C79, C80, C81, C82, C83, C84, C85, C86, C87, C88, C89, C90, C91, C92, C93, C94, C95, C96, C97, C98, C101, C102, C103, C112, C200, C201, C204, C205, C301, C302, C303, C304, C305, C306, C307, C308, C309, C310, CR2, CR3, CR4, CR5, J1, J2, J5, J6, J8, JA4, JB4, L1, L3, L4, L5, L6, L7, L9, L10, L11, L12, L13, L15, L16, L17, L18, L19, L20, L21, L22, L23, L25, L26, L27, L28, L29, L30, L31, L32, L102, Q1, Q2, Q3, Q7, R1, R2, R3, R4, R5, R6, R7, R8, R9, R10, R11, R13, R14, R15, R19, R20, R21, R22, R23, R24, R25, R30, R31, R33, R34, R35, R36, R37, R38, R39, R40, R41, R42, R43, R44, R45, R46, R47, R48, R49, R50, R51, R52, R53, R74, R75, R76, R77, R78, R79, R80, R81, R82, R83, R84, R85, R86, R87, R88, R89, R90, R91, R92, R93, R94, R95, R96, R116, R117, R118, R119, R120, R121, R122, R123, R124, R125, R126, R127, R128, R129, R130, R131, R132, R133, R134, R135, R136, R137, R138, R139, R140, R141, R142, R143, R144, R145, R146, R147, R148, R149, R150, R151, R152, R153, R200, R201, R202, R203, R204, R205, R206, U1, U7, U8, U17, U18, U19, U20, U22, U23, U24, U25, W1.

Through-hole parts became surface-mount ones of the same value; the 2N3904s became MMBT3904, the MPSA55
an MMBTA56, the 74LS08 a 74HCT08. J9 is new: a header with the RF modulator's five pins and ground.
SALLY's pin 38 is named VSS: it is ground in the netlist and in the bench's pin table.

## Pins left open

None: no kept pin was left alone on a net once the parts above were gone.

## Bus bridge

| Part | 5 V net | 3.3 V net | Use |
| --- | --- | --- | --- |
| U40 | `A0` | `VA0` | read |
| U40 | `A1` | `VA1` | read |
| U40 | `A2` | `VA2` | read |
| U40 | `A3` | `VA3` | read |
| U40 | `A4` | `VA4` | read |
| U40 | `A5` | `VA5` | read |
| U40 | `A6` | `VA6` | read |
| U40 | `A7` | `VA7` | read |
| U41 | `A8` | `VA8` | read |
| U41 | `A9` | `VA9` | read |
| U41 | `A10` | `VA10` | read |
| U41 | `A11` | `VA11` | read |
| U41 | `A12` | `VA12` | read |
| U41 | `A13` | `VA13` | read |
| U41 | `A14` | `VA14` | read |
| U41 | `A15` | `VA15` | read |
| U42 | `R//W` | `VRW` | read |
| U42 | `PHI2` | `VPHI2` | read |
| U42 | `HALT` | `VHALT` | read |
| U42 | `/REF` | `VnREF` | read |
| U42 | `/RST` | `VnRST` | read |
| U42 | `/IRQ` | `VnIRQ` | read |
| U42 | `/NMI` | `VnNMI` | read |
| U42 | `RDY` | `VRDY` | read |
| U43 | `PB0` | `VPB0` | read |
| U43 | `PB1` | `VPB1` | read |
| U43 | `PB2` | `VPB2` | read |
| U43 | `PB3` | `VPB3` | read |
| U43 | `PB4` | `VPB4` | read |
| U43 | `PB5` | `VPB5` | read |
| U43 | `PB7` | `VPB7` | read |
| U43 | `RD4` | `VRD4` | read |
| U44 | `RD5` | `VRD5` | read |
| U44 | `/MPD` | `VnMPD` | read |
| U44 | `/EXTSEL` | `VnEXTSEL` | read |
| U45 | `D0` | `VD0` | both ways |
| U45 | `D1` | `VD1` | both ways |
| U45 | `D2` | `VD2` | both ways |
| U45 | `D3` | `VD3` | both ways |
| U45 | `D4` | `VD4` | both ways |
| U45 | `D5` | `VD5` | both ways |
| U45 | `D6` | `VD6` | both ways |
| U45 | `D7` | `VD7` | both ways |
| U46 | `COLOR_OSC` | `VCOLOR_OSC` | driven |
| U46 | `PAL` | `VPAL` | driven |
| U46 | `GTIAsel` | `VGTIAsel` | driven |
| U46 | `/POKEYCS` | `VnPOKEYCS` | driven |
| U46 | `/PIACS` | `VnPIACS` | driven |
| U46 | `/CCTL` | `VnCCTL` | driven |
| U46 | `D1xx` | `VD1xx` | driven |
| U46 | `S4` | `VS4` | driven |
| U47 | `S5` | `VS5` | driven |
| U47 | `RST_TRIG` | `VRST_TRIG` | driven |
| U48 | `/IRQ` | `VnIRQ_PULL` | pulled low |
| U48 | `/NMI` | `VnNMI_PULL` | pulled low |
| U48 | `RDY` | `VRDY_PULL` | pulled low |

`VD_DIR` high sends the 3.3 V side onto the data bus; `VD_OEn` and `VOUT_OEn` are pulled high, so the bridge
drives nothing until the FPGA is running. 59 signals cross it, all on the board FPGA.

## Composite video

The 130XE makes composite inside its RF modulator can: luma with sync goes in on the can's pin 2 (Q3's
emitter), chroma on pin 3, and composite comes out on pin 5 to the monitor jack (traced in the netlist).
With the can gone, U50 (LMH6643) and R900-R907 do that job. **This mixer is ours, not Atari's.** Its two
gains are set from the 130XE's own output resistors so the composite pin carries the same share of luma
and chroma as the luma and chroma pins do (0.60 and 0.33 into 75 ohms). The 2.0 V reference is estimated
from signal levels worked out from the resistor ladder, not measured. Take R907 off to use a modulator
on J9 instead.

## Board FPGA pins

XC7A100T-2FGG676I, from KiCad's symbol for this device and package: 300 I/O pins in six banks and
8 transceivers (two quads). All of its banks are of the 3.3 V-capable kind.

| Bank | Supply | Pins | Used | Free | Use |
| --- | --- | --- | --- | --- | --- |
| 13 | +3V3 | 50 | 50 | 0 | bus bridge overflow, service controller; then single-ended lines |
| 14 | +3V3 | 50 | 50 | 0 | configuration flash, 50 MHz clock; then single-ended lines and HDMI out |
| 15 | +3V3 | 50 | 47 | 3 | bus bridge; then single-ended lines |
| 16 | +2V5 | 50 | 48 | 2 | link to the module; slot links and direct pairs (2.5 V) |
| 34 | +2V5 | 50 | 48 | 2 | slot links and direct pairs (2.5 V) |
| 35 | +2V5 | 50 | 44 | 6 | slot links and direct pairs (2.5 V) |
| all | | 300 | 287 | 13 | |

The link to the module is eight differential pairs (LVDS_25): a clock and three data pairs each way, the
clock received on a clock-capable pair at both ends. That is the fewest pairs that give each direction its
own clock and more than one data lane; the protocol is not designed. The module's bank 35 runs at 2.5 V for it.

Clocks the FPGA makes in place of the dropped oscillators: `COLOR_OSC` (GTIA's oscillator input, 3.579545 MHz
on NTSC, a quarter of Y61) and `PAL` (GTIA pin 16). GTIA still makes the fast clock for ANTIC, and ANTIC the
processor clock, as on the 130XE. The PAL frequencies (3.546894 and 4.433619 MHz) have no oscillator yet.

Reset: `RST_TRIG` recharges the 130XE's own reset timer through D700, so the NE555 resets the machine and
lets it go on its usual timing.

## Power rails

| Rail | Voltage | Source | Limit | Load |
| --- | --- | --- | --- | --- |
| `+12V` | 12 V | the PC supply's 24-pin connector, fuse F51 (15 A), 2 milliohm shunt | 12 A: two contacts at 6 A (assumed) | the two compute sockets' converters, fans |
| `+12V_SL` | 12 V | the PC supply's 8-pin 12 V connector, fuse F54 (15 A), 2 milliohm shunt | 15 A fuse | the seven slots' +12 V |
| `+5V` | 5.0 V | the 24-pin connector, fuse F52 (15 A), 2 milliohm shunt | 15 A fuse | the Atari chips, the module, the five low rails, USB, slots |
| `+3V3_PC` | 3.3 V | the 24-pin connector, fuse F53 (15 A), 2 milliohm shunt | 15 A fuse | slots and the M.2 sockets only |
| `-12V` | -12 V | the 24-pin connector, 0.5 A resettable fuse, 0.5 ohm sense | about 0.3 A from a PC supply (from memory) | slots |
| `+3V3_AON` | 3.3 V | LMR38010 from the standby 5 V through a 1.1 A resettable fuse | 1 A converter rating | service controller and everything it watches with |
| `+1V0` | 1.0 V | TPS56628 (U75) from +12V | 6 A converter rating (limit 6.6 A at least) | core and block RAM of the three FPGAs: 4.5 A assumed (1.5 A each; DS181 not read, estimator not run) |
| `+1V8` | 1.8 V | SY8089A1 (U76) from +5V, after +1V0 | 2 A rating | FPGA auxiliary and XADC, 0.75 A assumed, and the sheets' 0.52 A |
| `+3V3` | 3.3 V | TPS56628 (U77) from +12V, after +1V8 | 6 A rating | ten 3.3 V FPGA banks (1.0 A assumed), flashes, oscillators, the lane clock tree (0.55 A) and the sheets' loads at their limits: see the budget |
| `+2V5` | 2.5 V | TPS56628 (U78) from +12V, after +1V8 | 6 A rating | eight 2.5 V FPGA banks (1.6 A assumed), the two reference fan-outs, the level bank |
| `+1V2` | 1.2 V | SY8089A1 (U79) from +5V, after +1V8 | 2 A rating | the transceivers' termination supply MGTAVTT, through a bead and capacitors at each FPGA: 0.75 A assumed; 10 mA of display pull-ups |
| `+1V0_MGT` | 1.0 V | SY8089A1 (U87) from +5V, with +1V2 | 2 A rating | the transceivers' MGTAVCC only, through a bead and capacitors at each FPGA: 0.75 A assumed |

Order: 5 V, then +1V0, then +1V8, then +3V3, +2V5, +1V2 and +1V0_MGT together.

### Where the power sheet's values come from

Data sheets read on 2026-12-11.

| Part | Values | Source |
| --- | --- | --- |
| U75-U79 SY8089A1 | pins 1 EN, 2 GND, 3 LX, 4 IN, 5 FB; 0.6 V reference; RL 100k and RH from the formula; 1.0 uH; 10 uF in; 2 x 22 uF out; 22 pF feed-forward | Silergy AN_SY8089A1 rev 0.0, pin table, selection table, application section |
| U86 SN74LV1T34 | pins 1 NC, 2 A, 3 GND, 4 Y, 5 VCC; VIH 1.39 V (3 V to 3.3 V), 1.48 V (3.6 V); VIL 0.65 V; input to 5.5 V; edges 20 ns/V or faster, hence the 10k and 330k feedback. PWR_OK reads high at or under 1.43 V and low at or above 0.56 V, against the PC supply's 2.4 V and 0.4 V (those two figures as the owner gave them) | TI SN74LV1T34 data sheet, pin table 5-1, tables 6.3 and 6.5 |
| U75, U77, U78 TPS56628 | pins 1 EN, 2 VFB, 3 VREG5, 4 PG, 5 GND, 6 SW, 7 VBST, 8 VIN; 4.5 to 18 V in; 0.765 V reference; EN high above 1.6 V with 200k to 800k to ground inside; limit 6.6 A at least; R2 22.1k, R1 6.81k / 49.9k / 73.2k and 1.5 uH / 2.2 uH / 2.2 uH for 1.0 / 2.5 / 3.3 V; 22 to 68 uF out; over 10 uF in; 1 uF on VREG5; 0.1 uF VBST to SW | TI TPS56628 data sheet SLVSC94A: pin table, electrical table, table 1, figure 17 |
| U80 TPS3839L30 | 2.63 V falling threshold (2.564 to 2.669 V), 26 mV hysteresis, push-pull output | TI TPS3839 data sheet |
| J50, J53 | the 24-pin and 8-pin pinouts; 6 A a contact | **from memory** of the ATX12V and EPS12V specifications |
| U84 INA226 | A1 and A0 to SCL: address 0x4F | TI INA226 data sheet, table 6-2, as remembered |

**PC supply.** The board's own +3V3 (FPGA banks and logic) is still made here from +5V, after +1V0 and +1V8, so
the FPGA's supply order does not depend on the PC supply's; the PC supply's 3.3 V (`+3V3_PC`) feeds only the slots
and the M.2 sockets. The supply is started by Q50 on PS_ON#, whose gate is pulled up from the standby rail: with no
service controller the board starts when the supply's own switch is on. `HOLD_VIN` high stops the supply;
`HOLD_5V` does nothing on this board. PWR_OK is read on U93 (`VIN_PG`) through the buffer U86. The case's power switch is an input to the
controller (`BTN_POWER`, U93 P13) and does nothing by itself. Read back: +12 V, +5 V and +3.3 V at the connector
(U81), +1V0, +1V8 and +3V3 (U82), the 8-pin 12 V (U84), -12 V voltage and current (U112 inputs 5 and 6).
**Not read: +2V5, +1V2 and +1V0_MGT currents.** There is no -5 V: a card that needs it makes it.

**12 V budget.** The 24-pin connector's two +12 V contacts (12 A at the assumed 6 A each) carry the two compute
sockets (about 7.4 A with both at 40 W) and the four fans (3.2 A at their fuses): 10.6 A. The slots' +12 V is
the 8-pin connector's, through one 15 A fuse: each slot may take 5 A, so three slots at full load use all of
it. The limits are ceilings, not expected loads; the service controller must refuse a set of cards whose ID
records ask for more than the fuse gives. A larger fuse or a second 8-pin connector is an open choice.

Still estimated on this sheet: every load current; the 20 mR and 10 mR shunt values; the 50 V rating written on the input capacitors (chosen for 27 V working, not taken from a part); the two-transistor
sequencer's resistor values; the decoupling counts at the FPGA.

## Protection on the outside connectors

D920 and up: one half of a PESD15VS2UT (C3011176; two diodes to ground, 15 V stand-off, 100 nA leakage at
15 V and 85 pF by the stock listing) on each of these 25 pins:

- J5: pins 1 (`J5_1`), 2 (`J5_2`), 3 (`J5_3`), 4 (`J5_4`), 5 (`J5_5`), 6 (`J5_6`), 9 (`J5_9`)
- J6: pins 1 (`J6_1`), 2 (`J6_2`), 3 (`J6_3`), 4 (`J6_4`), 5 (`J6_5`), 6 (`J6_6`), 9 (`J6_9`)
- J1: pins 1 (`C301_2`), 2 (`C302_2`), 3 (`C303_2`), 5 (`C304_2`), 7 (`COMMAND`), 8 (`MOTOR_CONTROL`), 9 (`PROCEED`), 13 (`INTERRUPT`)
- J2: pins 1 (`LUMA`), 4 (`COMPOSITE`), 5 (`CHROMA`)
**The cartridge port is a cable header, JA4, and it is not a drive port.** The cartridge socket itself is on a
front drive-bay board (a separate board, not drawn), joined by a standard 80-wire, 40-pin drive cable. The
pins follow what the cable fixes: 2, 19, 22, 24, 26, 30 and 40 are ground (the ATA pin list, **from memory, not
re-read**), 20 is the key, 28 and 34 carry nothing because some cables cut or ground them. The lines the main
board drives have 33 ohm in series at the header; the data lines and the lines the cartridge drives are
direct, as on the cartridge port before, and want their series resistors on the front board. Nothing detects
what is plugged in: a disk drive on this cable, or this cable on a PC, is simply wrong and is not protected.

| Pin | Signal | 33 ohm | Pin | Signal | 33 ohm |
| --- | --- | --- | --- | --- | --- |
| 1 | +5V |  | 2 | GND |  |
| 3 | S4 | yes | 4 | A3 | yes |
| 5 | A2 | yes | 6 | A1 | yes |
| 7 | A0 | yes | 8 | D4 |  |
| 9 | D5 |  | 10 | D2 |  |
| 11 | D1 |  | 12 | RD4 |  |
| 13 | A4 | yes | 14 | A5 | yes |
| 15 | A6 | yes | 16 | A7 | yes |
| 17 | A8 | yes | 18 | A9 | yes |
| 19 | GND |  | 20 | no pin (key) |  |
| 21 | A12 | yes | 22 | GND |  |
| 23 | D3 |  | 24 | GND |  |
| 25 | D7 |  | 26 | GND |  |
| 27 | A11 | yes | 28 | not used |  |
| 29 | A10 | yes | 30 | GND |  |
| 31 | R//W | yes | 32 | Bphi2 | yes |
| 33 | D0 |  | 34 | not used |  |
| 35 | D6 |  | 36 | S5 | yes |
| 37 | RD5 |  | 38 | /CCTL | yes |
| 39 | +5V |  | 40 | GND |  |

The cartridge port has 28 signals and the cable leaves 29 pins, so +5 V has the pins left over.
2 pins carry +5 V. **The front controller header, J12** (2x10), carries both controller ports for the same
front board, wired straight across the rear plugs: odd pins 1 to 17 are port 1's pins 1 to 9, even pins 2 to
18 are port 2's, 19 and 20 are ground. Two sticks plugged into the same port front and rear fight each other,
as they would on any machine wired this way.


Why a real peripheral cannot tell: nothing is in series, and nothing clamps to a supply, so the diodes do
nothing between 0 and 15 V except add 85 pF and their leakage. On the paddle pins (5 and 9 of J5 and J6) 85 pF
sits beside the 130XE's 47 nF timing capacitor, under 0.2 %; the leakage at 5 V is below the listed 100 nA at
15 V, which across a 1 megohm paddle would be 0.1 V at the very worst. That last figure is the one to measure.
No fuse or current limit is added to the 5 V pins of the controller ports or SIO: a short there pulls the
rail down as on a 130XE. Left bare: the two audio pins (a diode to ground would clip a signal that swings
below ground), every supply and ground pin, and the cartridge and ECI connectors (the processor bus).
The diode's pin numbers are as remembered, not from a data sheet read today.

## Service controller

U90 is an RP2040 (C2040) with its own flash and 12 MHz crystal. It was picked because it is cheap and well
stocked, has a USB device port and a ROM loader that takes firmware over USB with a blank flash (hold SVC BOOT
while it starts), and open debug-probe firmware for JTAG, SWD and serial already exists for it. It runs from
`+3V3_AON`, a small converter (U97) fed from `VIN_OR`, the joined inputs ahead of the fuse, so it stays up
when the fuse or any rail is off, and needs neither FPGA.

| Pin | Net | Use |
| --- | --- | --- |
| GPIO0 | `SVC_TX` | console out, to the selector |
| GPIO1 | `SVC_RX` | console in, from the selector |
| GPIO2 | `SVC_CAN_TX` | service CAN transmit (the transceiver on the header sheet is not fitted) |
| GPIO3 | `SVC_CAN_RX` | service CAN receive |
| GPIO4 | `SVC_SDA` | service bus data |
| GPIO5 | `SVC_SCL` | service bus clock |
| GPIO6 | `SVC_A7_TCK` | board FPGA JTAG clock |
| GPIO7 | `SVC_A7_TMS` | board FPGA JTAG mode |
| GPIO8 | `SVC_A7_TDI` | board FPGA JTAG data in |
| GPIO9 | `SVC_A7_TDO` | board FPGA JTAG data out (read) |
| GPIO10 | `SVC_ZQ_TCK` | module JTAG clock |
| GPIO11 | `SVC_ZQ_TMS` | module JTAG mode |
| GPIO12 | `SVC_ZQ_TDI` | module JTAG data in |
| GPIO13 | `SVC_ZQ_TDO` | module JTAG data out (read) |
| GPIO14 | `SVC_PROG` | high pulls the board FPGA's PROGRAM_B low |
| GPIO15 | `SVC_INIT` | board FPGA INIT_B: read, or held low |
| GPIO16 | `ETH_CSn` | service network chip select (it shares the recovery card's SPI lines) |
| GPIO17 | `SVC_POR` | high pulls the module's PS_POR_B low |
| GPIO18 | `SD_SCK` | recovery card clock |
| GPIO19 | `SD_MOSI` | recovery card data out |
| GPIO20 | `SD_MISO` | recovery card data in |
| GPIO21 | `SD_CS` | recovery card select |
| GPIO22 | `SVC_HB_R` | heartbeat to the board FPGA |
| GPIO23 | `A7_HB_R` | heartbeat from the board FPGA |
| GPIO24 | `IO_LED_SVC` | light chain data (no chain is drawn on the main board yet) |
| GPIO25 | `SVC_BEEP` | tone for the case speaker header |
| GPIO26 | `SENSE_1V2` | +1V2 level (converter input 0) |
| GPIO27 | `SVC_XINT` | port expander interrupt |
| GPIO28 | `VIN_IMON` | not used on the main board (100k to ground) |
| GPIO29 | `SENSE_VIN` | standby 5 V from the PC supply, 1/11 (converter input 3) |

All 30 pins are used. The slower lines are on a port expander:

| Expander pin | Net |
| --- | --- |
| P00 | `HOLD_VIN` |
| P01 | `HOLD_5V` |
| P02 | `HOLD_1V0` |
| P03 | `HOLD_1V8` |
| P04 | `HOLD_3V3` |
| P05 | `HOLD_2V5` |
| P06 | `HOLD_1V2` |
| P07 | `SD_DET` |
| P10 | `VIN_PG` |
| P11 | `PV_A` |
| P12 | `PV_B` |
| P13 | `BTN_POWER` |
| P14 | `ZQ_DONE` |
| P15 | `SVC_ALIVE` |
| P16 | `SVC_SEL0` |
| P17 | `SVC_SEL1` |

Service bus (I2C, 3.3 V, always on):

| Address | Part | Use |
| --- | --- | --- |
| 0x20 | U93 TCA9535 | holds, power-good lines, card detect, console select |
| 0x24-0x27, 0x34-0x37 | U96 TM1650 | start-up code display |
| 0x40 | U81 INA3221 | the PC supply's +12 V, +5 V and +3.3 V |
| 0x41 | U82 INA3221 | +1V0, +1V8, +3V3 |
| 0x4F | U84 INA226 | the 8-pin connector's +12 V (the slots) |
| 0x57 | U94 MB85RC64TA | event log, 64 kbit FRAM (moved from 0x50 so a card's ID chip at 0x50 to 0x56 cannot answer for it) |
| 0x60 | U111 ATECC608A | secure store (its factory address, as remembered) |
| 0x68 | U95 DS3231M | clock, coin cell |
| 0x74 | U99 PCA9539 | bus stretch switches, buttons, board FPGA DONE, service network interrupt and reset |
| 0x3A | U130 PCF8574A | Cleo's and the third FPGA's DONE, INIT_B and PROGRAM_B |
| 0x3B | U131 PCF8574A | service panel: encoder, two buttons, display reset |
| 0x3C | service panel display | an SSD1309 OLED module on the panel cable (address as such modules are usually set; not read) |

Second expander U99 (PCA9539, 0x74):

| Pin | Net |
| --- | --- |
| IO0_0 | `SB_SNS_EN`: joins socket current converter (ADS7830, 0x48) on this sheet to the bus |
| IO0_1 | `SB_AUDIO_EN`: joins the Sound sockets and audio sheet to the bus |
| IO0_2 | `SB_COMMS_EN`: joins the Serial, network and level bank sheet to the bus |
| IO0_3 | `SB_IO_EN`: joins the Headers, lights, sensors and receiver sheet to the bus |
| IO0_4 | `SB_PANEL_EN`: joins the Case headers and fans sheet to the bus |
| IO0_5 | `SB_SLOTB_EN`: joins slots 6 and 7 on the Card slots sheet to the bus |
| IO0_6 | `SB_SLOTS_EN`: joins the Card slots sheet to the bus |
| IO0_7 | `SB_VIDEO_EN`: joins the Storage sheet to the bus |
| IO1_0 | `SB_USB_EN`: joins the USB and radios sheet to the bus |
| IO1_1 | `BTN_RECOVERY` |
| IO1_2 | `BTN_RESET` |
| IO1_3 | `SVC_DONE` |
| IO1_4 | `ETH_INTn` |
| IO1_5 | `ETH_RSTn` |
| IO1_6 | `CM_FAULT` |
| IO1_7 | `CM_HDMI_SEL` |

Moved to make room on the RP2040 for the service network select (GPIO16), the unfitted CAN pair (GPIO2, GPIO3),
the light chain (GPIO24) and the beeper (GPIO25):

| Line | Was on | Now on |
| --- | --- | --- |
| console select 0 and 1 | GPIO2, GPIO3 | U93 P16, P17 |
| recovery button | GPIO24 | U99 IO1_1 |
| reset button | GPIO25 | U99 IO1_2 |
| board FPGA DONE (read) | GPIO16 | U99 IO1_3 |

The buttons and DONE are now read over the bus, a few milliseconds later than before; the console select
lines have 100k to ground, so with no controller the console is on the board FPGA.

**Service network.** U110 is a W5500 on the recovery card's SPI lines with its own select, a 25 MHz crystal
and jack J94 (HR911105A, transformer inside). Pins and the EXRES1, TOCAP, 1V2O and PMODE connections are from
WIZnet's data sheet v1.1.0; the 49.9 ohm line terminations and center-tap connections are as remembered from
WIZnet's reference schematic and are not checked against it.

**Secure store.** U111 is an ATECC608A (SOIC-8, pins from Microchip's summary data sheet) on the bus itself.
Its address, 0x60, is the factory default as remembered; the summary data sheet does not print it.

**Socket currents.** Each of the five Atari sockets has a 50 milliohm resistor in its supply pin's feed (U7 ANTIC from `+5A`, U8 SALLY from `+5A`, U17 GTIA from `+5A`, U22 POKEY from `U22_VCC`, U23 PIA from `+5A`)
with an INA180A3 across it (U51 to U55, gain 100: 5 V per amp) into U112, an ADS7830 on its own stretch of the
bus. A chip drawing 150 mA sees 7.5 mV less supply; nothing else about the socket changes. The reading stops
at 0.5 A (the converter's 2.5 V reference). The amplifiers run from the always-on supply.


**What it can hold off.** Each hold net drives a transistor that pulls one enable low:

| Hold | Stops |
| --- | --- |
| `HOLD_VIN` | the fuse: everything after VIN |
| `HOLD_5V` | +5V and all below it |
| `HOLD_1V0` | +1V0 |
| `HOLD_1V8` | +1V8 |
| `HOLD_3V3` | +3V3 |
| `HOLD_2V5` | +2V5 |
| `HOLD_1V2` | +1V2 |

**With no controller.** Every hold gate has 100k to ground and the expander's pins are inputs at power-on, so
with U90 or U93 missing, blank or in reset no hold is active and the rails start by themselves in the order
above, from the same chain as before (the three last rails now have an enable each, all fed from +1V8). The
PROGRAM_B and PS_POR_B transistors are off the same way, JTAG belongs to the J60 header, and the board FPGA
configures from its flash. Lost without the controller: the console selector, the start-up code, the log,
the clock, recovery from the card and the power report. The rail lights still work.

**With a controller.** It can stop any rail or the whole board, let them go in any order no faster than
the chain allows, and power-cycle one rail. It cannot start a rail the chain is not ready to start.

**Power good.** The SY8089A1 has no power-good pin. The controller reads the fuse's PG (`VIN_PG`), each power
monitor's power-valid output (`PV_A`: +5V, +3V3; `PV_B`: +1V0, +1V8, +2V5; limits set over the bus), every
monitored voltage and current over the bus, `+1V2` and the input voltage on its own converter inputs. The
monitors moved to the always-on supply and are no longer on the board FPGA, which learns of power through
the controller.

**JTAG.** Two chains, one per device, so a dead device cannot break the other's. The board FPGA's is shared
with J60 through 100 ohm. The module's goes to its connector's JTAG pins.

**Console.** One UART through a 74HC4052 to: 0 the board FPGA (two bank 13 pins), 1 the module (FPGA pins V15
and W15 in bank 34, since the module's table names no processor UART; they carry a console only once the
module's FPGA is loaded to pass one through), 2 and 3 the J93 header for later processors.

**Write protect.** There is no write-protect jumper. Both flashes are the W25Q128JVSIQ, whose four-line bit
is fixed at 1 at the factory; the pin is then IO2 and is never a write-protect input (Winbond W25Q128JV data
sheet, the QE bit and the pin description). Protection is by the flash's status register bits only, set by
software. A jumper to ground on that pin would also have broken four-line reads.

**Lights.** One per rail, switched by the rail itself: lit means present, not in range. Plus the always-on
supply and a controller-alive light.

Estimated on this sheet, not from a data sheet read today: everything around the RP2040 (crystal load
capacitors, 1k in the crystal line, 27 ohm USB resistors, decoupling, the 1k boot resistor: Raspberry Pi's
reference design as remembered); the 74HC4052, TM1650 and display pin numbers (FJ3261AH's pin order in
particular is a guess); the bus addresses; the TCA9535's power-on state; all series and pull resistor values.
From data sheets read today: the LMR38010 pins and values (TI SNVSC73B, tables 6-1, 8-1 and 9-1, section 9.2.2;
the 22 uH is calculated, the table has no 3.3 V row) and the INA3221's open-drain PV pin.

## Budgets

### Board FPGA pins, by bank

Every request of a sheet on this board has a ball. The build stops if a bank group runs out.

| Bank | Supply | Pins | Used | Free | Use |
| --- | --- | --- | --- | --- | --- |
| 13 | +3V3 | 50 | 50 | 0 | bus bridge overflow, service controller; then single-ended lines |
| 14 | +3V3 | 50 | 50 | 0 | configuration flash, 50 MHz clock; then single-ended lines and HDMI out |
| 15 | +3V3 | 50 | 47 | 3 | bus bridge; then single-ended lines |
| 16 | +2V5 | 50 | 48 | 2 | link to the module; slot links and direct pairs (2.5 V) |
| 34 | +2V5 | 50 | 48 | 2 | slot links and direct pairs (2.5 V) |
| 35 | +2V5 | 50 | 44 | 6 | slot links and direct pairs (2.5 V) |
| all | | 300 | 287 | 13 | |

### Cleo (second FPGA) pins, by bank

| Bank | Supply | Pins | Used | Free | Use |
| --- | --- | --- | --- | --- | --- |
| 13 | +3V3 | 50 | 50 | 0 | outside world, 3.3 V |
| 14 | +3V3 | 50 | 50 | 0 | configuration flash, clocks; outside world, 3.3 V |
| 15 | +3V3 | 50 | 42 | 8 | outside world, 3.3 V |
| 16 | +2V5 | 50 | 50 | 0 | link to the first FPGA, display pairs, level-bank lines 0 to 14 (2.5 V) |
| 34 | +3V3 | 50 | 46 | 4 | outside world, 3.3 V |
| 35 | +3V3 | 50 | 42 | 8 | outside world, 3.3 V |
| all | | 300 | 280 | 20 | |

0 plain 3.3 V requests did not fit Cleo's 3.3 V banks and are on the module's free 3.3 V FPGA pins.


### Third FPGA pins, by bank

| Bank | Supply | Pins | Used | Free | Use |
| --- | --- | --- | --- | --- | --- |
| 13 | +3V3 | 50 | 50 | 0 | modem, prototype area, compute modules' dedicated lines (3.3 V) |
| 14 | +3V3 | 50 | 50 | 0 | configuration flash, 50 MHz clock; then as bank 13 |
| 15 | +2V5 | 50 | 50 | 0 | slots 4 to 7: packet links and direct pairs (2.5 V) |
| 16 | +2V5 | 50 | 50 | 0 | 10 MHz reference, link to the first FPGA; then slot pairs and camera lanes (2.5 V) |
| 34 | +2V5 | 50 | 50 | 0 | slot pairs (2.5 V) |
| 35 | +2V5 | 50 | 50 | 0 | slot pairs (2.5 V) |
| all | | 300 | 300 | 0 | |


### FPGA pins, by sheet

| Sheet | FPGA | 2.5 V pins | 3.3 V pair pins | 3.3 V single | All |
| --- | --- | --- | --- | --- | --- |
| Card slots | first FPGA (U60) | 108 | 0 | 5 | 113 |
| Card slots | third FPGA (U67) | 108 | 0 | 3 | 111 |
| Video in and out | first FPGA (U60) | 0 | 8 | 4 | 12 |
| Video in and out | Cleo (U62) | 12 | 0 | 57 | 69 |
| Sound sockets and audio | Cleo (U62) | 0 | 0 | 53 | 53 |
| Compute module sockets | first FPGA (U60) | 0 | 0 | 22 | 22 |
| Headers, lights, sensors and receiver | Cleo (U62) | 0 | 0 | 59 | 59 |
| USB and radios | first FPGA (U60) | 0 | 0 | 18 | 18 |
| Serial, network and level bank | Cleo (U62) | 30 | 0 | 54 | 84 |
| Compute module sockets | third FPGA (U67) | 0 | 0 | 28 | 28 |
| Telephone line and modem | third FPGA (U67) | 0 | 0 | 18 | 18 |
| Glue and prototype area | third FPGA (U67) | 0 | 0 | 28 | 28 |
| Storage | first FPGA (U60) | 0 | 0 | 17 | 17 |
| all sheets | | | | | 632 |

Before these, on the first FPGA the bus bridge, configuration, service, reference, module link and FPGA link pins take 105;
on Cleo, configuration, the 50 MHz clock and the FPGA link take 15.

### Third FPGA spare lines

98 pins no request took, each a named line on a header of the Third FPGA sheet (pin 1 the bank supply; 2, 39 and 40 ground).

| Header | Pin | Net | Ball | Bank | Supply |
| --- | --- | --- | --- | --- | --- |
| J15900 | 3 | `F3_SPA0` | K18 | 15 | +2V5 |
| J15900 | 4 | `F3_SPA1` | L19 | 15 | +2V5 |
| J15900 | 5 | `F3_SPA2` | J16 | 15 | +2V5 |
| J15900 | 6 | `F3_SPA3` | K15 | 15 | +2V5 |
| J15900 | 7 | `F3_SPA4` | J15 | 15 | +2V5 |
| J15900 | 8 | `F3_SPA5` | J14 | 15 | +2V5 |
| J15900 | 9 | `F3_SPA6` | K17 | 15 | +2V5 |
| J15900 | 10 | `F3_SPA7` | K16 | 15 | +2V5 |
| J15900 | 11 | `F3_SPA8` | L14 | 15 | +2V5 |
| J15900 | 12 | `F3_SPA9` | M14 | 15 | +2V5 |
| J15900 | 13 | `F3_SPA10` | L15 | 15 | +2V5 |
| J15900 | 14 | `F3_SPA11` | M15 | 15 | +2V5 |
| J15900 | 15 | `F3_SPA12` | M17 | 15 | +2V5 |
| J15900 | 16 | `F3_SPA13` | M16 | 15 | +2V5 |
| J15900 | 17 | `F3_SPA14` | H19 | 15 | +2V5 |
| J15900 | 18 | `F3_SPA15` | J19 | 15 | +2V5 |
| J15900 | 19 | `F3_SPA16` | L18 | 15 | +2V5 |
| J15900 | 20 | `F3_SPA17` | L17 | 15 | +2V5 |
| J15900 | 21 | `F3_SPA18` | J20 | 15 | +2V5 |
| J15900 | 22 | `F3_SPA19` | K20 | 15 | +2V5 |
| J15900 | 23 | `F3_SPA20` | H18 | 15 | +2V5 |
| J15900 | 24 | `F3_SPA21` | J18 | 15 | +2V5 |
| J15900 | 25 | `F3_SPA22` | G21 | 15 | +2V5 |
| J15900 | 26 | `F3_SPA23` | G20 | 15 | +2V5 |
| J15900 | 27 | `F3_SPA24` | J21 | 15 | +2V5 |
| J15900 | 28 | `F3_SPA25` | K21 | 15 | +2V5 |
| J15900 | 29 | `F3_SPA26` | H22 | 15 | +2V5 |
| J15900 | 30 | `F3_SPA27` | H21 | 15 | +2V5 |
| J15900 | 31 | `F3_SPA28` | H23 | 15 | +2V5 |
| J15900 | 32 | `F3_SPA29` | J23 | 15 | +2V5 |
| J15900 | 33 | `F3_SPA30` | F22 | 15 | +2V5 |
| J15900 | 34 | `F3_SPA31` | G22 | 15 | +2V5 |
| J15900 | 35 | `F3_SPA32` | H24 | 15 | +2V5 |
| J15900 | 36 | `F3_SPA33` | J24 | 15 | +2V5 |
| J15900 | 37 | `F3_SPA34` | E23 | 15 | +2V5 |
| J15900 | 38 | `F3_SPA35` | F23 | 15 | +2V5 |
| J15901 | 3 | `F3_SPA36` | K23 | 15 | +2V5 |
| J15901 | 4 | `F3_SPA37` | K22 | 15 | +2V5 |
| J15901 | 5 | `F3_SPA38` | F24 | 15 | +2V5 |
| J15901 | 6 | `F3_SPA39` | G24 | 15 | +2V5 |
| J15901 | 7 | `F3_SPA40` | D25 | 15 | +2V5 |
| J15901 | 8 | `F3_SPA41` | E25 | 15 | +2V5 |
| J15901 | 9 | `F3_SPA42` | D26 | 15 | +2V5 |
| J15901 | 10 | `F3_SPA43` | E26 | 15 | +2V5 |
| J15901 | 11 | `F3_SPA44` | G26 | 15 | +2V5 |
| J15901 | 12 | `F3_SPA45` | H26 | 15 | +2V5 |
| J15901 | 13 | `F3_SPA46` | F25 | 15 | +2V5 |
| J15901 | 14 | `F3_SPA47` | G25 | 15 | +2V5 |
| J15901 | 15 | `F3_SPA48` | J26 | 15 | +2V5 |
| J15901 | 16 | `F3_SPA49` | J25 | 15 | +2V5 |
| J15901 | 17 | `F3_SPA50` | H17 | 16 | +2V5 |
| J15901 | 18 | `F3_SPA51` | E22 | 16 | +2V5 |
| J15901 | 19 | `F3_SPA52` | E18 | 16 | +2V5 |
| J15901 | 20 | `F3_SPA53` | E17 | 16 | +2V5 |
| J15901 | 21 | `F3_SPA54` | D20 | 16 | +2V5 |
| J15901 | 22 | `F3_SPA55` | E20 | 16 | +2V5 |
| J15901 | 23 | `F3_SPA56` | N8 | 34 | +2V5 |
| J15901 | 24 | `F3_SPA57` | U4 | 34 | +2V5 |
| J15901 | 25 | `F3_SPA58` | N4 | 34 | +2V5 |
| J15901 | 26 | `F3_SPA59` | P4 | 34 | +2V5 |
| J15901 | 27 | `F3_SPA60` | J8 | 35 | +2V5 |
| J15901 | 28 | `F3_SPA61` | H3 | 35 | +2V5 |
| J15901 | 29 | `F3_SPA62` | F4 | 35 | +2V5 |
| J15901 | 30 | `F3_SPA63` | G4 | 35 | +2V5 |
| J15901 | 31 | `F3_SPA64` | F5 | 35 | +2V5 |
| J15901 | 32 | `F3_SPA65` | G5 | 35 | +2V5 |
| J15901 | 33 | `F3_SPA66` | D5 | 35 | +2V5 |
| J15901 | 34 | `F3_SPA67` | E5 | 35 | +2V5 |
| J15901 | 35 | `F3_SPA68` | C4 | 35 | +2V5 |
| J15901 | 36 | `F3_SPA69` | D4 | 35 | +2V5 |
| J15901 | 37 | `F3_SPA70` | B2 | 35 | +2V5 |
| J15901 | 38 | `F3_SPA71` | C2 | 35 | +2V5 |
| J15902 | 3 | `F3_SPA72` | A2 | 35 | +2V5 |
| J15902 | 4 | `F3_SPA73` | A3 | 35 | +2V5 |
| J15902 | 5 | `F3_SPA74` | B1 | 35 | +2V5 |
| J15902 | 6 | `F3_SPA75` | C1 | 35 | +2V5 |
| J15902 | 7 | `F3_SPA76` | E2 | 35 | +2V5 |
| J15902 | 8 | `F3_SPA77` | F2 | 35 | +2V5 |
| J15902 | 9 | `F3_SPA78` | D1 | 35 | +2V5 |
| J15902 | 10 | `F3_SPA79` | E1 | 35 | +2V5 |
| J15902 | 11 | `F3_SPA80` | G1 | 35 | +2V5 |
| J15902 | 12 | `F3_SPA81` | G2 | 35 | +2V5 |
| J15903 | 3 | `F3_SPB0` | Y23 | 13 | +3V3 |
| J15903 | 4 | `F3_SPB1` | Y22 | 13 | +3V3 |
| J15903 | 5 | `F3_SPB2` | V22 | 13 | +3V3 |
| J15903 | 6 | `F3_SPB3` | U22 | 13 | +3V3 |
| J15903 | 7 | `F3_SPB4` | V21 | 13 | +3V3 |
| J15903 | 8 | `F3_SPB5` | U21 | 13 | +3V3 |
| J15903 | 9 | `F3_SPB6` | Y21 | 13 | +3V3 |
| J15903 | 10 | `F3_SPB7` | W21 | 13 | +3V3 |
| J15903 | 11 | `F3_SPB8` | L23 | 14 | +3V3 |
| J15903 | 12 | `F3_SPB9` | L22 | 14 | +3V3 |
| J15903 | 13 | `F3_SPB10` | M22 | 14 | +3V3 |
| J15903 | 14 | `F3_SPB11` | N22 | 14 | +3V3 |
| J15903 | 15 | `F3_SPB12` | N21 | 14 | +3V3 |
| J15903 | 16 | `F3_SPB13` | P21 | 14 | +3V3 |
| J15903 | 17 | `F3_SPB14` | P20 | 14 | +3V3 |
| J15903 | 18 | `F3_SPB15` | T23 | 14 | +3V3 |

### Transceiver lanes

| FPGA | Quad | Lane | Use |
| --- | --- | --- | --- |
| first FPGA (U60) | 213 | 0 | M.2 drive |
| first FPGA (U60) | 213 | 1 | SATA |
| first FPGA (U60) | 213 | 2 | compute socket 1 |
| first FPGA (U60) | 213 | 3 | slot 1 |
| first FPGA (U60) | 216 | 0 | compute socket 2 |
| first FPGA (U60) | 216 | 1 | slot 2 |
| first FPGA (U60) | 216 | 2 | slot 3 |
| first FPGA (U60) | 216 | 3 | link to Cleo |
| Cleo (U62) | 213 | 0 | link to the first FPGA |
| Cleo (U62) | 213 | 1 | link to the third FPGA |
| Cleo (U62) | 213 | 2 | free |
| Cleo (U62) | 213 | 3 | free |
| Cleo (U62) | 216 | 0 | free |
| Cleo (U62) | 216 | 1 | free |
| Cleo (U62) | 216 | 2 | free |
| Cleo (U62) | 216 | 3 | free |
| third FPGA (U67) | 213 | 0 | link to Cleo |
| third FPGA (U67) | 213 | 1 | slot 4 |
| third FPGA (U67) | 213 | 2 | slot 5 |
| third FPGA (U67) | 213 | 3 | slot 6 |
| third FPGA (U67) | 216 | 0 | free |
| third FPGA (U67) | 216 | 1 | free |
| third FPGA (U67) | 216 | 2 | free |
| third FPGA (U67) | 216 | 3 | free |

Every one of our six slots has a lane; the PC card slot's four lanes are compute socket 2's. Reference clocks: each compute socket's PCIE1 clock goes to input 0 of the first FPGA's
quad its lane is in, and the M.2 slot on socket 1 and the PC card slot take the clock of the module port they are on.
The board's own 100 MHz lane reference (Cleo sheet): U170 (PI6C557-05B, a 25 MHz crystal, no spread) makes four HCSL pairs;
three feed an LMK00334 each (four HCSL pairs) and the fourth goes to the M.2 drive socket.

| Source | Output | Goes to |
| --- | --- | --- |
| U170 | CLK3 | M.2 drive socket (`CARD_M2M_REFCLK`) |
| U171 (from U170 CLK0) | A0 | slot 1 (`SL1_REFCLK`) |
| U171 (from U170 CLK0) | A1 | slot 2 (`SL2_REFCLK`) |
| U171 (from U170 CLK0) | B0 | slot 3 (`SL3_REFCLK`) |
| U171 (from U170 CLK0) | B1 | first FPGA (U60), quad 213, reference input 1, through 100 nF |
| U172 (from U170 CLK1) | A0 | slot 4 (`SL4_REFCLK`) |
| U172 (from U170 CLK1) | A1 | slot 5 (`SL5_REFCLK`) |
| U172 (from U170 CLK1) | B0 | slot 6 (`SL6_REFCLK`) |
| U172 (from U170 CLK1) | B1 | third FPGA (U67), quad 213, reference input 0, through 100 nF |
| U173 (from U170 CLK2) | A0 | first FPGA (U60), quad 216, reference input 1, through 100 nF |
| U173 (from U170 CLK2) | A1 | Cleo (U62), quad 213, reference input 0, through 100 nF |
| U173 (from U170 CLK2) | B0 | not used (left open) |
| U173 (from U170 CLK2) | B1 | not used (left open) |

All of it is one frequency, 100 MHz. **SATA is not settled by this:** a 7-series GTP usually runs SATA from 150 MHz, and whether
the SATA lane can run from 100 MHz was not checked (AMD UG482 not read). Cleo's and the third FPGA's quad 216 have no lane and no clock.
Jitter of the two-stage tree against a PCI Express limit was not worked out. The generator and buffers draw up to 0.55 A from +3V3 (data sheet maximums).

### Module pins

| Sheet | Pins given | Of which processor (MIO) |
| --- | --- | --- |
| Headers, lights, sensors and receiver | 16 | 0 |
| USB and radios | 22 | 13 |
| Video in and out | 24 | 0 |
| Second FPGA (Cleo) and reference clock | 1 | 0 |

20 of the module's bank 34 and bank 13 FPGA pins are left free. Bank 13's supply is fixed on the module and is taken
to be 3.3 V (from memory of the maker's manual, not checked).

Not assigned (a 1.8 V request, or one that needs a fixed processor pin not chosen yet): `CARD_M2E_SDIO_CLK`, `CARD_M2E_SDIO_CMD`, `CARD_M2E_SDIO_D0`, `CARD_M2E_SDIO_D1`, `CARD_M2E_SDIO_D2`, `CARD_M2E_SDIO_D3`, `CARD_M2E_SDIO_RSTn`, `CARD_M2E_UART_TXD`, `CARD_M2E_UART_RXD`, `CARD_M2E_UART_RTS`, `CARD_M2E_UART_CTS`.

### Amps asked of each rail

Each sheet's own estimate at the limits it sets, not a measurement, and not the expected load: the slot figures are
all six slots and the PC card slot at their switch limits at once. The column "FPGAs" is the three FPGAs and the parts beside them,
**assumed, not from AMD's data sheet (DS181 could not be fetched) or its power estimator**: per FPGA 1.5 A core, 0.25 A auxiliary, 0.1 A a 3.3 V bank,
0.2 A a 2.5 V bank, 0.25 A on each transceiver supply; plus the lane clock tree and the flashes on +3V3. On +12V and +5V that column is the
low-rail converters' input current at these loads (88 % and 85 % efficiency assumed). The Atari sockets, the module and the bus bridge are still not in the sum.

| Rail | Sound sockets and audio | Cellular | Serial, network and level bank | Compute module sockets | Headers, lights, sensors and receiver | Telephone line and modem | Case headers and fans | Glue and prototype area | Card slots | Storage | USB and radios | Video in and out | FPGAs | Asked | Rating | From | |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| +12V | 0.15 |  | 0.45 |  | 2.00 |  | 3.20 | 0.50 |  |  |  |  | 2.61 | 8.91 | 10.0 A | fuse F51, 10 A; two 24-pin contacts at 6 A (assumed) | within |
| +12V_SL |  |  |  | 7.40 |  |  |  |  | 35.50 |  |  |  |  | 42.90 | 40.0 A | fuses F54 and F56, 20 A each, one per 8-pin connector; eight contacts at 6 A (assumed) | over |
| +5V | 1.20 | 1.90 | 0.85 | 3.10 | 5.00 | 0.30 | 2.30 | 0.50 | 18.00 |  | 4.60 | 1.15 | 0.93 | 39.83 | 25.0 A | fuse F52, 25 A; five 24-pin contacts at 6 A (assumed) are 30 A | over |
| +3V3_PC |  |  |  |  |  |  |  |  | 24.00 |  |  |  |  | 24.00 | 20.0 A | fuse F53, 20 A; four 24-pin contacts are 24 A | over |
| -12V | 0.08 |  |  |  |  |  |  | 0.50 | 3.00 |  |  |  |  | 3.58 | 0.3 A | a PC supply's -12 V is usually 0.3 to 0.8 A (from memory); fuse F55 is 0.5 A | over |
| +3V3 | 0.15 | 0.00 | 0.20 | 0.10 | 0.80 |  | 0.25 | 0.50 | 0.10 | 0.45 | 0.75 | 0.65 | 1.65 | 5.60 | 6.0 A | U77 TPS56628 from +12V | within |
| +1V8 |  |  |  | 0.01 |  |  |  |  |  |  | 0.06 | 0.45 | 0.75 | 1.27 | 2.0 A | U76 SY8089A1 from +5V | within |
| +2V5 |  |  | 0.05 |  |  |  |  |  |  |  |  |  | 1.80 | 1.85 | 6.0 A | U78 TPS56628 from +12V | within |
| +1V2 |  |  |  |  |  |  |  |  |  |  |  | 0.01 | 0.75 | 0.76 | 2.0 A | U79 SY8089A1 from +5V | within |
| +1V0 |  |  |  |  |  |  |  |  |  |  |  |  | 4.50 | 4.50 | 6.0 A | U75 TPS56628 from +12V | within |
| +1V0_MGT |  |  |  |  |  |  |  |  |  |  |  |  | 0.75 | 0.75 | 2.0 A | U87 SY8089A1 from +5V | within |
| +3V3_AON | 0.00 | 0.00 | 0.01 | 0.01 | 0.20 |  | 0.01 | 0.00 | 0.10 | 0.00 | 0.01 | 0.01 |  | 0.35 | 1.0 A | U97 LMR38010 from the standby 5 V | within |

### Placement area estimate

The sum of each part's footprint courtyard (bounding box), by sheet, from the footprint files. It is not a placement: parts need
routing room around them, usually taken as two to three times their own area on a dense board. Not fitted parts are counted.

| Sheet | Parts | Footprints found | Courtyard area, mm2 |
| --- | --- | --- | --- |
| Atari core | 325 | 325 | 10545 |
| Venus module | 8 | 8 | 283 |
| Bus bridge | 35 | 35 | 598 |
| Board FPGA | 102 | 102 | 1599 |
| Second FPGA (Cleo) and reference clock | 203 | 203 | 2221 |
| Third FPGA | 103 | 103 | 2767 |
| Power (PC supply) | 160 | 160 | 2779 |
| Service controller | 237 | 237 | 4112 |
| Sound sockets and audio | 343 | 335 | 10221 |
| Cellular | 57 | 57 | 905 |
| Serial, network and level bank | 336 | 334 | 5362 |
| Compute module sockets | 291 | 291 | 6435 |
| Headers, lights, sensors and receiver | 516 | 516 | 8975 |
| Telephone line and modem | 136 | 132 | 2012 |
| Case headers and fans | 132 | 132 | 1956 |
| Glue and prototype area | 160 | 159 | 5234 |
| Card slots | 524 | 524 | 10192 |
| Storage | 66 | 66 | 940 |
| USB and radios | 261 | 260 | 5285 |
| Video in and out | 204 | 203 | 4343 |
| all | 4199 | 4182 | 86764 |

The E-ATX board is 100645 mm2 a side, 201290 mm2 on two sides. Less the slot strips, the modules and the mounting holes on the top side
(23570 mm2, estimated) that leaves 177720 mm2. The parts' own area is 86764 mm2: **49 % of the two-sided area** before any routing room;
at two and a half times its own area a part would need 216910 mm2, which is 122 % of it. 17 parts have no footprint file and are not in the sum.
Through-hole sockets and connectors occupy both sides, which this does not count twice.


### Rear panel

Widths are estimates, to the nearest connector body, not measured from footprints. The rear window of an ATX case is 158.75 mm wide
and about 44 mm high, so connectors can stack two high where a stacked part exists; none is chosen here except as drawn.

| Connector | Width, mm | Running total |
| --- | --- | --- |
| Two joystick ports (DE-9, side by side) | 62 | 62 |
| SIO | 28 | 90 |
| Monitor DIN | 21 | 111 |
| HDMI out | 16 | 127 |
| HDMI in | 16 | 143 |
| Network jack with two USB, compute socket 1 | 18 | 161 (past the window) |
| Network jack, compute socket 2 | 17 | 178 (past the window) |
| Service network jack | 17 | 195 (past the window) |
| USB host, stacked pair x2 | 30 | 225 (past the window) |
| USB-C device port | 10 | 235 (past the window) |
| USB-C recovery, compute sockets x2 | 20 | 255 (past the window) |
| USB 3, compute sockets x2 | 30 | 285 (past the window) |
| Composite in and out (RCA x2) | 24 | 309 (past the window) |
| Analog RGB in and out (two connectors) | 50 | 359 (past the window) |
| Line in, line out, S/PDIF optical in and out | 48 | 407 (past the window) |
| MIDI in and out (DIN-5 x2) | 42 | 449 (past the window) |
| RS-232 (DE-9) | 31 | 480 (past the window) |
| RS-422/485 and current loop (terminal blocks) | 35 | 515 (past the window) |
| Telephone line (RJ11) | 14 | 529 (past the window) |
| Compute HDMI | 16 | 545 (past the window) |
| Antenna jacks: FujiNet, Wi-Fi 6, cellular x2, GNSS | 50 | 595 (past the window) |

All of it side by side is 595 mm against 159 mm: about 3.7 windows' worth. The Atari connectors, HDMI out, the network jacks and
USB fit in the window in one row (the first rows above); everything from the first line marked past the window has to stack above
another connector, go on a case-bracket plate in a slot position on a cable from a header, or go to the front bay. Which goes where
is a question for the owner; nothing has been moved.


### Service bus addresses

On the bus itself, always answering:

| Address | Part | Use |
| --- | --- | --- |
| 0x20 | U93 TCA9535 | holds, power-good lines, card detect, console select |
| 0x24-0x27, 0x34-0x37 | U96 TM1650 | start-up code display |
| 0x40 | U81 INA3221 | the PC supply's +12 V, +5 V and +3.3 V |
| 0x41 | U82 INA3221 | +1V0, +1V8, +3V3 |
| 0x4F | U84 INA226 | the 8-pin connector's +12 V (the slots) |
| 0x57 | U94 MB85RC64TA | event log, 64 kbit FRAM (moved from 0x50 so a card's ID chip at 0x50 to 0x56 cannot answer for it) |
| 0x60 | U111 ATECC608A | secure store (its factory address, as remembered) |
| 0x68 | U95 DS3231M | clock, coin cell |
| 0x74 | U99 PCA9539 | bus stretch switches, buttons, board FPGA DONE, service network interrupt and reset |
| 0x3A | U130 PCF8574A | Cleo's and the third FPGA's DONE, INIT_B and PROGRAM_B |
| 0x3B | U131 PCF8574A | service panel: encoder, two buttons, display reset |
| 0x3C | service panel display | an SSD1309 OLED module on the panel cable (address as such modules are usually set; not read) |

Each sheet's parts are on that sheet's own stretch of the bus, joined by a 74LVC2G66 on the Service controller
sheet when U99 raises its enable. Every enable has 100k to ground. The controller joins one stretch at a time,
so the same address on two stretches never shares a wire.

| Stretch | U99 pin | Switch | Address | Part | Use |
| --- | --- | --- | --- | --- | --- |
| SNS | IO0_0 | U113 | 0x48 | U112 ADS7830 | supply current of the five Atari sockets |
| SNS | IO0_0 | U113 | 0x43 | U10010 INA3221 | cellular card supply (cell sheet) |
| SNS | IO0_0 | U113 | 0x21 | U10011 TCA9535 | supply enable, faults, card configuration lines (cell sheet) |
| AUDIO | IO0_1 | U114 | 0x42 | U3090 INA3221 | audio supplies |
| AUDIO | IO0_1 | U114 | 0x43 | U3091 INA3221 | audio supplies |
| AUDIO | IO0_1 | U114 | 0x10 | ES8388 codec | telephone line audio (address select low; the address is from memory) (modem sheet) |
| AUDIO | IO0_1 | U114 | 0x50 | M24C02 | the modem circuit's ID memory (modem sheet) |
| AUDIO | IO0_1 | U114 | 0x44, 0x45 | INA226 | compute socket supplies (compute sheet) |
| AUDIO | IO0_1 | U114 | 0x21 | TCA9535 | compute socket control (compute sheet) |
| COMMS | IO0_2 | U115 | 0x21 | U6090 TCA9535 | port control |
| COMMS | IO0_2 | U115 | 0x42 | U6091 INA3221 | level bank |
| COMMS | IO0_2 | U115 | 0x43 | U6092 INA3221 | level bank, plug supply |
| IO | IO0_3 | U116 | 0x21 | U7000 TCA9535 | branch enables, fan and light control |
| IO | IO0_3 | U116 | 0x48, 0x49, 0x4A | TMP102 | branch 1 (buffer U7001): board FPGA, module, power section |
| IO | IO0_3 | U116 | 0x4B | U7013 ADS1115 | branch 1: thermistors |
| IO | IO0_3 | U116 | 0x38, 0x23, 0x18, 0x33 | AHT20, BH1750, LIS3DH, thermal-array header | branch 2 (buffer U7002) |
| IO | IO0_3 | U116 | 0x4C, 0x42 | EMC2101, INA3221 | branch 3, one position of the 74HC4052 selector at a time: fans |
| IO | IO0_3 | U116 | 0x43 | INA3221 | prototyping area supplies (proto sheet) |
| PANEL | IO0_4 | U117 | 0x21 | TCA9535 | fan selector, front audio presence |
| PANEL | IO0_4 | U117 | 0x42, 0x43 | INA3221 | fan and front USB supplies |
| PANEL | IO0_4 | U117 | 0x4C | EMC2101 | behind the fan selector, one position at a time: four fan controllers |
| SLOTB | IO0_5 | U118 | 0x21, 0x22 | TCA9535 | managers of slots 6 and 7 |
| SLOTB | IO0_5 | U118 | 0x42 | INA3221 | behind each slot's monitor switch |
| SLOTB | IO0_5 | U118 | 0x50 | a card's ID chip | behind each slot's ID switch |
| SLOTS | IO0_6 | U119 | 0x21, 0x22, 0x23 | TCA9535 | managers of slots 1, 2 and 3 |
| SLOTS | IO0_6 | U119 | 0x75, 0x76 | PCA9539 | managers of slots 4 and 5 |
| SLOTS | IO0_6 | U119 | 0x77 | PCA9539 | M.2 sockets |
| SLOTS | IO0_6 | U119 | 0x44, 0x45 | INA226 | M.2 supplies |
| SLOTS | IO0_6 | U119 | 0x42 | INA3221 | behind each slot's monitor switch: that slot's +12 V, +5 V and +3.3 V |
| SLOTS | IO0_6 | U119 | 0x50 | a card's ID chip | behind each slot's ID switch, with the card's own parts |
| VIDEO | IO0_7 | U120 | 0x42 | INA3221 | video supplies |
| VIDEO | IO0_7 | U120 | 0x21 | TCA9535 | video port control |
| VIDEO | IO0_7 | U120 | 0x43 | U9010 INA3221 | card and SATA supplies (store sheet) |
| VIDEO | IO0_7 | U120 | 0x22 | U9011 TCA9535 | holds, faults, card detect (store sheet) |
| USB | IO1_0 | U121 | 0x42 | U4050 INA3221 | port supplies |
| USB | IO1_0 | U121 | 0x43 | U4051 INA3221 | port supplies |
| USB | IO1_0 | U121 | 0x21 | U4052 TCA9535 | port control |

## Sheet: Sound sockets and audio

### Sound sockets and audio (`tools/jezebel_sheets/audio.py`)

- **Sockets, true pinouts:** two SID (U3010, U3011), two POKEY (U3012, U3013), AY-3-8910 or YM2149 (U3014), SN76489 (U3015), YM2151 (U3016) with its YM3012 (U3017). An original chip or an FPGA module fits each.
- **Sound bus:** 8 data lines through an SN74LVC8T245, 24 driven lines through three 74AHCT245 at 5 V, two lines read back through a 74LVC245. With the FPGA unloaded the driven lines are released: selects are pulled high, the AY's BDIR and BC1 low, and reset low, so the sockets sit quiet in reset.
- **SID supply:** a three-pin jumper per socket picks +12V (6581) or +9V (8580). 470 pF filter capacitors are always fitted; a jumper per capacitor adds 22 nF in parallel for an 8580. The wrong jumper for the chip gives the wrong supply or filter, as on a real board. EXT IN and the two paddle pins are on a header.
- **POKEY and AY ports:** the paddle, keyboard and serial pins of each extra POKEY, and the AY's two 8-bit ports, are on headers with nothing attached.
- **Codecs:** two PCM3168A, chosen over the AK4619VN because the sockets alone need nine inputs and one AK4619 has four. Single-ended input mode (1 Vrms full scale), TDM on one data line each way, I2C control. Inputs: codec A = SID 1, SID 2, POKEY 3, POKEY 4, AY left (A + B/2), AY right (C + B/2); codec B = SN76489, YM2151 left, YM2151 right, line in left, line in right or microphone (jumper J3050), the Atari core's own sound (tapped from MONITOR_AUDIO). Outputs: codec A 1-2 line out, 3-4 headphones, 5 speaker; codec A 6-8 and all of codec B on header J3060 as differential pairs.
- **S/PDIF:** optical and coaxial out from one FPGA line; optical in and coaxial in on a line each. **MIDI:** in through an H11L1 opto-isolator, out and thru through 74LVC07 open-drain buffers and 220 ohm, 5-pin DIN each.
- **Supplies and ground:** one ground net. The codecs' data sheet asks for all their ground pins joined under the part on the analog ground, so the audio section is to be laid out as its own area of the plane, joined to the rest under the codecs, with the sockets' digital bus kept out of it. Analog 5 V (AUD_5VA) is +5V through a ferrite and 100 uF; whether that is clean enough is not measured, and a linear regulator from +12V is the fallback. Op-amps run from +12V and -12V through 10 ohm and 10 uF each.
- **Logic supply:** the level shifters run from +5V directly; the monitored socket supply AUD_5VS feeds the sockets and their pull-ups only.
- **Monitoring (service bus):** INA3221 U3090 at 0x42: analog 5 V, SID 1 supply, SID 2 supply. INA3221 U3091 at 0x43: socket 5 V, speaker amplifier feed, op-amp +12 V. Not monitored: the op-amp -12 V feed (the monitor cannot read a negative rail) and +3V3 to the codecs' logic. Nothing on this sheet is switched electronically, so there are no fault lines.
- **Protection:** MIDI out and thru pins have the board's discharge diodes. Audio jacks are left bare, as the monitor jack's audio pin is: a diode to ground would clip a signal that swings below it. MIDI in is isolated.
- **Not drawn:** a proper headphone driver (the headphone outputs are op-amp stages through 33 ohm, enough for modest level only; MAX97220 shows 209 in stock); a microphone bias switch; muting of the outputs at power-up, which the codec data sheet recommends; balanced outputs; volume controls (all levels are set in the codecs).
- **Unverified:** every divider and gain value is an estimate; the YM3012 output stage follows Yamaha's basic circuit with NE5532s on +-12 V in place of the NJM4560; the TDM clocking of two codecs from one bit clock; jack, optical module and DIN pin numbers; the SN76489's data pins follow TI's naming, where D0 is the high bit.

## Sheet: Cellular

### Cellular (sheet `cell`)

A socket for a bought 4G LTE card, its SIM holder and its supply. The card is the radio and carries its own approvals; the owner fits the card that suits their country and carrier.

| Block | Parts | Notes |
| --- | --- | --- |
| Card socket | J10001, M.2 key B (C590859) | USB 2.0, SIM lines, power-off, reset, radio disable, status light, CONFIG pins. The PCI Express, USB 3 and SATA pairs are not connected. |
| SIM | J10002 SMN-303 nano-SIM holder (C266888), U10003 SRV05-4 | 22R in series, 33 pF and 100 nF, discharge array on the holder side; the holder's detect switch goes to the card's SIM-detect pin. |
| Supply | U10001 AP62300 (C1880390), L10001 3.3 uH, 2 x 220 uF polymer at the socket | 3.3 V for 2.5 A peaks from +5V. Off until the service controller turns it on (enable pulled low). |
| Service side, on +3V3_AON | U10010 INA3221 at 0x43, U10011 TCA9535 at 0x21 | Reads +5V in (current and voltage), the card's 3.3 V (current and voltage) and the SIM supply's voltage. The monitor's CRITICAL and power-valid outputs are the fault lines. CONFIG_0 to CONFIG_3 are read here, so the controller can tell which kind of card is fitted before powering it. |
| Working side, on +3V3 | U10012 TCA9535 at 0x20 on the io sheet's user bus (IO_I2C_SDA, IO_I2C_SCL) | Card power-off, reset, radio disable 1 and 2 (each through a 2N7002, so the card pins are only ever pulled low), and the status-light and wake lines as inputs. With the bus idle every line rests released: a powered card runs. |
| Card audio | J10003, 1x6 header | The card's four audio pins (1.8 V) and ground, unbuffered. |

- **USB.** The card's pair (`CELL_USB_DP`, `CELL_USB_DM`) is on port 2 of the root hub U4060 on the USB sheet.
- **Board-FPGA pins used: 0. Module pins used: 0** (the user I2C bus already exists on the io sheet).
- **With the service controller absent the card stays off.** A radio that transmits should not start by itself.
- **Antennas** plug into the card (u.FL). The layout needs two panel SMA positions near the socket for u.FL-to-SMA pigtails (main and diversity; a third if the card's GNSS is used), and room for a 30 x 42 or 30 x 52 mm card with its standoff. Nothing for them is on the schematic.
- **Not drawn:** a USB host port for the card; a level shifter to read SIM-detect or the card's 1.8 V audio pins; the card's USB 3 or PCI Express lanes; a second SIM.
- **Not verified:** see this sheet's entries in the unconfirmed list (card logic levels, SIM passives, detect polarity, the supply at 5 V in).

## Sheet: Serial, network and level bank

### Serial, network and level bank (`tools/jezebel_sheets/comms.py`)

| Block | Parts | Source |
| --- | --- | --- |
| RS-232, two ports | MAX3243 each; DE-9 male wired as a PC port (1 DCD, 2 RXD, 3 TXD, 4 DTR, 5 GND, 6 DSR, 7 RTS, 8 CTS, 9 RI) | TI SLLS350Q table 4-1; 100 nF pump capacitors |
| RS-422/485 | two THVD1400 (3 to 5.5 V, 500 kbit/s, open/short/idle failsafe), one per pair; G6K-2F relay switches 120 ohm onto both pairs | TI SLLSF78B table 4-1 |
| Current loop | PC817 + MMBT5551 send switch, PC817 receive detector, isolated 12 V converter, LM317L 20 mA sources (62 ohm), six jumpers | calculated |
| Instrument Ethernet, three | DP83640 on MII, 25 MHz oscillator through a CDCLVC1104 buffer, HR911105A jacks | TI SNOSAY8F sections 3.2, 3.10, 6.2.1.1; CDCLVC1104 pin table |
| Level bank | 32 x SN74LVC1T45, 4 x TCA6408A, 4 x LM317L, 2 x INA3221, TCA9535, 50-pin header | TI data sheets for the 1T45 (DIR high drives B), TCA6408A and INA3221 (address table); the rest calculated |

**Service bus addresses used on this sheet:** 0x21 U6090 TCA9535 (level select, bank feed, loop supply, fault and presence lines); 0x42 U6091 INA3221 (bank feed, group 0 rail, group 1 rail); 0x43 U6092 INA3221 (group 2 rail, group 3 rail, port-plug 5 V).
The sheet's own expander buses from the board FPGA: bus 0 has TCA6408A 0x20 (group 0), 0x21 (group 1) and TCA9535 0x22 (slow serial lines); bus 1 has TCA6408A 0x20 (group 2) and 0x21 (group 3). The port plug's ID chip has a bus of its own.

**Monitoring.** The service controller reads, with the rest of the board off: the bank feed's voltage and current, each group rail's voltage and current, the port plug's 5 V current and voltage (INA3221s, 1 ohm shunts, 0.1 ohm on the plug's 5 V); and as lines on U6090: either monitor's alert, plug 5 V present after its fuse, plug 3.3 V present after its fuse, the isolated loop supply present, and the plug-fitted line. A 1 ohm shunt in a group rail drops 50 mV at 50 mA.

**Level bank, how it works.** Group level: both select lines high (the state with the expander unprogrammed) gives 1.8 V; A low and B high gives 3.3 V; both low gives 5.0 V. Each line: DIR low reads the line, DIR high drives it; open-drain is made by holding data low and switching DIR, which is why every line has its own DIR pin on the FPGA. The 4k7 on each line goes to an expander pin powered from the group rail: high is a pull-up, low a pull-down, input is nothing.

**What the level bank cannot do.**
- Sink a line that is pulled up harder than about 1 k: the 100 ohm in series leaves 2 V on a 150 ohm terminator at 5 V. Shugart drives with 150 ohm terminators, IEEE-488 (48 mA) and SCSI need their own drivers on the port plug.
- Survive more than 5.5 V on a line, or a short to anything above the group rail for long: the series resistor and the diode take a discharge, not a steady 12 V.
- Give two levels inside one group, or a level other than 1.8, 3.3 or 5.0 V.
- Supply more than about 100 mA per group rail (the LM317L's limit; a short folds it back and heats it).
- Be fast at 5 V open-drain: the rise is the pull-up into the cable's capacitance.
- Run without +12V: the group rails are made from it (shared rail from the cards sheet).

**Current loop limits.** The board's source has 12 V behind it, enough for optocoupler and electronic interfaces and short runs, not for bare selector magnets wanting 60 V or more. In passive mode the far end's open-circuit voltage must stay under 30 V (the optocoupler's limit). Jumpers: JP6021/6022/6023 for send and JP6024/6025/6026 for receive; 1-2 on the first two and the third open is passive, 2-3 on the first two and the third fitted is active.

**Ethernet notes.** PHY addresses 1, 2 and 3 by 2k2 straps. GPIO1 is strapped high so CLK_OUT runs from power-up; GPIO3 (event in) and GPIO4 (trigger out) go to the FPGA. COL and CRS are not taken to the FPGA: full duplex only. The FPGA must not drive RXD, RX_DV, RX_ER or the GPIO lines while the reset line is low, because they are read as straps.

**Board FPGA pins asked for: 139** (level bank 70, Ethernet 55, RS-232 8, RS-422/485 4, current loop 2). If that is too many: RMII in place of MII saves 21 (the data sheet's precision-time figures are for MII and were not compared); one DIR per group in place of one per line saves 28 and loses per-line open-drain.

**Not drawn on this sheet.**
- The gigabit port. The module's connectors carry no network pairs (checked in the pin table), so the board needs its own PHY on the processor's MIO16-27 and MIO52-53. The RTL8211F data sheet could not be fetched and KiCad's symbol is the 64-pin RTL8211E, so the PHY, its jack (HR911130A) and its straps are left for a later pass rather than drawn from memory. The module's bank 501 level (1.8 V on ALINX's schematic, as remembered) decides the PHY's I/O supply.
- The Mini-DIN-8's handshake pins (1 HSKo, 2 HSKi, 7 GPi): not connected.
- No extra discharge parts on RS-232 and RS-485 pins: the transceivers' own ratings are relied on (a diode to ground would clip signals that swing below it).
- Isolation distances for the current loop, and all footprints.

## Sheet: Compute module sockets

### Compute module sockets (sheet `compute`)

Two identical sockets, J11001 and J11401, for bought computer modules in the Nvidia Jetson SO-DIMM layout: a Jetson Orin Nano or Orin NX, an RK3588 module built to that layout (Turing RK1, Mixtile Core 3588E), or a RISC-V module built to it (Milk-V Jupiter NX with the SpacemiT K1, Milk-V Jupiter2 NX with the SpacemiT K3), in either socket in any mix. They are guest computers: the board does not need them, nothing on the board is powered or clocked by them, and both are off until the service controller turns them on. Both sockets come from one function in the generator, so they cannot differ.

**Sources.** Nvidia's data sheet and design guide need a sign-in and were not fetched. The pin table and the carrier circuits are from Antmicro's open Jetson Orin Baseboard (KiCad files, read on 2026-12-11). No pin table for either RK3588 module or either Milk-V module was found, so where they differ from Nvidia's layout is **not known** and is not drawn for.

| Module | Pin table | Differences from Nvidia's layout | What the sheet does |
| --- | --- | --- | --- |
| Jetson Orin Nano, Orin NX | Antmicro's open baseboard symbol (Nvidia's own not fetched) | the reference | drawn for it |
| Turing RK1, Mixtile Core 3588E (RK3588) | not found | not known | nothing changed; kept at 5 V by the controller |
| Milk-V Jupiter NX (SpacemiT K1) | not found; maker says it fits Jetson Nano and Xavier NX carriers | not known. A Nano-class module is 5 V only | nothing changed; kept at 5 V by the controller |
| Milk-V Jupiter2 NX (SpacemiT K3) | not found; maker says it fits Jetson Orin carriers and states 18 to 35 W | not known, including whether it accepts more than 5 V | nothing changed; at 5 V the socket gives 25 W, under its stated 35 W |

Before any module other than an Orin is fitted, check its maker's pin table against the table in this sheet's generator for at least: the supply pins and voltage, pin 217, POWER_EN (237), reset (239), recovery (214), the fan pins (230, 208), the debug UART (236, 238) and the DP1/HDMI pins. Carriers are reported to differ in small ways for these modules; none of those reports was verified here.

| Part of each socket | What is drawn |
| --- | --- |
| Socket | TE 2309413-1 (C2766246), 260 contacts, 9.2 mm high: the part Antmicro's Jetson Orin board uses. It is not the card slots' part, but it takes the same card edge |
| Supply | Its own TPS54560B from VIN, the data sheet's 5 V 5 A example. Off unless the controller drives the enable; a 100k holds it off when the controller is unpowered or absent. A second setting raises it to 9.0 V |
| Readback | INA226 on +3V3_AON across a 5 mR shunt: voltage at the module and current. Its alert joins CM_FAULT |
| Sequencing | POWER_EN (pin 237), reset (pin 239, open drain, with a button), force recovery (pin 214, with a button), all from the expander; the reset line and the shutdown request (pin 233) are read back, inverted, through transistors |
| Network | Gigabit jack with magnetics (HR911130A), the module's own link and activity lights |
| Video | DP1 pins as HDMI, 100 nF in each line, to the shared selector |
| USB | USB0 to a USB-C device socket (flashing and recovery); USB1 and the first SuperSpeed port to a USB 3 type-A socket with a 1.2 A switch; USB2 left as named nets |
| Debug UART | UART2, shifted to 3.3 V, to the header and through 100R to a console selector channel (socket 1 channel 2, socket 2 channel 3) |
| Header (2 x 8) | debug UART, UART1, SPI0 (all shifted to 3.3 V), I2C1, three GPIO at the module's 1.8 V through 330R |
| Sound and signals | I2S0 and I2S1 shifted to 3.3 V as CM<n>_AUD_* and CM<n>_IQ_* for the board FPGA |
| PCI Express | lane 0 of the module's first port, reference clock and the three side-band lines as CM<n>_PCIE_*, with 220 nF in both directions. Connected to nothing else |
| Fan | 4-pin header, 5 V, PWM and tach shifted between 1.8 V and 5 V |

**Shared parts.** U11801 TCA9535 (service bus 0x21) carries both sockets' control lines. U11802 TS3DV642 selects which socket's HDMI reaches the one connector J11801 through a TPD12S521 (CM_HDMI_SEL: low socket 1, high socket 2). To show a module on the board's own HDMI input, fit a short cable from J11801 to the video sheet's J5002. CEC is not connected to the modules.

**Power.** Each supply gives 5 A: 25 W at 5 V, which is the Orin NX's standard maximum (from memory), and every module's safe voltage. The Orin NX's higher mode (about 40 W) needs 8 V or more, so the controller can set a socket to 9.0 V (45 W) when VIN is above about 10.5 V. A module that ties pin 217 (MODULE_ID) low is held at 5 V whatever the controller asks. **9 V into a 5 V-only module will destroy it; what the RK3588 and Milk-V modules do with pin 217 is not known, so the controller must never select 9 V for them.** Combined worst case, both sockets at 40 W: about 89 W from VIN (7.4 A at 12 V, 3.3 A at 27 V); both at 25 W: 56 W (4.6 A at 12 V, 8.7 A at 6.4 V). The board's input fuse is set to 4.5 A, so two modules at full power need a supply of 20 V or more or a higher limit: that is a decision for the power sheet. None of these figures is measured.

**FPGA pins.** The sockets need none to run. The signal paths cost, for each socket: 8 pins for the two I2S ports, 3 for the PCI Express side-band lines, one transceiver lane and one transceiver reference clock input. Both sockets: 22 pins, 2 lanes, 2 reference clocks. Sound is bridged by the FPGA from the codec's TDM bus, and the receiver's I/Q the same way. Live full-rate data (oscilloscope, RF, SDR) goes over PCI Express with the FPGA as an endpoint; captures and anything that need not be live go over the gigabit network; the I2S nets are for sound-rate streams (the shifters pass 24 Mbit/s at most).

**Network.** Each socket has its own jack. The five-port switch chip that would join both modules, one jack and two instrument ports (RTL8367S-CG, stocked) is not drawn because its data sheet could not be fetched.

**Not drawn or not verified:** the network switch chip; the modules' cameras, CAN, the other PCI Express lanes and ports, SuperSpeed ports 1 and 2, DP0, I2C0, I2C2, the remaining GPIO, the clock battery pin; the footprints of the TE socket and the USB 3 socket; the Ethernet jack's pin numbers (placeholders); every level and sequence that Nvidia's guide defines (see the unconfirmed list); the module standoff height. The pull-ups on the hot-plug pin go to +1V8 and the link lights to +3V3, so an unpowered module sees up to 0.2 mA and one light's current on those pins.

#### Hazard: these sockets take the same card edge as the card slots

A module (Jetson, RK3588 or Milk-V: all use this card edge) fits a card slot and a card fits a module socket. Key or mark them at layout (different height and position, a printed outline, and standoffs that only a module reaches). What happens otherwise:

| Card slot contacts | Slot supplies | A Jetson-layout module has there (the RK3588 and Milk-V modules' own tables were not found; ground pins are expected to match) |
| --- | --- | --- |
| 9-12 | +5V | CSI0/CSI1 clock pairs |
| 13, 14 | +5V | GND: the +5V rail is shorted |
| 15, 16 | +5V | CSI1_D1_N, CSI0_D1_N |
| 21-24 | +3V3 | CSI3_D0, CSI2_D0 pairs (1.2 V camera inputs) |
| 25, 26 | +3V3 | GND: the +3V3 rail is shorted |
| 31, 32 | +12V | GND: the +12V rail is shorted |
| 33, 34 | +12V | CSI3_D1_N, CSI2_D1_N: 12 V on camera inputs |
| 37, 38 | -12V | GND: the -12V rail is shorted |
| 39, 40 | -5V | USBSS1_RX_N, PCIE2_RX0_N: -5 V on receiver inputs |
| 43, 44 | VPP (11.7 to 25.3 V) | GND: VPP is shorted |
| 3 | ID_VCC | CSI1_D0_N |

A module in a card slot is destroyed if the slot is powered: 12 V and -5 V reach signal pins, and four supplies are shorted to ground through the module. The module's own supply pins (251 to 260) meet reserved pins, grounds and PRSNT2 in a slot, so it would not even be powered.

A card in a module socket: the socket puts its 5 V (or 9 V) on contacts 251 to 260, where a card has grounds on 252, 254, 256, 257, 258 and 260, so the supply is shorted through the card until the converter limits at 5 A, and PRSNT2 (259) and RSV34 to RSV36 (251, 253, 255) see 5 or 9 V. The card's own supply contacts (9 to 44) meet module signal pins and grounds, so the card is not powered. The socket is off until the controller enables it, and the controller should read the INA226 for a short before leaving it on.


## Sheet: Headers, lights, sensors and receiver

## Headers, lights, sensors and receiver (sheet `io`, `tools/jezebel_sheets/io.py`)

Everything the service controller reads on this sheet is a reading only: nothing here holds a rail or a reset.

**Service side (+3V3_AON).** U7000, a second TCA9535 on the service bus at 0x21, gives the lines this sheet needs (the RP2040 has no free pin). The service bus goes on through three PCA9517A buffers, each with an enable on that expander and a pull-up so a branch is on when the expander is idle; a part that holds its branch low is cut off by dropping the enable. I2C addresses:

- Service bus itself: 0x21 U7000 TCA9535 (this sheet's expander). Already there: 0x20, 0x24-0x27, 0x34-0x37, 0x40, 0x41, 0x50, 0x68.
- Branch 1 (buffer U7001, enable IO_SB1_EN): 0x48 U7010 TMP102 at the board FPGA, 0x49 U7011 TMP102 at the module, 0x4A U7012 TMP102 at the power section, 0x4B U7013 ADS1115 (thermistors, always-on rail).
- Branch 2 (buffer U7002, enable IO_SB2_EN): 0x38 AHT20, 0x23 BH1750, 0x18 LIS3DH, 0x33 the thermal-array header (MLX90640, not fitted).
- Fan and monitor branch (buffer U7003, enable IO_FB_EN, then selector U7004): each of the four selector positions holds one EMC2101 at 0x4C; positions 0, 1 and 2 also hold an INA3221 at 0x42. Position 0: fan 1, and the monitor of the three 12 V fan feeds. Position 1: fan 2, and the monitor of the light chain 5 V, HAT 5 V and HAT 3.3 V. Position 2: fan 3, and the monitor of the PMOD 3.3 V, switched-output 12 V and servo 5 V. Position 3: fan 4 (5 V, two pins).
- User bus from the board FPGA (IO_I2C_SDA, IO_I2C_SCL, on +3V3, not the service bus): 0x40 PCA9685 (0x70 all-call), 0x48 ADS1115 (analog inputs), 0x60 Si5351A, 0x6A LSM6DS3TR-C, 0x30 MMC5603NJ, 0x46 BMP581, and the two Qwiic sockets.

Expander U7000: P00 IO_FAN_SEL0 (fan branch selector, bit 0); P01 IO_FAN_SEL1 (fan branch selector, bit 1); P02 IO_SB1_EN (enable: branch 1 (temperature sensors, thermistor converter)); P03 IO_SB2_EN (enable: branch 2 (humidity, light, shock, thermal-array header)); P04 IO_FB_EN (enable: fan and monitor branch); P05 IO_NTC_A (thermistor selector, bit 0); P06 IO_NTC_B (bit 1); P07 IO_NTC_C (bit 2); P10 IO_CASE_OPEN (in: case-open switch); P11 IO_FP_PWR (in: front-panel power button); P12 IO_TMP_ALERT (in: the three temperature sensors' alert lines); P13 IO_ACC_INT (in: shock sensor interrupt); P14 IO_NTC_RDY (in: thermistor converter ready); P15 IO_CAN_RS (CAN transceiver standby); P16 IO_LED_TAKE (light chain source: low the board FPGA, high the service controller); P17 free (free).

**Thermistors.** Sixteen 10k NTC spots (TH7001 to TH7016), each with its own 10k resistor from +3V3_AON, through two 74HC4051 selectors (U7014 spots 1 to 8, U7015 spots 9 to 16) into ADS1115 U7013 (AIN0, AIN1). AIN2 reads +3V3_AON through a divider by two. A shorted or open thermistor changes its own reading only. Where each goes, for the layout stage: TH7001 board FPGA (Artix-7); TH7002 Venus module; TH7003 CPU, ANTIC, GTIA sockets; TH7004 POKEY and PIA sockets; TH7005 sound sockets (SID, YM, AY); TH7006 5 V converter; TH7007 low-rail converters; TH7008 always-on converter; TH7009 card slot 1; TH7010 card slot 2; TH7011 input fuse; TH7012 light row, front edge; TH7013 corner, front left; TH7014 corner, front right; TH7015 corner, rear left; TH7016 corner, rear right.

**Fans.** J7020 to J7022 are 4-pin PC fan headers on +12V, each with its own EMC2101 (speed control and tach, plus the chip's own temperature and a remote transistor sensor), its own shunt and its own 0.5 A fuse. J7023 is a two-pin 5 V fan switched by a fourth EMC2101 through a transistor. The four controllers share one fixed address, so they sit behind selector U7004. An empty header changes nothing. With the strap fitted (5.6k) a controller waits for the host and starts its fan at full speed.

**Supply readback.** INA3221 monitors behind the same selector read the voltage and current of: each 12 V fan feed; the light chain's 5 V (with the strip header); the HAT header's 5 V and 3.3 V; the four PMODs' 3.3 V together; the switched outputs' 12 V; the servo 5 V. Each feed also has a resettable fuse. Not read: the 5 V fan, the keyboard cable's 5 V, and the -12 V, -5 V and +9 V rails (they belong to the cards sheet).

**Lights.** 64 WS2812B in one chain (D7001 is index 0), data from the board FPGA (IO_LED_FPGA) or the service controller (IO_LED_SVC) through switch U7030, raised to 5 V by U7031. The chain's last output goes on to strip header J7030, which has its own 2 A fuse. The chain runs from +5V, so the service controller can light it only while +5V is up. Index list: 0 front 1; 1 front 2; 2 front 3; 3 front 4; 4 front 5; 5 front 6; 6 front 7; 7 front 8; 8 front 9; 9 front 10; 10 front 11; 11 front 12; 12 front 13; 13 front 14; 14 front 15; 15 front 16; 16 CPU socket; 17 ANTIC socket; 18 GTIA socket; 19 POKEY 1 socket; 20 POKEY 2 socket; 21 PIA socket; 22 SID 1 socket; 23 SID 2 socket; 24 YM2151 socket; 25 AY/YM2149 socket; 26 card slot 1; 27 card slot 2; 28 M.2 slot A; 29 M.2 slot B; 30 cartridge slot; 31 ECI; 32 controller port 1; 33 controller port 2; 34 SIO; 35 keyboard; 36 USB host 1; 37 USB host 2; 38 USB host 3; 39 USB host 4; 40 USB-C to a PC; 41 HDMI out; 42 HDMI in; 43 composite and S-video in; 44 monitor jack; 45 RGB out; 46 RS-232 A; 47 RS-232 B; 48 RS-422/485; 49 MIDI; 50 instrument Ethernet 1; 51 instrument Ethernet 2; 52 instrument Ethernet 3; 53 network Ethernet; 54 Raspberry Pi header; 55 level-bank port; 56 PMOD A; 57 PMOD B; 58 PMOD C; 59 PMOD D; 60 Venus module; 61 FujiNet; 62 Zigbee/Thread radio; 63 receiver.

**Headers.** J7040 Raspberry Pi compatible 40-pin header, 28 lines to the board FPGA through 33 ohm, 5 V and 3.3 V pins fused and measured. J7041 to J7044 PMOD A to D (A and B on the board FPGA, C and D on the module), 200 ohm in each line, a 0.5 A fuse each. J7050 and J7051 Qwiic. J7052 four analog inputs (ADS1115 U7050, 0 to 3.3 V, clamped). J7060 to J7063 servos and J7064 to J7067 switched open-drain outputs with flyback diodes, all from PCA9685 U7051 on the user bus (outputs 0 to 3 servos, 4 to 7 switched outputs, 8 the receiver band line, 9 to 15 on header J7068). Infrared receiver U7052 and LED D7100. J7070 keyboard cable (the 24 lines of the keyboard connector J8, in the same order, on a 26-pin ribbon header with a discharge diode on each signal). J7071 front panel: reset, recovery and power buttons, the Atari RESET, START, SELECT and OPTION keys, power, activity and controller lights. J7072 case-open switch. J7073 thermal-array header. J7074 service CAN (SN65HVD230 U7016, not fitted; 120 ohm termination by jumper JP7000). BZ7000 beeper for start-up codes, from the service controller (SVC_BEEP).

**Sensors for programs (working side, +3V3, on the user bus).** LSM6DS3TR-C motion sensor U7090, MMC5603NJ compass U7091, BMP581 pressure sensor U7092. GNSS receiver U7093 (L76KB-A58) wired as on FujiMesh, with its own switched regulator U7094 (off until the FPGA turns it on), a u.FL antenna connector J7082, and serial data and the pulse-per-second line to the board FPGA. X7001 is a 10 MHz temperature-compensated reference to a clock-capable FPGA pin. It does not feed the Si5351A: the data sheet gives that part a 25 or 27 MHz crystal input only, so the receiver keeps its own 25 MHz oscillator X7000.

**Receiver.** HF: BNC J7080, a clamp, a 30 MHz low-pass, then a switching mixer (SN74CBTLV3253 U7081) clocked in quadrature by Si5351A U7080 from a 25 MHz TCXO; four 10 nF sampling capacitors; two OPA1678 stages (gain about 47); PCM1808 U7084 at 96 kHz, master, clocked at 24.576 MHz by the Si5351A's third output; I on the left channel, Q on the right. VHF: SMA J7081 through a 40 MHz high-pass into the mixer's second half, chosen by PCA9685 output 8 (low is HF). The VHF path has no preamplifier and no band filters and is untested. Not drawn: the AT86RF215 for 389-510 and 779-1020 MHz, and the Si4732 broadcast receiver.

**Open on this sheet.** No free RP2040 pin for SVC_CAN_TX, SVC_CAN_RX, IO_LED_SVC and SVC_BEEP. No protection part on the CAN lines. Fan PWM frequency and the start-up level of the 5 V fan's switch are unchecked. Parts marked unconfirmed in the module carry pins or values from memory.

## Sheet: Telephone line and modem

The Princess circuit (`tools/make_princess.py`, `hardware/princess/`) placed on the main board part for part, references 14000 + the Princess number, nets prefixed `MDM_`. Both paths sit behind the relay as on Princess: path A, the discrete line interface with the ES8388 codec for a software modem, is fitted; path B, the Skyworks ISOmodem with its Si3018 line side, is drawn and **not fitted** (45 parts). The RJ11 jack is J14001.
**Host side.** Princess's header is not placed. Its 18 lines go to the second FPGA (Cleo) as `MDM_...`; the I2C pair (codec control and the ID memory at 0x50) is on the service bus, on the stretch shared with the Sound sheet.
**Isolation barrier.** The telephone side is its own net group: every net touched only by the line-side parts (46 of them) is telephone-line potential, and only T14001, U14010, U14011, K14001, C14001, C14002, C14008, C14009 bridge to the board side (the transformer, the optocouplers, the relay and the ISOmodem's isolation capacitors). Nothing else may cross. Creepage and clearance across the barrier are to be held at layout. **The figure is not stated here**: Princess's README does not record the distance AN93 gives, and AN93 was not re-read in this pass; take it from Skyworks AN93's layout guidelines before layout, with the safety standard the product is to meet.
Everything Princess lists as estimated or unverified (path A values, the relay and caller ID chip pins from memory, the unread ES8388 data sheet) applies unchanged; see `hardware/princess/README.md`.

## Sheet: Case headers and fans

**Front panel header** (2x5, pin 10 absent). The case's power switch goes to the service controller (`BTN_POWER`, an input of U93); the supply starts by itself when no controller holds it off, so a board with blank firmware still powers up. The reset switch is in parallel with SW93. The power light is fed from +5V; the drive light from the storage sheet's activity line.
**Speaker header** (1x4). The service controller's beeper line switches pin 4 to ground through a 2N7002; pin 1 is +5V through 33 ohm.
**Front USB.** Two 2x5 headers (pin 9 absent), four ports, behind a second USB2514B on the first hub's port 4 (the USB sheet's fourth type-A socket is not fitted on the main board). Each port has its own AP2171 switch and USBLC6; each header's 5 V has a 20 milliohm shunt read by an INA3221.
**Front audio** (2x5, pin 8 absent, HD Audio order). Headphone left and right and microphone left and right are wired to analog pairs AN2 and AN3 of all seven slots, for the sound card. **Nothing drives or reads them on the main board today**, and the sense lines (`AUD_FP_SENSE1`, `AUD_FP_SENSE2`, `AUD_FP_SENSE_SEND`) go nowhere yet. The presence line is read by this sheet's expander.
**Fans.** Four 4-pin headers on +12V (CPU fan with a 1.1 A fuse, three case fans with 0.5 A), each with its own EMC2101, shunt and resettable fuse; the io sheet's circuit. The 5 V two-pin fan is not carried over.
**USB 3 front header: not drawn.** The compute sockets each bring out one USB 3 port to their own type-A socket; a 19-pin front header would need a switch or a USB 3 hub, and no stocked 19-pin header was found.
**Every pinout here is from memory**, not from the Intel guide or the fan specification; see the unconfirmed list.

## Sheet: Glue and prototype area

### Glue and prototype area

A place to add 1980s glue chips and other old parts that have no modern equivalent, or to let the board FPGA stand in for one. Nothing here is connected to the machine until a jumper wire is fitted.

- **Six uncommitted DIP positions** (U8001 to U8006): two 16-pin (a 14-pin chip sits at the pin 1 end), two 20-pin, one 28-pin with holes for both narrow and wide bodies (a 24-pin chip sits at the pin 1 end), one 40-pin. Every pin goes to its own pin of a header beside that row and to nothing else. The second header of each position is numbered down from the highest pin, so each header pin faces its socket pin.
- **Supply is not pre-wired.** A three-pin jumper on each usual supply pin ties it to the area's +5 V, to ground, or (as built) to neither: pins 16, 8 and 7 on the 16-pin positions, 20 and 10 on the 20-pin, 28, 14 and 12 on the 28-pin, 40 and 20 on the 40-pin. Chips with supplies elsewhere (a 6502 has +5 V on pin 8) take jumper wires from the power header. One 100 nF sits on the area's +5 V at each position; it is rail decoupling beside the socket, not a capacitor across the socket's pins, so it never loads a pin used as a signal.
- **Atari bus tap** (2x25 header): A0-A15, D0-D7, PHI2, R/W, HALT, /REF, /RST, /IRQ, /NMI, RDY, the GTIA, POKEY and PIA selects, /CCTL, D1xx, S4, S5, /MPD and /EXTSEL, each through 100 ohm, the last nine pins ground. It is a direct tap with no drivers. With nothing plugged in it adds a short stub, the resistor and a header pin to each line (a few picofarads; not measured). Whatever is wired to it loads the bus directly behind 100 ohm, and a wiring mistake shows on the machine as it would on a real one.
- **Sixteen patch lines** (2x16 header, signal on odd pins, ground on even): one SN74LVC1T45 per line between the board FPGA at 3.3 V and the header at 5 V, so the FPGA can act as a PAL or a custom gate array wired by jumpers into a position or the bus. Each line is either driven by the FPGA or read by it; the part has no off state of its own, so a line whose DIR is low is an input and its 5 V side is not driven. DIR is pulled low. Lines 0 to 7 have DIR straight from the FPGA and can turn round every cycle; lines 8 to 15 take DIR from a 74HC595, which is slow to change, so they suit fixed inputs and outputs. The 5 V side has no series resistor and no clamp beyond the part's own.
- **Power header** (2x06): +5 V, +3.3 V, +12 V, -12 V and -5 V, each through a 0.5 A resettable fuse, with ground on every even pin. Ground is not fused. The fuses are the only protection.
- **Current readback**: the three positive rails each pass a 100 milliohm shunt after the fuse into an INA3221 (U8130) on the service I2C bus at address 0x43, powered from +3V3_AON, so the service controller reads the voltage and current the area takes on +5 V, +3.3 V and +12 V. The positions' +5 V jumpers are fed from the measured side. **-12 V and -5 V are fused but not read**: the INA3221 cannot measure a rail below ground, and no negative-rail monitor is drawn.
- **Prototype grid** (layout stage, not schematic parts): a plain 0.1 inch grid of plated holes, about 20 by 30 holes (51 by 76 mm) beside the positions, each hole isolated, with a +5 V strip along one long edge, a +3.3 V strip along the other and a ground strip at each end, the strips fed from this sheet's fused rails. Size is a proposal until the board outline exists.

Board FPGA signals: 28 (16 patch lines, 8 direction lines, 4 for the direction shift register). Service bus address used: 0x43.

Open: the dual-width 28-pin footprint (`jezebel:DIP-28_W7.62mm_W15.24mm_Socket`) is still to be drawn; supplier numbers for the 16, 20 and 28-pin sockets were not looked up; the 100 ohm, the shunt value and the fuse figures are not from data sheets; the SN74LVC1T45's DIR sense was not re-read.

## Sheet: Card slots

**Card slots.** Six upright 164-contact card-edge slots of one type (FUJI SLOT 1 to 6) and, in position 7 at the board edge, one standard PC card slot (below), defined in `SLOTS.md` beside this file. Each slot has its own manager (a 16-bit port expander), a presence line that every enable is ANDed with, switches with limits on +12 V (5 A), +5 V and +3.3 V (3 A each), a 20 milliohm shunt and an INA3221 on each, a switched and fused -12 V, the card's ID chip on its own switched piece of the service bus, a reset line and a light. Everything is off until the service controller turns it on.
**Service bus.** Two stretches. SLOTS: managers at 0x21, 0x22, 0x23 (slots 1 to 3, TCA9535), 0x75, 0x76 (slots 4 and 5, PCA9539), the M.2 expander at 0x77 and the M.2 monitors (INA226) at 0x44 and 0x45. SLOTB: managers at 0x21 and 0x22 (slots 6 and 7). Each slot's INA3221 answers at 0x42 behind that slot's monitor switch, and each card's own bus sits behind that slot's ID switch; the firmware closes one such switch at a time.
**PC CARD SLOT (position 7).** A standard PCI Express slot, x16 mechanical with four lanes wired, from compute socket 2's 4-lane port; that socket has no M.2 drive slot of its own. A different connector from our six (X1613WS-164D-9TV01, C21263088, with a latch; **its drawing is not read and it is drawn on the 3113-113T footprint**) and the value text PC CARD SLOT. +12 V limited to 5.5 A and +3.3 V to 3 A (a 75 W slot's figures, from memory); a card that needs more takes it from the supply's own cables. PERST#, CLKREQ#, WAKE# and the reference clock come from the module; presence is read by an expander at 0x22 on the SLOTB stretch. Contact assignments are from memory of the PCI Express specification, not re-read. Any PC card works electrically; a graphics card depends on the module's driver support, which is unverified.
**FPGAs.** Per slot: four LVDS pairs (the packet link), fourteen direct pairs and the interrupt, 37 pins, and one transceiver lane; slots 1 to 3 on the first FPGA, 4 to 6 on the third. Reset comes from the slot manager, not the FPGA.
**M.2.** The key M drive socket (one transceiver lane) and the key E radio socket, as drawn before, now fed from the PC supply's 3.3 V. The key E socket's USB pair is on port 3 of the root hub on the USB sheet; the drive's 100 MHz reference comes from the generator on the Cleo sheet.
**Not drawn or not checked.** Each slot's REFCLK pair comes from the 100 MHz fan-out on the Cleo sheet, as do REF10 and SYNC. No card JTAG. The bused spare lines are plain traces. Analog pairs AN0 and AN1 are plain bused traces with no protection. -12 V current is not read per slot. The connector's drawing is not read. The 665 ohm and 1k1 limit resistors are scaled from two table rows, not read from the table.

## Sheet: Storage

### Storage

Local storage that works with the Zynq module absent: everything here hangs off the board FPGA.

| Part | What | Goes to |
| --- | --- | --- |
| J9001 microSD, removable, at the box edge | 4-bit SD mode at 3.3 V, card detect, two SRV05-4 discharge parts on its six lines | board FPGA, 8 pins |
| J9002 microSD, fixed inside, for the system | the same without the discharge parts | board FPGA, 8 pins |
| J9003 SATA, 22 contacts (data and power) | 10 nF in series with all four data lines; +5 V through a TPS2553 limited to 1.2 to 1.375 A; activity light | one board-FPGA transceiver lane, plus 1 pin for the light |
| U9010 INA3221, U9011 TCA9535, on +3V3_AON | voltage and current of each card's 3.3 V and the drive's +5 V; three fault lines; three supply holds; a copy of each card-detect line | service bus |

- **Each card has its own supply switch** (TPS2051B, 0.5 A limit, fault line). A shorted card trips its own switch and cannot hold +3V3 down; the fault line and the current reading show it. Nothing retries, hides or reports it otherwise.
- **Supplies are on with no controller and no FPGA.** Each enable is pulled up from +3V3_AON. The service controller can hold any of the three off through the expander, and the FPGA can switch each card's supply off with its own line (`STO_SDn_OFF`, pulled low) to power-cycle a hung card. The FPGA has no line for the drive's supply.
- **The card lines are pulled up to the card's own switched supply**, 33 ohm in series at the FPGA end. With a card's supply off the FPGA must stop driving that card's lines high, or it feeds the card through the card's own input diodes; nothing on the board prevents that.
- **Signalling is 3.3 V only**, so cards run at up to 50 MHz (25 MB/s); the 1.8 V modes above that are not possible on this circuit.
- **SATA power:** only +5 V is supplied, enough for 2.5 inch drives and solid-state drives. **+12 V is not provided, so 3.5 inch drives do not run from this socket.** The 3.3 V contacts are left open.
- **SATA reference clock is not drawn.** The lane's transceiver quad needs a 150 MHz differential clock; no such oscillator was found in stock (a 125 MHz LVDS one is, C5173622, which does not reach the SATA rates by my arithmetic). A clock generator that makes both this and the M.2 lane's 100 MHz (CDCI6214, C469901, is stocked) is the likely answer; the integrator decides.
- **Activity light:** lit by the drive's own activity contact (P11) or by the FPGA pulling `STO_SATA_LEDn` low.
- **Card detect** is pulled up to +3V3, so the expander's copy is meaningful only while +3V3 is up.

Board FPGA: 17 ordinary pins at 3.3 V (8 per card, 1 for the light) and one transceiver lane (4 pins) with its reference clock. Module: none. Service bus addresses: 0x43 (INA3221) and 0x22 (TCA9535, A1 high, so it can share a stretch of the bus with the Video sheet), on this sheet's own switched stretch of the service bus.

Open: both socket drawings unread (contact order from the standards); the SATA socket is a vertical part; footprints `jezebel:SATA_22P_XUTS-2218-0127` to be drawn (`jezebel:microSD_TF-01A` is shared with the recovery socket, which uses a different TF-01A listing); shunt, series and pull-up values are our choices; no eMMC and no CompactFlash here (CompactFlash is a port plug in the specification).

## Sheet: USB and radios

## USB and radios (`tools/jezebel_sheets/usb.py`)

| Block | Parts | Reaches |
| --- | --- | --- |
| USB host | U4001 USB3320C transceiver, root hub U4060 (USB2514B: port 1 the hub U4002, port 2 the cellular socket, port 3 the radio socket, port 4 not used), U4002 USB2514B hub, four type-A ports J4001 to J4004, each with its own AP2171 power switch (1 A), 150 uF and a USBLC6 | the module's processor (USB0, MIO28 to MIO39) |
| USB-C device port J4010 | U4015 USB3300 transceiver | the board FPGA (ULPI, 13 pins): the core-bus bridge of specification section 3.3, as a device core in the FPGA |
| USB helper | U4020 RP2350B, its flash, one type-A port J4020 | the board FPGA over SPI (5 pins), so a keyboard, mouse or pad works with the module absent |
| FujiNet | U4030 ESP32-WROVER-IE with the FujiNet board's own circuit: two 74LS07 buffers, buffer supply switch, card socket, three buttons, three lights, CP2102N and USB-C J4030 | the SIO jack's nets on the Atari core sheet, through an 8-way bus switch U4033 |
| Second radio | U4040 ESP32-C6-WROOM-1, USB-C J4040 on its own USB pins, spare pins on J4041 | the module's fabric (SDIO, serial, one ready line: 9 pins) |
| Monitoring | U4050 and U4051 INA3221, U4052 TCA9535, all on +3V3_AON | the service bus |

**The host transceiver is a USB3320C, not the USB3300 named in the plan.** The module carries no USB transceiver, and its processor's USB pins (bank 501) run at 1.8 V; the USB3300's logic is 3.3 V only. The USB3320 takes 1.8 V logic (data sheet: VDDIO 1.6 to 3.6 V). It is not at JLCPCB, so it is bought elsewhere. The stocked USB3300 is used where 3.3 V logic exists: the device port on the board FPGA.

**FujiNet switch SW4030** (two poles). On: the FujiNet's 3.3 V regulator runs and the bus switch joins its eight lines to the SIO jack's. Off: the regulator stops and the eight lines are open. The audio line is not switched: it stays joined through 10k and 4.7 uF, and the 5 V sense divider (1k2 and 2k) stays on the jack's +5V/READY pin, as on a FujiNet that is plugged in and turned off. The buffers and their supply switch are the FujiNet board's, part for part, so the bus sees what a plugged-in FujiNet presents.

**Flashing.** FujiNet: USB-C J4030 through the CP2102N with the FujiNet's own reset pair. Second radio: USB-C J4040 on the ESP32-C6's built-in USB serial port; button SW4040 holds IO9 low for download mode. USB helper: the USB_BOOT button and port J4020 (a type-A to type-A cable), or the three-pin SWD header J4021.

**Housekeeping on the helper.** The RP2350B also holds the hub's reset, both radios' enable lines and the second radio's boot line (each through 1k, so the buttons and the reset pair still work), and reads the port fault lines.

**Bluetooth** audio, keyboards, mice and pads, Zigbee and Thread are firmware on the two radios. No hardware is drawn for them beyond the radios themselves. The ESP32 on the FujiNet has classic Bluetooth; the ESP32-C6 has Bluetooth LE only.

**Antennas.** U4030 is the -IE module (connector for an outside antenna); U4040 has a board antenna and needs a copper-free area under and beside its antenna end at the board edge, away from the FPGA and the converters. Not placed yet.

**Service bus addresses used here:** 0x42 U4050 INA3221 (5 V current and voltage of host ports 1, 2 and 3); 0x43 U4051 INA3221 (host port 4, the FujiNet's 5 V feed, the second radio's 3.3 V feed); 0x21 U4052 TCA9535 (five port fault lines, FujiNet switch, both cable-present lines). The port switch (AP2171) reports a fault line only, so port current is measured by 20 mR shunts ahead of the switches. The helper's own port J4020 has a fault line and no current reading (the two monitors' six channels are used).

**Not drawn or not verified:** no USB power delivery on either USB-C port (5 V is only sensed); the hub is strapped for its default configuration and its SMBus is not connected; no battery-charging mode on the host ports; the antenna areas; every item in this module's UNCONFIRMED table.

## Sheet: Video in and out

### Video in and out (`tools/jezebel_sheets/video.py`)

| Function | Parts | Notes |
| --- | --- | --- |
| HDMI out | J5001, U5001 TPD12S521, U5002 TPS2051B | TMDS pairs straight from the board FPGA (TMDS_33 on a 3.3 V bank) through the protection chip, which also shifts DDC, CEC and hot-plug and limits the 5 V pin to 55 mA |
| HDMI in with sound | J5002, U5003 ADV7611, D5001-D5002 | 16-bit 4:2:2 pixel bus and I2S to the module; EDID is held inside the ADV7611. Data sheet not read |
| Composite and S-video in | J5003 (RCA), J5004 (mini-DIN, hand-fitted), U5004 TVP5150AM1 | BT.656 to the board FPGA. Composite and S-video luma share one input: use one at a time |
| Antenna in | J5005 (SMA), J5006 | A header only. No tuner or demodulator is stocked, so none is drawn |
| Analog RGB out | U5005 ADV7125, J5007 | 8 bits a color, drives 75 ohm loads directly (no separate drivers). Sync is TTL at 5 V on pins 13 and 14; composite sync goes out on pin 13. No sync on green. Data sheet not read |
| Digital RGBI out, 5 V | U5006 74AHCT245, J5007 pins 4, 11, 12, 15 | R, G, B are the top bits of the pixel bus; intensity has its own line. These pins are the monitor ID/DDC pins on a VGA cable, so there is no DDC on this port |
| Analog RGB in | J5008, U5007 THS7316, U5008 LM1881, J5009 | **The converter is not drawn**: no triple video converter is stocked (TVP7002: 1). The connector, 75 ohm terminations, clamping buffers and sync separator are drawn and end at header J5009. JP5001 picks green or pin 13 as the separator's source |
| Digital RGBI in, 5 V | U5009 74LVC245A, J5008 pins 4, 11, 12, 15, 13, 14 | 5 V tolerant buffer at 3.3 V |
| 40-pin panel | J5010, U5010 TPS61169, J5011 (touch), J5012 (resistive touch lines) | Shares the pixel bus with the RGB converter. Backlight set to 40 mA by R; pinout from memory |
| SPI display | J5013 | |
| Raspberry Pi display connectors | J5014 (15-pin, 1 mm), J5015 (22-pin, 0.5 mm) | **Unproven.** Two lanes and a clock through a resistor network; see the open points |
| Monitoring | U5011 INA3221 at 0x42, U5012 TCA9535 at 0x21 | Current and voltage of the 5 V that leaves on HDMI and the 15-pin connector, the panel's 3.3 V and the backlight's 5 V; an enable and a fault line for each of the four switches. Enables are pulled high, so the ports are powered with no service controller |

Service bus addresses used: 0x21 (TCA9535), 0x42 (INA3221). The INA3221 has only four addresses and two were taken, so other sheets may collide.

Open points:
- ADV7611 and ADV7125: data sheets not read; everything about them beyond KiCad's ADV7611 pin list is from memory.
- Analog RGB in has no converter. Three MS9280 (C1509021, 35 million samples a second) would cover 15 kHz sources and 640 x 480 but cost about 31 pins.
- Raspberry Pi DSI: the network values and the low-power levels are unproven, and the 22-pin pinout is from memory.
- No 28.63636 MHz or 14.31818 MHz crystal and no 4-pin mini-DIN socket were found in the stock search.
- No series resistors on the pixel buses; the board stage may want them.
- The analog RGB lines carry an 85 pF discharge diode each, which rolls off above about 50 MHz with 37.5 ohms.
- Pin budget: 81 board FPGA pins (12 of them the unproven DSI) and 24 module pins.

## Before layout

Still open after the pass of 2026-12-11. None of these is a pass.

- FPGA pin assignment is not verified in Vivado: bank rules, differential standards and simultaneous switching are the generator's own checks only. The build now checks, against AMD's package table (`data/xc7a100tfgg676_pins.tsv`), that every P/N net pair is on the P and N balls of one pair and every clock coming in is on a clock-capable ball; a clock an FPGA only drives is not held to that.
- No placement study: the area figure is a sum of courtyards, and the rear panel list is wider than the window.
- No audit of each custom symbol and footprint against its data sheet; 17 parts had no footprint at the last ERC before this pass and FOOTPRINTS.md's corrections are not applied.
- Clocks: the 100 MHz lane reference is drawn (one generator, three buffers) but SATA's reference frequency is not settled (a GTP usually wants 150 MHz for it; UG482 not read), the FPGA inputs' 100 nF coupling is from memory, and the tree's jitter is not worked out.
- USB: each compute socket's second USB 2.0 port (a host port) reaches nothing. The host transceiver's reset is on module processor pin MIO53 (else MIO52), whose use on the module itself is not checked: no ALINX document was found on disk. The root hub's unused-port strap is from memory.
- Supplies: +1V0, +3V3 and +2V5 are now 6 A converters from +12V and the transceivers have their own 1.0 V converter, but every FPGA current is an assumption (DS181 not fetched, the power estimator not run), +3V3 is asked for 5.6 A of its 6 A when every sheet is at its limit (see the budget), the two inductors' data sheets are not read, and the transceiver rails are switching converters behind beads with their ripple unchecked.
- Slot power: the switch limits are as before; -12 V is asked for 3.6 A against about 0.3 A and no converter is added; three rail fuses have no supplier number.
- The PC card slot's connector drawing, the 75 W figures and the contact table are from memory; its 3.3Vaux is on the switched 3.3 V.
- PAL clock sources and the PAL/NTSC switch, the ECI ribbon header, the Jetson socket's pin-by-pin check, its network jack pads and its larger supply, and the front-panel audio driver are not drawn.
- The camera inputs have reserved pins and no circuit; the service panel has a connector and no display or encoder chosen.
- E-ATX mounting holes and slot positions are not taken from the SSI EEB specification (not fetched).

### Net checks

The build stops on a requested signal that reaches no controller sheet (the FPGAs, the module, the service
controller) and on a net with a single endpoint, unless the net is waived here with a reason. This build: 796 requested
signals, 11 on no controller sheet (0 not waived); 67 single-endpoint nets (0 not waived).

| Waived net | Reason |
| --- | --- |
| `-5V` | the -5 V rail has no load on this board; its fuse's far end is the rail's only pin |
| `AUD_FP_SENSE1` | front audio header jack-sense contact, unused: no jack detection is drawn |
| `AUD_FP_SENSE2` | front audio header jack-sense contact, unused |
| `AUD_FP_SENSE_SEND` | front audio header jack-sense contact, unused |
| `CARD_M2E_SDIO_CLK` | OPEN, not a pass: the radio socket's 1.8 V SDIO and UART lines have no module pin: bank 501 processor pins are not assigned for them yet |
| `CARD_M2E_SDIO_CMD` | OPEN, not a pass: the radio socket's 1.8 V SDIO and UART lines have no module pin: bank 501 processor pins are not assigned for them yet |
| `CARD_M2E_SDIO_D0` | OPEN, not a pass: the radio socket's 1.8 V SDIO and UART lines have no module pin: bank 501 processor pins are not assigned for them yet |
| `CARD_M2E_SDIO_D1` | OPEN, not a pass: the radio socket's 1.8 V SDIO and UART lines have no module pin: bank 501 processor pins are not assigned for them yet |
| `CARD_M2E_SDIO_D2` | OPEN, not a pass: the radio socket's 1.8 V SDIO and UART lines have no module pin: bank 501 processor pins are not assigned for them yet |
| `CARD_M2E_SDIO_D3` | OPEN, not a pass: the radio socket's 1.8 V SDIO and UART lines have no module pin: bank 501 processor pins are not assigned for them yet |
| `CARD_M2E_SDIO_RSTn` | OPEN, not a pass: the radio socket's 1.8 V SDIO and UART lines have no module pin: bank 501 processor pins are not assigned for them yet |
| `CARD_M2E_UART_CTS` | OPEN, not a pass: the radio socket's 1.8 V SDIO and UART lines have no module pin: bank 501 processor pins are not assigned for them yet |
| `CARD_M2E_UART_RTS` | OPEN, not a pass: the radio socket's 1.8 V SDIO and UART lines have no module pin: bank 501 processor pins are not assigned for them yet |
| `CARD_M2E_UART_RXD` | OPEN, not a pass: the radio socket's 1.8 V SDIO and UART lines have no module pin: bank 501 processor pins are not assigned for them yet |
| `CARD_M2E_UART_TXD` | OPEN, not a pass: the radio socket's 1.8 V SDIO and UART lines have no module pin: bank 501 processor pins are not assigned for them yet |
| `CM1_CSI0_CLK_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI0_CLK_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI0_D0_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI0_D0_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI0_D1_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI0_D1_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI1_CLK_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI1_CLK_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI1_D0_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI1_D0_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI1_D1_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI1_D1_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI2_CLK_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI2_CLK_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI2_D0_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI2_D0_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI2_D1_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI2_D1_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI3_CLK_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI3_CLK_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI3_D0_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI3_D0_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI3_D1_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_CSI3_D1_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM1_USB2_DM` | OPEN, not a pass: the socket's second USB 2.0 port is a host port of the compute module: it cannot go on a hub's downstream port, and what it should reach (a socket, a hub of its own, a device) is the owner's choice |
| `CM1_USB2_DP` | OPEN, not a pass: the socket's second USB 2.0 port is a host port of the compute module: it cannot go on a hub's downstream port, and what it should reach (a socket, a hub of its own, a device) is the owner's choice |
| `CM2_CSI0_CLK_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI0_CLK_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI0_D0_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI0_D0_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI0_D1_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI0_D1_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI1_CLK_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI1_CLK_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI1_D0_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI1_D0_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI1_D1_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI1_D1_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI2_CLK_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI2_CLK_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI2_D0_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI2_D0_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI2_D1_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI2_D1_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI3_CLK_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI3_CLK_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI3_D0_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI3_D0_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI3_D1_N` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_CSI3_D1_P` | OPEN, not a pass: camera input named and left open; no D-PHY circuit is drawn (XAPP894 could not be fetched) |
| `CM2_USB2_DM` | OPEN, not a pass: the socket's second USB 2.0 port is a host port of the compute module: it cannot go on a hub's downstream port, and what it should reach (a socket, a hub of its own, a device) is the owner's choice |
| `CM2_USB2_DP` | OPEN, not a pass: the socket's second USB 2.0 port is a host port of the compute module: it cannot go on a hub's downstream port, and what it should reach (a socket, a hub of its own, a device) is the owner's choice |

## Open points

- Third FPGA (U67, a third XC7A100T-2FGG676I): it has slots 4 to 6, the modem, the prototype area, the compute modules' dedicated lines and the reserved camera pins. Every request on the board now has a pin and nothing overflows onto the Zynq module. The FPGA links are LVDS pairs again and the sync pulse comes from the first FPGA. Every pin of the third FPGA that no request took is a named spare line (F3_SPA: 2.5 V banks, F3_SPB: 3.3 V banks) on 2 x 20 headers on its sheet; the list is in the budget.
- Camera inputs: Xilinx XAPP894 could not be fetched (the address returned a web page, not the note), and no stocked bridge was looked for. So no camera circuit is drawn: each socket's 24 CSI pins are named nets left open, and 24 pins a socket are reserved in the third FPGA's 2.5 V banks (CM<n>_CSIF*). A D-PHY transmitter needs more than the pins.
- Compute sockets' PCI Express: the 4-lane port (PCIE0) goes to an M.2 key M 2280 slot on socket 1 and to the PC card slot on socket 2, so each socket's FPGA lane moved to the module's one-lane port PCIE1 (pins 167 to 175, 182, 183, as Antmicro's key E socket uses it). PERST#, CLKREQ# and WAKE# go straight through; Antmicro has two parts in those lines that are not copied.
- Dedicated module lines: two SN74LVC8T245 a socket (C27643; 1 to 7.4 ns from 1.8 V to 3.3 V, 0.7 to 23.4 ns from 3.3 V to 1.8 V, TI's sheet section 5.7): SPI1, two interrupts each way, the time-base pulse and four more GPIO, fixed direction. Which way each GPIO runs and the module being the SPI1 master are choices, not read from NVIDIA.
- Service panel: header J130 (2 x 7, always-on supply) carries the service bus for an I2C OLED module, its reset, an encoder with push, two buttons and the beeper line; the controls are read by a PCF8574A at 0x3B. **Only the connector is drawn.** No display module, panel drive circuit or encoder is chosen: the mirror lists 2.42 inch SSD1309 panels HS242L03B2C01 (C7466000, 93) and HS242L01WZ01 (C5139769, 11), whose data sheets were not read. A 256 x 64 SSD1322 panel on SPI was not looked into. What the controller can already show there: every rail's voltage and current, per-socket and per-slot current, temperatures, fan speeds, power-good and fault lines, FPGA configuration state (now all three: the PCF8574A at 0x3A reads Cleo's and the third FPGA's DONE and INIT_B and drives PROGRAM_B), slot presence and card IDs, and the event log in FRAM. The seven-segment displays and the beeper stay.
- Radio antennas: a rear-panel antenna is an option, not fitted. The ESP32-WROVER-IE (C701352) has a U.FL socket and no board antenna, so it always needs an antenna plugged in: at least a small 2.4 GHz U.FL antenna inside the case (the mirror lists 2118309-1, C589712, 13 in stock, 2.4 and 5 GHz; its data sheet and connector were not read), or, for the rear panel, a U.FL to SMA bulkhead cable such as HJ-IPEX1-SMA-RG1.13-110mm (C1509145, 105 in stock; not read) in a bracket hole. No jack is drawn on the board. The ESP32-C6-WROOM-1 keeps its board antenna, which needs a copper keep-out at layout and works on an open bench. There is no RF switch and no detection.
- The lane reference clock is 100 MHz for everything, SATA included, which is probably wrong for SATA; the two compute sockets supply their own ports' clocks.
- Not done in this pass: PAL clock sources and the PAL/NTSC switch; the ECI ribbon header and rear antenna jacks; the Jetson socket's pin-by-pin check, network jack pads and larger supply; the footprint corrections of FOOTPRINTS.md; -12 V, +3V3, +1V0 and +1V8 re-sizing (the third FPGA adds to +1V0, +1V8, +2V5 and +3V3 and is not in the rail sums); the front-panel audio driver.
- Supplies at the sheets' limits exceed their ratings on +5V, +3V3 (the 2 A converter against about 4 A asked, before the two FPGAs' own pins), the PC supply's 3.3 V, the slot 12 V rail and -12 V; see the budget. The +3V3 rail should probably come from the PC supply's 3.3 V through a switch; not drawn.
- The 20 A, 25 A and 10 A fuses on the PC supply's rails have no supplier number.
- PIA register selects: settled. The netlist's A0 on pin 35 (RS1) and A1 on pin 36 (RS0) is right. The 6520 puts the two data registers at RS1 = 0 and 1 with RS0 = 0, and Atari's map has PORTA at $D300, PORTB at $D301 and the control registers at $D302 and $D303 (Altirra Hardware Reference Manual; src/chips/pia6520.h and .c agree).
- GTIA luminance pins: the generator and the netlist have L0 on pin 31 and L1-L3 on pins 22-24. The bench's own table (IC_GTIA in src/blocks/atari800/atari800.c) names pins 22, 23, 24, 31 LUM0-LUM3. No data sheet is on disk to settle which numbering is Atari's.
- The always-on converter's inductor (22 uH, SWPA5040S220MT, 1.5 A) is rated under the LMR38010's 1.6 A typical switch limit; the controller's load is far below 1 A, but the load is not added up.
- Not found in JLCPCB's list: the two oscillators, a 7.2 uH 5 V inductor of the example's size.
- No oscillator for PAL (14.187576 MHz and 4.433619 MHz).
- The module's pins are unused except its 5 V, the two bank supplies and the eight link pairs.
- The transceivers are powered but not wired; MGTAVTT comes from a switching converter through a bead, which is a draft, not what AMD recommends for a transceiver supply.
- Sequencing by default is still enable chaining with two transistors, not measured power-good signals. +1V8 enables the last three converters, whose enable is high above 1.2 V (data sheet).
- Hardware write protection of the two flashes is not possible with the IQ part fitted (the IM version was not found at JLCPCB); see Write protect above.
- The module's PS_POR_B is pulled low by a transistor here; ALINX's schematic was not checked for what else drives it.
- Lines from the always-on controller into parts on switched rails have 100 ohm or 1k in line and no isolating buffer; the firmware must leave them low or as inputs while that rail is off.
- The debug port's 5 V powers nothing, so the controller cannot be reached with no input power on the board.
- The module's processor console: no UART pin is known on the module's connectors; two FPGA pins stand in.
- The FPGA's power has not been estimated with AMD's tool, and the board's total draw is not added up.
- The FPGA's block RAM and flash hold layer 0's memory and ROM images; nothing here checks they are large enough.
- Joining pass: no board FPGA or module pin is assigned for the nine added sheets; the request is far above what is free (see Budgets). Three inputs of U8120 on the glue sheet have no driver until then, and the rule check reports them.
- Joining pass: +5V and +3V3 are asked for several times their converters' ratings, +12V and -12V too (see Budgets); the supplies are not redrawn for that.
- Service bus: the controller must join one stretch at a time; nothing in hardware stops firmware joining two. A card's ID chip must not use 0x57 (the event log). The sheets' own notes below still describe their addresses as they asked for them; the table under Budgets is the one that holds. The io sheet's note that no RP2040 pin is free is out of date.
- Service network: line terminations and center taps as remembered, not checked against WIZnet's reference schematic. The ATECC608A address is from memory. The 25 MHz crystal, 12.4k and 49.9 ohm resistors, the 50 milliohm shunts and the bead have no supplier number looked up.
- Socket current sensing: values calculated, not simulated; the 7.5 mV drop at 150 mA is the only intended effect on a socket.
- Decoupling capacitors of the 130XE are all kept except the sixteen at the RAMs; they have not been matched to the remaining chips one by one.

## Supplier numbers

From a search of JLCPCB's parts list on 2026-12-11.

| Part | LCSC | Stock that day |
| --- | --- | --- |
| 0603L050/6AR | C7472536 | 193423 |
| 1812L200/16GR | C18198340 | 68769 |
| 1812L200/33GR | C18198343 | 71501 |
| 1N4148WS | C2128 | 4910075 |
| 1N5819WS | C191023 | 4776807 |
| 2199230-3 | C590859 | 6509 |
| 2309413-1 | C2766246 | 5094 |
| 2510-4A | C2847671 | 88883 |
| 2N7002 | C8545 | 5125658 |
| 3.579545 MHz | C2195 | 11494 |
| 3113-113T | C404104 | 584 |
| 321050RG0ABK00A04 | C601962 | 239 |
| 33pF Y2 | C48937409 | 2916 |
| 39281243 | C114088 | 1265 |
| 43V zener | C235770 | 5 |
| 470531000 | C240840 | 43660 |
| 74HC4052PW,118 | C5646 | 7777 |
| 74HC595PW | C52140499 | not recorded |
| 74LVC125A | C6059 | 51149 |
| 74LVC2G66DP,125 | C282354 | 7885 |
| 7V25000025 | C331600 | 564 |
| 8122H-Y10.000NK33DT | C51822847 | 2572 |
| A2541WV-2x5P | C225520 | 7452 |
| ADS1115IDGSR | C37593 | 63519 |
| ADS7830IPWR | C161747 | 3581 |
| ADV7125KSTZ140 | C9668 | 232 |
| ADV7611BSWZ-RL | C706706 | 180 |
| AF 90 WJDG | C456018 | not recorded |
| AFA07-S15FCC-00 | C262349 | 20376 |
| AFC11-S22ICC-00 | C11074 | 18163 |
| AHT20 | C2757850 | 0 |
| AMS1117-3.3 | C6067465 | 135143 |
| AO3400A | C20917 | 876487 |
| AO3401A | C347476 | 1252634 |
| AON7264E | C431191 | 19051 |
| AP2171WG-7 | C110466 | 91882 |
| AP62300WU-7 | C1880390 | 1573 |
| ASAA821-H4SB5-7H | C2759888 | 4965 |
| ATECC608A-SSHDA-T | C616024 | 4847 |
| AV-5 | C18080 | 4744 |
| AXK6A2337YG | C2843222 | 3298 |
| B560C-13-F | C85100 | 47800 |
| BAV99 | C68983 | 2098869 |
| BCP56-16 | C22751462 | 63949 |
| BH1750FVI-TR | C78960 | 0 |
| BLM18AG601SN1 | C19330 | 306315 |
| BLM18PG121SN1D | C14709 | 1314760 |
| BMP581 | C5362283 | 0 |
| BWSMA-KE-Z001 | C496549 | 133323 |
| BZT52C18 | C19077414 | 649227 |
| BZT52C3V3 | C19077396 | 626484 |
| C 22uF 25V 1210 | C2918511 | 119933 |
| CD4050BDR | C352821 | 4203 |
| CD4051BM96 | C21379 | 98622 |
| CD74HC4051M96 | C132065 | 0 |
| CDCLVC1104PWR | C485518 | 14548 |
| CP 220uF 25V | C2918361 | 608362 |
| CP2102N-A02-GQFN24R | C969151 | not recorded |
| CYH125-33UH | C2879698 | 6617 |
| DE-9 male | C75750 | 0 |
| DF04S | C155531 | 2906 |
| DIP-40 socket | C2874018 | not recorded |
| DMG2302UK-7-ES | C5224188 | not recorded |
| DMP2035U-7 | C110499 | not recorded |
| DP83640TVVX/NOPB | C544437 | 2970 |
| DS3231MZ | C107410 | 17339 |
| EMC2101-R-ACZL-TR | C626968 | 455 |
| ES8388 | C365736 | 30615 |
| ESP32-C6-WROOM-1-N4 | C6034714 | not recorded |
| ESP32-WROVER-IE-N16R8 | C701352 | not recorded |
| FHW0603UCR39JST | C295702 | 2757 |
| FJ3261AH | C10694 | 1484 |
| FPC-05FB-40PH20 | C2856837 | 89442 |
| FXL0630-3R3-M | C167219 | 79006 |
| G6K-2F-Y 5V | C47190 | 70107 |
| G6K-2F-Y-TR DC5 | C47190 | 70107 |
| H11AA1 | C416004 | 3894 |
| H11L1M | C16587 | not recorded |
| HC-USB3.0-L168-WP | C7501850 | 19296 |
| HDMI 19PIN 043 | C2858275 | 68032 |
| HLM337IMP/NOPB | C22449577 | 152 |
| HMS0603-2R2 | C967697 | 8577 |
| HR911105A | C12074 | 114001 |
| HR911130A | C54408 | 26064 |
| HT9032D | C22397227 | 434 |
| HUSB238A-BB001-QN16R | C24833806 | 6125 |
| HYC06-HDR15B-060 | C711364 | 1338 |
| HYCW21E-05NGFF-320B | C41430841 | 1025 |
| HYCW25M-05NGFF-230B | C41430851 | 1367 |
| INA180A3IDBVR | C122882 | 58823 |
| INA226AIDGSR | C49851 | 33589 |
| INA3221AIRGVR | C181255 | 4031 |
| IR333/H0-A | C264292 | 19332 |
| JFC2410-2150TS | C136393 | 56379 |
| KF128-2.54-4P | C474922 | 7991 |
| KF301-5.0-2P | C474881 | 155851 |
| KH-BNC50-3511 | C2837587 | 11362 |
| L76KB-A58 | C2916234 | 0 |
| LIS3DHTR | C15134 | 0 |
| LM1881 | C5122511 | 1117 |
| LM317LZ/NOPB SO-8 | C27605 | 8048 |
| LM358 | C5296727 | 255625 |
| LM358DR2G | C7950 | 187291 |
| LM74700QDBVRQ1 | C2941042 | 2789 |
| LMH6643MMX/NOPB | C478382 | 13698 |
| LMK00334RTVR | C201644 | 984 |
| LMR38010SDDAR | C5219310 | 8522 |
| LQG15HS47NJ02D | C97998 | 35814 |
| LSM6DS3TR-C | C967633 | 20650 |
| MAX3243IDBR | C2652867 | 408 |
| MB6S | C114014 | 201622 |
| MB85RC64TAPNF-G-BDERE1 | C189804 | 14663 |
| MC34063ACD-TR | C7304 | 15748 |
| MCP4725A0T-E/CH | C144198 | 23906 |
| ME6211C33M5G-N | C82942 | 156505 |
| MF-MSMF050-2 | C17313 | 94144 |
| MLT-8530 | C94599 | 79392 |
| MMBT3904 | C7420353 | 6889880 |
| MMBT3906 | C7420354 | 449317 |
| MMBT5551 | C7420357 | 7002377 |
| MMBTA06 | C22458940 | 64591 |
| MMBTA42 | C20069138 | 250086 |
| MMBTA56LT1G | C85394 | 115499 |
| MMBTA92 | C20069146 | 401623 |
| MMC5603NJ | C404328 | 12541 |
| MST22D18G2 125 | C2906280 | not recorded |
| NCP15XH103F03RC | C77131 | 0 |
| NE5532DR | C7426 | not recorded |
| NE555DR | C7593 | 174420 |
| OPA1678IDR | C192421 | 4787 |
| P3100SC | C5364055 | 4225 |
| PAM8302AASCR | C113367 | not recorded |
| PC817C | C3025164 | 1187915 |
| PCA9517ADP | C80799 | 0 |
| PCA9539PW | C129516 | 24731 |
| PCA9685PW,118 | C2678753 | 662 |
| PCM1808PWR | C55513 | 41988 |
| PCM3168APAPR | C529289 | not recorded |
| PESD15VS2UT | C3011176 | 4800 |
| PESD5V0S1BBN | C314264 | 371176 |
| PI6C557-05BLE | C212303 | 1550 |
| PIM201610-3R3MTS00 | C5137211 | not recorded |
| PJ-002BH | C22359705 | 651 |
| PJ-320A-4P DIP | C18185602 | not recorded |
| R 2mR | C2994640 | 161886 |
| R 5mR 2512 | C2903482 | 137466 |
| RClamp0524P.TCT-MS | C3008054 | 89201 |
| RJ11 6P2C | C7205186 | 113 |
| RP2040 | C2040 | 71446 |
| RP2350B | C42415655 | not recorded |
| SATA-004-M07S1BY-B | C49568033 | 6191 |
| SI5351A-B-GTR | C504891 | 9867 |
| SM04B-SRSS-TB(LF)(SN) | C160404 | 33357 |
| SMBJ20A | C364296 | 152279 |
| SMBJ28A | C383705 | 6157 |
| SMD1206P050TF/24 | C492011 | not recorded |
| SMD1812P050TF/30 | C12559 | 191656 |
| SMD1812P110TF/33 | C21000 | 32778 |
| SMMS0650-1R5M | C149579 | 1871 |
| SMN-303 | C266888 | 72033 |
| SN65HVD230DR | C12084 | 0 |
| SN74AHCT1G125DBVR | C7484 | 21616 |
| SN74AHCT245PWR | C10910 | 3879 |
| SN74CBT3245CPWR | C2871035 | not recorded |
| SN74CBTLV3253PWR | C105246 | 2149 |
| SN74HCU04APWR | C2873199 | not recorded |
| SN74LS07DR | C371970 | not recorded |
| SN74LV1T34DBVR | C100024 | 10631 |
| SN74LVC07APWR | C7809 | 5724 |
| SN74LVC08APWR | C465737 | 10293 |
| SN74LVC1G3157DCKR | C2681224 | 114764 |
| SN74LVC1T45DBVR | C7843 | 182131 |
| SN74LVC245APWR | C7848 | 47133 |
| SN74LVC8T245PWR | C27643 | 50660 |
| SRP4020TA-1R0M | C913245 | 1405 |
| SRV05-4 | C2836319 | 543592 |
| SS34 | C7420365 | 2535703 |
| SVC1A151M0505 | C52722391 | not recorded |
| SWPA5040S100MT | C84608 | 29411 |
| SWPA5040S220MT | C68434 | 23615 |
| SY8089A1AAC | C479074 | 123095 |
| T520B227M006ATE025 | C212684 | 2006 |
| TC32H4-25.000-33GNDTNL | C5119013 | 8822 |
| TCA6408APWR | C206177 | 4933 |
| TCA9535PWR | C130204 | 7117 |
| TF-01A | C91145 | 90798 |
| TF-01A-ZYD9AH1.85 | C20613191 | not recorded |
| THS7316DR | C544774 | 1609 |
| THVD1400DR | C3235232 | 60303 |
| TLP627 | C30336 | 9939 |
| TLV9062 | C398355 | 176276 |
| TM1650-SOP16-TA1809D | C52200315 | 52553 |
| TMP102AIDRLR | C99269 | 14918 |
| TPD12S521DBTR | C126920 | 627 |
| TPS16630PWPR | C1849461 | 2087 |
| TPS2051BDBVR | C24593 | 30878 |
| TPS2553DBVR | C55266 | 19344 |
| TPS259474LRPWR | C2864845 | 8691 |
| TPS3839L30DBZR | C702205 | 408 |
| TPS54560BDDAR | C1850354 | 20675 |
| TPS56628DDAR | C485522 | 6817 |
| TPS61040QDBVRQ1 | C2653403 | 230 |
| TPS61169DCKR | C71045 | 10238 |
| TS-1187A-B-A-B | C318884 | 393235 |
| TS3DV642A0RUAR | C157482 | 19034 |
| TSOP38238 | C141632 | 70135 |
| TVP5150AM1PBSR | C10013 | 1155 |
| TXS0104EPWR | C44955 | 32670 |
| TYPE-C 16PIN 2MD(073) | C2765186 | 1066783 |
| U.FL-R-SMT-1(80) | C88374 | 365076 |
| UMH3N | C62892 | not recorded |
| USB2514B-AEZC-TR | C16251 | 12232 |
| USB3300-EZK-TR | C108383 | not recorded |
| USBLC6-2SC6-ES | C5180249 | 97917 |
| W25Q128JVSIQ | C97521 | 69118 |
| W5500 | C32843 | 20415 |
| WS2812B-V6 | C52917433 | 91948 |
| X1E0000210129 | C255917 | not recorded |
| X322512MOB4SI | C70565 | 119641 |
| XC6220B331MR | C3040644 | not recorded |
| XC7A100T-2FGG676I | C1521803 | 197 |
| XDCR-2032-603 | C7498148 | 28515 |
| XUTS-2218-0127 | C19193804 | not recorded |
| Y322525MNCCZ | C49207939 | 6664 |
| header 1x3 | C49257 | 364274 |
| header 1x4 | C124378 | 71550 |
| header 2x13 shrouded | C48687629 | 2416 |
| header 2x20 shrouded | C9138 | 20622 |
| pin header 1x40 2.54 | C429959 | not recorded |
| 1.25 A telecom fuse | unconfirmed | hand-fitted: not in JLCPCB's list; a 1.25 A fuse or PTC rated for telephone lines, type not chosen |
| 2199230-3 footprint | unconfirmed | jezebel:M2_B_2199230-3 is still to be drawn; card length (3042 or 3052) and the standoff are layout choices |
| 2309413-1 footprint | unconfirmed | no footprint is drawn for the TE socket; its 9.2 mm height is from the name of Antmicro's symbol; the module standoff height was not found in any source read |
| 39281083 | unconfirmed | the 8-pin 12 V header (Molex Mini-Fit Jr 2x4): a search for 39281083 found nothing; pinout from memory of the EPS12V specification |
| 4.9152 MHz | unconfirmed | not looked up |
| 40-pin panel pinout | unconfirmed | the common 40-pin 0.5 mm RGB panel pinout, from memory; check against the panel bought |
| 680pF Y2 | unconfirmed | not looked up |
| 74HCT08 | unconfirmed | no 74HCT08 found in the search; any SOIC-14 74HCT08 fits |
| 9 V setting | unconfirmed | the TPS54560B parts are the data sheet's 5 V example; at 9 V out the same inductor gives about 2 A of ripple and the compensation was not recalculated |
| AOTA-B201610S3R3-101-T | unconfirmed | Raspberry Pi's required inductor for the RP2350 core regulator is not at JLCPCB; PIM201610-3R3MTS00 is the same value and size but has no polarity mark and is not validated by Raspberry Pi |
| AP62300 at 5 V in | unconfirmed | Table 1's 3.3 V values are for 12 V in; duty cycle at 5 V in is about 68 %, inside the part's range as far as its data sheet states, not bench-checked. C6 220 nF is inside Table 1's range |
| ATX connectors | unconfirmed | the 24-pin and 8-pin pinouts are from memory of the ATX12V and EPS12V specifications, not re-read; 6 A per contact is assumed |
| B0512S-1WR3 | unconfirmed | isolated 5 V to 12 V, 1 W converter: none found in the search (B0512S, B0505S-1W, F0512S); hand-fitted; pin order from memory (1 -Vin, 2 +Vin, 3 -Vout, 4 +Vout) |
| C 10nF (SATA) | unconfirmed | the standard's coupling value (12 nF maximum) from memory; 0402 parts are intended |
| C values | unconfirmed | decoupling counts at the RP2350B, the hub and the transceivers are typical, not counted from reference designs |
| DAC output stage | unconfirmed | the data sheet's figure 62 values could not be read from the PDF text; 4k7/4k7 with 1 nF is an estimate |
| DE-9 plug | unconfirmed | the two rear controller plugs stay single right-angle DE-9 parts side by side: searches for a stacked dual DE-9 found nothing. Two fit the ATX rear window by width (about 31 mm each, from memory) |
| DIN-5 jack 180deg | unconfirmed | searches for DIN 5 and DS-5 found nothing; hand-fitted, part not chosen |
| DIP sockets 16/20/28 | unconfirmed | no supplier number looked up; only the 40-pin socket was searched |
| DIP-16 socket | unconfirmed | not looked up; hand-fitted |
| DIP-24 socket 600mil | unconfirmed | not looked up; hand-fitted |
| DIP-28 socket | unconfirmed | not looked up; hand-fitted machined-pin socket |
| DSI network | unconfirmed | unproven: 330R in each high-speed line and 49R9 in each low-power line, as remembered from FPGA vendor notes; the low-power lines need 1.2 V levels, which no bank of the board FPGA has, so each has a place for a 1k pull-up to +1V2 for open-drain drive |
| ESP32-WROVER-IE pin names | unconfirmed | pin numbers and nets are the FujiNet board's (FN32ROV 1.7.1, WROVER-E); the GPIO names written on the symbol are from memory of the module's pin table |
| Ethernet center taps | unconfirmed | 100 nF from each center tap to ground and nothing else, as Antmicro wires its jack to the module |
| FCPO divider | unconfirmed | 8k2 over 10k from the card supply gives 1.81 V unloaded; the card's own pull-down on this pin (value differs by card) lowers it; calculated, not measured |
| FPGA supply currents | unconfirmed | ASSUMED, not from a data sheet: AMD DS181 could not be fetched and the power estimator was not run (FPGA_EST in the generator: 1.5 A core, 0.25 A auxiliary, 0.1 A a 3.3 V bank, 0.2 A a 2.5 V bank, 0.25 A each transceiver supply, per FPGA) |
| HDMI pull-downs | unconfirmed | 499R from each TMDS line to ground after the 100 nF, switched by a transistor, as Antmicro draws it; Nvidia's values were not read |
| HR911130A pins | unconfirmed | the jack's data sheet could not be fetched: the pin numbers on its symbol are placeholders in a plausible order and MUST be replaced from the data sheet before layout |
| INA3221 address | unconfirmed | 0x43 with A0 tied to SCL: from memory of the data sheet's address table |
| INA3221 alerts | unconfirmed | CRITICAL and PV are open drain with their limits set by firmware; until it sets them the fault line means nothing |
| Jetson pin table | unconfirmed | taken from Antmicro's open baseboard symbol, not from Nvidia's data sheet or design guide (not fetchable without a sign-in) |
| L 100nH | unconfirmed | not looked up; the VHF input filter is calculated, not simulated, and the mixer above 30 MHz is untested |
| L 10uH | unconfirmed | the backlight inductor value is a guess inside the range remembered for the TPS61169; no part chosen |
| L 7.2uH | unconfirmed | searches for 7.2uH and 'SRP1038' found nothing; 6.8 uH parts found are too small (MS1350-6R8M C380073 is 10 A, 333 in stock, a different footprint) |
| LED | unconfirmed | 0603 light, color not chosen (the bench's themes decide), not looked up |
| M.2 key B pin use | unconfirmed | pin numbers are the specification's (through KiCad's symbol); which card pins carry W_DISABLE2# (26), WoWWAN# (23), DPR (25) and audio (20, 22, 24, 28) is from memory of the specification and of Quectel's card manuals, and varies by card |
| M24C02 | unconfirmed | not looked up; the search found no 2 kbit I2C memory under the names tried |
| MODULE_ID pin 217 | unconfirmed | Antmicro pulls it up and reads low as a 5 V-only module; here a low holds the supply at 5 V. Whether Orin modules leave it open and what the RK3588 modules do with it was not read |
| Milk-V module pins | unconfirmed | no pinout was found for the Jupiter NX (K1) or Jupiter2 NX (K3); their makers claim Jetson Nano / Xavier NX and Jetson Orin carrier compatibility. Which pins differ, whether they accept more than 5 V, and what they do with pins 217, 237, 239 and 214 are NOT known. The Jupiter2 NX's stated 35 W is above this socket's 25 W at 5 V |
| Mini-DIN-8 | unconfirmed | none found in the search; hand-fitted. Apple serial pin order from memory |
| Orin NX power | unconfirmed | 25 W (5 V x 5 A) is the Orin NX's maximum in its standard modes, from memory; the higher mode is about 40 W and needs 8 V or more on VDD_IN (Antmicro's board notes). Nvidia's figures were not read |
| PCI Express contact names | unconfirmed | the contact table is from memory of the Card Electromechanical specification, not re-read |
| PCI Express coupling | unconfirmed | 220 nF on the module's transmit pairs as Antmicro fits on the carrier, and 220 nF on the FPGA's transmit pairs as the standard asks of every transmitter; which side Nvidia's guide puts them was not read |
| PCI Express side-band levels | unconfirmed | PERST#, CLKREQ# and WAKE# (pins 181, 180, 179) taken as 3.3 V open-drain with the pull-ups on the module; not read |
| PMOD header | unconfirmed | Digilent 2x6 pin order and the 200 ohm series resistors from memory of the PMOD specification |
| POWER_EN level | unconfirmed | driven to 3.3 V through 1k; the allowed level on pin 237 was not read (Antmicro drives it from a 74LVC1G175 on a standby 3.3 V rail) |
| Pi DSI 22-pin pinout | unconfirmed | from memory |
| R 0R5 | unconfirmed | 0.5 ohm sense resistor in the -12 V line, not looked up |
| R 100R (bus tap) | unconfirmed | series value is our choice, not from a reference design |
| R 100mR (shunt) | unconfirmed | chosen for 50 mV at 0.5 A against the INA3221's 163.8 mV range (from memory of the data sheet) |
| R 10mR (shunt) | unconfirmed | chosen for 25 mV at 2.5 A against the INA3221's 163.8 mV range (range from memory) |
| R 20mR | unconfirmed | shunt value estimated for 1 A ports and for the radios |
| R 20mR (shunt) | unconfirmed | our choice: 26 mV at 1.3 A |
| R 33R (SD series) | unconfirmed | our choice |
| R 37R4 | unconfirmed | two in series make the 75 ohm termination and halve the input for the TVP5150's 0.75 V range (data sheet: an attenuator may be needed) |
| R 47k (SD pull-up) | unconfirmed | inside the SD standard's 10k to 100k as remembered |
| R 49R9 | unconfirmed | DP83640 line network from the data sheet's figure 6-3; the jack's own centre-tap parts were not checked against it |
| R 5R1 | unconfirmed | sets the backlight to 0.204 V / 5.1 = 40 mA; panels differ, change to suit |
| R divider | unconfirmed | every level divider ahead of a converter input is an estimate of the chip's output level, not a measurement |
| RCA jack | unconfirmed | a search for RCA found only resistors; hand-fitted, part not chosen |
| RK3588 module pins | unconfirmed | no pin table for the Turing RK1 or Mixtile Core 3588E was found; which pins differ from Nvidia's is NOT known. Expected from memory only: no CAN, different camera and PCI Express lane counts, HDMI on the DP1 pins, 5 V only on VDD_IN |
| RP2350B pin functions | unconfirmed | SPI0 on GPIO16-19 and UART0 on GPIO0/1 are from the RP2040's function table, from memory; any pin can be reassigned in firmware |
| Raspberry Pi header | unconfirmed | pinout from memory of the published 40-pin header; 1.8k pull-ups on GPIO2 and GPIO3 as a Raspberry Pi has; no pull-ups on the ID pins, which the HAT carries |
| SATA P1-P3 | unconfirmed | left open: 3.3 V is unused by current drives and P3 is the power-disable input on newer ones (from memory) |
| SATA P11 | unconfirmed | device activity, open collector, low when busy; also the staggered spin-up input: from memory |
| SATA pair direction | unconfirmed | host transmit on S2/S3 (A+/A-) and host receive on S6/S5 (B+/B-): from memory of the standard |
| SATA reference clock | unconfirmed | 150 MHz for the 7-series GTP at 1.5, 3 and 6 Gbit/s is from memory of Xilinx's material, not checked |
| SID filter capacitors | unconfirmed | 470 pF (6581) and 22 nF (8580) are the values Commodore's boards used, from memory |
| SIM detect polarity | unconfirmed | SMN-303's switch shorts CD to ground with no card and opens when one is in (its drawing); the line relies on the card's own pull-up and most cards take high as present, but the polarity is a card setting |
| SIM passives | unconfirmed | 22R in series, 33 pF on reset, clock and data, 100 nF on the SIM supply, 15k data pull-up: as remembered from modem makers' reference designs, not read today |
| SMN-303 VPP (C6) | unconfirmed | left unconnected |
| Si2434-D-FT | unconfirmed | hand-fitted: not in JLCPCB's list; any Si2493/57/34/15/04 revision D in TSSOP-24 fits |
| Si3018-F-FS | unconfirmed | hand-fitted: not in JLCPCB's list |
| TPS2553 ILIM | unconfirmed | 20k for 1.2 to 1.375 A as the store sheet read from the data sheet |
| TPS56628 inductors | unconfirmed | SMMS0650-1R5M (1.5 uH) and HMS0603-2R2 (2.2 uH): current ratings from the stock listing (10 A class), data sheets and drawings NOT read; the footprint is a 0630-size stand-in |
| TRST pull-down | unconfirmed | the DP83640 data sheet gives TRST# an internal pull-up; the 2k2 to ground on it is from memory of TI's guidance |
| TY-145P | unconfirmed | hand-fitted: not in JLCPCB's list; Triad Magnetics TY-145P, 600:600 ohm, 1500 V, through hole |
| USB0 VBUS detect | unconfirmed | the recovery port's VBUS is not connected to the module; Nvidia's guide was not read for a required VBUS-detect pin (Antmicro uses pin 87 for a port ID instead) |
| USB2514B pin 28 | unconfirmed | pulled low for NON_REM0 = 0 (all ports removable); how the hub reads the same pin as LOCAL_PWR afterwards in the default configuration is not checked |
| USB2514B unused port | unconfirmed | the root hub's port 4 is disabled by pulling both its lines to 3.3 V (PRT_DIS straps): from memory of the data sheet, not re-read; the hub's supply current is not added to the sheet's +3V3 figure |
| USB3 socket footprint | unconfirmed | HC-USB3.0-L168-WP: no footprint drawn, pin order taken as the standard type-A order of KiCad's USB3_A symbol |
| USB3320 RVBUS | unconfirmed | 1k as table 5-7 gives for an OTG-capable port; the host-only row was not read |
| USB3320C-EZK-TR | unconfirmed | not at JLCPCB (searches for USB3320, USB3320C and six other 1.8 V ULPI transceivers found nothing): bought elsewhere and supplied or hand-fitted |
| VDD_IN range | unconfirmed | 5 V for every module; up to 20 V allowed on Orin modules (Antmicro feeds 9 to 20 V). The 9 V setting here relies on that |
| XT60PW-M | unconfirmed | searches for XT60PW-M, XT60-M, XT60PB-M and 'XT60 male' show only female parts (XT60PW-F C428722, XT60U-F C19191801) |
| box header 2x10 | unconfirmed | 2.54 mm shrouded 2x10 header for the front controller cable: RA-H201TD-1190 C160781 shows 161 in stock, drawing not read |
| box header 2x20 | unconfirmed | 2.54 mm shrouded 2x20 header for the cartridge cable: DS1013-40SSiB1-B-0 C7430317 shows 9 in stock; a stocked part is still to be found. The cable's ground pins are from memory of the ATA pin list |
| bulk capacitance | unconfirmed | 2 x 220 uF plus small ceramics at the socket: modem makers ask for a few hundred uF; the figure for any one card was not read |
| card logic levels | unconfirmed | RESET# and FULL_CARD_POWER_OFF# taken as 1.8 V inputs and W_DISABLE# as 3.3 V tolerant, from memory of the M.2 specification; no card's manual was read |
| crystal 14.31818MHz | unconfirmed | no 14.31818 MHz crystal found in the search; load capacitors are a guess |
| crystal 28.63636MHz | unconfirmed | no 28.63636 MHz crystal found in the search; load capacitors are a guess |
| fan header | unconfirmed | pin order GND, supply, tach, PWM as a 4-pin PC fan; a 5 V fan is assumed (Jetson coolers); Antmicro's board uses a 1.25 mm Molex PicoBlade, this one is 2.54 mm |
| front USB header | unconfirmed | 2x5, pin 9 absent: 1 and 2 +5 V, 3 and 4 D-, 5 and 6 D+, 7 and 8 ground, 10 not connected. From memory of Intel's front panel guide; pin 9 is pulled before fitting |
| front audio header | unconfirmed | 2x5, pin 8 absent, the HD Audio order: 1 microphone left, 2 analog ground, 3 microphone right, 4 presence (low when an HD Audio front panel is plugged in), 5 headphone right, 6 microphone jack sense return, 7 sense send, 9 headphone left, 10 headphone jack sense return. From memory; pin 8 is pulled before fitting |
| front panel header | unconfirmed | 2x5, pin 10 absent: 1 drive light +, 3 drive light -, 5 reset ground, 7 reset, 9 +5 V, 2 power light +, 4 power light -, 6 power switch, 8 power switch ground. From memory of Intel's front panel guide. The stocked header (A2541WV-2x5P) has all ten pins: pin 10 is pulled before fitting |
| generic | unconfirmed | ordinary value, not looked up |
| half watt | unconfirmed | ordinary value at 1/2 W, not looked up |
| header | unconfirmed | pin headers are not looked up |
| high voltage | unconfirmed | ordinary value at 250 V, not looked up |
| lane reference clock | unconfirmed | read: PI6C557-05B and LMK00334 data sheets (pins, select tables, terminations). NOT read: AMD UG482 (the 100 nF coupling at each MGTREFCLK input and whether an HCSL swing suits it are from memory); what the LMK00334 wants on an unused OSCin (left open); the crystal's own data sheet (7V25000025: 18 pF by the stock listing). SATA from a 100 MHz reference is unchecked |
| mini-DIN-4 | unconfirmed | no 4-pin mini-DIN socket found in the search; hand-fitted; pin order from memory (1, 2 grounds, 3 luma, 4 chroma) |
| module 1.8 V logic | unconfirmed | UART, SPI, I2S, fan and GPIO pins taken as 1.8 V (Antmicro shifts UART and fan pins from +1V8); I2C1 and the DP1 DDC pins taken as open-drain, 3.3 V tolerant, as Antmicro wires them |
| negative rail switch | unconfirmed | the AO3400A gate drive (a PNP fed from the enable line) is calculated, not simulated |
| optical receiver PLR135 | unconfirmed | PLR135, DLR1111 not found in stock; hand-fitted. Pin order (1 OUT, 2 GND, 3 VCC) is from memory |
| optical transmitter PLT133 | unconfirmed | PLT133, DLT1111 not found in stock; hand-fitted. Pin order (1 IN, 2 VCC, 3 GND) is from memory |
| oscillator 14.31818MHz | unconfirmed | searches for 14.31818MHz and 14.318 found nothing |
| oscillator 50MHz | unconfirmed | searched again: only 50 MHz crystals and two temperature-compensated parts (8132H-50.000ML33DTL C19674255, 785) came up; no plain 3.3 V oscillator found |
| output capacitors | unconfirmed | 3 x 22 uF 25 V and 220 uF 25 V replace the example's 3 x 47 uF so the rail can sit at 9 V; loop stability not recalculated |
| service addresses | unconfirmed | 0x43 (INA3221) and 0x21 (TCA9535) are already claimed by other sheets; the integrator re-addresses or puts this sheet behind a segment switch |
| shunt 100mR | unconfirmed | not looked up; values are estimates for about 0.5 A full scale |
| shunt values | unconfirmed | chosen for an assumed full load on each feed; none of the loads is measured |
| speaker header | unconfirmed | 1x4: 1 +5 V, 4 speaker (switched to ground), 2 and 3 unused. From memory |
| time base | unconfirmed | on the main board REF10 and SYNC are driven by two CDCLVD1208 fan-outs on the second FPGA's sheet; the sync pulse itself comes from the module |
| transceiver supplies | unconfirmed | +1V0_MGT and +1V2 are switching converters with a bead and capacitors at each FPGA; AMD's ripple limit for MGTAVCC and MGTAVTT (UG482) was not read, and the supply order among core, MGTAVCC and MGTAVTT is as remembered |
| user-bus address | unconfirmed | 0x20 for the working-side TCA9535 assumes nothing else on IO_I2C uses it (the io sheet's map shows it free) |

Two supplier numbers were given for the same part name; the first is the one used:

- SS34: C7420365 is used; the Headers, lights, sensors and receiver sheet named C8678.
