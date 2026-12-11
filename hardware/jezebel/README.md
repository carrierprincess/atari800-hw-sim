# Jezebel

Our 130XE-compatible main board: the five large chips in sockets, the 130XE's own video, keyboard,
controller, SIO, cartridge and ECI circuits, and an FPGA module in place of the RAM, ROM, decoding
and clock parts. This file is written by `tools/make_jezebel.py`; do not edit it by hand.

Stage 3 holds the schematic only (`jezebel.kicad_sch` and one file per sheet). There is no board yet.

## Sheets

| Sheet | File | Parts | Nets |
| --- | --- | --- | --- |
| Atari core | `jezebel-core.kicad_sch` | 286 | 242 |
| Venus module | `jezebel-venus.kicad_sch` | 8 | 30 |
| Bus bridge | `jezebel-bridge.kicad_sch` | 35 | 117 |
| Board FPGA | `jezebel-fpga.kicad_sch` | 102 | 108 |
| Power | `jezebel-power.kicad_sch` | 132 | 76 |
| Service controller | `jezebel-svc.kicad_sch` | 139 | 141 |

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
| 13 | +3V3 | 50 | 20 | 30 | bus bridge overflow, service controller (console, heartbeats); the rest free |
| 14 | +3V3 | 50 | 7 | 43 | configuration flash, 50 MHz clock; the rest free |
| 15 | +3V3 | 50 | 44 | 6 | bus bridge |
| 16 | +2V5 | 50 | 16 | 34 | link to the module (LVDS_25); the rest free |
| 34 | +3V3 | 50 | 0 | 50 | free |
| 35 | +3V3 | 50 | 0 | 50 | free |
| all | | 300 | 87 | 213 | |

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
| `VIN` | 6.4 to 27 V | XT60 or the barrel jack (one input), or USB-C (15 V requested), through an ideal diode each, then the fuse | 4.5 A limit (R(ILIM) 4.02k, data sheet table) | limit from the data sheet; the load is not added up |
| `+5V` | 5.0 V | TPS54560, the data sheet's 5 V 5 A example at 400 kHz | 5 A converter rating | values from the data sheet example; load is a guess: the five NMOS chips about 0.6 A, the module up to 1.5 A (its maker's figure for another module), the low rails about 1.5 A |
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
| U70 HUSB238A | 11k on SNK_VSET = 15 V; 21k on SNK_ISET = 3 A; ADDR open = resistor mode; 900k (910k fitted) from DEBUG_N and EN_HVDCP to ground; 1 uF at VDD | Hynetek HUSB238A data sheet rev 1.2, pin table, tables 8 and 9 |
| U71, U72 LM74700-Q1 | 100 nF charge pump capacitor from VCAP to ANODE; ANODE 65 V and CATHODE to ANODE 75 V absolute | TI LM74700-Q1 data sheet, table 6.1 |
| Q50, Q51 AON7264E | 60 V, 9.5 mR at 10 V gate, gate +-20 V; DFN 3x3 pins: source 1-3, gate 4, drain 5-8 and the pad | Alpha and Omega AON7264E data sheet |
| U81 INA3221 | inputs 26 V absolute, so it no longer measures VIN; an unused channel has IN- tied to a used rail and IN+ open | TI INA3221 data sheet, table 6.1 and section 7.3.2.3 |
| U73 TPS16630 (HTSSOP-20) | pins: IN 1-3, P_IN 6, UVLO 7, OVP 8, GND 9, dVdT 10, ILIM 11, MODE 12, SHDN 13, IMON 14, FLT 15, PGOOD 16, OUT 18-20; 4.5 to 60 V, 67 V absolute; UVLO and OVP switch at 1.20 V rising (1.176 to 1.224 V), 1.122 V falling: on at 6.36 V, off above 27.1 V (26.5 V at the low end of the threshold), back on under 25.3 V; I(OL) = 18 / R(ILIM) in kilohms: 4.02k = 4.5 A; t(dVdT) = 20.8e3 x VIN x C: 82 nF = 0.59 V/ms; MODE open = latch off, reset by UVLO; PGOOD open drain, 60 V; IMON 27.9 uA/A | TI TPS1663 data sheet SLVSET9G: pin table 5-1, tables 6.1, 6.3 and 6.5, equations 2 and 6, table 8-1, section 8.3.8 |
| U74 TPS54560B | every value around it | TI TPS54560B data sheet, the 5 V 5 A 400 kHz example (read for stage 2) |
| U75-U79 SY8089A1 | pins 1 EN, 2 GND, 3 LX, 4 IN, 5 FB; 0.6 V reference; RL 100k and RH from the formula; 1.0 uH; 10 uF in; 2 x 22 uF out; 22 pF feed-forward | Silergy AN_SY8089A1 rev 0.0, pin table, selection table, application section |
| U80 TPS3839L30 | 2.63 V falling threshold (2.564 to 2.669 V), 26 mV hysteresis, push-pull output | TI TPS3839 data sheet |
| D51 SMBJ28A, D52 SMBJ20A | 28 V and 20 V stand-off; 45.4 V and 32.4 V clamp at full pulse current | the JLCPCB stock listing, not a data sheet |

