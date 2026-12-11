# FujiMesh: LoRa mesh radio and GNSS for FujiNet (rev 0.1)

Our own board. It joins the FujiNet to the Meshtastic mesh: a Semtech SX1262 LoRa radio (Ebyte
E22-900M22S module, 850-930 MHz, 22 dBm) and a Quectel L76KB-A58 GNSS receiver, with an
ESP32-S3-WROOM-1-N8R8 of its own. It works two ways:

- **Add-on to the FujiNet.** The FujiNet supplies 5 V on the 20-pin connector, holds this board's
  ESP32-S3 in reset (ESP_EN low), and drives the radio and the GNSS itself over the same
  connector: SPI and the LoRa control lines, the GNSS UART, PPS and enable, and I2C, where the ID
  EEPROM tells the FujiNet firmware which services the add-on has.
- **Stand-alone node.** Its own ESP32-S3 runs the mesh firmware, powered from USB-C or a 1S Li-ion
  cell (charged from USB-C), with the power switch on the left edge.

The design note behind it is `research/references/fujinet-radio/fujimesh-design.md` in the
owner's workspace (section 1 and "Pinout as built").

## Source and license

The circuit started from the main board of the **Hackaday Supercon 2025 Communicator badge**
(github.com/Hack-a-Day/2025-Communicator_Badge, folder `hardware/communicator_pcb`, commit
6e923e9, 2026-08-25), published under the MIT license. Its license text is kept beside this file
as `LICENSE-communicator.txt`, as the license asks for copies. About 500 of those badges were built
and used at Supercon 2025, and upstream Meshtastic has a variant for it
(`variants/esp32s3/hackaday-communicator`). No file of the badge is copied here: the circuit was
read from its schematic and written again as data in `tools/make_fujimesh.py`; the board is a new
layout.

The two module footprints and symbols in `fujimesh.pretty` and `fujimesh.kicad_sym` come from
LCSC/EasyEDA by supplier number (easyeda2kicad 1.0.1, C411293 and C2916234), with their 3D model
lines removed, the courtyards redrawn round the pads (0.25 mm), and the L76KB-A58 marked as a
surface-mount part. Every other symbol and footprint is KiCad's own library.

## Changes from the Communicator board

Kept:
- ESP32-S3-WROOM-1 with the Communicator's radio pin map (SCK IO8, MISO IO9, MOSI IO3, NSS IO17,
  RESET IO18, DIO1 IO16, BUSY IO15; RF switch IO10), I2C on IO47/IO14 with 5.1k pull-ups, the
  active-low LED on IO1, EN pull-up and RESET button, USB-C to the module's own USB (IO19/IO20)
  with 5.1k CC pull-downs. The Meshtastic variant's pin map therefore still applies.
- MCP73831-2 charger (2k: 500 mA) with its charge LED, the P-channel FET that lets the cell take
  over when no 5 V is present, the AP2112K-3.3 regulator with its enable on a slide switch
  (100k pull-up, the switch grounds it), the Schottky diode from VBUS.

Replaced:
- Radio module: Seeed Wio-SX1262-N (JLCPCB has none) by the Ebyte E22-900M22S (C411293), an
  SX1262 with TCXO (DIO3, 1.8 V, as the Meshtastic variant sets). The E22 has separate TX and RX
  switch inputs: TXEN is wired to DIO2 (the SX1262 drives it while transmitting) and RXEN is driven
  from IO10, the Communicator's RF switch pin. 10k pull-up on NSS.
- Edge SMA and the pi attenuator with its bypass jumper (JP1, R4, R6, R16): a U.FL connector
  straight on the module's antenna pad, through a 0.37 mm line (about 50 ohm over the In1 ground
  plane on JLCPCB's JLC04161H-7628 stack, by the Hammerstad-Jensen formula in the generator).
- P-FET gate: from VBUS alone to the higher of VBUS and the FujiNet's 5 V (BAT54C, 100k down), so
  the cell is cut off whenever either supply is present.
- DMG2305 by AO3401A (JLCPCB basic part), 1N5819WS by B5819W, 0603 passives by 0402 where
  JLCPCB has basic parts, the Communicator's sidemount LED by a 0603 LED, its slide switch by the
  Shouhan MSK12C02, its JST PH SMD socket (2 in stock) by the side-entry through-hole S2B-PH-K-S.

