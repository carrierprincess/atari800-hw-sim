# Jezebel

Our 130XE-compatible main board: the five large chips in sockets, the 130XE's own video, keyboard,
controller, SIO, cartridge and ECI circuits, and an FPGA module in place of the RAM, ROM, decoding
and clock parts. This file is written by `tools/make_jezebel.py`; do not edit it by hand.

Stage 3 holds the schematic only (`jezebel.kicad_sch` and one file per sheet). There is no board yet.

**This is the ATX main board** (305 x 244 mm, a PC case and a PC power supply): the Atari core, the board
FPGA, the Zynq module, the service controller, storage, the USB host side with the on-board FujiNet, HDMI
out, the two compute sockets, seven card slots (`SLOTS.md` defines them) and the headers a PC case plugs
into. Sound, serial ports, the instrument network, video in, the radios, the cellular socket and the
prototype area are cards: their sheet modules (audio, cards, cell, comms, io, proto) stay in `tools/jezebel_sheets/` and are not built here.
`python3 tools/make_jezebel.py sch <file> --all` still builds the earlier everything-on-one-board
schematic with its own DC inputs, kept so that nothing is deleted. **This board is a PC motherboard: its
only power input is the PC supply** (the 24-pin connector and the 8-pin 12 V connector).

Sheet modules cut down for the main board (parts left out): store 13, usb 39, video 183. The rules are `MAIN_RULES` in the generator.

## Sheets

| Sheet | File | Parts | Nets |
| --- | --- | --- | --- |
| Atari core | `jezebel-core.kicad_sch` | 325 | 271 |
| Venus module | `jezebel-venus.kicad_sch` | 8 | 42 |
| Bus bridge | `jezebel-bridge.kicad_sch` | 35 | 117 |
| Board FPGA | `jezebel-fpga.kicad_sch` | 102 | 348 |
| Power (PC supply) | `jezebel-power.kicad_sch` | 125 | 70 |
| Service controller | `jezebel-svc.kicad_sch` | 221 | 202 |
| Compute module sockets | `jezebel-compute.kicad_sch` | 246 | 307 |
| Case headers and fans | `jezebel-panel.kicad_sch` | 132 | 102 |
| Card slots | `jezebel-slots.kicad_sch` | 558 | 641 |
| Storage | `jezebel-store.kicad_sch` | 66 | 55 |
| USB and radios | `jezebel-usb.kicad_sch` | 203 | 193 |
| Video in and out | `jezebel-video.kicad_sch` | 21 | 29 |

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
| 15 | +3V3 | 50 | 49 | 1 | bus bridge; then single-ended lines |
| 16 | +2V5 | 50 | 48 | 2 | link to the module; slot links and direct pairs (2.5 V) |
| 34 | +2V5 | 50 | 48 | 2 | slot links and direct pairs (2.5 V) |
| 35 | +2V5 | 50 | 46 | 4 | slot links and direct pairs (2.5 V) |
| all | | 300 | 291 | 9 | |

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
| `+1V0` | 1.0 V | SY8089A1 from +5V | 2 A converter rating | FPGA core and block RAM; AMD's power estimator has not been run, so the load is a guess |
| `+1V8` | 1.8 V | SY8089A1 from +5V, after +1V0 | 2 A rating | FPGA auxiliary and XADC; a guess of under 0.3 A |
| `+3V3` | 3.3 V | SY8089A1 from +5V, after +1V8 | 2 A rating | FPGA banks, flash, oscillators, bus bridge, module bank 34; a guess of under 1 A in this stage |
| `+2V5` | 2.5 V | SY8089A1 from +5V, after +1V8 | 2 A rating | the link banks at both ends; a guess of under 0.2 A |
| `+1V2` | 1.2 V | SY8089A1 from +5V, after +1V8 | 2 A rating | transceiver termination supply; unused in this stage |

Order: 5 V, then +1V0, then +1V8, then +3V3, +2V5 and +1V2 together.

### Where the power sheet's values come from

Data sheets read on 2026-12-11.

| Part | Values | Source |
| --- | --- | --- |
| U75-U79 SY8089A1 | pins 1 EN, 2 GND, 3 LX, 4 IN, 5 FB; 0.6 V reference; RL 100k and RH from the formula; 1.0 uH; 10 uF in; 2 x 22 uF out; 22 pF feed-forward | Silergy AN_SY8089A1 rev 0.0, pin table, selection table, application section |
| U80 TPS3839L30 | 2.63 V falling threshold (2.564 to 2.669 V), 26 mV hysteresis, push-pull output | TI TPS3839 data sheet |
| J50, J53 | the 24-pin and 8-pin pinouts; 6 A a contact | **from memory** of the ATX12V and EPS12V specifications |
| U84 INA226 | A1 and A0 to SCL: address 0x4F | TI INA226 data sheet, table 6-2, as remembered |