**Input range.** 6.4 to 27 V: on above 6.36 V, off above 27.1 V (26.5 V at the low end of the fuse's
threshold), back on under 25.3 V. A full six-cell pack (25.2 V) runs, which meets the specification's 26 V.
The fuse (TPS16630), the ideal diodes and their FETs and the 5 V converter are 60 V parts or better, above the
battery surge diode's 45.4 V clamp, and so is the always-on converter (LMR38010, 80 V).

**Inputs.** J50 (XT60) and J52 (a 5.5 mm barrel jack with a 2.5 mm pin, center positive, PJ-002BH) are in
parallel on `VBAT`, behind one ideal diode, surge diode and fuse; they are not isolated from each other, so a
pack and a brick must not be plugged in together. The reference supply is a 24 V 5 A brick (Mean Well
GST120A24-P1M, 2.5 mm plug). The jack is rated 24 V and 5 A, so inputs above 24 V belong on the XT60.

**Input current.** The INA3221's inputs are rated 26 V, under this input's range, so the input shunt is gone
(a 0 ohm link is in its place) and U81's first channel is unused. The fuse's IMON pin puts 0.558 V per amp on
`VIN_IMON` (27.9 uA per amp into 20k; 2.5 V at the 4.5 A limit), read by the service controller's GPIO28.
It reads nothing while the fuse is off.

**USB-C.** The board asks a USB-C PD source for 15 V at 3 A. On a source that offers 5 V only, the fuse's
6.36 V turn-on threshold is never reached: the board does not start, and nothing works around that.

Still estimated on this sheet: every load current; the 20 mR and 10 mR shunt values; the 50 V rating written on the input capacitors (chosen for 27 V working, not taken from a part); the two-transistor
sequencer's resistor values; the decoupling counts at the FPGA.

## Protection on the outside connectors

D920 and up: one half of a PESD15VS2UT (C3011176; two diodes to ground, 15 V stand-off, 100 nA leakage at
15 V and 85 pF by the stock listing) on each of these 25 pins:

- J5: pins 1 (`J5_1`), 2 (`J5_2`), 3 (`J5_3`), 4 (`J5_4`), 5 (`J5_5`), 6 (`J5_6`), 9 (`J5_9`)
- J6: pins 1 (`J6_1`), 2 (`J6_2`), 3 (`J6_3`), 4 (`J6_4`), 5 (`J6_5`), 6 (`J6_6`), 9 (`J6_9`)
- J1: pins 1 (`C301_2`), 2 (`C302_2`), 3 (`C303_2`), 5 (`C304_2`), 7 (`COMMAND`), 8 (`MOTOR_CONTROL`), 9 (`PROCEED`), 13 (`INTERRUPT`)
- J2: pins 1 (`LUMA`), 4 (`COMPOSITE`), 5 (`CHROMA`)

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
| GPIO2 | `SVC_SEL0` | console select |
| GPIO3 | `SVC_SEL1` | console select |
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
| GPIO16 | `SVC_DONE` | board FPGA DONE (read) |
| GPIO17 | `SVC_POR` | high pulls the module's PS_POR_B low |
| GPIO18 | `SD_SCK` | recovery card clock |
| GPIO19 | `SD_MOSI` | recovery card data out |
| GPIO20 | `SD_MISO` | recovery card data in |
| GPIO21 | `SD_CS` | recovery card select |
| GPIO22 | `SVC_HB_R` | heartbeat to the board FPGA |
| GPIO23 | `A7_HB_R` | heartbeat from the board FPGA |
| GPIO24 | `BTN_RECOVERY` | recovery button |
| GPIO25 | `BTN_RESET` | reset button |
| GPIO26 | `SENSE_1V2` | +1V2 level (converter input 0) |
| GPIO27 | `SVC_XINT` | port expander interrupt |
| GPIO28 | `VIN_IMON` | input current from the fuse, 0.558 V per amp (converter input 2) |
| GPIO29 | `SENSE_VIN` | input voltage ahead of the fuse, 1/11 (converter input 3) |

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
| P13 | `USBC_FAULT` |
| P14 | `ZQ_DONE` |
| P15 | `SVC_ALIVE` |
| P16 | free |
| P17 | free |

Service bus (I2C, 3.3 V, always on):

| Address | Part | Use |
| --- | --- | --- |
| 0x20 | U93 TCA9535 | holds, power-good lines, card detect |
| 0x24-0x27, 0x34-0x37 | U96 TM1650 | start-up code display |
| 0x40 | U81 INA3221 | VIN, +5V, +3V3 |
| 0x41 | U82 INA3221 | +1V0, +1V8, +2V5 |
| 0x50 | U94 MB85RC64TA | event log, 64 kbit FRAM |
| 0x68 | U95 DS3231M | clock, coin cell |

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

## Open points

- PIA register selects: settled. The netlist's A0 on pin 35 (RS1) and A1 on pin 36 (RS0) is right. The 6520 puts the two data registers at RS1 = 0 and 1 with RS0 = 0, and Atari's map has PORTA at $D300, PORTB at $D301 and the control registers at $D302 and $D303 (Altirra Hardware Reference Manual; src/chips/pia6520.h and .c agree).
- GTIA luminance pins: the generator and the netlist have L0 on pin 31 and L1-L3 on pins 22-24. The bench's own table (IC_GTIA in src/blocks/atari800/atari800.c) names pins 22, 23, 24, 31 LUM0-LUM3. No data sheet is on disk to settle which numbering is Atari's.
- USB-C: when the source has no offer at or under 15 V with 3 A, the HUSB238A either tries the next lower voltage or asks for 5 V at once, by a factory option (RDO_VOLTAGE_SELECT) the data sheet does not state for the BB001 order code. A 9 V or 12 V result runs the board with less power in hand; a 5 V result leaves it off.
- The controller-alive light is now on the port expander (P15), so it needs the service bus working as well as the controller; its pin went to the input-current reading. The 100 nF on `VIN_IMON` and the 20k are chosen, not from a data sheet example; the fuse's IMON pin is rated 4 V.
- The barrel jack's terminal numbers (1 center, 2 sleeve, 3 switched contact) are read off the data sheet's small schematic and should be checked against the part; its footprint is still to be drawn. A 2.1 mm plug in the 2.5 mm jack makes loose contact.
- The always-on converter's inductor (22 uH, SWPA5040S220MT, 1.5 A) is rated under the LMR38010's 1.6 A typical switch limit; the controller's load is far below 1 A, but the load is not added up.
- Surge diode figures (28 V stand-off, 45.4 V clamp; 20 V, 32.4 V) are from the stock listing, not a data sheet.
- A source between 5 V and 6.4 V, a 5 V USB source included, still does not start the board.
- The USB-C receptacle's supplier number is a generic 16-pin part (C2765186); the footprint named is still the HRO TYPE-C-31-M-12's and has to be matched to the part bought.
- Not found in JLCPCB's list: a male XT60, the two oscillators, a 7.2 uH 5 V inductor of the example's size.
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
- Footprints named `jezebel:...` (keyboard, SIO, monitor, cartridge, ECI, module connectors, XT60, barrel jack) are still to be drawn.
- Decoupling capacitors of the 130XE are all kept except the sixteen at the RAMs; they have not been matched to the remaining chips one by one.

