# Jezebel

Our 130XE-compatible main board: the five large chips in sockets, the 130XE's own video, keyboard,
controller, SIO, cartridge and ECI circuits, and an FPGA module in place of the RAM, ROM, decoding
and clock parts. This file is written by `tools/make_jezebel.py`; do not edit it by hand.

Stage 3 holds the schematic only (`jezebel.kicad_sch` and one file per sheet). There is no board yet.

## Sheets

| Sheet | File | Parts | Nets |
| --- | --- | --- | --- |
| Atari core | `jezebel-core.kicad_sch` | 306 | 253 |
| Venus module | `jezebel-venus.kicad_sch` | 8 | 30 |
| Bus bridge | `jezebel-bridge.kicad_sch` | 35 | 117 |
| Board FPGA | `jezebel-fpga.kicad_sch` | 102 | 108 |
| Power | `jezebel-power.kicad_sch` | 137 | 79 |
| Service controller | `jezebel-svc.kicad_sch` | 231 | 204 |
| Sound sockets and audio | `jezebel-audio.kicad_sch` | 343 | 365 |
| Card slots and carrier manager | `jezebel-cards.kicad_sch` | 434 | 515 |
| Cellular | `jezebel-cell.kicad_sch` | 57 | 47 |
| Serial, network and level bank | `jezebel-comms.kicad_sch` | 412 | 413 |
| Headers, lights, sensors and receiver | `jezebel-io.kicad_sch` | 565 | 434 |
| Glue and prototype area | `jezebel-proto.kicad_sch` | 160 | 291 |
| Storage | `jezebel-store.kicad_sch` | 78 | 62 |
| USB and radios | `jezebel-usb.kicad_sch` | 242 | 234 |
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
| `VIN` | 6.4 to 27 V | XT60, the barrel jack or USB-C (15 V requested), through an ideal diode each, then the fuse | 4.5 A limit (R(ILIM) 4.02k, data sheet table) | limit from the data sheet; the load is not added up |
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
| U71, U72, U83 LM74700-Q1 | 100 nF charge pump capacitor from VCAP to ANODE; ANODE 65 V and CATHODE to ANODE 75 V absolute | TI LM74700-Q1 data sheet, table 6.1 |
| Q50, Q51, Q61 AON7264E | 60 V, 9.5 mR at 10 V gate, gate +-20 V; DFN 3x3 pins: source 1-3, gate 4, drain 5-8 and the pad | Alpha and Omega AON7264E data sheet |
| U81 INA3221 | inputs 26 V absolute, so it no longer measures VIN; an unused channel has IN- tied to a used rail and IN+ open | TI INA3221 data sheet, table 6.1 and section 7.3.2.3 |
| U73 TPS16630 (HTSSOP-20) | pins: IN 1-3, P_IN 6, UVLO 7, OVP 8, GND 9, dVdT 10, ILIM 11, MODE 12, SHDN 13, IMON 14, FLT 15, PGOOD 16, OUT 18-20; 4.5 to 60 V, 67 V absolute; UVLO and OVP switch at 1.20 V rising (1.176 to 1.224 V), 1.122 V falling: on at 6.36 V, off above 27.1 V (26.5 V at the low end of the threshold), back on under 25.3 V; I(OL) = 18 / R(ILIM) in kilohms: 4.02k = 4.5 A; t(dVdT) = 20.8e3 x VIN x C: 82 nF = 0.59 V/ms; MODE open = latch off, reset by UVLO; PGOOD open drain, 60 V; IMON 27.9 uA/A | TI TPS1663 data sheet SLVSET9G: pin table 5-1, tables 6.1, 6.3 and 6.5, equations 2 and 6, table 8-1, section 8.3.8 |
| U74 TPS54560B | every value around it | TI TPS54560B data sheet, the 5 V 5 A 400 kHz example (read for stage 2) |
| U75-U79 SY8089A1 | pins 1 EN, 2 GND, 3 LX, 4 IN, 5 FB; 0.6 V reference; RL 100k and RH from the formula; 1.0 uH; 10 uF in; 2 x 22 uF out; 22 pF feed-forward | Silergy AN_SY8089A1 rev 0.0, pin table, selection table, application section |
| U80 TPS3839L30 | 2.63 V falling threshold (2.564 to 2.669 V), 26 mV hysteresis, push-pull output | TI TPS3839 data sheet |
| D51, D53 SMBJ28A, D52 SMBJ20A | 28 V and 20 V stand-off; 45.4 V and 32.4 V clamp at full pulse current | the JLCPCB stock listing, not a data sheet |

**Input range.** 6.4 to 27 V: on above 6.36 V, off above 27.1 V (26.5 V at the low end of the fuse's
threshold), back on under 25.3 V. A full six-cell pack (25.2 V) runs, which meets the specification's 26 V.
The fuse (TPS16630), the ideal diodes and their FETs and the 5 V converter are 60 V parts or better, above the
battery surge diode's 45.4 V clamp, and so is the always-on converter (LMR38010, 80 V).

**Inputs.** J50 (XT60, `VBAT`), J52 (a 5.5 mm barrel jack with a 2.5 mm pin, center positive, PJ-002BH, `VJACK`)
and J51 (USB-C) each have their own surge diode and ideal diode (LM74700 with an AON7264E) into `VIN_OR`, so
any of them may be plugged in together: the highest feeds the board and none feeds another. The reference
supply is a 24 V 5 A brick (Mean Well GST120A24-P1M, 2.5 mm plug). The jack is rated 24 V and 5 A, so inputs
above 24 V belong on the XT60.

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
| GPIO24 | `IO_LED_SVC` | light chain data, when the controller takes the chain over |
| GPIO25 | `SVC_BEEP` | beeper tone for start-up codes |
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
| P16 | `SVC_SEL0` |
| P17 | `SVC_SEL1` |