**PC supply.** The board's own +3V3 (FPGA banks and logic) is still made here from +5V, after +1V0 and +1V8, so
the FPGA's supply order does not depend on the PC supply's; the PC supply's 3.3 V (`+3V3_PC`) feeds only the slots
and the M.2 sockets. The supply is started by Q50 on PS_ON#, whose gate is pulled up from the standby rail: with no
service controller the board starts when the supply's own switch is on. `HOLD_VIN` high stops the supply;
`HOLD_5V` does nothing on this board. PWR_OK is read on U93 (`VIN_PG`). The case's power switch is an input to the
controller (`BTN_POWER`, U93 P13) and does nothing by itself. Read back: +12 V, +5 V and +3.3 V at the connector
(U81), +1V0, +1V8 and +3V3 (U82), the 8-pin 12 V (U84), -12 V voltage and current (U112 inputs 5 and 6).
**Not read: +2V5 and +1V2 currents.** There is no -5 V: a card that needs it makes it.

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

Second expander U99 (PCA9539, 0x74):

| Pin | Net |
| --- | --- |
| IO0_0 | `SB_SNS_EN`: joins socket current converter (ADS7830, 0x48) on this sheet to the bus |
| IO0_1 | `SB_COMPUTE_EN`: joins the Compute module sockets sheet to the bus |
| IO0_2 | `SB_PANEL_EN`: joins the Case headers and fans sheet to the bus |
| IO0_3 | `SB_SLOTB_EN`: joins slots 6 and 7 on the Card slots sheet to the bus |
| IO0_4 | `SB_SLOTS_EN`: joins the Card slots sheet to the bus |
| IO0_5 | `SB_STORE_EN`: joins the Storage sheet to the bus |
| IO0_6 | `SB_USB_EN`: joins the USB and radios sheet to the bus |
| IO0_7 | `SB_VIDEO_EN`: joins the Video in and out sheet to the bus |
| IO1_0 | `BTN_RECOVERY` |
| IO1_1 | `BTN_RESET` |
| IO1_2 | `SVC_DONE` |
| IO1_3 | `ETH_INTn` |
| IO1_4 | `ETH_RSTn` |
| IO1_5 | `CM_FAULT` |
| IO1_6 | `CM_HDMI_SEL` |

Moved to make room on the RP2040 for the service network select (GPIO16), the unfitted CAN pair (GPIO2, GPIO3),
the light chain (GPIO24) and the beeper (GPIO25):

| Line | Was on | Now on |
| --- | --- | --- |
| console select 0 and 1 | GPIO2, GPIO3 | U93 P16, P17 |
| recovery button | GPIO24 | U99 IO1_0 |
| reset button | GPIO25 | U99 IO1_1 |
| board FPGA DONE (read) | GPIO16 | U99 IO1_2 |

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
| 15 | +3V3 | 50 | 49 | 1 | bus bridge; then single-ended lines |
| 16 | +2V5 | 50 | 48 | 2 | link to the module; slot links and direct pairs (2.5 V) |
| 34 | +2V5 | 50 | 48 | 2 | slot links and direct pairs (2.5 V) |
| 35 | +2V5 | 50 | 46 | 4 | slot links and direct pairs (2.5 V) |
| all | | 300 | 291 | 9 | |

### Board FPGA pins, by sheet

| Sheet | 2.5 V pairs (pins) | 3.3 V pairs (pins) | 3.3 V single | All |
| --- | --- | --- | --- | --- |
| Card slots | 126 | 0 | 9 | 135 |
| Video in and out | 0 | 8 | 4 | 12 |
| USB and radios | 0 | 0 | 18 | 18 |
| Compute module sockets | 0 | 0 | 22 | 22 |
| Storage | 0 | 0 | 17 | 17 |
| all sheets | 126 | 8 | 70 | 204 |

Before these, the bus bridge, configuration, service and module link pins take 87.

### Transceiver lanes

| Quad | Lane | Use |
| --- | --- | --- |
| 213 | 0 | M.2 drive |
| 213 | 1 | SATA |
| 213 | 2 | compute socket 1 |
| 213 | 3 | slot 1 |
| 216 | 0 | compute socket 2 |
| 216 | 1 | slot 2 |
| 216 | 2 | slot 3 |
| 216 | 3 | slot 4 |

Slots 5, 6 and 7 have no lane. Reference clocks: each compute socket's own PCI Express clock goes to input 0 of the
quad its lane is in; input 1 of both quads is free. No reference clock generator is drawn for the drive, SATA or the slots.