Added:
- Quectel L76KB-A58 GNSS (C2916234) on its own ME6211C33 regulator, enabled by GNSS_EN (IO4, and
  pin 18 of the connector; 100k pull-down, so the GNSS is off until asked for). V_BCKP from +3V3
  for hot starts. UART on IO5 (to the module) and IO6 (from it), PPS on IO7. U.FL for the antenna
  with an active-antenna feed from VDD_RF through 10 ohm and 47 nH, as in Quectel's L76 reference
  design. WAKE_UP, RESET_N, ANTON and SET are left open: the L76 series hardware design says to
  leave unused pins open; the L76K's own document was not found, so this is unconfirmed for it.
- Second 5 V input from the FujiNet (connector pin 1) through its own B5819W.
- M24C02 ID EEPROM (address 0x50, write control tied low).
- Battery voltage on IO2 (ADC1): VBAT halved by 2 x 100k, 100 nF.
- BOOT button on IO0 (the Communicator had a test pad), 1 uF on EN, test pads for TXD0/RXD0.
- The 20-pin connector to the FujiNet (below).

Removed: the keyboard matrix and its TCA8418 controller, the display connector and its backlight
transistor, the SAO and the two expansion headers, the battery mock-up.

## The 20-pin connector

2x10 header, 2.54 mm, odd pins in one row (pin 1 square):