Service bus (I2C, 3.3 V, always on):

| Address | Part | Use |
| --- | --- | --- |
| 0x20 | U93 TCA9535 | holds, power-good lines, card detect, console select |
| 0x24-0x27, 0x34-0x37 | U96 TM1650 | start-up code display |
| 0x40 | U81 INA3221 | +5V, +3V3 |
| 0x41 | U82 INA3221 | +1V0, +1V8, +2V5 |
| 0x57 | U94 MB85RC64TA | event log, 64 kbit FRAM (moved from 0x50 so a card's ID chip at 0x50 to 0x56 cannot answer for it) |
| 0x60 | U111 ATECC608A | secure store (its factory address, as remembered) |
| 0x68 | U95 DS3231M | clock, coin cell |
| 0x74 | U99 PCA9539 | bus stretch switches, buttons, board FPGA DONE, service network interrupt and reset |

Second expander U99 (PCA9539, 0x74):

| Pin | Net |
| --- | --- |
| IO0_0 | `SB_SNS_EN`: joins socket current converter (ADS7830, 0x48) on this sheet to the bus |
| IO0_1 | `SB_AUDIO_EN`: joins the Sound sockets and audio sheet to the bus |
| IO0_2 | `SB_CARDS_EN`: joins the Card slots and carrier manager sheet to the bus |
| IO0_3 | `SB_CELL_EN`: joins the Cellular sheet to the bus |
| IO0_4 | `SB_COMMS_EN`: joins the Serial, network and level bank sheet to the bus |
| IO0_5 | `SB_IO_EN`: joins the Headers, lights, sensors and receiver sheet to the bus |
| IO0_6 | `SB_PROTO_EN`: joins the Glue and prototype area sheet to the bus |
| IO0_7 | `SB_STORE_EN`: joins the Storage sheet to the bus |
| IO1_0 | `SB_USB_EN`: joins the USB and radios sheet to the bus |
| IO1_1 | `SB_VIDEO_EN`: joins the Video in and out sheet to the bus |
| IO1_2 | `BTN_RECOVERY` |
| IO1_3 | `BTN_RESET` |
| IO1_4 | `SVC_DONE` |
| IO1_5 | `ETH_INTn` |
| IO1_6 | `ETH_RSTn` |

Moved to make room on the RP2040 for the service network select (GPIO16), the unfitted CAN pair (GPIO2, GPIO3),
the light chain (GPIO24) and the beeper (GPIO25):

| Line | Was on | Now on |
| --- | --- | --- |
| console select 0 and 1 | GPIO2, GPIO3 | U93 P16, P17 |
| recovery button | GPIO24 | U99 IO1_2 |
| reset button | GPIO25 | U99 IO1_3 |
| board FPGA DONE (read) | GPIO16 | U99 IO1_4 |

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

### Pins asked of the board FPGA

None of these is assigned: each is a named label on its sheet until the pin plan is decided. The numbers are
counted from each sheet module's own list; the voltage is the one the module names.

| Sheet | 2V5 LVDS | 2V5 LVDS_25 | 2V5 or 3V3, open drain | 3V3 | 3V3 TMDS_33 | GTP | transceiver | transceiver clock | All |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Sound sockets and audio | 0 | 0 | 0 | 53 | 0 | 0 | 0 | 0 | 53 |
| Card slots and carrier manager | 12 | 0 | 0 | 106 | 0 | 0 | 4 | 2 | 124 |
| Cellular | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| Serial, network and level bank | 0 | 0 | 0 | 139 | 0 | 0 | 0 | 0 | 139 |
| Headers, lights, sensors and receiver | 0 | 0 | 0 | 59 | 0 | 0 | 0 | 0 | 59 |
| Glue and prototype area | 0 | 0 | 0 | 28 | 0 | 0 | 0 | 0 | 28 |
| Storage | 0 | 0 | 0 | 17 | 0 | 5 | 0 | 0 | 22 |
| USB and radios | 0 | 0 | 0 | 18 | 0 | 0 | 0 | 0 | 18 |
| Video in and out | 0 | 6 | 6 | 61 | 8 | 0 | 0 | 0 | 81 |
| asked | 12 | 6 | 6 | 481 | 8 | 5 | 4 | 2 | 524 |

Free on the board FPGA after the bridge, configuration, service and link pins: 179 pins in the 3.3 V banks,
34 in the 2.5 V bank (bank 16, with the link), and 8 transceiver lanes, none used. Asked for: 513 ordinary pins
(everything that is not a transceiver pin) against 213 free.

### Pins asked of the module

| Sheet | 1V8 | 3V3 | bank 501 level | All |
| --- | --- | --- | --- | --- |
| Card slots and carrier manager | 11 | 0 | 0 | 11 |
| Serial, network and level bank | 0 | 0 | 14 | 14 |
| Headers, lights, sensors and receiver | 0 | 16 | 0 | 16 |
| USB and radios | 13 | 9 | 0 | 22 |
| Video in and out | 0 | 24 | 0 | 24 |
| asked | 24 | 49 | 14 | 87 |

The module's connectors carry 120 FPGA pins, of which 18 are used (the link and the console pair), leaving 102,
and 50 processor (MIO) pins, none used on this board yet. Whether a request is for an FPGA pin or a fixed
processor pin is in each module's note, not in this count.

### Amps asked of each rail

Each sheet's own estimate at the limits it sets, not a measurement. The five low rails are made from +5V, so
their load is on +5V as well and is not added to it here; the base board's own load (the first six sheets) is
not in the sum either.

| Rail | Sound sockets and audio | Card slots and carrier manager | Cellular | Serial, network and level bank | Headers, lights, sensors and receiver | Glue and prototype area | Storage | USB and radios | Video in and out | Asked | Source | Rating | |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| VIN |  | 1.30 |  |  |  |  |  |  |  | 1.30 | U73 fuse limit | 4.5 A | within |
| +5V | 1.20 | 4.60 | 1.90 | 0.85 | 5.00 | 0.50 | 1.30 | 4.60 | 1.15 | 21.10 | U74 TPS54560B | 5.0 A | over |
| +3V3 | 0.15 | 5.20 | 0.00 | 0.50 | 0.80 | 0.50 | 0.45 | 0.75 | 0.65 | 9.00 | U77 SY8089A1 | 2.0 A | over |
| +1V8 |  |  |  |  |  |  |  | 0.06 | 0.45 | 0.51 | U76 SY8089A1 | 2.0 A | within |
| +1V2 |  |  |  |  |  |  |  |  | 0.01 | 0.01 | U79 SY8089A1 | 2.0 A | within |
| +3V3_AON | 0.00 | 0.05 | 0.00 | 0.01 | 0.20 | 0.00 | 0.00 | 0.01 | 0.01 | 0.28 | U97 LMR38010 | 1.0 A | within |
| +12V | 0.15 |  |  | 0.45 | 3.50 | 0.50 |  |  |  | 4.60 | TPS54560B on the card sheet, set for 2 A | 2.0 A | over |
| -12V | 0.08 |  |  |  |  | 0.50 |  |  |  | 0.58 | MC34063 on the card sheet | 0.3 A | over |
| -5V |  |  |  |  |  | 0.50 |  |  |  | 0.50 | made on the card sheet | not known | not known |
| +9V | 0.05 |  |  |  |  |  |  |  |  | 0.05 | made on the card sheet | not known | not known |

### Service bus addresses

On the bus itself, always answering:

| Address | Part | Use |
| --- | --- | --- |
| 0x20 | U93 TCA9535 | holds, power-good lines, card detect, console select |
| 0x24-0x27, 0x34-0x37 | U96 TM1650 | start-up code display |
| 0x40 | U81 INA3221 | +5V, +3V3 |
| 0x41 | U82 INA3221 | +1V0, +1V8, +2V5 |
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
| AUDIO | IO0_1 | U114 | 0x42 | U3090 INA3221 | audio supplies |
| AUDIO | IO0_1 | U114 | 0x43 | U3091 INA3221 | audio supplies |
| CARDS | IO0_2 | U115 | 0x21 | TCA9535 | slot 1 manager |
| CARDS | IO0_2 | U115 | 0x22 | TCA9535 | slot 2 manager |
| CARDS | IO0_2 | U115 | 0x23 | TCA9535 | card rails, M.2, and the two switches below |
| CARDS | IO0_2 | U115 | 0x61 | MCP4725 | programming voltage (moved from 0x60, the secure store's address) |
| CARDS | IO0_2 | U115 | 0x42, 0x43 | INA3221 | behind the sheet's monitor switch: slot supplies |
| CARDS | IO0_2 | U115 | 0x44-0x47, 0x4C-0x4E | INA226 | behind the monitor switch: +12V, +9V, VPP, M.2 supplies |
| CARDS | IO0_2 | U115 | 0x48, 0x49, 0x4B | ADS1115 | behind the monitor switch: negative rails |
| CARDS | IO0_2 | U115 | 0x50-0x56 | a card's ID chip | behind each slot's ID switch, one slot at a time; 0x57 is the event log's |
| CELL | IO0_3 | U116 | 0x43 | U10010 INA3221 | cellular card supply |
| CELL | IO0_3 | U116 | 0x21 | U10011 TCA9535 | supply enable, faults, card configuration lines |
| COMMS | IO0_4 | U117 | 0x21 | U6090 TCA9535 | port control |
| COMMS | IO0_4 | U117 | 0x42 | U6091 INA3221 | level bank |
| COMMS | IO0_4 | U117 | 0x43 | U6092 INA3221 | level bank, plug supply |
| IO | IO0_5 | U118 | 0x21 | U7000 TCA9535 | branch enables, fan and light control |
| IO | IO0_5 | U118 | 0x48, 0x49, 0x4A | TMP102 | branch 1 (buffer U7001): board FPGA, module, power section |
| IO | IO0_5 | U118 | 0x4B | U7013 ADS1115 | branch 1: thermistors |
| IO | IO0_5 | U118 | 0x38, 0x23, 0x18, 0x33 | AHT20, BH1750, LIS3DH, thermal-array header | branch 2 (buffer U7002) |
| IO | IO0_5 | U118 | 0x4C, 0x42 | EMC2101, INA3221 | branch 3, one position of the 74HC4052 selector at a time: fans |
| PROTO | IO0_6 | U119 | 0x43 | INA3221 | prototyping area supplies |
| STORE | IO0_7 | U120 | 0x43 | U9010 INA3221 | card and SATA supplies |
| STORE | IO0_7 | U120 | 0x21 | U9011 TCA9535 | holds, faults, card detect (moved from 0x27, the display's) |
| USB | IO1_0 | U121 | 0x42 | U4050 INA3221 | port supplies |
| USB | IO1_0 | U121 | 0x43 | U4051 INA3221 | port supplies |
| USB | IO1_0 | U121 | 0x21 | U4052 TCA9535 | port control |
| VIDEO | IO1_1 | U122 | 0x42 | INA3221 | video supplies |
| VIDEO | IO1_1 | U122 | 0x21 | TCA9535 | video port control |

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

## Sheet: Card slots and carrier manager

## Card slots and carrier manager

Two card slots (J2001, J2002) on DDR4 SO-DIMM sockets, used as a mechanical part: the pinout below is ours and a memory module must never be fitted. Contact numbers are the socket's own, 1 to 260, odd on the front row.

| Contacts | Front (odd) | Back (even) |
| --- | --- | --- |
| 1, 2 | PRSNT1 | GND |
| 3, 4 | ID_VCC | GND |
| 5, 6 | ID_SDA | ID_SCL |
| 7, 8 | GND | GND |
| 9 to 16 | +5V | +5V |
| 17 to 20 | GND | GND |
| 21 to 26 | +3V3 | +3V3 |
| 27 to 30 | GND | GND |
| 31 to 34 | +12V | +12V |
| 35, 36 | GND | GND |
| 37, 38 | -12V | -12V |
| 39, 40 | -5V | -5V |
| 41, 42 | GND | GND |
| 43, 44 | VPP | VPP |
| 45, 46 | GND | GND |
| 47, 48 | AOUT_L | AGND |
| 49, 50 | AOUT_R | AGND |
| 51, 52 | AIN_L | AGND |
| 53, 54 | AIN_R | AGND |
| 55, 56 | VID_A | AGND |
| 57, 58 | VID_B | AGND |
| 59, 60 | GND | GND |
| 61, 62 | LNK_CK_P | GND |
| 63, 64 | LNK_CK_N | GND |
| 65, 66 | GND | LNK_TX_P |
| 67, 68 | GND | LNK_TX_N |
| 69, 70 | LNK_RX_P | GND |
| 71, 72 | LNK_RX_N | GND |
| 73, 74 | GND | GND |
| 75, 76 | A0 | D0 |
| 77, 78 | A1 | D1 |
| 79, 80 | GND | GND |
| 81, 82 | A2 | D2 |
| 83, 84 | A3 | D3 |
| 85, 86 | GND | GND |
| 87, 88 | A4 | D4 |
| 89, 90 | A5 | D5 |
| 91, 92 | GND | GND |
| 93, 94 | A6 | D6 |
| 95, 96 | A7 | D7 |
| 97, 98 | GND | GND |
| 99, 100 | A8 | D8 |
| 101, 102 | A9 | D9 |
| 103, 104 | GND | GND |
| 105, 106 | A10 | D10 |
| 107, 108 | A11 | D11 |
| 109, 110 | GND | GND |
| 111, 112 | A12 | D12 |
| 113, 114 | A13 | D13 |
| 115, 116 | GND | GND |
| 117, 118 | A14 | D14 |
| 119, 120 | A15 | D15 |
| 121, 122 | GND | GND |
| 123, 124 | A16 | IRQ0 |
| 125, 126 | A17 | IRQ1 |
| 127, 128 | GND | GND |
| 129, 130 | A18 | IRQ2 |
| 131, 132 | A19 | IRQ3 |
| 133, 134 | GND | GND |
| 135, 136 | A20 | IRQ4 |
| 137, 138 | A21 | IRQ5 |
| 139, 140 | GND | GND |
| 141, 142 | A22 | IRQ6 |
| 143, 144 | A23 | IRQ7 |
| 145, 146 | GND | GND |
| 147, 148 | STB0 | DRQ0 |
| 149, 150 | STB1 | DRQ1 |
| 151, 152 | GND | GND |
| 153, 154 | STB2 | DRQ2 |
| 155, 156 | STB3 | DRQ3 |
| 157, 158 | GND | GND |
| 159, 160 | STB4 | DACK0 |
| 161, 162 | STB5 | DACK1 |
| 163, 164 | GND | GND |
| 165, 166 | STB6 | DACK2 |
| 167, 168 | STB7 | DACK3 |
| 169, 170 | GND | GND |
| 171, 172 | CLK0 | RDY |
| 173, 174 | CLK1 | AUXIN0 |
| 175, 176 | GND | GND |
| 177, 178 | RESET | AUXIN1 |
| 179, 180 | AUXOUT | AUXIN2 |
| 181, 182 | GND | GND |
| 183, 184 | RSV0 | GND |
| 185, 186 | RSV1 | GND |
| 187, 188 | RSV2 | GND |
| 189, 190 | RSV3 | GND |
| 191, 192 | RSV4 | GND |
| 193, 194 | RSV5 | GND |
| 195, 196 | RSV6 | GND |
| 197, 198 | RSV7 | GND |
| 199, 200 | RSV8 | GND |
| 201, 202 | RSV9 | GND |
| 203, 204 | RSV10 | GND |
| 205, 206 | RSV11 | GND |
| 207, 208 | RSV12 | GND |
| 209, 210 | RSV13 | GND |
| 211, 212 | RSV14 | GND |
| 213, 214 | RSV15 | GND |
| 215, 216 | RSV16 | GND |
| 217, 218 | RSV17 | GND |
| 219, 220 | RSV18 | GND |
| 221, 222 | RSV19 | GND |
| 223, 224 | RSV20 | GND |
| 225, 226 | RSV21 | GND |
| 227, 228 | RSV22 | GND |
| 229, 230 | RSV23 | GND |
| 231, 232 | RSV24 | GND |
| 233, 234 | RSV25 | GND |
| 235, 236 | RSV26 | GND |
| 237, 238 | RSV27 | GND |
| 239, 240 | RSV28 | GND |
| 241, 242 | RSV29 | GND |
| 243, 244 | RSV30 | GND |
| 245, 246 | RSV31 | GND |
| 247, 248 | RSV32 | GND |
| 249, 250 | RSV33 | GND |
| 251, 252 | RSV34 | GND |
| 253, 254 | RSV35 | GND |
| 255, 256 | RSV36 | GND |
| 257, 258 | GND | GND |
| 259, 260 | PRSNT2 | GND |

- Bus lines (A0-A23, D0-D15, STB0-STB7, IRQ0-7, DRQ0-3, DACK0-3, CLK0-1, RESET, RDY, AUXIN, AUXOUT) are 5 V logic through SN74LVC8T245 level shifters powered on the card side from that slot's switched +5V. The board FPGA gives each line its meaning for the riser fitted. Address, data and strobes are one shared 3.3 V bus for both slots, each slot with its own direction lines, so a processor card in one slot can drive cards in the other; the interrupt, request, grant, clock and reset lines are separate for each slot.
- Supply contacts: 8 for +5V, 6 for +3V3, 4 for +12V, 2 each for -12V, -5V and VPP, at an assumed 0.5 A a contact (not read from the socket's data sheet). Limits set: +5V 2.0 A, +3V3 1.0 A, +12V 1.0 A, -12V and -5V 0.5 A (resettable fuse).
- PRSNT1 and PRSNT2 are at the two ends of the socket. The card joins them; the board feeds PRSNT2 and reads PRSNT1, so a card counts as present only when both ends are seated.
- ID_VCC, ID_SDA, ID_SCL: the card's ID chip, powered from a manager pin and reached through a switch, so it is read before any supply is on and a dead card cannot hold the service bus.
- AOUT, AIN, VID: analog lines to and from the card (a chip carrier's sound and video). They are named CARD_S<n>_AOUT_L and so on and are not yet joined to the sound and video sheets.
- LNK pairs: the packet link for cards with their own FPGA, three pairs a slot, to 2.5 V LVDS pins.
- RSV contacts are not connected.

### Manager

The service controller runs the slots over its I2C bus through one TCA9535 a slot. With no controller the expander pins are inputs, every enable is pulled low, and both slots stay off and disconnected.

- Each supply to a slot has its own switch: TPS259474L (current limit, slow turn-on, power-good line) for +5V, +3V3 and +12V; an AO3400A with a resettable fuse for -12V and -5V; an AO3401A for VPP.
- Every enable passes an AND gate with the slot's presence line, and the bus enable also needs the board FPGA's consent. Pulling a card opens the level shifters and cuts the supplies without waiting for firmware.
- The level shifters open when their enable goes high and again when the slot's +5V is gone.
- Fault lines: the three power-good lines of each slot, and of each M.2 slot, are read by the expanders. The negative rails and VPP have no fault line: a fault shows in their voltage and current readings.

### Auxiliary rails

| Rail | From | Part | Notes |
| --- | --- | --- | --- |
| +12V | VIN | TPS54560B, 2 A | A step-down converter: it runs only when VIN is above 14 V (off again below 13 V). On a 12 V supply or a three- or four-cell pack there is no +12V, and so no -12V, -5V or +9V. A converter that also steps up (TPS552882 class) would remove that limit; not drawn. |
| -12V | +12V | MC34063, 0.3 A | Inverting converter. |
| -5V | -12V | LM337 | Linear. |
| +9V | +12V | LM317 | Linear. |
| VPP | +5V | TPS61040 with MCP4725 | 11.7 to 25.3 V set by the DAC (25.3 V at code 0, 11.7 V at full scale): Vout = 20.23 V + (1.233 V - Vdac) x 4.115. Sits near 4.6 V when off. The DAC's stored power-on code must be set to full scale before first use. |

CARD_HOLD_12V high stops +12V and the three rails made from it; low or released, it runs. The raised chip supply (6 or 6.25 V) that EPROM programming needs is not on this sheet: it belongs on the carrier card.

### Voltage and current readback

Every rail made here and every switched supply reads back to the service controller, from parts on +3V3_AON, so they read with the main rails off. They sit on a segment of the service bus (CARD_MON_SDA, CARD_MON_SCL) behind a 74LVC2G66 that expander 0x23 closes, because the INA and ADS address ranges are nearly full on the main bus. The board would be better served by one real I2C multiplexer; none was found in stock.

- Positive supplies: INA3221 and INA226, voltage and current.
- Negative supplies: voltage through a divider to +3V3_AON into an ADS1115 (0.62 V means -12 V, 2.72 V means 0 V; 0.71 V means -5 V, 2.27 V means 0 V); current through a 0.5 ohm resistor and an LM358 difference amplifier (5 V per amp, full scale about 0.36 A). Calculated, not simulated; a few percent at best.

| Address | Part | Where |
| --- | --- | --- |
| 0x21 | TCA9535, slot 1 manager | service bus |
| 0x22 | TCA9535, slot 2 manager | service bus |
| 0x23 | TCA9535, rails, M.2 and the segment switch | service bus |
| 0x61 | MCP4725, programming voltage (A0 high) | service bus |
| 0x42 | INA3221, slot 1 +5V, +3V3, +12V | monitor segment |
| 0x43 | INA3221, slot 2 +5V, +3V3, +12V | monitor segment |
| 0x44 | INA226, +12V rail | monitor segment |
| 0x45 | INA226, +9V rail | monitor segment |
| 0x46 | INA226, programming supply | monitor segment |
| 0x47 | INA226, slot 1 VPP | monitor segment |
| 0x4C | INA226, slot 2 VPP | monitor segment |
| 0x4D | INA226, M.2 key M 3.3 V | monitor segment |
| 0x4E | INA226, M.2 key E 3.3 V | monitor segment |
| 0x48 | ADS1115, negative rail voltages (-12V, -5V, slot 1 -12 V, slot 1 -5 V) | monitor segment |
| 0x49 | ADS1115, slot 2 -12 V and -5 V voltages; -12V and -5V rail currents | monitor segment |
| 0x4B | ADS1115, slot 1 and slot 2 -12 V and -5 V currents | monitor segment |
| 0x50-0x57 | the fitted card's ID chip, one slot at a time | slot ID segment |

### M.2 slots

- J2003, key M (socket C41430851): a drive on one board-FPGA transceiver lane, 3.3 V through its own switch (2.0 A). Needs a 100 MHz reference clock and a host core; neither exists yet.
- J2004, key E (socket C41430841): a radio card on USB (CARD_M2E_USB_DP, CARD_M2E_USB_DM, to be joined on the USB sheet), SDIO and a UART, 3.3 V through its own switch (1.0 A). The M.2 standard puts SDIO and the UART at 1.8 V, so they need a 1.8 V bank or level shifters; not drawn.

### Open points on this sheet

- The +3V3 this sheet can draw (about 5 A at the limits set) is more than the board's 2 A +3V3 converter gives.
- 118 board-FPGA pins are asked for (106 at 3.3 V, 12 LVDS), plus one transceiver lane with its reference clock.
- No pull resistors on the card side of the bus; a riser sets its own idle levels.
- Nothing here was simulated or built.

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

- **USB is not joined.** The card's pair is on `CELL_USB_DP` and `CELL_USB_DM`. It needs a USB 2.0 host port, and the usb sheet's four-port hub has none free: that sheet needs a larger hub or a second one.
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
- Joining pass: no board FPGA or module pin is assigned for the nine added sheets; the request is far above what is free (see Budgets). Three inputs of U8120 on the glue sheet have no driver until then, and the rule check reports them.
- Joining pass: +5V and +3V3 are asked for several times their converters' ratings, +12V and -12V too (see Budgets); the supplies are not redrawn for that.
- Service bus: the controller must join one stretch at a time; nothing in hardware stops firmware joining two. A card's ID chip must not use 0x57 (the event log). The sheets' own notes below still describe their addresses as they asked for them; the table under Budgets is the one that holds. The io sheet's note that no RP2040 pin is free is out of date.
- Service network: line terminations and center taps as remembered, not checked against WIZnet's reference schematic. The ATECC608A address is from memory. The 25 MHz crystal, 12.4k and 49.9 ohm resistors, the 50 milliohm shunts and the bead have no supplier number looked up.
- Socket current sensing: values calculated, not simulated; the 7.5 mV drop at 150 mA is the only intended effect on a socket.
- Footprints named `jezebel:...` (keyboard, SIO, monitor, cartridge, ECI, module connectors, XT60, barrel jack) are still to be drawn.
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
| 2N7002 | C8545 | 5125658 |
| 321050RG0ABK00A04 | C601962 | 239 |
| 470531000 | C240840 | 43660 |
| 74HC4052PW,118 | C5646 | 7777 |
| 74HC595PW | C52140499 | not recorded |
| 74LVC2G66DP,125 | C282354 | 7885 |
| 8122H-Y10.000NK33DT | C51822847 | 2572 |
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
| AP2171WG-7 | C110466 | not recorded |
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
| CD4050BDR | C352821 | 4203 |
| CD4051BM96 | C21379 | 98622 |
| CD74HC4051M96 | C132065 | 0 |
| CDCLVC1104PWR | C485518 | 14548 |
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
| HDMI 19PIN 043 | C2858275 | 68032 |
| HLM337IMP/NOPB | C22449577 | 152 |
| HR911105A | C12074 | 114001 |
| HUSB238A-BB001-QN16R | C24833806 | 6125 |
| HYC06-HDR15B-060 | C711364 | 1338 |
| HYCW21E-05NGFF-320B | C41430841 | 1025 |
| HYCW25M-05NGFF-230B | C41430851 | 1367 |
| INA180A3IDBVR | C122882 | 58823 |
| INA226AIDGSR | C49851 | 33589 |
| INA3221AIRGVR | C181255 | 4031 |
| IR333/H0-A | C264292 | 19332 |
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
| RClamp0524P.TCT-MS | C3008054 | 89201 |
| RP2040 | C2040 | 71446 |
| RP2350B | C42415655 | not recorded |
| SI5351A-B-GTR | C504891 | 9867 |
| SM04B-SRSS-TB(LF)(SN) | C160404 | 33357 |
| SMBJ20A | C364296 | 152279 |
| SMBJ28A | C383705 | 6157 |
| SMD1206P050TF/24 | C492011 | not recorded |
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
| TPS2553DBVR | C55266 | not recorded |
| TPS259474LRPWR | C2864845 | 8691 |
| TPS3839L30DBZR | C702205 | 408 |
| TPS54560BDDAR | C1850354 | 20675 |
| TPS61040QDBVRQ1 | C2653403 | 230 |
| TPS61169DCKR | C71045 | 10238 |
| TS-1187A-B-A-B | C318884 | 393235 |
| TSOP38238 | C141632 | 70135 |
| TVP5150AM1PBSR | C10013 | 1155 |
| TYPE-C 16PIN 2MD(073) | C2765186 | 1066783 |
| U.FL-R-SMT-1(80) | C88374 | 365076 |
| UMH3N | C62892 | not recorded |
| USB2514B-AEZC-TR | C16251 | not recorded |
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
| header 2x13 shrouded | C48687629 | 2416 |
| header 2x20 shrouded | C9138 | 20622 |
| pin header 1x40 2.54 | C429959 | not recorded |
| 2199230-3 footprint | unconfirmed | jezebel:M2_B_2199230-3 is still to be drawn; card length (3042 or 3052) and the standoff are layout choices |
| 40-pin panel pinout | unconfirmed | the common 40-pin 0.5 mm RGB panel pinout, from memory; check against the panel bought |
| 74HCT08 | unconfirmed | no 74HCT08 found in the search; any SOIC-14 74HCT08 fits |
| AOTA-B201610S3R3-101-T | unconfirmed | Raspberry Pi's required inductor for the RP2350 core regulator is not at JLCPCB; PIM201610-3R3MTS00 is the same value and size but has no polarity mark and is not validated by Raspberry Pi |
| AP62300 at 5 V in | unconfirmed | Table 1's 3.3 V values are for 12 V in; duty cycle at 5 V in is about 68 %, inside the part's range as far as its data sheet states, not bench-checked. C6 220 nF is inside Table 1's range |
| B0512S-1WR3 | unconfirmed | isolated 5 V to 12 V, 1 W converter: none found in the search (B0512S, B0505S-1W, F0512S); hand-fitted; pin order from memory (1 -Vin, 2 +Vin, 3 -Vout, 4 +Vout) |
| C 100uF 25V | unconfirmed | electrolytic, not looked up |
| C 10nF (SATA) | unconfirmed | the standard's coupling value (12 nF maximum) from memory; 0402 parts are intended |
| C 470uF 25V | unconfirmed | electrolytic, not looked up |
| C 47uF 25V | unconfirmed | not looked up; the 5 V converter uses 47 uF at a lower voltage |
| C values | unconfirmed | decoupling counts at the RP2350B, the hub and the transceivers are typical, not counted from reference designs |
| DAC output stage | unconfirmed | the data sheet's figure 62 values could not be read from the PDF text; 4k7/4k7 with 1 nF is an estimate |
| DIN-5 jack 180deg | unconfirmed | searches for DIN 5 and DS-5 found nothing; hand-fitted, part not chosen |
| DIP sockets 16/20/28 | unconfirmed | no supplier number looked up; only the 40-pin socket was searched |
| DIP-16 socket | unconfirmed | not looked up; hand-fitted |
| DIP-24 socket 600mil | unconfirmed | not looked up; hand-fitted |
| DIP-28 socket | unconfirmed | not looked up; hand-fitted machined-pin socket |
| DSI network | unconfirmed | unproven: 330R in each high-speed line and 49R9 in each low-power line, as remembered from FPGA vendor notes; the low-power lines need 1.2 V levels, which no bank of the board FPGA has, so each has a place for a 1k pull-up to +1V2 for open-drain drive |
| ESP32-WROVER-IE pin names | unconfirmed | pin numbers and nets are the FujiNet board's (FN32ROV 1.7.1, WROVER-E); the GPIO names written on the symbol are from memory of the module's pin table |
| FCPO divider | unconfirmed | 8k2 over 10k from the card supply gives 1.81 V unloaded; the card's own pull-down on this pin (value differs by card) lowers it; calculated, not measured |
| INA3221 address | unconfirmed | 0x43 with A0 tied to SCL: from memory of the data sheet's address table |
| INA3221 alerts | unconfirmed | CRITICAL and PV are open drain with their limits set by firmware; until it sets them the fault line means nothing |
| L 100nH | unconfirmed | not looked up; the VHF input filter is calculated, not simulated, and the mixer above 30 MHz is untested |
| L 10uH | unconfirmed | the backlight inductor value is a guess inside the range remembered for the TPS61169; no part chosen |
| L 150uH 1.5A | unconfirmed | no 150 uH inductor rated for the 1.3 A peak was looked up |
| L 7.2uH | unconfirmed | searches for 7.2uH and 'SRP1038' found nothing; 6.8 uH parts found are too small (MS1350-6R8M C380073 is 10 A, 333 in stock, a different footprint) |
| LM317 TO-252 | unconfirmed | no supplier number looked up for a TO-252 LM317 (the search showed LM317LZ and LM317T only) |
| M.2 key B pin use | unconfirmed | pin numbers are the specification's (through KiCad's symbol); which card pins carry W_DISABLE2# (26), WoWWAN# (23), DPR (25) and audio (20, 22, 24, 28) is from memory of the specification and of Quectel's card manuals, and varies by card |
| Mini-DIN-8 | unconfirmed | none found in the search; hand-fitted. Apple serial pin order from memory |
| PMOD header | unconfirmed | Digilent 2x6 pin order and the 200 ohm series resistors from memory of the PMOD specification |
| Pi DSI 22-pin pinout | unconfirmed | from memory |
| R 0R24 | unconfirmed | not looked up |
| R 0R5 1W | unconfirmed | 0.5 ohm sense resistor, not looked up |
| R 100R (bus tap) | unconfirmed | series value is our choice, not from a reference design |
| R 100mR (shunt) | unconfirmed | chosen for 50 mV at 0.5 A against the INA3221's 163.8 mV range (from memory of the data sheet) |
| R 10mR (shunt) | unconfirmed | chosen for 25 mV at 2.5 A against the INA3221's 163.8 mV range (range from memory) |
| R 1R | unconfirmed | not looked up |
| R 20mR | unconfirmed | shunt value estimated for 1 A ports and for the radios |
| R 20mR (shunt) | unconfirmed | our choice: 26 mV at 1.3 A |
| R 33R (SD series) | unconfirmed | our choice |
| R 37R4 | unconfirmed | two in series make the 75 ohm termination and halve the input for the TVP5150's 0.75 V range (data sheet: an attenuator may be needed) |
| R 47k (SD pull-up) | unconfirmed | inside the SD standard's 10k to 100k as remembered |
| R 49R9 | unconfirmed | DP83640 line network from the data sheet's figure 6-3; the jack's own centre-tap parts were not checked against it |
| R 5R1 | unconfirmed | sets the backlight to 0.204 V / 5.1 = 40 mA; panels differ, change to suit |
| R divider | unconfirmed | every level divider ahead of a converter input is an estimate of the chip's output level, not a measurement |
| RCA jack | unconfirmed | a search for RCA found only resistors; hand-fitted, part not chosen |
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
| TRST pull-down | unconfirmed | the DP83640 data sheet gives TRST# an internal pull-up; the 2k2 to ground on it is from memory of TI's guidance |
| USB2514B pin 28 | unconfirmed | pulled low for NON_REM0 = 0 (all ports removable); how the hub reads the same pin as LOCAL_PWR afterwards in the default configuration is not checked |
| USB3320 RVBUS | unconfirmed | 1k as table 5-7 gives for an OTG-capable port; the host-only row was not read |
| USB3320C-EZK-TR | unconfirmed | not at JLCPCB (searches for USB3320, USB3320C and six other 1.8 V ULPI transceivers found nothing): bought elsewhere and supplied or hand-fitted |
| XT60PW-M | unconfirmed | searches for XT60PW-M, XT60-M, XT60PB-M and 'XT60 male' show only female parts (XT60PW-F C428722, XT60U-F C19191801) |
| bulk capacitance | unconfirmed | 2 x 220 uF plus small ceramics at the socket: modem makers ask for a few hundred uF; the figure for any one card was not read |
| card logic levels | unconfirmed | RESET# and FULL_CARD_POWER_OFF# taken as 1.8 V inputs and W_DISABLE# as 3.3 V tolerant, from memory of the M.2 specification; no card's manual was read |
| crystal 14.31818MHz | unconfirmed | no 14.31818 MHz crystal found in the search; load capacitors are a guess |
| crystal 28.63636MHz | unconfirmed | no 28.63636 MHz crystal found in the search; load capacitors are a guess |
| fan header | unconfirmed | 4-pin PC fan order (1 ground, 2 +12 V, 3 tach, 4 PWM) from memory |
| header | unconfirmed | pin headers are not looked up |
| mini-DIN-4 | unconfirmed | no 4-pin mini-DIN socket found in the search; hand-fitted; pin order from memory (1, 2 grounds, 3 luma, 4 chroma) |
| negative rail monitor | unconfirmed | the level shift (resistors to +3V3_AON) and the LM358 difference amplifiers are calculated, not simulated; they need 0.1 % resistors to hold a few percent |
| negative rail switch | unconfirmed | the AO3400A gate drive (a PNP fed from the enable line) is calculated, not simulated |
| optical receiver PLR135 | unconfirmed | PLR135, DLR1111 not found in stock; hand-fitted. Pin order (1 OUT, 2 GND, 3 VCC) is from memory |
| optical transmitter PLT133 | unconfirmed | PLT133, DLT1111 not found in stock; hand-fitted. Pin order (1 IN, 2 VCC, 3 GND) is from memory |
| oscillator 14.31818MHz | unconfirmed | searches for 14.31818MHz and 14.318 found nothing |
| oscillator 50MHz | unconfirmed | searched again: only 50 MHz crystals and two temperature-compensated parts (8132H-50.000ML33DTL C19674255, 785) came up; no plain 3.3 V oscillator found |
| service addresses | unconfirmed | 0x43 (INA3221) and 0x21 (TCA9535) are already claimed by other sheets; the integrator re-addresses or puts this sheet behind a segment switch |
| shunt 100mR | unconfirmed | not looked up; values are estimates for about 0.5 A full scale |
| shunt values | unconfirmed | chosen for an assumed full load on each feed; none of the loads is measured |
| user-bus address | unconfirmed | 0x20 for the working-side TCA9535 assumes nothing else on IO_I2C uses it (the io sheet's map shows it free) |

Two supplier numbers were given for the same part name; the first is the one used:

- SS34: C7420365 is used; the Headers, lights, sensors and receiver sheet named C8678.