## Supplier numbers

From a search of JLCPCB's parts list on 2026-12-11.

| Part | LCSC | Stock that day |
| --- | --- | --- |
| 1N4148WS | C2128 | 4910075 |
| 2N7002 | C8545 | 5125658 |
| 74HC4052PW,118 | C5646 | 7777 |
| AON7264E | C431191 | 19051 |
| AXK6A2337YG | C2843222 | 3298 |
| B560C-13-F | C85100 | 47800 |
| BLM18PG121SN1D | C14709 | 1314760 |
| CD4050BDR | C352821 | 4203 |
| CD4051BM96 | C21379 | 98622 |
| DS3231MZ | C107410 | 17339 |
| FJ3261AH | C10694 | 1484 |
| HUSB238A-BB001-QN16R | C24833806 | 6125 |
| INA3221AIRGVR | C181255 | 4031 |
| LM358DR2G | C7950 | 187291 |
| LM74700QDBVRQ1 | C2941042 | 2789 |
| LMH6643MMX/NOPB | C478382 | 13698 |
| LMR38010SDDAR | C5219310 | 8522 |
| MB85RC64TAPNF-G-BDERE1 | C189804 | 14663 |
| MMBT3904 | C7420353 | 6889880 |
| MMBTA56LT1G | C85394 | 115499 |
| NE555DR | C7593 | 174420 |
| PESD15VS2UT | C3011176 | 4800 |
| PJ-002BH | C22359705 | 651 |
| RP2040 | C2040 | 71446 |
| SMBJ20A | C364296 | 152279 |
| SMBJ28A | C383705 | 6157 |
| SN74AHCT245PWR | C10910 | 3879 |
| SN74LVC07APWR | C7809 | 5724 |
| SN74LVC245APWR | C7848 | 47133 |
| SN74LVC8T245PWR | C27643 | 50660 |
| SRP4020TA-1R0M | C913245 | 1405 |
| SWPA5040S220MT | C68434 | 23615 |
| SY8089A1AAC | C479074 | 123095 |
| TCA9535PWR | C130204 | 7117 |
| TF-01A | C91145 | 90798 |
| TM1650-SOP16-TA1809D | C52200315 | 52553 |
| TPS16630PWPR | C1849461 | 2087 |
| TPS3839L30DBZR | C702205 | 408 |
| TPS54560BDDAR | C1850354 | 20675 |
| TS-1187A-B-A-B | C318884 | 393235 |
| TYPE-C 16PIN 2MD(073) | C2765186 | 1066783 |
| USBLC6-2SC6-ES | C5180249 | 97917 |
| W25Q128JVSIQ | C97521 | 69118 |
| X322512MOB4SI | C70565 | 119641 |
| XC7A100T-2FGG676I | C1521803 | 197 |
| XDCR-2032-603 | C7498148 | 28515 |
| 74HCT08 | unconfirmed | no 74HCT08 found in the search; any SOIC-14 74HCT08 fits |
| DIP-40 socket | unconfirmed | not looked up |
| L 7.2uH | unconfirmed | searches for 7.2uH and 'SRP1038' found nothing; 6.8 uH parts found are too small (MS1350-6R8M C380073 is 10 A, 333 in stock, a different footprint) |
| XT60PW-M | unconfirmed | searches for XT60PW-M, XT60-M, XT60PB-M and 'XT60 male' show only female parts (XT60PW-F C428722, XT60U-F C19191801) |
| oscillator 14.31818MHz | unconfirmed | searches for 14.31818MHz and 14.318 found nothing |
| oscillator 50MHz | unconfirmed | searched again: only 50 MHz crystals and two temperature-compensated parts (8132H-50.000ML33DTL C19674255, 785) came up; no plain 3.3 V oscillator found |