| Pin | Signal | Pin | Signal |
| --- | --- | --- | --- |
| 1 | +5 V in (to VSYS through a B5819W) | 2 | HOST_3V3 (open; a DNP 0R joins it to +3V3) |
| 3 | GND | 4 | ESP_EN (pull low: holds this board's ESP32-S3 in reset) |
| 5 | SCK | 6 | GND |
| 7 | MOSI | 8 | MISO |
| 9 | LORA_CS (10k pull-up) | 10 | LORA_BUSY |
| 11 | LORA_DIO1 | 12 | LORA_RST |
| 13 | LORA_RXEN | 14 | GND |
| 15 | GNSS_TX (from the module) | 16 | GNSS_RX (to the module) |
| 17 | GNSS_PPS | 18 | GNSS_EN (100k pull-down) |
| 19 | I2C_SDA (5.1k pull-up) | 20 | I2C_SCL (5.1k pull-up) |

Firmware on either side should leave GNSS_RX low or as an input while the GNSS is switched off,
so the UART does not feed the unpowered module.

## Files and how they are made

Everything is generated by `tools/make_fujimesh.py`, which holds the circuit as data:

    python3 tools/make_fujimesh.py sch    hardware/fujimesh/fujimesh.kicad_sch
    python3 tools/route_fujimesh.py --jar <freerouting-2.6.0.jar> --host wetlab    # writes fujimesh.ses
    python3 tools/make_fujimesh.py pcb    hardware/fujimesh/fujimesh.kicad_pcb    # placed + session read back
    python3 tools/make_fujimesh.py fab    hardware/fujimesh/fujimesh.kicad_pcb    # fab/: Gerbers, drill, BOM, CPL
    kicad-cli sch export netlist -o <net> hardware/fujimesh/fujimesh.kicad_sch
    python3 tools/make_fujimesh.py compare <net> hardware/fujimesh/fujimesh.kicad_pcb
    python3 tools/make_fujimesh.py rotcheck <cache folder>                       # placement turns against JLCPCB
    python3 tools/make_fujimesh.py render <folder>                               # schematic and board pictures

Only `route_fujimesh.py` needs Java and Freerouting; its session is kept beside the board, so the
board is rebuilt the same on every run.

### JLCPCB placement

`rotcheck` fetches JLCPCB's own footprint for every supplier number (EasyEDA's, by
easyeda2kicad) and finds the turn and offset that lay each KiCad footprint's pads on it; the
result is the generator's `JLC_CORRECTION` table, which the placement file applies. Pads that the
two libraries number differently are paired by hand in `PAD_MAP` (the TS-1187A's four pads, the
U.FL's two ground pads).

The edits the generator makes to the routed board, besides the session:
- ground vias on a 3 mm grid wherever one fits, never inside a keep-out (the board's and the
  module's own antenna area), and a via or short track for every ground pad whose copper reaches
  no via, hole or inner plane;
- the antenna lines: LoRa leaves pad 21 outward (the pad sits between two ground pads), clears
  pad 22 and turns in to J3; GNSS runs straight from pad 11 to J4;
- footprint silkscreen that reaches within 0.5 mm of the board edge is left off (the USB-C,
  switch and battery connector overhang marks, the module's keep-out lines), so KiCad reports
  those three footprints (J2, J5, U1) as differing from the library copy;
- the board's design rules ask for one thermal spoke per pad, not two: some reflowed 0402 and
  0603 ground pads have room for one only.

## Checks (2026-12-11, KiCad 10.0.8)

- ERC: 0 violations.
- DRC with schematic parity, all severities, zones refilled: 0 errors, 0 unconnected items,
  0 parity issues; 3 warnings, all `lib_footprint_mismatch` for the trimmed silkscreen above.
- Netlist compare (`make_fujimesh.py compare`): 243 pins on 71 nets on both sides, 0 different.
- JLCPCB placement (`rotcheck`) for all 27 supplier numbers.
- Not checked: the RF lines' impedance (computed, not simulated or measured), the GNSS antenna
  bias, current draw, and a built board. Nothing has been ordered.

## Parts (JLCPCB, stock read 2026-12-11)

| Part | LCSC | JLCPCB | Stock | Per board |
| --- | --- | --- | --- | --- |
| ESP32-S3-WROOM-1-N8R8 | C2913201 | extended | 10,531 | 1 |
| Ebyte E22-900M22S | C411293 | extended | 1,306 | 1 |
| Quectel L76KB-A58 | C2916234 | extended | 2,511 | 1 |
| MCP73831T-2ATI/OT | C14879 | extended | 1,860 | 1 |
| AP2112K-3.3TRG1 | C51118 | extended | 12,322 | 1 |
| ME6211C33M5G-N | C82942 | extended | 156,492 | 1 |
| M24C02-RMN6TP | C83836 | extended | 189,281 | 1 |
| BAT54C | C37704 | extended | 390,948 | 1 |
| AO3401A | C15127 | basic | 805,260 | 1 |
| B5819W | C8598 | basic | 1,715,846 | 2 |
| USB-C, HRO TYPE-C-31-M-12 | C165948 | extended | 199,325 | 1 |
| U.FL, Hirose U.FL-R-SMT-1(80) | C88374 | extended | 365,023 | 2 |
| Slide switch, Shouhan MSK12C02 | C431540 | extended | 246,098 | 1 |
| Button, XKB TS-1187A | C318884 | basic | 383,947 | 2 |
| JST S2B-PH-K-S, side entry | C173752 | extended | 121,244 | 1 |
| Header 2x10, 2.54 mm | C5383109 | extended | 5,846 | 1 |
| 47 nH, Murata LQG15HS47NJ02D | C97998 | extended | 35,814 | 1 |
| LED red 0603 | C2286 | basic | 9,701,164 | 2 |
| 10 ohm 0402 | C25077 | basic | 2,369,902 | 1 |
| 1k, 2k, 5.1k, 10k, 100k 0402 | C11702, C4109, C25905, C25744, C25741 | basic | millions | 2, 1, 4, 3, 5 |
| 100 nF, 1 uF 0402; 10 uF 0603 | C1525, C52923, C19702 | basic | millions | 6, 5, 7 |

The 0R (C17168) between HOST_3V3 and +3V3 is not fitted. Test pads are not parts.

## Not confirmed

- The L76KB-A58 pin use: taken from Quectel's L76 series hardware design (unused pins open,
  VDD_RF through 10 ohm and 47 nH to the antenna); the L76K's own document was not found.
- The active antenna feed is always on: a passive antenna with a DC short would load VDD_RF.
- The AP2112K's 600 mA with Wi-Fi, 22 dBm LoRa transmit and the GNSS all at once.
- Which way the header meets the FujiNet: it stands on the top side here.