### Module pins

| Sheet | Pins given | Of which processor (MIO) |
| --- | --- | --- |
| USB and radios | 12 | 12 |

70 of the module's bank 34 and bank 13 FPGA pins are left free. Bank 13's supply is fixed on the module and is taken
to be 3.3 V (from memory of the maker's manual, not checked).

Not assigned (a 1.8 V request, or one that needs a fixed processor pin not chosen yet): `CARD_M2E_SDIO_CLK`, `CARD_M2E_SDIO_CMD`, `CARD_M2E_SDIO_D0`, `CARD_M2E_SDIO_D1`, `CARD_M2E_SDIO_D2`, `CARD_M2E_SDIO_D3`, `CARD_M2E_SDIO_RSTn`, `CARD_M2E_UART_TXD`, `CARD_M2E_UART_RXD`, `CARD_M2E_UART_RTS`, `CARD_M2E_UART_CTS`, `USB_HOST_RESET_N`.

### Amps asked of each rail

Each sheet's own estimate at the limits it sets, not a measurement, and not the expected load: the slot figures are
all seven slots at their switch limits at once. The first six sheets' own load is not in the sum.

| Rail | Compute module sockets | Case headers and fans | Card slots | Storage | USB and radios | Video in and out | Asked | Rating | From | |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| +12V | 7.40 | 3.20 |  |  |  |  | 10.60 | 12.0 A | two 24-pin contacts at 6 A (assumed); fuse F51 is 15 A | within |
| +12V_SL |  |  | 35.00 |  |  |  | 35.00 | 15.0 A | fuse F54; four 8-pin contacts at 6 A (assumed) | over |
| +5V | 3.10 | 2.30 | 21.00 |  | 3.60 | 0.10 | 30.10 | 15.0 A | fuse F52; five 24-pin contacts | over |
| +3V3_PC |  |  | 24.00 |  |  |  | 24.00 | 15.0 A | fuse F53; four 24-pin contacts | over |
| -12V |  |  | 3.50 |  |  |  | 3.50 | 0.3 A | a PC supply's usual -12 V rating (from memory); fuse F55 is 0.5 A | over |
| +3V3 | 0.10 | 0.25 | 0.10 | 0.45 | 0.40 | 0.05 | 1.35 | 2.0 A | U77 SY8089A1 from +5V | within |
| +1V8 | 0.01 |  |  |  | 0.06 |  | 0.07 | 2.0 A | U76 SY8089A1 | within |
| +2V5 |  |  |  |  |  |  | 0.00 | 2.0 A | U78 SY8089A1 | within |
| +1V2 |  |  |  |  |  |  | 0.00 | 2.0 A | U79 SY8089A1 | within |
| +1V0 |  |  |  |  |  |  | 0.00 | 2.0 A | U75 SY8089A1 | within |
| +3V3_AON | 0.01 | 0.01 | 0.10 | 0.00 | 0.01 | 0.01 | 0.13 | 1.0 A | U97 LMR38010 from the standby 5 V | within |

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

Each sheet's parts are on that sheet's own stretch of the bus, joined by a 74LVC2G66 on the Service controller
sheet when U99 raises its enable. Every enable has 100k to ground. The controller joins one stretch at a time,
so the same address on two stretches never shares a wire.

| Stretch | U99 pin | Switch | Address | Part | Use |
| --- | --- | --- | --- | --- | --- |
| SNS | IO0_0 | U113 | 0x48 | U112 ADS7830 | supply current of the five Atari sockets |
| COMPUTE | IO0_1 | U114 | 0x44, 0x45 | INA226 | compute socket supplies |
| COMPUTE | IO0_1 | U114 | 0x21 | TCA9535 | compute socket control |
| PANEL | IO0_2 | U115 | 0x21 | TCA9535 | fan selector, front audio presence |
| PANEL | IO0_2 | U115 | 0x42, 0x43 | INA3221 | fan and front USB supplies |
| PANEL | IO0_2 | U115 | 0x4C | EMC2101 | behind the fan selector, one position at a time: four fan controllers |
| SLOTB | IO0_3 | U116 | 0x21, 0x22 | TCA9535 | managers of slots 6 and 7 |
| SLOTB | IO0_3 | U116 | 0x42 | INA3221 | behind each slot's monitor switch |
| SLOTB | IO0_3 | U116 | 0x50 | a card's ID chip | behind each slot's ID switch |
| SLOTS | IO0_4 | U117 | 0x21, 0x22, 0x23 | TCA9535 | managers of slots 1, 2 and 3 |
| SLOTS | IO0_4 | U117 | 0x75, 0x76 | PCA9539 | managers of slots 4 and 5 |
| SLOTS | IO0_4 | U117 | 0x77 | PCA9539 | M.2 sockets |
| SLOTS | IO0_4 | U117 | 0x44, 0x45 | INA226 | M.2 supplies |
| SLOTS | IO0_4 | U117 | 0x42 | INA3221 | behind each slot's monitor switch: that slot's +12 V, +5 V and +3.3 V |
| SLOTS | IO0_4 | U117 | 0x50 | a card's ID chip | behind each slot's ID switch, with the card's own parts |
| STORE | IO0_5 | U118 | 0x43 | U9010 INA3221 | card and SATA supplies |
| STORE | IO0_5 | U118 | 0x21 | U9011 TCA9535 | holds, faults, card detect (moved from 0x27, the display's) |
| USB | IO0_6 | U119 | 0x42 | U4050 INA3221 | port supplies |
| USB | IO0_6 | U119 | 0x43 | U4051 INA3221 | port supplies |
| USB | IO0_6 | U119 | 0x21 | U4052 TCA9535 | port control |
| VIDEO | IO0_7 | U120 | 0x42 | INA3221 | video supplies |
| VIDEO | IO0_7 | U120 | 0x21 | TCA9535 | video port control |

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


## Sheet: Case headers and fans

**Front panel header** (2x5, pin 10 absent). The case's power switch goes to the service controller (`BTN_POWER`, an input of U93); the supply starts by itself when no controller holds it off, so a board with blank firmware still powers up. The reset switch is in parallel with SW93. The power light is fed from +5V; the drive light from the storage sheet's activity line.
**Speaker header** (1x4). The service controller's beeper line switches pin 4 to ground through a 2N7002; pin 1 is +5V through 33 ohm.
**Front USB.** Two 2x5 headers (pin 9 absent), four ports, behind a second USB2514B on the first hub's port 4 (the USB sheet's fourth type-A socket is not fitted on the main board). Each port has its own AP2171 switch and USBLC6; each header's 5 V has a 20 milliohm shunt read by an INA3221.
**Front audio** (2x5, pin 8 absent, HD Audio order). Headphone left and right and microphone left and right are wired to analog pairs AN2 and AN3 of all seven slots, for the sound card. **Nothing drives or reads them on the main board today**, and the sense lines (`AUD_FP_SENSE1`, `AUD_FP_SENSE2`, `AUD_FP_SENSE_SEND`) go nowhere yet. The presence line is read by this sheet's expander.
**Fans.** Four 4-pin headers on +12V (CPU fan with a 1.1 A fuse, three case fans with 0.5 A), each with its own EMC2101, shunt and resettable fuse; the io sheet's circuit. The 5 V two-pin fan is not carried over.
**USB 3 front header: not drawn.** The compute sockets each bring out one USB 3 port to their own type-A socket; a 19-pin front header would need a switch or a USB 3 hub, and no stocked 19-pin header was found.
**Every pinout here is from memory**, not from the Intel guide or the fan specification; see the unconfirmed list.

## Sheet: Card slots

**Card slots.** Seven upright 164-contact card-edge slots of one type, defined in `SLOTS.md` beside this file. Each slot has its own manager (a 16-bit port expander), a presence line that every enable is ANDed with, switches with limits on +12 V (5 A), +5 V and +3.3 V (3 A each), a 20 milliohm shunt and an INA3221 on each, a switched and fused -12 V, the card's ID chip on its own switched piece of the service bus, a reset line and a light. Everything is off until the service controller turns it on.
**Service bus.** Two stretches. SLOTS: managers at 0x21, 0x22, 0x23 (slots 1 to 3, TCA9535), 0x75, 0x76 (slots 4 and 5, PCA9539), the M.2 expander at 0x77 and the M.2 monitors (INA226) at 0x44 and 0x45. SLOTB: managers at 0x21 and 0x22 (slots 6 and 7). Each slot's INA3221 answers at 0x42 behind that slot's monitor switch, and each card's own bus sits behind that slot's ID switch; the firmware closes one such switch at a time.
**Board FPGA.** Per slot: four LVDS pairs (the packet link), five direct pairs and the interrupt, 19 pins; slots 1 to 4 also have one transceiver lane. Reset comes from the slot manager, not the FPGA.
**M.2.** The key M drive socket (one transceiver lane) and the key E radio socket, as drawn before, now fed from the PC supply's 3.3 V. The key E socket's USB pair and the drive's reference clock are still not joined to anything.
**Not drawn or not checked.** No reference clock generator or fan-out, no 10 MHz reference, no sync pulse driver: each slot's REFCLK, REF10 and SYNC pairs are labels. No card JTAG. The neighbour pairs and the bused spare lines are plain traces. Analog pairs AN0 and AN1 are plain bused traces with no protection. -12 V current is not read per slot. The connector's drawing is not read. The 665 ohm and 1k1 limit resistors are scaled from two table rows, not read from the table.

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

Board FPGA: 17 ordinary pins at 3.3 V (8 per card, 1 for the light) and one transceiver lane (4 pins) with its reference clock. Module: none. Service bus addresses: 0x43 (INA3221) and 0x21 (TCA9535, A0 high), on this sheet's own switched stretch of the service bus.

Open: both socket drawings unread (contact order from the standards); the SATA socket is a vertical part; footprints `jezebel:SATA_22P_XUTS-2218-0127` to be drawn (`jezebel:microSD_TF-01A` is shared with the recovery socket, which uses a different TF-01A listing); shunt, series and pull-up values are our choices; no eMMC and no CompactFlash here (CompactFlash is a port plug in the specification).

## Sheet: USB and radios

## USB and radios (`tools/jezebel_sheets/usb.py`)

| Block | Parts | Reaches |
| --- | --- | --- |
| USB host | U4001 USB3320C transceiver, U4002 USB2514B hub, four type-A ports J4001 to J4004, each with its own AP2171 power switch (1 A), 150 uF and a USBLC6 | the module's processor (USB0, MIO28 to MIO39) |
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

## Open points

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
| 3113-113T | C404104 | 584 |
| 321050RG0ABK00A04 | C601962 | 239 |
| 39281243 | C114088 | 1265 |
| 470531000 | C240840 | 43660 |
| 74HC4052PW,118 | C5646 | 7777 |
| 74HC595PW | C52140499 | not recorded |
| 74LVC2G66DP,125 | C282354 | 7885 |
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
| BH1750FVI-TR | C78960 | 0 |
| BLM18PG121SN1D | C14709 | 1314760 |
| BMP581 | C5362283 | 0 |
| BWSMA-KE-Z001 | C496549 | 133323 |
| C 22uF 25V 1210 | C2918511 | 119933 |
| CD4050BDR | C352821 | 4203 |
| CD4051BM96 | C21379 | 98622 |
| CD74HC4051M96 | C132065 | 0 |
| CDCLVC1104PWR | C485518 | 14548 |
| CP 220uF 25V | C2918361 | 608362 |
| CP2102N-A02-GQFN24R | C969151 | not recorded |
| CYH125-33UH | C2879698 | 6617 |
| DE-9 male | C75750 | 0 |
| DIP-40 socket | C2874018 | not recorded |
| DMG2302UK-7-ES | C5224188 | not recorded |
| DMP2035U-7 | C110499 | not recorded |
| DP83640TVVX/NOPB | C544437 | 2970 |
| DS3231MZ | C107410 | 17339 |
| EMC2101-R-ACZL-TR | C626968 | 455 |
| ESP32-C6-WROOM-1-N4 | C6034714 | not recorded |
| ESP32-WROVER-IE-N16R8 | C701352 | not recorded |
| FHW0603UCR39JST | C295702 | 2757 |
| FJ3261AH | C10694 | 1484 |
| FPC-05FB-40PH20 | C2856837 | 89442 |
| FXL0630-3R3-M | C167219 | 79006 |
| G6K-2F-Y-TR DC5 | C47190 | 70107 |
| H11L1M | C16587 | not recorded |
| HC-USB3.0-L168-WP | C7501850 | 19296 |
| HDMI 19PIN 043 | C2858275 | 68032 |
| HLM337IMP/NOPB | C22449577 | 152 |
| HR911105A | C12074 | 114001 |
| HR911130A | C54408 | 26064 |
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
| LMR38010SDDAR | C5219310 | 8522 |
| LQG15HS47NJ02D | C97998 | 35814 |
| LSM6DS3TR-C | C967633 | 20650 |
| MAX3243IDBR | C2652867 | 408 |
| MB85RC64TAPNF-G-BDERE1 | C189804 | 14663 |
| MC34063ACD-TR | C7304 | 15748 |
| MCP4725A0T-E/CH | C144198 | 23906 |
| ME6211C33M5G-N | C82942 | 156505 |
| MF-MSMF050-2 | C17313 | 94144 |
| MLT-8530 | C94599 | 79392 |
| MMBT3904 | C7420353 | 6889880 |
| MMBT3906 | C7420354 | 449317 |
| MMBT5551 | C7420357 | 7002377 |
| MMBTA56LT1G | C85394 | 115499 |
| MMC5603NJ | C404328 | 12541 |
| MST22D18G2 125 | C2906280 | not recorded |
| NCP15XH103F03RC | C77131 | 0 |
| NE5532DR | C7426 | not recorded |
| NE555DR | C7593 | 174420 |
| OPA1678IDR | C192421 | 4787 |
| PAM8302AASCR | C113367 | not recorded |
| PC817C | C3025164 | 1187915 |
| PCA9517ADP | C80799 | 0 |
| PCA9539PW | C129516 | 24731 |
| PCA9685PW,118 | C2678753 | 662 |
| PCM1808PWR | C55513 | 41988 |
| PCM3168APAPR | C529289 | not recorded |
| PESD15VS2UT | C3011176 | 4800 |
| PESD5V0S1BBN | C314264 | 371176 |
| PIM201610-3R3MTS00 | C5137211 | not recorded |
| PJ-002BH | C22359705 | 651 |
| PJ-320A-4P DIP | C18185602 | not recorded |
| R 2mR | C2994640 | 161886 |
| R 5mR 2512 | C2903482 | 137466 |
| RClamp0524P.TCT-MS | C3008054 | 89201 |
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
| SMN-303 | C266888 | 72033 |
| SN65HVD230DR | C12084 | 0 |
| SN74AHCT1G125DBVR | C7484 | 21616 |
| SN74AHCT245PWR | C10910 | 3879 |
| SN74CBT3245CPWR | C2871035 | not recorded |
| SN74CBTLV3253PWR | C105246 | 2149 |
| SN74HCU04APWR | C2873199 | not recorded |
| SN74LS07DR | C371970 | not recorded |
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
| TM1650-SOP16-TA1809D | C52200315 | 52553 |
| TMP102AIDRLR | C99269 | 14918 |
| TPD12S521DBTR | C126920 | 627 |
| TPS16630PWPR | C1849461 | 2087 |
| TPS2051BDBVR | C24593 | 30878 |
| TPS2553DBVR | C55266 | 19344 |
| TPS259474LRPWR | C2864845 | 8691 |
| TPS3839L30DBZR | C702205 | 408 |
| TPS54560BDDAR | C1850354 | 20675 |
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
| 2309413-1 footprint | unconfirmed | no footprint is drawn for the TE socket; its 9.2 mm height is from the name of Antmicro's symbol; the module standoff height was not found in any source read |
| 39281083 | unconfirmed | the 8-pin 12 V header (Molex Mini-Fit Jr 2x4): a search for 39281083 found nothing; pinout from memory of the EPS12V specification |
| 40-pin panel pinout | unconfirmed | the common 40-pin 0.5 mm RGB panel pinout, from memory; check against the panel bought |
| 74HCT08 | unconfirmed | no 74HCT08 found in the search; any SOIC-14 74HCT08 fits |
| 9 V setting | unconfirmed | the TPS54560B parts are the data sheet's 5 V example; at 9 V out the same inductor gives about 2 A of ripple and the compensation was not recalculated |
| AOTA-B201610S3R3-101-T | unconfirmed | Raspberry Pi's required inductor for the RP2350 core regulator is not at JLCPCB; PIM201610-3R3MTS00 is the same value and size but has no polarity mark and is not validated by Raspberry Pi |
| ATX connectors | unconfirmed | the 24-pin and 8-pin pinouts are from memory of the ATX12V and EPS12V specifications, not re-read; 6 A per contact is assumed |
| C 10nF (SATA) | unconfirmed | the standard's coupling value (12 nF maximum) from memory; 0402 parts are intended |
| C values | unconfirmed | decoupling counts at the RP2350B, the hub and the transceivers are typical, not counted from reference designs |
| DE-9 plug | unconfirmed | the two rear controller plugs stay single right-angle DE-9 parts side by side: searches for a stacked dual DE-9 found nothing. Two fit the ATX rear window by width (about 31 mm each, from memory) |
| DSI network | unconfirmed | unproven: 330R in each high-speed line and 49R9 in each low-power line, as remembered from FPGA vendor notes; the low-power lines need 1.2 V levels, which no bank of the board FPGA has, so each has a place for a 1k pull-up to +1V2 for open-drain drive |
| ESP32-WROVER-IE pin names | unconfirmed | pin numbers and nets are the FujiNet board's (FN32ROV 1.7.1, WROVER-E); the GPIO names written on the symbol are from memory of the module's pin table |
| Ethernet center taps | unconfirmed | 100 nF from each center tap to ground and nothing else, as Antmicro wires its jack to the module |
| HDMI pull-downs | unconfirmed | 499R from each TMDS line to ground after the 100 nF, switched by a transistor, as Antmicro draws it; Nvidia's values were not read |
| HR911130A pins | unconfirmed | the jack's data sheet could not be fetched: the pin numbers on its symbol are placeholders in a plausible order and MUST be replaced from the data sheet before layout |
| Jetson pin table | unconfirmed | taken from Antmicro's open baseboard symbol, not from Nvidia's data sheet or design guide (not fetchable without a sign-in) |
| L 10uH | unconfirmed | the backlight inductor value is a guess inside the range remembered for the TPS61169; no part chosen |
| L 7.2uH | unconfirmed | searches for 7.2uH and 'SRP1038' found nothing; 6.8 uH parts found are too small (MS1350-6R8M C380073 is 10 A, 333 in stock, a different footprint) |
| MODULE_ID pin 217 | unconfirmed | Antmicro pulls it up and reads low as a 5 V-only module; here a low holds the supply at 5 V. Whether Orin modules leave it open and what the RK3588 modules do with it was not read |
| Milk-V module pins | unconfirmed | no pinout was found for the Jupiter NX (K1) or Jupiter2 NX (K3); their makers claim Jetson Nano / Xavier NX and Jetson Orin carrier compatibility. Which pins differ, whether they accept more than 5 V, and what they do with pins 217, 237, 239 and 214 are NOT known. The Jupiter2 NX's stated 35 W is above this socket's 25 W at 5 V |
| Orin NX power | unconfirmed | 25 W (5 V x 5 A) is the Orin NX's maximum in its standard modes, from memory; the higher mode is about 40 W and needs 8 V or more on VDD_IN (Antmicro's board notes). Nvidia's figures were not read |
| PCI Express contact names | unconfirmed | the contact table is from memory of the Card Electromechanical specification, not re-read |
| PCI Express coupling | unconfirmed | 220 nF on the module's transmit pairs as Antmicro fits on the carrier, and 220 nF on the FPGA's transmit pairs as the standard asks of every transmitter; which side Nvidia's guide puts them was not read |
| PCI Express side-band levels | unconfirmed | PERST#, CLKREQ# and WAKE# (pins 181, 180, 179) taken as 3.3 V open-drain with the pull-ups on the module; not read |
| POWER_EN level | unconfirmed | driven to 3.3 V through 1k; the allowed level on pin 237 was not read (Antmicro drives it from a 74LVC1G175 on a standby 3.3 V rail) |
| Pi DSI 22-pin pinout | unconfirmed | from memory |
| R 0R5 | unconfirmed | 0.5 ohm sense resistor in the -12 V line, not looked up |
| R 100mR (shunt) | unconfirmed | our choice: 20 mV at 0.2 A against the INA3221's 163.8 mV range |
| R 20mR | unconfirmed | shunt value estimated for 1 A ports and for the radios |
| R 20mR (shunt) | unconfirmed | our choice: 26 mV at 1.3 A |
| R 33R (SD series) | unconfirmed | our choice |
| R 37R4 | unconfirmed | two in series make the 75 ohm termination and halve the input for the TVP5150's 0.75 V range (data sheet: an attenuator may be needed) |
| R 47k (SD pull-up) | unconfirmed | inside the SD standard's 10k to 100k as remembered |
| R 5R1 | unconfirmed | sets the backlight to 0.204 V / 5.1 = 40 mA; panels differ, change to suit |
| RK3588 module pins | unconfirmed | no pin table for the Turing RK1 or Mixtile Core 3588E was found; which pins differ from Nvidia's is NOT known. Expected from memory only: no CAN, different camera and PCI Express lane counts, HDMI on the DP1 pins, 5 V only on VDD_IN |
| RP2350B pin functions | unconfirmed | SPI0 on GPIO16-19 and UART0 on GPIO0/1 are from the RP2040's function table, from memory; any pin can be reassigned in firmware |
| SATA P1-P3 | unconfirmed | left open: 3.3 V is unused by current drives and P3 is the power-disable input on newer ones (from memory) |
| SATA P11 | unconfirmed | device activity, open collector, low when busy; also the staggered spin-up input: from memory |
| SATA pair direction | unconfirmed | host transmit on S2/S3 (A+/A-) and host receive on S6/S5 (B+/B-): from memory of the standard |
| SATA reference clock | unconfirmed | 150 MHz for the 7-series GTP at 1.5, 3 and 6 Gbit/s is from memory of Xilinx's material, not checked |
| TPS2553 ILIM | unconfirmed | 20k for 1.2 to 1.375 A as the store sheet read from the data sheet |
| USB0 VBUS detect | unconfirmed | the recovery port's VBUS is not connected to the module; Nvidia's guide was not read for a required VBUS-detect pin (Antmicro uses pin 87 for a port ID instead) |
| USB2514B pin 28 | unconfirmed | pulled low for NON_REM0 = 0 (all ports removable); how the hub reads the same pin as LOCAL_PWR afterwards in the default configuration is not checked |
| USB3 socket footprint | unconfirmed | HC-USB3.0-L168-WP: no footprint drawn, pin order taken as the standard type-A order of KiCad's USB3_A symbol |
| USB3320 RVBUS | unconfirmed | 1k as table 5-7 gives for an OTG-capable port; the host-only row was not read |
| USB3320C-EZK-TR | unconfirmed | not at JLCPCB (searches for USB3320, USB3320C and six other 1.8 V ULPI transceivers found nothing): bought elsewhere and supplied or hand-fitted |
| VDD_IN range | unconfirmed | 5 V for every module; up to 20 V allowed on Orin modules (Antmicro feeds 9 to 20 V). The 9 V setting here relies on that |
| XT60PW-M | unconfirmed | searches for XT60PW-M, XT60-M, XT60PB-M and 'XT60 male' show only female parts (XT60PW-F C428722, XT60U-F C19191801) |
| box header 2x10 | unconfirmed | 2.54 mm shrouded 2x10 header for the front controller cable: RA-H201TD-1190 C160781 shows 161 in stock, drawing not read |
| box header 2x20 | unconfirmed | 2.54 mm shrouded 2x20 header for the cartridge cable: DS1013-40SSiB1-B-0 C7430317 shows 9 in stock; a stocked part is still to be found. The cable's ground pins are from memory of the ATA pin list |
| crystal 14.31818MHz | unconfirmed | no 14.31818 MHz crystal found in the search; load capacitors are a guess |
| crystal 28.63636MHz | unconfirmed | no 28.63636 MHz crystal found in the search; load capacitors are a guess |
| fan header | unconfirmed | pin order GND, supply, tach, PWM as a 4-pin PC fan; a 5 V fan is assumed (Jetson coolers); Antmicro's board uses a 1.25 mm Molex PicoBlade, this one is 2.54 mm |
| front USB header | unconfirmed | 2x5, pin 9 absent: 1 and 2 +5 V, 3 and 4 D-, 5 and 6 D+, 7 and 8 ground, 10 not connected. From memory of Intel's front panel guide; pin 9 is pulled before fitting |
| front audio header | unconfirmed | 2x5, pin 8 absent, the HD Audio order: 1 microphone left, 2 analog ground, 3 microphone right, 4 presence (low when an HD Audio front panel is plugged in), 5 headphone right, 6 microphone jack sense return, 7 sense send, 9 headphone left, 10 headphone jack sense return. From memory; pin 8 is pulled before fitting |
| front panel header | unconfirmed | 2x5, pin 10 absent: 1 drive light +, 3 drive light -, 5 reset ground, 7 reset, 9 +5 V, 2 power light +, 4 power light -, 6 power switch, 8 power switch ground. From memory of Intel's front panel guide. The stocked header (A2541WV-2x5P) has all ten pins: pin 10 is pulled before fitting |
| header | unconfirmed | plain pin headers, not looked up |
| mini-DIN-4 | unconfirmed | no 4-pin mini-DIN socket found in the search; hand-fitted; pin order from memory (1, 2 grounds, 3 luma, 4 chroma) |
| module 1.8 V logic | unconfirmed | UART, SPI, I2S, fan and GPIO pins taken as 1.8 V (Antmicro shifts UART and fan pins from +1V8); I2C1 and the DP1 DDC pins taken as open-drain, 3.3 V tolerant, as Antmicro wires them |
| negative rail switch | unconfirmed | the AO3400A gate drive (a PNP fed from the enable line) is calculated, not simulated |
| oscillator 14.31818MHz | unconfirmed | searches for 14.31818MHz and 14.318 found nothing |
| oscillator 50MHz | unconfirmed | searched again: only 50 MHz crystals and two temperature-compensated parts (8132H-50.000ML33DTL C19674255, 785) came up; no plain 3.3 V oscillator found |
| output capacitors | unconfirmed | 3 x 22 uF 25 V and 220 uF 25 V replace the example's 3 x 47 uF so the rail can sit at 9 V; loop stability not recalculated |
| slot reference clock | unconfirmed | no clock generator or fan-out is drawn: each slot's REFCLK pair and the M.2 drive's are labels only |
| speaker header | unconfirmed | 1x4: 1 +5 V, 4 speaker (switched to ground), 2 and 3 unused. From memory |
| time base | unconfirmed | no 10 MHz reference oscillator, fan-out or sync driver is drawn: each slot's REF10 and SYNC pairs are labels only |

Two supplier numbers were given for the same part name; the first is the one used:

- SS34: C7420365 is used; the Headers, lights, sensors and receiver sheet named C8678.
