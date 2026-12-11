#!/usr/bin/env python3
"""Build fujinet-kim1, our own FujiNet for the KIM-1, as a KiCad project: schematic and board,
both from the one description of the circuit in this file.

usage: make_fujinet_kim1.py sch     hardware/fujinet-kim1/fujinet-kim1.kicad_sch
       make_fujinet_kim1.py placed  hardware/fujinet-kim1/fujinet-kim1.kicad_pcb   (placed, not routed: input to the router)
       make_fujinet_kim1.py pcb     hardware/fujinet-kim1/fujinet-kim1.kicad_pcb   (placed and routed from fujinet-kim1.ses)
       make_fujinet_kim1.py bom     hardware/fujinet-kim1/fujinet-kim1-bom.csv
       make_fujinet_kim1.py fab     hardware/fujinet-kim1/fujinet-kim1.kicad_pcb   (JLCPCB files in hardware/fujinet-kim1/fab)
       make_fujinet_kim1.py compare <netlist exported from the schematic> hardware/fujinet-kim1/fujinet-kim1.kicad_pcb
       make_fujinet_kim1.py render  <output folder>

This revision is the teletype, the cassette and the expansion card. The FujiNet is the KIM-1 monitor's
teletype on the application connector, in the monitor's 20 mA current loops (KIM-1 User Manual,
figure 3.5 and appendix A), run by an ESP32-S3 module (8 MB flash, 8 MB PSRAM):

  - keyboard loop (A-R KBD_R, +5 V through the KIM's R49 150 ohm, to A-T TTY KBD, the base of the
    KIM's Q7): the photo-transistor of U4 closes the loop for a mark. Its LED is driven from IO17
    (TXD) through R2.
  - printer loop (A-S PTR_R, +5 V through the KIM's R48 150 ohm, to A-U PTR, the KIM's open-collector
    7438 U26C): the loop current lights U3's LED; U3's photo-transistor pulls IO18 (RXD) up to
    3.3 V against R1, so a mark reads high.
  - the KB/TTY strap (A-21 to A-V) is JP2, a solder jumper made closed. DECODE ENABLE (A-K) is
    pulled to ground by R7 (1K), the User Manual's strap, and driven by the card's RP2354B
    (GPIO27) from AB13-AB15 while its firmware runs (docs/fujinet-kim1-card.md).
  - power: the KIM-1 takes its supply only through its application connector (User Manual
    figure 2.2: +5 V on A-A, ground on A-1, +12 V on A-N for its cassette receiver), and this
    board covers that connector, so the supply's leads go to J5, a screw terminal wired to those
    three contacts. The board runs from that +5 V or the USB-C port, each through a Schottky
    diode, to an AMS1117-3.3. The USB-C port is the ESP32-S3's own USB (programming and a console), with
    BOOT (IO0) and RESET (EN) buttons.

The expansion card, on the expansion connector (J3): an RP2354B (2 MB of flash in its package)
on the 6502's buses serves 32 KB of RAM, the loader ROM, the mailbox registers and an 8 KB bank
window onto an 8 GB eMMC (FORESEE FEMDRW008G-88A39), which it runs as a 4-bit eMMC host in PIO.
Its address map is docs/fujinet-kim1-card.md. Its core supply is its own switching regulator
(L1), its clock a 12 MHz crystal (Y1), and it is programmed over SWD (J4). Its UART goes to the
ESP32-S3 (IO4, IO5).

The board stands at the KIM-1's application edge: J1 is a straight 44-contact 3.96 mm edge slot
along its bottom edge, and the KIM-1's fingers go into it with its component side (contacts
1-22) toward the board's top. Seen from the front, contact 1 is on the right, so the expansion
connector, 159.0 mm along the same KIM edge (Eduardo Casino's KIM-1 replica board, P1 and P2),
is to the right, and J3 takes it there: one board spans both connectors. The left part of this
board holds the power entry and the cassette stage.

The cassette (User Manual chapter 2 and Appendix E): the FujiNet records what the monitor's DUMP
(1800) sends and plays tapes into its LOAD (1873). Record: AUDIO OUT HIGH (A-P) through C31 onto
an LM311 (U8, on V5) biased at 1.65 V against 1.49 V, its open collector on IO6. Play: IO7 through
a 1k/1k divider and C33 onto AUDIO IN (A-L), about 0.8 V either side.

Symbols and footprints are KiCad's, except the edge slot's footprint, kept in
hardware/fujinet-kim1/fujinet-kim1.pretty and drawn from the maker's drawing (Wingtat KSD xxx ME,
LCSC C5242040), and the eMMC's symbol, kept in hardware/fujinet-kim1/fujinet-kim1.kicad_sym with
its balls from the part's data sheet (FORESEE FEMDRW008G-88A39, table 2). Every output is the
same bytes on every run."""
import csv, io, json, math, os, re, subprocess, sys, uuid

SYMS = "/usr/share/kicad/symbols"
FPS = "/usr/share/kicad/footprints"
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
NS = uuid.UUID("5e7a1850-0000-4000-8000-6b696d316e74")
NAME = "fujinet-kim1"
TITLE = "fujinet-kim1: FujiNet for the KIM-1, teletype, cassette and expansion card"
REV = "0.3"
NC = None

# ------------------------------------------------------------------------------------------
# Supplier numbers, as found on LCSC/JLCPCB on 2026-12-11 (stock is what the search showed that day)
# ------------------------------------------------------------------------------------------
LCSC = {
    "ESP32-S3-WROOM-1-N8R8": ("C2913201", "extended", 10531),
    "EL817S1(C)(TU)-F":  ("C2912100", "extended", 487863),
    "KSD44MEP03BK":      ("C5242040", "extended", 78),       # Wingtat 44P 3.96 mm edge slot, straight, middle ears
    "AMS1117-3.3":       ("C6186",   "basic",    784846),
    "B5819W":            ("C8598",   "basic",    1715837),
    "USBLC6-2SC6":       ("C2827654", "extended", 174942),
    "USB-C":             ("C165948", "extended", 199320),    # HRO TYPE-C-31-M-12
    "TS-1187A":          ("C318884", "basic",    341676),
    "10k":               ("C25744",  "basic",    31971775),
    "5k1":               ("C25905",  "basic",    5634908),
    "150":               ("C25082",  "extended", 488730),    # 0402 1 %
    "100n":              ("C1525",   "basic",    36793446),
    "1u":                ("C52923",  "basic",    12895267),
    "10u":               ("C15850",  "basic",    8564694),   # 0805 25 V
    "22u":               ("C45783",  "basic",    4256282),   # 0805 25 V
    "RP2354B":           ("C39843328", "extended", 7495),
    "FEMDRW008G-88A39":  ("C3249966", "extended", 878),
    "X322512MSB4SI":     ("C9002",   "basic",    307559),    # 12 MHz, 20 pF load
    "CKCS201610-3.3uH/M": ("C5120855", "extended", 1829),    # 3.3 uH 0.88 A, 2.0 x 1.6 mm
    "33p":               ("C1562",   "basic",    1629050),
    "4u7":               ("C23733",  "basic",    3637651),   # 0402 10 V
    "1k":                ("C11702",  "basic",    24024622),
    "2u2":               ("C12530",  "basic",    3064254),   # 0402 6.3 V
    "33":                ("C25105",  "basic",    4978034),
    "8k2":               ("C25924",  "extended", 94300),
    "LM311DR":           ("C12597",  "extended", None),     # TI, SOIC-8; JLCPCB's page showed no stock figure
    "KF301-5.0-3P":      ("C474882", "extended", None),     # Cixi Kefa 3-way screw terminal, 5.0 mm; no stock figure
}
FIT_UNCHECKED = {   # the number is confirmed; the KiCad footprint has not been checked against the maker's drawing
    "EL817S1(C)(TU)-F": "KiCad's SMDIP-4_W9.53mm; LCSC links another maker's PC817 data sheet for this part",
    "TS-1187A": "",
    "CKCS201610-3.3uH/M": "the RP2350 hardware design guide names Abracon's AOTA-B201610S3R3-101-T for the core "
                          "regulator; this Cenker part (KiCad's L_Cenker_CKCS201610) has its size and value, not its "
                          "guide-checked layout",
    "FEMDRW008G-88A39": "KiCad's LFBGA-153_11.5x13mm_Layout14x14_P0.5mm; escaping its inner balls on two layers is not checked",
    "KF301-5.0-3P": "KiCad's Phoenix MKDS-1,5-3 5.00 mm footprint",
}
UNCONFIRMED = {}

# ------------------------------------------------------------------------------------------
# The circuit
# ------------------------------------------------------------------------------------------
PARTS = []      # (ref, symbol, value, footprint, {pin name or number: net}, placement, bom key)

def part(ref, sym, value, fp, pins, bom=None, **place):
    PARTS.append((ref, sym, value, fp, pins, place, bom if bom is not None else value))

R0402 = "Resistor_SMD:R_0402_1005Metric"
R0603 = "Resistor_SMD:R_0603_1608Metric"
C0402 = "Capacitor_SMD:C_0402_1005Metric"
C0805 = "Capacitor_SMD:C_0805_2012Metric"
ESP_FP = "RF_Module:ESP32-S3-WROOM-1"
EDGE_FP = NAME + ":KIM1_EdgeSlot_44P_3.96mm_KSD44MEP03BK"
OPTO_FP = "Package_DIP:SMDIP-4_W9.53mm"
JUMPER_FP = "Jumper:SolderJumper-2_P1.3mm_Bridged_RoundedPad1.0x1.5mm"
BUTTON_FP = "Button_Switch_SMD:SW_Push_1P1T_XKB_TS-1187A"

BOARD_W, BOARD_H = 280.0, 72.0
ORIGIN = (100.0, 50.0)
EDGE_X, EDGE_Y = 60.0, BOARD_H - 7.5                # J1's center: between its two rows
EXP_DX = 159.0                                      # J3 from J1 along the KIM-1's edge (Casino's replica, P1 to P2)
EDGE_PITCH = 3.96

LETTERS = "ABCDEFHJKLMNPRSTUVWXYZ"                    # the KIM's lettered contacts (no G, I, O, Q)
def edge_pin(c):
    """The socket's pad for a KIM contact: 1-22, then A-Z as 23-44 (the kim1-application port's order)."""
    return str(c) if isinstance(c, int) else str(23 + LETTERS.index(c))
def edge_x(c, dx=0.0):
    """Where a contact sits along J1 (J3 with dx=EXP_DX) on the board: contact 1 (and A) on the right."""
    i = c - 1 if isinstance(c, int) else LETTERS.index(c)
    return EDGE_X + dx + 41.58 - i * EDGE_PITCH

# --- J1: the KIM-1's application connector (User Manual, appendix A / figure 3.5) ---
APP = {1: "GND", 21: "KBTTY_A21", "A": "VKIM", "K": "DECEN", "L": "AUDIN", "N": "V12", "P": "AUD_H",
       "R": "KBD_R", "S": "PTR_R", "T": "TTY_KBD", "U": "PTR", "V": "KBTTY_V"}
edge = {str(k): NC for k in range(1, 45)}
for c, net in APP.items(): edge[edge_pin(c)] = net
part("J1", "Connector_Generic:Conn_02x22_Top_Bottom", "KIM-1 APPLICATION", EDGE_FP, edge, bom="KSD44MEP03BK",
     slot=(EDGE_X, EDGE_Y))

# --- the straps the KIM-1 needs on this connector: DECODE ENABLE held low by R7 (the card drives it) ---
part("R7", "Device:R", "1k", R0402, {"1": "DECEN", "2": "GND"}, at=(edge_x("K"), 55.0, 0))
part("JP2", "Jumper:SolderJumper_2_Bridged", "KB/TTY", JUMPER_FP, {"1": "KBTTY_A21", "2": "KBTTY_V"}, bom="",
     at=((edge_x(21) + edge_x("V")) / 2, 55.0, 0))

# --- the ESP32-S3 (antenna at the top edge) ---
esp = {n: NC for n in ["IO4", "IO5", "IO6", "IO7", "IO15", "IO16", "IO8", "IO3", "IO46", "IO9", "IO10", "IO11",
                       "IO12", "IO13", "IO14", "IO21", "IO47", "IO48", "IO45", "IO35", "IO36", "IO37", "IO38",
                       "IO39", "IO40", "IO41", "IO42", "RXD0", "TXD0", "IO2", "IO1"]}
esp.update({"GND": "GND", "3V3": "+3V3", "EN": "EN", "IO17": "TTY_TXD", "IO18": "TTY_RXD", "IO0": "IO0",
            "USB_D-": "USB_CDM", "USB_D+": "USB_CDP", "IO4": "RP_TX", "IO5": "RP_RX", "IO6": "TAPE_RX",
            "IO7": "TAPE_TX"})
part("U1", "RF_Module:ESP32-S3-WROOM-1", "ESP32-S3-WROOM-1-N8R8", ESP_FP, esp, edge=("top", 90.0))
part("R3", "Device:R", "10k", R0402, {"1": "+3V3", "2": "EN"}, near=("U1", "3", 3.0))
part("C3", "Device:C", "1u", C0402, {"1": "EN", "2": "GND"}, near=("U1", "3", 4.5))
part("R4", "Device:R", "10k", R0402, {"1": "+3V3", "2": "IO0"}, near=("U1", "27", 3.0))
part("C4", "Device:C", "100n", C0402, {"1": "+3V3", "2": "GND"}, near=("U1", "2", 2.5))
part("C5", "Device:C", "10u", C0805, {"1": "+3V3", "2": "GND"}, near=("U1", "2", 5.0))
part("SW1", "Switch:SW_Push", "BOOT", BUTTON_FP, {"1": "IO0", "2": "GND"}, bom="TS-1187A", at=(58.0, 8.0, 0))
part("SW2", "Switch:SW_Push", "RESET", BUTTON_FP, {"1": "EN", "2": "GND"}, bom="TS-1187A", at=(58.0, 18.0, 0))

# --- the two loops ---
part("U3", "Isolator:PC817", "EL817S1(C)(TU)-F", OPTO_FP, {"1": "PTR_R", "2": "PTR", "3": "TTY_RXD", "4": "+3V3"},
     at=((edge_x("S") + edge_x("U")) / 2, 45.0, 0))
part("U4", "Isolator:PC817", "EL817S1(C)(TU)-F", OPTO_FP, {"1": "TXD_LED", "2": "GND", "3": "TTY_KBD", "4": "KBD_R"},
     at=((edge_x("R") + edge_x("T")) / 2 + 12.0, 45.0, 0))
part("R1", "Device:R", "10k", R0402, {"1": "TTY_RXD", "2": "GND"}, near=("U3", "3", 3.0))
part("R2", "Device:R", "150", R0402, {"1": "TTY_TXD", "2": "TXD_LED"}, near=("U4", "1", 3.0))

# --- power: the KIM's +5 V or USB-C, through Schottky diodes, to 3.3 V ---
part("J2", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C", "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12",
     {"GND": "GND", "VBUS": "VBUS", "CC1": "CC1", "CC2": "CC2", "D+": "USB_CDP", "D-": "USB_CDM",
      "SBU1": NC, "SBU2": NC, "SHIELD": "GND"}, edge=("right", 22.0))
part("U5", "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6", "Package_TO_SOT_SMD:SOT-23-6",
     {"I/O1": "USB_CDP", "I/O2": "USB_CDM", "GND": "GND", "VBUS": "VBUS"}, at=(104.0, 34.0, 0))
part("D1", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "VKIM", "K": "V5"}, at=(96.0, 48.0, 0))
part("D2", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "VBUS", "K": "V5"}, at=(112.0, 42.0, 90))
part("U2", "Regulator_Linear:AMS1117-3.3", "AMS1117-3.3", "Package_TO_SOT_SMD:SOT-223-3_TabPin2",
     {"VI": "V5", "VO": "+3V3", "GND": "GND"}, at=(104.0, 50.0, 0))
part("C1", "Device:C", "10u", C0805, {"1": "V5", "2": "GND"}, near=("U2", "3", 3.0))
part("C2", "Device:C", "22u", C0805, {"1": "+3V3", "2": "GND"}, near=("U2", "2", 3.5))
part("R5", "Device:R", "5k1", R0402, {"1": "CC1", "2": "GND"}, near=("J2", "A5", 3.0))
part("R6", "Device:R", "5k1", R0402, {"1": "CC2", "2": "GND"}, near=("J2", "B5", 3.0))

# --- the power entry: the KIM-1's supply (User Manual figure 2.2), its leads moved here from the
#     KIM's connector: ground to A-1, +5 V to A-A, +12 V to A-N ---
part("J5", "Connector:Screw_Terminal_01x03", "KIM-1 SUPPLY", "TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-3_1x03_P5.00mm_Horizontal",
     {"1": "GND", "2": "VKIM", "3": "V12"}, bom="KF301-5.0-3P", edge=("left", 26.0))

# --- the cassette: record (the KIM's DUMP into the FujiNet) and play (the FujiNet into the KIM's LOAD) ---
# AUDIO OUT HIGH (A-P, about 1 V either side of ground) through C31 onto CMP_IN, held at 1.65 V by
# R16/R17; U8, an LM311 on V5, against CMP_REF (1.49 V, R18/R19); its open collector on TAPE_RX
# (IO6) against R20.
part("U8", "Comparator:LM311", "LM311DR", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
     {"1": "GND", "2": "CMP_IN", "3": "CMP_REF", "4": "GND", "5": NC, "6": NC, "7": "TAPE_RX", "8": "V5"},
     at=(30.0, 14.0, 0))
part("C31", "Device:C", "1u", C0402, {"1": "AUD_H", "2": "CMP_IN"}, near=("U8", "2", 3.0))
part("R16", "Device:R", "10k", R0402, {"1": "+3V3", "2": "CMP_IN"}, near=("U8", "2", 5.0))
part("R17", "Device:R", "10k", R0402, {"1": "CMP_IN", "2": "GND"}, near=("U8", "2", 7.0))
part("R18", "Device:R", "10k", R0402, {"1": "+3V3", "2": "CMP_REF"}, near=("U8", "3", 3.0))
part("R19", "Device:R", "8k2", R0402, {"1": "CMP_REF", "2": "GND"}, near=("U8", "3", 5.0))
part("R20", "Device:R", "10k", R0402, {"1": "+3V3", "2": "TAPE_RX"}, near=("U8", "7", 3.0))
part("C32", "Device:C", "100n", C0402, {"1": "V5", "2": "GND"}, near=("U8", "8", 3.0))
# TAPE_TX (IO7) through R21/R22 (1.65 V from 3.3 V: about 0.8 V either side, the level of the
# KIM-1's own AUDIO OUT HIGH, "1 volt peak", that it loads from) and C33 onto AUDIO IN (A-L)
part("R21", "Device:R", "1k", R0402, {"1": "TAPE_TX", "2": "TAPE_DIV"}, at=(30.0, 26.0, 0))
part("R22", "Device:R", "1k", R0402, {"1": "TAPE_DIV", "2": "GND"}, near=("R21", "2", 2.0))
part("C33", "Device:C", "1u", C0402, {"1": "TAPE_DIV", "2": "AUDIN"}, near=("R21", "2", 3.5))

# --- the expansion card: J3 on the KIM-1's expansion connector (User Manual, figure 3.10) ---
EXP = {7: "/RES", 21: "VKIM", 22: "GND", "U": "PHI2", "V": "R/W"}
for i in range(8): EXP[8 + i] = "D%d" % (7 - i)
for i in range(16): EXP[LETTERS[i]] = "A%d" % i
exp = {str(k): NC for k in range(1, 45)}
for c, net in EXP.items(): exp[edge_pin(c)] = net
part("J3", "Connector_Generic:Conn_02x22_Top_Bottom", "KIM-1 EXPANSION", EDGE_FP, exp, bom="KSD44MEP03BK",
     slot=(EDGE_X + EXP_DX, EDGE_Y))

# the RP2354B: pins by pad number (rp2350.h, the RP2350 datasheet's QFN-80 pinout)
RP_GPIO_PAD = [77, 78, 79, 80, 1, 2, 3, 4, 6, 7, 8, 9, 11, 12, 13, 14, 16, 17, 18, 19, 20, 21, 22, 23, 25, 26, 27, 28,
               36, 37, 38, 39, 40, 42, 43, 44, 45, 46, 47, 48, 49, 52, 53, 54, 55, 56, 57, 58]
rp = {str(n): NC for n in range(1, 82)}
for n in (5, 15, 24, 29, 41, 50, 60, 76, 59, 64, 68, 69): rp[str(n)] = "+3V3"      # IOVDD, ADC_AVDD, VREG_VIN, USB_OTP_VDD, QSPI_IOVDD
for n in (10, 32, 51, 65): rp[str(n)] = "+1V1"                                    # DVDD, VREG_FB
rp.update({"81": "GND", "62": "GND", "61": "VREG_AVDD", "63": "VREG_LX", "30": "XIN", "31": "XOUT_R",
           "33": "SWCLK", "34": "SWDIO"})
GP = {**{i: "D%d" % i for i in range(8)}, **{8 + i: "A%d" % i for i in range(16)}, 24: "PHI2", 25: "R/W",
      26: "/RES", 27: "DECEN", 30: "EMMC_CLK", 31: "EMMC_CMD", 32: "EMMC_DAT0", 33: "EMMC_DAT1", 34: "EMMC_DAT2",
      35: "EMMC_DAT3", 36: "EMMC_RST", 44: "RP_TX", 45: "RP_RX"}
for g, net in GP.items(): rp[str(RP_GPIO_PAD[g])] = net
CARD_X, CARD_Y = 200.0, 30.0
part("U6", "MCU_RaspberryPi:RP2354B", "RP2354B", "Package_DFN_QFN:QFN-80-1EP_10x10mm_P0.4mm_EP3.4x3.4mm_ThermalVias", rp,
     at=(CARD_X, CARD_Y, 0))
for i, pad in enumerate((5, 15, 24, 29, 41, 50, 60, 76)):
    part("C%d" % (10 + i), "Device:C", "100n", C0402, {"1": "+3V3", "2": "GND"}, near=("U6", str(pad), 1.6))
for i, pad in enumerate((10, 32, 51)):
    part("C%d" % (18 + i), "Device:C", "100n", C0402, {"1": "+1V1", "2": "GND"}, near=("U6", str(pad), 1.6))
part("L1", "Device:L", "3.3uH", "Inductor_SMD:L_Cenker_CKCS201610", {"1": "VREG_LX", "2": "+1V1"}, bom="CKCS201610-3.3uH/M",
     near=("U6", "63", 2.5))
part("C21", "Device:C", "4u7", C0402, {"1": "+3V3", "2": "GND"}, near=("U6", "64", 2.0))
part("C22", "Device:C", "4u7", C0402, {"1": "+1V1", "2": "GND"}, near=("U6", "65", 3.0))
part("R8", "Device:R", "33", R0402, {"1": "+3V3", "2": "VREG_AVDD"}, near=("U6", "61", 2.5))
part("C23", "Device:C", "4u7", C0402, {"1": "VREG_AVDD", "2": "GND"}, near=("U6", "61", 4.0))
part("Y1", "Device:Crystal_GND24", "12MHz", "Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm",
     {"1": "XIN", "3": "XOUT", "2": "GND", "4": "GND"}, bom="X322512MSB4SI", near=("U6", "30", 4.0))
part("R9", "Device:R", "1k", R0402, {"1": "XOUT_R", "2": "XOUT"}, near=("U6", "31", 2.0))
part("C24", "Device:C", "33p", C0402, {"1": "XIN", "2": "GND"}, near=("Y1", "1", 2.0))
part("C25", "Device:C", "33p", C0402, {"1": "XOUT", "2": "GND"}, near=("Y1", "3", 2.0))
part("J4", "Connector_Generic:Conn_01x03", "SWD", "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical",
     {"1": "SWCLK", "2": "GND", "3": "SWDIO"}, bom="", at=(CARD_X - 22.0, 12.0, 0))

# the eMMC: its balls (FORESEE FEMDRW008G-88A39 data sheet, table 2) on the project's own symbol
emmc = {"CLK": "EMMC_CLK", "CMD": "EMMC_CMD", "DAT0": "EMMC_DAT0", "DAT1": "EMMC_DAT1", "DAT2": "EMMC_DAT2",
        "DAT3": "EMMC_DAT3", "DAT4": NC, "DAT5": NC, "DAT6": NC, "DAT7": NC, "RSTN": "EMMC_RST", "DS": NC,
        "VCC": "+3V3", "VCCQ": "+3V3", "VDDI": "EMMC_VDDI", "VSS": "GND"}
part("U7", NAME + ":eMMC_FBGA153", "FEMDRW008G-88A39", "Package_BGA:LFBGA-153_11.5x13mm_Layout14x14_P0.5mm", emmc,
     at=(CARD_X + 32.0, CARD_Y, 0))
part("C26", "Device:C", "1u", C0402, {"1": "EMMC_VDDI", "2": "GND"}, near=("U7", "C2", 2.0))
part("C27", "Device:C", "10u", C0805, {"1": "+3V3", "2": "GND"}, near=("U7", "J10", 3.0))
part("C28", "Device:C", "100n", C0402, {"1": "+3V3", "2": "GND"}, near=("U7", "K9", 2.0))
part("C29", "Device:C", "2u2", C0402, {"1": "+3V3", "2": "GND"}, near=("U7", "P5", 2.0))
part("C30", "Device:C", "100n", C0402, {"1": "+3V3", "2": "GND"}, near=("U7", "M4", 2.0))
for i, net in enumerate(("EMMC_CMD", "EMMC_DAT0", "EMMC_DAT1", "EMMC_DAT2", "EMMC_DAT3", "EMMC_RST")):
    part("R%d" % (10 + i), "Device:R", "10k", R0402, {"1": "+3V3", "2": net},
         near=("U7", {"EMMC_CMD": "M5", "EMMC_DAT0": "A3", "EMMC_DAT1": "A4", "EMMC_DAT2": "A5", "EMMC_DAT3": "B2",
                      "EMMC_RST": "K5"}[net], 2.5))

POWER_FLAGS = ["GND", "VKIM", "VBUS", "V5", "+1V1", "VREG_AVDD", "V12"]
POWER_NETS = ["+3V3", "V5", "VKIM", "VBUS", "GND", "+1V1", "V12"]

# --- routing: net classes (width, clearance, via diameter, via drill) ---
CLASSES = {"Default": (0.2, 0.15, 0.6, 0.3), "Power": (0.4, 0.15, 0.6, 0.3)}
CLASS_OF = {n: "Power" for n in POWER_NETS}
SES = os.path.join(ROOT, "hardware", NAME, NAME + ".ses")
# JLCPCB's capabilities (jlcpcb.com/capabilities/pcb-capabilities, read 2026-12-11): 2-layer via
# 0.15 mm hole / 0.25 mm diameter, 0.2 mm the preferred least hole (the ESP32-S3 module's ground pad
# has 0.2 mm holes); trace/space 0.127 mm here, routed edge to copper 0.3 mm. The board's own
# classes stay wider (see CLASSES).
JLC_2LAYER = {"min_clearance": 0.127, "min_track_width": 0.127, "min_via_diameter": 0.4,
              "min_through_hole_diameter": 0.2, "min_via_annular_width": 0.1, "min_copper_edge_clearance": 0.3,
              "min_hole_clearance": 0.25, "min_hole_to_hole": 0.5}
STITCH = 5.0

# ------------------------------------------------------------------------------------------
# The edge slot's footprint
# ------------------------------------------------------------------------------------------
# Wingtat KSD xxx ME x xx BK (LCSC C5242040 for 44 contacts), the maker's drawing "KS D xxx ME x xx
# xx": two rows of contacts 3.96 mm apart along the slot and 5.08 mm apart across it (section
# A-A), holes 1.50 mm (recommended P.C.B. layout), two mounting ears with 3.50 mm holes 102.43 mm
# apart (dimension B for 44 contacts), body 108.86 mm (A) by 10.00 mm. Pads 1-22 are the row
# that meets the card's contacts 1-22 (the KIM-1's component side), 23-44 the other row (A-Z);
# contact 1 is at the +x end.
SLOT = {"pitch": EDGE_PITCH, "rows": 5.08, "drill": 1.5, "pad": 2.3, "ear_drill": 3.5, "ears": 102.43,
        "body": (108.86, 10.0)}

def edge_slot_footprint(path):
    s = SLOT
    name = EDGE_FP.split(":")[1]
    k = [0]
    def uid():
        k[0] += 1
        return Q(str(uuid.uuid5(NS, "slot fp %d" % k[0])))
    bw, bh = s["body"][0] / 2, s["body"][1] / 2
    fp = ["footprint", Q(name), ["version", "20240108"], ["generator", Q("fujibench")], ["layer", Q("F.Cu")],
          ["descr", Q("Wingtat KSD44MEP03BK: 44 contact 3.96 mm card edge slot, straight, middle mounting ears "
                      "(LCSC C5242040); from the maker's drawing KS D xxx ME x xx xx")],
          ["tags", Q("card edge slot 3.96mm KIM-1")], ["attr", "through_hole"],
          ["property", Q("Reference"), Q("REF**"), ["at", "0", num(-bh - 1.5), "0"], ["layer", Q("F.SilkS")], ["uuid", uid()],
           ["effects", ["font", ["size", "1", "1"], ["thickness", "0.15"]]]],
          ["property", Q("Value"), Q(name), ["at", "0", num(bh + 1.5), "0"], ["layer", Q("F.Fab")], ["uuid", uid()],
           ["effects", ["font", ["size", "1", "1"], ["thickness", "0.15"]]]]]
    def line(layer, a, b, w):
        fp.append(["fp_line", ["start", num(a[0]), num(a[1])], ["end", num(b[0]), num(b[1])],
                   ["stroke", ["width", w], ["type", "solid"]], ["layer", Q(layer)], ["uuid", uid()]])
    def rect(layer, x0, y0, x1, y1, w):
        for a, b in (((x0, y0), (x1, y0)), ((x1, y0), (x1, y1)), ((x1, y1), (x0, y1)), ((x0, y1), (x0, y0))):
            line(layer, a, b, w)
    rect("F.Fab", -bw, -bh, bw, bh, "0.1")
    rect("F.SilkS", -bw - 0.12, -bh - 0.12, bw + 0.12, bh + 0.12, "0.12")
    rect("F.CrtYd", -bw - 0.5, -bh - 0.5, bw + 0.5, bh + 0.5, "0.05")
    # contact 1's end marked on the silkscreen, outside the body
    line("F.SilkS", (bw + 0.12, -bh - 0.8), (bw - 2.0, -bh - 0.8), "0.12")
    for i in range(22):
        x = 41.58 - i * s["pitch"]
        for row, n in ((-s["rows"] / 2, str(i + 1)), (s["rows"] / 2, str(23 + i))):
            fp.append(["pad", Q(n), "thru_hole", "circle" if n not in ("1", "23") else "rect",
                       ["at", num(x), num(row)], ["size", num(s["pad"]), num(s["pad"])], ["drill", num(s["drill"])],
                       ["layers", Q("*.Cu"), Q("*.Mask")], ["uuid", uid()]])
    for x in (-s["ears"] / 2, s["ears"] / 2):
        fp.append(["pad", Q(""), "np_thru_hole", "circle", ["at", num(x), "0"], ["size", num(s["ear_drill"]), num(s["ear_drill"])],
                   ["drill", num(s["ear_drill"])], ["layers", Q("*.Cu"), Q("*.Mask")], ["uuid", uid()]])
    open(path, "w").write(dump(fp) + "\n")

# ------------------------------------------------------------------------------------------
# Board
# ------------------------------------------------------------------------------------------
def make_board(out, routed=False):
    import pcbnew
    mm = lambda v: pcbnew.FromMM(float(v))
    P = lambda x, y: pcbnew.VECTOR2I(mm(ORIGIN[0] + x), mm(ORIGIN[1] + y))
    nets, resolved = netlist()
    # a pin left unconnected gets the net KiCad's schematic gives it, unconnected-(REF-NAME-PadN), as an update from
    # the schematic would; the name is left out when it is empty, "~" or the same as the number
    for ref, sym, value, fp, pins, place, bom in PARTS:
        names = {num_: name for unit, num_, name, *_ in symbol_pins(symbol_def(sym))}
        for num_, net in list(resolved[ref].items()):
            if net is None:
                nm = names[num_]
                net = "unconnected-(%s-%sPad%s)" % (ref, "" if nm in ("", "~", num_) else nm + "-", num_)
                resolved[ref][num_] = net
                nets.setdefault(net, set()).add((ref, num_))
    board = pcbnew.BOARD()
    board.SetCopperLayerCount(2)
    ds = board.GetDesignSettings()
    ds.m_TrackMinWidth = mm(JLC_2LAYER["min_track_width"]); ds.m_MinClearance = mm(JLC_2LAYER["min_clearance"])
    ds.m_ViasMinSize = mm(JLC_2LAYER["min_via_diameter"]); ds.m_MinThroughDrill = mm(JLC_2LAYER["min_through_hole_diameter"])
    ds.m_ViasMinAnnularWidth = mm(JLC_2LAYER["min_via_annular_width"])
    ds.m_CopperEdgeClearance = mm(JLC_2LAYER["min_copper_edge_clearance"])
    ds.m_HoleClearance = mm(JLC_2LAYER["min_hole_clearance"]); ds.m_HoleToHoleMin = mm(JLC_2LAYER["min_hole_to_hole"])
    netinfo = {}
    for name in sorted(nets):
        n = pcbnew.NETINFO_ITEM(board, name)
        board.Add(n)
        netinfo[name] = n
    ids = [0]
    def stable_id(item):
        ids[0] += 1
        item.SetUuid(pcbnew.KIID(str(uuid.uuid5(NS, "board %d" % ids[0]))))

    # the outline, its corners rounded 2 mm
    R = 2.0
    def seg(a, b):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(P(*a)); s.SetEnd(P(*b))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        board.Add(s)
    W, H = BOARD_W, BOARD_H
    for a, b in (((R, 0), (W - R, 0)), ((W, R), (W, H - R)), ((W - R, H), (R, H)), ((0, H - R), (0, R))):
        seg(a, b)
    for cx, cy, a, b in ((R, R, (0, R), (R, 0)), (W - R, R, (W - R, 0), (W, R)),
                         (W - R, H - R, (W, H - R), (W - R, H)), (R, H - R, (R, H), (0, H - R))):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_ARC)
        d = 0.7071067811865476
        mx = cx + (a[0] + b[0] - 2 * cx) / abs(a[0] + b[0] - 2 * cx) * R * d
        my = cy + (a[1] + b[1] - 2 * cy) / abs(a[1] + b[1] - 2 * cy) * R * d
        s.SetArcGeometry(P(*a), P(mx, my), P(*b))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        board.Add(s)
    outline = [(0, 0), (W, 0), (W, H), (0, H)]

    # the edge slot's footprint, kept in the project's library
    libdir = os.path.join(ROOT, "hardware", NAME, NAME + ".pretty")
    os.makedirs(libdir, exist_ok=True)
    edge_slot_footprint(os.path.join(libdir, EDGE_FP.split(":")[1] + ".kicad_mod"))

    placed, boxes, owners = {}, [], []
    def box_of(fp, margin=0.15):
        fp.BuildCourtyardCaches()
        c = fp.GetCourtyard(pcbnew.F_CrtYd).BBox()
        if c.GetWidth() <= 0: c = fp.GetBoundingBox(False)
        return (pcbnew.ToMM(c.GetLeft()) - margin, pcbnew.ToMM(c.GetTop()) - margin,
                pcbnew.ToMM(c.GetRight()) + margin, pcbnew.ToMM(c.GetBottom()) + margin)
    def clash_with(b):
        return [owners[i] for i, o in enumerate(boxes) if b[0] < o[2] and o[0] < b[2] and b[1] < o[3] and o[1] < b[3]]
    def load(ref, value, fpname, table):
        lib, name = fpname.split(":")
        fp = pcbnew.FootprintLoad(libdir if lib == NAME else "%s/%s.pretty" % (FPS, lib), name)
        if fp is None: sys.exit("%s: footprint %s not found" % (ref, fpname))
        fp.SetReference(ref); fp.SetValue(value)
        fp.SetFPID(pcbnew.LIB_ID(lib, name))
        numbers = {p.GetNumber() for p in fp.Pads()}
        for pnum in table:
            if pnum not in numbers: sys.exit("%s: footprint %s has no pad %s" % (ref, fpname, pnum))
        for p in fp.Pads():
            net = table.get(p.GetNumber())
            if net is not None: p.SetNet(netinfo[net])
        fp.SetPath(pcbnew.KIID_PATH("/" + sym_uuid(ref)))
        board.Add(fp)
        return fp
    def pad_xy(ref, pnum):
        q = next(p for p in placed[ref].Pads() if p.GetNumber() == pnum).GetPosition()
        return (pcbnew.ToMM(q.x) - ORIGIN[0], pcbnew.ToMM(q.y) - ORIGIN[1])
    def keep(ref, fp):
        placed[ref] = fp
        boxes.append(box_of(fp)); owners.append(ref)

    by_ref = {ref: (value, fpname, resolved[ref], place) for ref, sym, value, fpname, pins, place, bom in PARTS}
    keepouts = []

    # 1. the edge slot, the module (antenna at the top edge) and the USB-C socket (flush with its edge)
    for ref, (value, fpname, table, place) in by_ref.items():
        if "slot" in place:
            fp = load(ref, value, fpname, table)
            fp.SetPosition(P(*place["slot"]))
            keep(ref, fp)
        elif "edge" in place and fpname == ESP_FP:
            side, along = place["edge"]
            if side != "top": sys.exit("%s: the ESP32 is only placed on the top edge" % ref)
            # Espressif's layout guide: the antenna end of the module flush with the board edge, no copper
            # beside or under the antenna
            fp = load(ref, value, fpname, table)
            fp.SetOrientationDegrees(0)                        # the antenna (the footprint's top) up
            fp.SetPosition(P(along, 12.75))
            keepouts.append((along - 24.0, 0.0, along + 24.0, 6.0))
            keep(ref, fp)
        elif "edge" in place:
            side, along = place["edge"]
            fp = load(ref, value, fpname, table)
            best = None
            for rot in (0, 90, 180, 270):
                fp.SetOrientationDegrees(rot)
                fp.SetPosition(P(0, 0))
                b = box_of(fp, 0)
                pads = [pcbnew.ToMM(p.GetPosition().x) for p in fp.Pads()]
                reach = {"right": (b[2] - ORIGIN[0]) - max(pads), "left": min(pads) - (b[0] - ORIGIN[0])}[side]
                if not best or reach > best[0] + 1e-6: best = (reach, rot)
            fp.SetOrientationDegrees(best[1])
            fp.SetPosition(P(0, 0))
            b = box_of(fp, 0)
            cy = (b[1] + b[3]) / 2 - ORIGIN[1]
            fp.SetPosition(P(BOARD_W - (b[2] - ORIGIN[0]) if side == "right" else -(b[0] - ORIGIN[0]), along - cy))
            keep(ref, fp)

    # 2. parts with a place of their own
    for ref, (value, fpname, table, place) in by_ref.items():
        if "at" not in place: continue
        fp = load(ref, value, fpname, table)
        x, y, rot = place["at"]
        fp.SetOrientationDegrees(rot)
        fp.SetPosition(P(0, 0))
        b = box_of(fp, 0)
        c = pcbnew.ToMM(fp.GetPosition().x), pcbnew.ToMM(fp.GetPosition().y)
        fp.SetPosition(P(x - ((b[0] + b[2]) / 2 - c[0]), y - ((b[1] + b[3]) / 2 - c[1])))   # (x, y) is the body's center
        nb = box_of(fp)
        if clash_with(nb): sys.exit("%s: placed on top of %s at %s" % (ref, clash_with(nb), place["at"]))
        keep(ref, fp)

    # 3. small parts beside the pin they serve: the nearest free spot, the pad on the pin's net facing it
    offsets = sorted(((ix * 0.25, iy * 0.25) for ix in range(-60, 61) for iy in range(-60, 61)),
                     key=lambda d: (round(math.hypot(*d), 3), d))
    for ref, (value, fpname, table, place) in by_ref.items():
        if "near" not in place: continue
        tref, tpin, dist = place["near"]
        fp = load(ref, value, fpname, table)
        tx, ty = pad_xy(tref, tpin)
        c = placed[tref].GetPosition()
        cx, cy = pcbnew.ToMM(c.x) - ORIGIN[0], pcbnew.ToMM(c.y) - ORIGIN[1]
        d = math.hypot(tx - cx, ty - cy) or 1.0
        wx, wy = tx + (tx - cx) / d * dist, ty + (ty - cy) / d * dist
        tnet = next(p.GetNetname() for p in placed[tref].Pads() if p.GetNumber() == tpin)
        best = None
        for rot in (0, 90, 180, 270):
            fp.SetOrientationDegrees(rot)
            fp.SetPosition(P(0, 0))
            b0 = box_of(fp)
            same = [p for p in fp.Pads() if p.GetNetname() == tnet]
            q0 = ((pcbnew.ToMM(same[0].GetPosition().x) - ORIGIN[0], pcbnew.ToMM(same[0].GetPosition().y) - ORIGIN[1])
                  if same else None)
            for dx, dy in offsets:
                x, y = wx + dx, wy + dy
                if best and math.hypot(dx, dy) >= best[0]: break
                b = (b0[0] + x, b0[1] + y, b0[2] + x, b0[3] + y)
                if b[0] < ORIGIN[0] + 0.5 or b[2] > ORIGIN[0] + BOARD_W - 0.5: continue
                if b[1] < ORIGIN[1] + 0.5 or b[3] > ORIGIN[1] + BOARD_H - 0.5: continue
                if clash_with(b): continue
                cost = math.hypot(dx, dy)
                if q0: cost += 0.3 * math.hypot(q0[0] + x - tx, q0[1] + y - ty)
                if not best or cost < best[0]: best = (cost, rot, x, y)
                break
        if not best: sys.exit("%s: no room near %s pad %s" % (ref, tref, tpin))
        fp.SetOrientationDegrees(best[1])
        fp.SetPosition(P(best[2], best[3]))
        keep(ref, fp)

    for fp in board.GetFootprints():
        stable_id(fp)
        fp.Value().SetLayer(pcbnew.F_Fab)
        bom = next(b for r, s, v, f, pn, pl, b in PARTS if r == fp.GetReference())
        if bom:
            lcsc = supplier(bom)
            for name, text in (("LCSC", lcsc[0]), ("LCSC status", lcsc[1])):
                fp.SetField(name, text)
                next(f for f in fp.GetFields() if f.GetName() == name).SetVisible(False)

    print("silkscreen items cut back from the board edge: %d" % trim_silk(board, pcbnew, mm))
    silk(board, pcbnew, placed, P, mm)
    shown = place_references(board, pcbnew, mm)
    for k in keepouts:                                 # the antenna's clear area: no copper, tracks or vias on either side
        z = pcbnew.ZONE(board)
        z.SetIsRuleArea(True)
        z.SetDoNotAllowTracks(True); z.SetDoNotAllowVias(True); z.SetDoNotAllowZoneFills(True)
        z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
        z.SetLayerSet(pcbnew.LSET.AllCuMask())
        z.SetZoneName("ESP32 antenna")
        o = z.Outline(); o.NewOutline()
        for x, y in ((k[0], k[1]), (k[2], k[1]), (k[2], k[3]), (k[0], k[3])):
            o.Append(mm(ORIGIN[0] + x), mm(ORIGIN[1] + y))
        board.Add(z)
    set_netclasses(board, pcbnew)
    routing = ""
    if routed:
        if not os.path.exists(SES): sys.exit("%s: no routing session; run tools/route_fujinet_kim1.py" % SES)
        wires, vias = add_routes(board, pcbnew, netinfo, SES, stable_id)
        stitched = stitch(board, pcbnew, netinfo, stable_id, ORIGIN[0], ORIGIN[1], ORIGIN[0] + BOARD_W, ORIGIN[1] + BOARD_H,
                          [(ORIGIN[0] + k[0] - 1.0, ORIGIN[1] + k[1] - 1.0, ORIGIN[0] + k[2] + 1.0, ORIGIN[1] + k[3] + 1.0)
                           for k in keepouts])
        routing = "; routed: %d segments and %d vias from the session, %d ground vias" % (wires, vias, stitched)
    for layer in (pcbnew.F_Cu, pcbnew.B_Cu):           # ground pours on both sides
        z = pcbnew.ZONE(board)
        ls = pcbnew.LSET(); ls.AddLayer(layer)
        z.SetLayerSet(ls)
        z.SetNet(netinfo["GND"])
        z.SetZoneName("GND")
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
        z.SetMinThickness(mm(0.2))
        z.SetLocalClearance(mm(0.25))
        o = z.Outline(); o.NewOutline()
        for a in outline: o.Append(mm(ORIGIN[0] + a[0]), mm(ORIGIN[1] + a[1]))
        board.Add(z)
    tb = board.GetTitleBlock()
    tb.SetTitle(TITLE); tb.SetCompany("fujibench.com"); tb.SetRevision(REV)
    board.BuildConnectivity()
    if not pcbnew.ZONE_FILLER(board).Fill(board.Zones()): sys.exit("the zones did not fill")
    pcbnew.SaveBoard(out, board)
    write_project(out)

    subprocess.run([sys.executable, os.path.join(HERE, "stamp_fujibench.py"), "--move", out], check=True)
    count = [0]
    def stable(m):
        count[0] += 1
        return '(uuid "%s")' % uuid.uuid5(NS, "pcb %d" % count[0])
    text = re.sub(r'\(uuid "[0-9a-f-]+"\)', stable, open(out).read())
    open(out, "w").write(text)
    print("%s: %d footprints, %d nets; %d references on the silkscreen, %d on the fabrication layer only%s" % (
        out, len(board.GetFootprints()), len(nets), shown, len(board.GetFootprints()) - shown, routing))
    sys.stdout.flush()
    os._exit(0)                                 # skip the library's teardown

def silk(board, pcbnew, placed, P, mm):
    """The edge slot's contact names and which way the KIM-1 goes in, the straps' names, the board's
    name on the back."""
    def text(s, x, y, size=1.0, layer=None, angle=0):
        t = pcbnew.PCB_TEXT(board)
        t.SetText(s)
        t.SetLayer(layer if layer is not None else pcbnew.F_SilkS)
        t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
        t.SetTextThickness(mm(0.15))
        t.SetTextAngleDegrees(angle)
        if t.GetLayer() == pcbnew.B_SilkS: t.SetMirrored(True)
        t.SetPosition(P(x, y))
        board.Add(t)
    top = EDGE_Y - SLOT["body"][1] / 2 - 1.6
    text("KIM-1 APPLICATION: component side up", EDGE_X, top, 1.0)
    for c in (1, 22):
        text(str(c), edge_x(c), top, 1.0)
    text("A", edge_x("A"), EDGE_Y + SLOT["body"][1] / 2 + 1.2, 1.0)
    text("Z", edge_x("Z"), EDGE_Y + SLOT["body"][1] / 2 + 1.2, 1.0)
    text("KIM-1 EXPANSION: component side up", EDGE_X + EXP_DX, top, 1.0)
    for c in (1, 22):
        text(str(c), edge_x(c, EXP_DX), top, 1.0)
    text("A", edge_x("A", EXP_DX), EDGE_Y + SLOT["body"][1] / 2 + 1.2, 1.0)
    text("Z", edge_x("Z", EXP_DX), EDGE_Y + SLOT["body"][1] / 2 + 1.2, 1.0)
    for ref, name in (("JP2", "KB/TTY"), ("SW1", "BOOT"), ("SW2", "RESET"), ("J4", "SWCLK GND SWDIO")):
        q = placed[ref].GetPosition()
        text(name, pcbnew.ToMM(q.x) - ORIGIN[0], pcbnew.ToMM(q.y) - ORIGIN[1] - (4.4 if ref[0] in "SJ" else 3.2), 0.8)
    text("%s rev %s" % (NAME, REV), BOARD_W / 2, 30.0, 1.5, pcbnew.B_SilkS)

# ------------------------------------------------------------------------------------------
# KiCad s-expressions
# ------------------------------------------------------------------------------------------
TOK = re.compile(r'\s*(\(|\)|"(?:\\.|[^"\\])*"|[^\s()]+)')
class Q(str): pass

def parse(text):
    stack = [[]]
    for m in TOK.finditer(text):
        t = m.group(1)
        if t == "(": stack.append([])
        elif t == ")":
            x = stack.pop(); stack[-1].append(x)
        elif t[0] == '"': stack[-1].append(Q(t[1:-1].replace('\\"', '"').replace("\\\\", "\\")))
        else: stack[-1].append(t)
    return stack[0][0]

def dump(x, ind=0):
    if isinstance(x, Q): return '"' + x.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'
    if isinstance(x, str): return x
    flat = "(" + " ".join(dump(y) for y in x) + ")"
    if len(flat) < 110 or not any(isinstance(y, list) for y in x): return flat
    pad = "\n" + "  " * (ind + 1)
    out = "(" + dump(x[0])
    for y in x[1:]:
        out += (pad + dump(y, ind + 1)) if isinstance(y, list) else (" " + dump(y))
    return out + "\n" + "  " * ind + ")"

def find(x, key): return [y for y in x if isinstance(y, list) and y and y[0] == key]
def first(x, key):
    f = find(x, key)
    return f[0] if f else None

# ------------------------------------------------------------------------------------------
# The project's own symbol: the eMMC, its balls from the data sheet (FORESEE FEMDRW008G-88A39,
# table 2; JEDEC JESD84's 153-ball layout). Balls the data sheet leaves NC are not on it.
# ------------------------------------------------------------------------------------------
EMMC_BALLS = [  # (name, balls, type, side)
    ("CLK", ["M6"], "input", "L"), ("CMD", ["M5"], "bidirectional", "L"), ("RSTN", ["K5"], "input", "L"),
    ("DS", ["H5"], "output", "L"),
    ("DAT0", ["A3"], "bidirectional", "R"), ("DAT1", ["A4"], "bidirectional", "R"), ("DAT2", ["A5"], "bidirectional", "R"),
    ("DAT3", ["B2"], "bidirectional", "R"), ("DAT4", ["B3"], "bidirectional", "R"), ("DAT5", ["B4"], "bidirectional", "R"),
    ("DAT6", ["B5"], "bidirectional", "R"), ("DAT7", ["B6"], "bidirectional", "R"),
    ("VCC", ["E6", "F5", "J10", "K9"], "power_in", "T"), ("VCCQ", ["C6", "M4", "N4", "P3", "P5"], "power_in", "T"),
    ("VDDI", ["C2"], "passive", "T"),
    ("VSS", ["A6", "C4", "E7", "G5", "H10", "J5", "K8", "N2", "N5", "P4", "P6"], "power_in", "B"),
]

def project_symbols():
    """The project's symbol library, as a .kicad_sym tree."""
    eff = ["effects", ["font", ["size", "1.27", "1.27"]]]
    pins, side_n = [], {"L": 0, "R": 0, "T": 0, "B": 0}
    W, H = 15.24, 17.78
    for name, balls, kind, side in EMMC_BALLS:
        for ball in balls:
            i = side_n[side]; side_n[side] += 1
            if side == "L": at = (-W - 2.54, H / 2 - 5.08 - 2.54 * i, 0)
            elif side == "R": at = (W + 2.54, H / 2 - 2.54 - 2.54 * i, 180)
            elif side == "T": at = (-W + 2.54 + 2.54 * i, H + 2.54, 270)
            else: at = (-W + 2.54 + 2.54 * i, -H - 2.54, 90)
            pins.append(["pin", kind, "line", ["at", num(at[0]), num(at[1]), str(at[2])], ["length", "2.54"]] +
                        [["name", Q(name), eff], ["number", Q(ball), eff]])
    sym = ["symbol", Q("eMMC_FBGA153"), ["pin_names", ["offset", "1.016"]], ["exclude_from_sim", "no"],
           ["in_bom", "yes"], ["on_board", "yes"],
           ["property", Q("Reference"), Q("U"), ["at", "0", num(H + 6.35), "0"], eff],
           ["property", Q("Value"), Q("eMMC_FBGA153"), ["at", "0", num(-H - 6.35), "0"], eff],
           ["property", Q("Footprint"), Q("Package_BGA:LFBGA-153_11.5x13mm_Layout14x14_P0.5mm"), ["at", "0", "0", "0"],
            ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]],
           ["property", Q("Datasheet"), Q(""), ["at", "0", "0", "0"], ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]],
           ["property", Q("Description"), Q("eMMC 5.1 in a 153-ball FBGA (JESD84), balls from the FORESEE FEMDRW008G-88A39 data sheet"),
            ["at", "0", "0", "0"], ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]],
           ["symbol", Q("eMMC_FBGA153_0_1"),
            ["rectangle", ["start", num(-W), num(H)], ["end", num(W), num(-H)], ["stroke", ["width", "0.254"], ["type", "default"]],
             ["fill", ["type", "background"]]]],
           ["symbol", Q("eMMC_FBGA153_1_1")] + pins]
    return ["kicad_symbol_lib", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")], sym]

_libs = {}
def library_symbol(lib, name):
    """The symbol as a schematic stores it: named LIB:NAME, with a derived symbol flattened."""
    if lib not in _libs:
        _libs[lib] = project_symbols() if lib == NAME else parse(open("%s/%s.kicad_sym" % (SYMS, lib)).read())
    sym = next(s for s in find(_libs[lib], "symbol") if s[1] == name)
    ext = first(sym, "extends")
    if ext:
        parent = next(s for s in find(_libs[lib], "symbol") if s[1] == ext[1])
        own = {p[1]: p for p in find(sym, "property")}
        out = ["symbol", Q("%s:%s" % (lib, name))]
        for item in parent[2:]:
            if item[0] == "property":
                out.append(own.pop(item[1], item))
            elif item[0] == "symbol":
                out.append(["symbol", Q(name + item[1][len(parent[1]):])] + item[2:])
            else:
                out.append(item)
        return out
    return ["symbol", Q("%s:%s" % (lib, name))] + sym[2:]

PIN_TYPE = {}   # pin types corrected in the schematic's copy of a library symbol: none here

def symbol_def(symname):
    lib, name = symname.split(":")
    sdef = library_symbol(lib, name)
    for (sym, pin), kind in PIN_TYPE.items():
        if sym != symname: continue
        for sub in find(sdef, "symbol"):
            for p in find(sub, "pin"):
                if str(first(p, "name")[1]) == pin: p[1] = kind
    return sdef

def symbol_pins(sdef):
    """[(unit, number, name, x, y, angle)] for the normal body style."""
    out = []
    for sub in find(sdef, "symbol"):
        unit, style = sub[1].rsplit("_", 2)[1:]
        if style == "2": continue
        for p in find(sub, "pin"):
            at = first(p, "at")
            out.append((int(unit), str(first(p, "number")[1]), str(first(p, "name")[1]),
                        float(at[1]), float(at[2]), int(float(at[3])) if len(at) > 3 else 0))
    return out

def resolve(ref, sdef, pins):
    """pin number -> net (None = not connected), from a table keyed by pin name or number."""
    out, used = {}, set()
    for unit, num, name, *_ in symbol_pins(sdef):
        if num in pins: out[num] = pins[num]; used.add(num)
        elif name in pins: out[num] = pins[name]; used.add(name)
        else: sys.exit("%s: pin %s (%s) has no net" % (ref, num, name))
    extra = set(pins) - used
    if extra: sys.exit("%s: no such pins: %s" % (ref, sorted(extra)))
    return out

def netlist():
    """{net: {(ref, pin number)}} for the whole circuit, and each part's resolved pins."""
    nets, resolved = {}, {}
    for ref, sym, value, fp, pins, place, bom in PARTS:
        r = resolve(ref, symbol_def(sym), pins)
        resolved[ref] = r
        for num, net in r.items():
            if net is not None: nets.setdefault(net, set()).add((ref, num))
    return nets, resolved

def sym_uuid(ref): return str(uuid.uuid5(NS, "symbol " + ref))

def supplier(key):
    """(LCSC number, status text) for a BOM key."""
    if key in LCSC:
        c, kind, stock = LCSC[key]
        note = ("confirmed: JLCPCB %s part, %d in stock on 2026-12-11" % (kind, stock) if stock is not None else
                "confirmed: JLCPCB %s part; its stock was not shown on 2026-12-11" % kind)
        if key in FIT_UNCHECKED:
            note += "; footprint fit to the maker's drawing not checked" + (
                " (" + FIT_UNCHECKED[key] + ")" if FIT_UNCHECKED[key] else "")
        return c, note
    if key in UNCONFIRMED: return "unconfirmed", UNCONFIRMED[key]
    return "unconfirmed", "not looked up"

# ------------------------------------------------------------------------------------------
# Schematic
# ------------------------------------------------------------------------------------------
def num(v):
    s = "%.2f" % v
    return s.rstrip("0").rstrip(".") if "." in s else s

def make_schematic(out):
    root = str(uuid.uuid5(NS, "root"))
    count = [0]
    def uid():
        count[0] += 1
        return Q(str(uuid.uuid5(NS, "sch %d" % count[0])))
    nets, resolved = netlist()
    lib_symbols, items, seen = ["lib_symbols"], [], {}
    pos = {"x": 30.0, "y": 40.0, "shelf": 0.0}
    font = ["effects", ["font", ["size", "1.27", "1.27"]]]
    hidden = ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]
    LABEL = {0: (180, "right"), 180: (0, "left"), 90: (270, "right"), 270: (90, "left")}
    WIDTH = 1150.0

    def place(ref, symname, value, fp, table, bom, flag_net=None):
        if symname not in seen:
            seen[symname] = symbol_def(symname)
            lib_symbols.append(seen[symname])
        sdef = seen[symname]
        sp = symbol_pins(sdef)
        units = sorted({u for u, *_ in sp if u != 0}) or [1]
        for unit in units:
            mine = [p for p in sp if p[0] in (0, unit)]
            horiz = any(p[5] in (0, 180) for p in mine)
            vert = any(p[5] in (90, 270) for p in mine)
            mx, my = (24.0 if horiz else 6.0), (24.0 if vert else 9.0)
            x0, x1 = min(p[3] for p in mine) - mx, max(p[3] for p in mine) + mx
            y0, y1 = min(-p[4] for p in mine) - my, max(-p[4] for p in mine) + my
            w, h = x1 - x0, y1 - y0
            if pos["x"] + w > WIDTH: pos["x"], pos["y"], pos["shelf"] = 30.0, pos["y"] + pos["shelf"] + 6.0, 0.0
            sx = round((pos["x"] - x0) / 2.54) * 2.54
            sy = round((pos["y"] - y0) / 2.54) * 2.54
            pos["x"] += w + 4.0
            pos["shelf"] = max(pos["shelf"], h)
            top = min(-p[4] for p in mine)
            if horiz:                                   # names above the body
                ref_at = (["at", num(sx), num(sy + top - 6.35), "0"], ["at", num(sx), num(sy + top - 3.81), "0"])
                ref_font = font
            else:                                       # a two-pin part standing up: names to its right, clear of the labels
                ref_at = (["at", num(sx + 2.54), num(sy - 1.27), "0"], ["at", num(sx + 2.54), num(sy + 1.27), "0"])
                ref_font = ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", "left"]]
            fitted = not ref.startswith("#") and bool(bom)
            inst = ["symbol", ["lib_id", Q(symname)], ["at", num(sx), num(sy), "0"], ["unit", str(unit)],
                    ["exclude_from_sim", "no"], ["in_bom", "yes" if fitted else "no"], ["on_board", "yes"], ["dnp", "no"],
                    ["uuid", Q(str(uuid.uuid5(NS, "symbol %s unit %d" % (ref, unit))) if unit > 1 else sym_uuid(ref))],
                    ["property", Q("Reference"), Q(ref), ref_at[0], ref_font],
                    ["property", Q("Value"), Q(value), ref_at[1], ref_font],
                    ["property", Q("Footprint"), Q(fp), ["at", num(sx), num(sy), "0"], hidden]]
            if fitted:
                lcsc = supplier(bom)
                inst += [["property", Q("LCSC"), Q(lcsc[0]), ["at", num(sx), num(sy), "0"], hidden],
                         ["property", Q("LCSC status"), Q(lcsc[1]), ["at", num(sx), num(sy), "0"], hidden]]
            inst.append(["instances", ["project", Q(NAME), ["path", Q("/" + root), ["reference", Q(ref)], ["unit", str(unit)]]]])
            items.append(inst)
            done = set()
            for u, pnum, name, px, py, ang in mine:
                net = flag_net if flag_net else table[pnum]
                wx, wy = sx + px, sy - py
                if (wx, wy) in done: continue           # stacked pins share one label
                done.add((wx, wy))
                if net is None:
                    items.append(["no_connect", ["at", num(wx), num(wy)], ["uuid", uid()]])
                else:
                    la, just = LABEL[ang]
                    # global labels: the net keeps its plain name, as the board has it (a local label would be /NAME)
                    items.append(["global_label", Q(net), ["shape", "passive"], ["at", num(wx), num(wy), str(la)],
                                  ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", just]], ["uuid", uid()],
                                  ["property", Q("Intersheetrefs"), Q("${INTERSHEET_REFS}"), ["at", num(wx), num(wy), "0"],
                                   ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]]])

    for ref, sym, value, fp, pins, _, bom in PARTS:
        place(ref, sym, value, fp, resolved[ref], bom)
    for i, net in enumerate(POWER_FLAGS):
        place("#FLG%02d" % (i + 1), "power:PWR_FLAG", "PWR_FLAG", "", None, "", flag_net=net)

    paper = ["paper", Q("User"), num(WIDTH + 30.0), num(pos["y"] + pos["shelf"] + 40.0)]
    sch = ["kicad_sch", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")],
           ["uuid", Q(root)], paper,
           ["title_block", ["title", Q(TITLE)], ["rev", Q(REV)], ["company", Q("fujibench.com")],
            ["comment", "1", Q("The KIM-1 monitor's teletype in its 20 mA loops, on the application connector; ESP32-S3 for Wi-Fi and USB")],
            ["comment", "2", Q("Generated by tools/make_fujinet_kim1.py; see hardware/fujinet-kim1/README.md")]],
           lib_symbols] + items + [["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    open(out, "w").write(dump(sch) + "\n")
    write_project(out)
    print("%s: %d parts, %d nets" % (out, len(PARTS), len(nets)))

def write_project(path):
    """The project file and the footprint library table (for the edge slot)."""
    d = os.path.dirname(os.path.abspath(path))
    open(os.path.join(d, NAME + ".kicad_sym"), "w").write(dump(project_symbols()) + "\n")
    open(os.path.join(d, "sym-lib-table"), "w").write(
        '(sym_lib_table\n  (version 7)\n  (lib (name "%s")(type "KiCad")(uri "${KIPRJMOD}/%s.kicad_sym")'
        '(options "")(descr "the eMMC, from its data sheet"))\n)\n' % (NAME, NAME))
    open(os.path.join(d, "fp-lib-table"), "w").write(
        '(fp_lib_table\n  (version 7)\n  (lib (name "%s")(type "KiCad")(uri "${KIPRJMOD}/%s.pretty")'
        '(options "")(descr "KIM-1 edge slot, drawn from the maker\'s drawing"))\n)\n' % (NAME, NAME))
    classes = [{"name": name, "clearance": c, "track_width": w, "via_diameter": vd, "via_drill": vh,
                "microvia_diameter": 0.3, "microvia_drill": 0.1, "diff_pair_width": 0.2, "diff_pair_gap": 0.25,
                "diff_pair_via_gap": 0.25, "wire_width": 6, "bus_width": 12, "line_style": 0,
                "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)",
                "priority": 2147483647 if name == "Default" else 0}
               for name, (w, c, vd, vh) in CLASSES.items()]
    pro = {"board": {"design_settings": {"rules": JLC_2LAYER}},
           "net_settings": {"classes": classes, "meta": {"version": 4},
                            "netclass_patterns": [{"netclass": "Power", "pattern": n}
                                                  for n in POWER_NETS]},
           "meta": {"filename": NAME + ".kicad_pro", "version": 3}}
    open(os.path.join(d, NAME + ".kicad_pro"), "w").write(json.dumps(pro, indent=2) + "\n")


def trim_silk(board, pcbnew, mm, gap=0.3):
    """Footprint silkscreen that reaches the board edge (connectors flush with it, the ESP32's
    antenna end) is cut back to stop 0.3 mm inside it: lines are clipped, other shapes that
    cross are left off. The parts' copper and courtyards are not touched."""
    x0, y0 = mm(ORIGIN[0] + gap), mm(ORIGIN[1] + gap)
    x1, y1 = mm(ORIGIN[0] + BOARD_W - gap), mm(ORIGIN[1] + BOARD_H - gap)
    n = 0
    for fp in board.GetFootprints():
        for g in list(fp.GraphicalItems()):
            if g.GetLayer() not in (pcbnew.F_SilkS, pcbnew.B_SilkS) or g.GetClass() == "PCB_TEXT": continue
            bb = g.GetBoundingBox()
            if bb.GetLeft() >= x0 and bb.GetRight() <= x1 and bb.GetTop() >= y0 and bb.GetBottom() <= y1: continue
            n += 1
            if g.GetClass() == "PCB_SHAPE" and g.GetShape() == pcbnew.SHAPE_T_SEGMENT:
                a, b = g.GetStart(), g.GetEnd()
                t0, t1, dx, dy = 0.0, 1.0, b.x - a.x, b.y - a.y
                ok = True
                for p, q in ((-dx, a.x - x0), (dx, x1 - a.x), (-dy, a.y - y0), (dy, y1 - a.y)):   # Liang-Barsky
                    if p == 0:
                        if q < 0: ok = False
                    else:
                        r = q / p
                        if p < 0: t0 = max(t0, r)
                        else: t1 = min(t1, r)
                if ok and t1 - t0 > 1e-6:
                    g.SetStart(pcbnew.VECTOR2I(int(a.x + t0 * dx), int(a.y + t0 * dy)))
                    g.SetEnd(pcbnew.VECTOR2I(int(a.x + t1 * dx), int(a.y + t1 * dy)))
                    continue
            fp.Remove(g)
    return n

def place_references(board, pcbnew, mm):
    """Each reference where it covers no pad, no part body and no other text; a part with no such
    place nearby keeps its reference on the fabrication layer only."""
    edge = board.GetBoardEdgesBoundingBox()
    def rect(bb, grow=0.0):
        g = mm(grow)
        return (bb.GetLeft() - g, bb.GetTop() - g, bb.GetRight() + g, bb.GetBottom() + g)
    def hits(a, b): return a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]
    fps = sorted(board.GetFootprints(), key=lambda f: f.GetReference())
    bodies = {}
    for f in fps:
        f.BuildCourtyardCaches()
        c = f.GetCourtyard(pcbnew.F_CrtYd).BBox()
        bodies[f.GetReference()] = rect(c if c.GetWidth() > 0 else f.GetBoundingBox(False, False), 0.0)
    pads = [rect(p.GetBoundingBox(), 0.2) for f in fps for p in f.Pads()]
    silk = [rect(g.GetBoundingBox(), 0.2) for f in fps for g in f.GraphicalItems() if g.GetLayer() == pcbnew.F_SilkS]
    texts = [rect(t.GetBoundingBox(), 0.2) for t in board.GetDrawings() if t.GetLayer() == pcbnew.F_SilkS]
    shown = 0
    for f in fps:
        ref = f.Reference()
        ref.SetLayer(pcbnew.F_SilkS); ref.SetVisible(True)
        ref.SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8))); ref.SetTextThickness(mm(0.15))
        ref.SetKeepUpright(True); ref.SetMirrored(False)
        body = bodies[f.GetReference()]
        cx, cy = (body[0] + body[2]) // 2, (body[1] + body[3]) // 2
        best = None
        for ang in (0, 90):
            ref.SetTextAngleDegrees(ang)
            ref.SetPosition(pcbnew.VECTOR2I(cx, cy))
            tb = ref.GetBoundingBox()
            hw, hh = tb.GetWidth() // 2, tb.GetHeight() // 2
            for gap in (0.2, 0.5, 0.9, 1.4, 2.0):
                g = mm(gap)
                for x, y in ((cx, body[1] - g - hh), (cx, body[3] + g + hh), (body[0] - g - hw, cy), (body[2] + g + hw, cy)):
                    r = (x - hw, y - hh, x + hw, y + hh)
                    if r[0] < edge.GetLeft() + mm(0.5) or r[2] > edge.GetRight() - mm(0.5): continue
                    if r[1] < edge.GetTop() + mm(0.5) or r[3] > edge.GetBottom() - mm(0.5): continue
                    if any(hits(r, o) for o in pads) or any(hits(r, o) for o in texts) or any(hits(r, o) for o in silk): continue
                    if any(hits(r, o) for k, o in bodies.items() if k != f.GetReference()): continue
                    cost = gap + (0.3 if ang else 0)
                    if not best or cost < best[0]: best = (cost, ang, x, y, r)
        if best:
            ref.SetTextAngleDegrees(best[1])
            ref.SetPosition(pcbnew.VECTOR2I(best[2], best[3]))
            texts.append(best[4])
            shown += 1
        else:
            ref.SetTextAngleDegrees(0)
            ref.SetPosition(pcbnew.VECTOR2I(cx, cy))
            ref.SetLayer(pcbnew.F_Fab)
    return shown

# ------------------------------------------------------------------------------------------
# Routing: the Freerouting session read back, ground stitching (as tools/make_fujinet_c64.py)
# ------------------------------------------------------------------------------------------
def set_netclasses(board, pcbnew):
    ns = board.GetDesignSettings().m_NetSettings
    for name, (w, c, vd, vh) in CLASSES.items():
        nc = ns.GetDefaultNetclass() if name == "Default" else pcbnew.NETCLASS(name)
        nc.SetTrackWidth(pcbnew.FromMM(w)); nc.SetClearance(pcbnew.FromMM(c))
        nc.SetViaDiameter(pcbnew.FromMM(vd)); nc.SetViaDrill(pcbnew.FromMM(vh))
        if name != "Default": ns.SetNetclass(name, nc)
    for net, name in sorted(CLASS_OF.items()): ns.SetNetclassPatternAssignment(net, name)
    ns.RecomputeEffectiveNetclasses()
    board.SynchronizeNetsAndNetClasses(True)

def add_routes(board, pcbnew, netinfo, path, stable_id):
    """The wires and vias of a Freerouting session, added to the board. A wire the board already
    has (the base copper, which the router was given as fixed) is not added twice."""
    ses = parse(open(path).read())
    routes = first(ses, "routes")
    unit = {"um": 1000.0, "mil": 25400.0, "mm": 1e6}[str(first(routes, "resolution")[1])] / float(first(routes, "resolution")[2])
    pt = lambda x, y: pcbnew.VECTOR2I(int(round(float(x) * unit)), int(round(-float(y) * unit)))
    have = set()
    for t in board.GetTracks():
        if t.GetClass() == "PCB_TRACK":
            a, b = (t.GetStart().x, t.GetStart().y), (t.GetEnd().x, t.GetEnd().y)
            have.add((t.GetNetname(), t.GetLayer(), min(a, b), max(a, b)))
    layers = {"F.Cu": pcbnew.F_Cu, "B.Cu": pcbnew.B_Cu}
    added = [0, 0]
    for net in find(first(routes, "network_out"), "net"):
        ni = netinfo[str(net[1])]
        for w in find(net, "wire"):
            path_ = first(w, "path")
            layer, width, xy = layers[str(path_[1])], int(round(float(path_[2]) * unit)), path_[3:]
            pts = [pt(xy[i], xy[i + 1]) for i in range(0, len(xy), 2)]
            for a, b in zip(pts, pts[1:]):
                key = (str(net[1]), layer, min((a.x, a.y), (b.x, b.y)), max((a.x, a.y), (b.x, b.y)))
                if a == b or key in have: continue
                t = pcbnew.PCB_TRACK(board)
                t.SetStart(a); t.SetEnd(b); t.SetWidth(width); t.SetLayer(layer); t.SetNet(ni)
                stable_id(t); board.Add(t); added[0] += 1
        for v in find(net, "via"):
            d, h = re.search(r"_(\d+):(\d+)_um", str(v[1])).groups()
            via = pcbnew.PCB_VIA(board)
            via.SetPosition(pt(v[2], v[3])); via.SetWidth(pcbnew.FromMM(int(d) / 1000.0))
            via.SetDrill(pcbnew.FromMM(int(h) / 1000.0)); via.SetNet(ni)
            stable_id(via); board.Add(via); added[1] += 1
    return added

def stitch(board, pcbnew, netinfo, stable_id, x0, y0, x1, y1, avoid=()):
    """Ground vias on a grid wherever one fits clear of all other copper, holes, the outline and
    the silkscreen, and outside the areas in avoid (the antenna's), so the two ground pours are
    tied together across the board."""
    d, h, gap = 0.6, 0.3, 0.3
    obstacles = []
    for fp in board.GetFootprints():
        for p in fp.Pads():
            for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
                if p.IsOnLayer(layer): obstacles.append(p.GetEffectiveShape(layer))
            if p.GetDrillSizeX() > 0: obstacles.append(p.GetEffectiveHoleShape())
        for g in list(fp.GraphicalItems()) + list(fp.GetFields()):
            if g.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS) and (g.GetClass() != "PCB_FIELD" or g.IsVisible()):
                obstacles.append(g.GetEffectiveShape(g.GetLayer()))
    for t in board.GetTracks(): obstacles.append(t.GetEffectiveShape(t.GetLayer() if t.GetClass() == "PCB_TRACK" else pcbnew.F_Cu))
    for g in board.GetDrawings():
        if g.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS): obstacles.append(g.GetEffectiveShape(g.GetLayer()))
    clear = pcbnew.FromMM(d / 2 + gap)
    n = 0
    y = y0 + 1.5
    while y < y1 - 1.0:
        x = x0 + 1.5
        while x < x1 - 1.0:
            at = pcbnew.VECTOR2I(pcbnew.FromMM(x), pcbnew.FromMM(y))
            inside = any(a[0] <= x <= a[2] and a[1] <= y <= a[3] for a in avoid)
            if not inside and not any(o.Collide(at, clear) for o in obstacles):
                via = pcbnew.PCB_VIA(board)
                via.SetPosition(at); via.SetWidth(pcbnew.FromMM(d)); via.SetDrill(pcbnew.FromMM(h))
                via.SetNet(netinfo["GND"]); stable_id(via); board.Add(via); n += 1
                obstacles.append(via.GetEffectiveShape(pcbnew.F_Cu))
            x += STITCH
        y += STITCH
    return n


# ------------------------------------------------------------------------------------------
# Checks and outputs
# ------------------------------------------------------------------------------------------
def compare(netfile, pcbfile):
    """The schematic's exported netlist against the board file's pad nets, by part, pin and net."""
    t = parse(open(netfile).read())
    sch = {}
    for net in find(first(t, "nets"), "net"):
        name = str(first(net, "name")[1]).lstrip("/")
        for n in find(net, "node"):
            ref, pin = str(first(n, "ref")[1]), str(first(n, "pin")[1])
            if ref.startswith("#"): continue
            sch[(ref, pin)] = name
    b = parse(open(pcbfile).read())
    pcb = {}
    for fp in find(b, "footprint"):
        ref = next(str(p[2]) for p in find(fp, "property") if p[1] == "Reference")
        for pad in find(fp, "pad"):
            if not str(pad[1]): continue
            net = first(pad, "net")
            name = str(net[-1]) if net else None
            prev = pcb.get((ref, str(pad[1])), "unset")
            if prev != "unset" and prev != name: print("PAD CONFLICT", ref, pad[1], prev, name)
            pcb[(ref, str(pad[1]))] = name
    keys = sorted(set(sch) | set(pcb))
    mech = [k for k in keys if k not in sch and pcb.get(k, "absent") is None]   # pads with no pin in the symbol and no net
    bad = [(k, sch.get(k, "absent"), pcb.get(k, "absent")) for k in keys
           if k not in mech and sch.get(k, "absent") != pcb.get(k, "absent")]
    for k, a, c in bad[:40]: print("DIFFERENT %s pin %s: schematic %s, board %s" % (k[0], k[1], a, c))
    named = {k: v for k, v in sch.items() if v}
    print("schematic: %d pins on %d nets; board: %d pads on %d nets; %d pins different; %d mechanical pads with no pin and no net (%s)" % (
        len(named), len(set(named.values())), sum(1 for v in pcb.values() if v), len({v for v in pcb.values() if v}), len(bad),
        len(mech), " ".join("%s.%s" % k for k in mech)))
    sys.exit(1 if bad else 0)

FAB_LAYERS = "F.Cu,B.Cu,F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts"
DATED = [(re.compile(r"^%TF\.CreationDate,.*\n", re.M), ""), (re.compile(r"^; #@! TF\.CreationDate,.*\n", re.M), ""),
         (re.compile(r"(G04 Created by KiCad \(PCBNEW [^)]*\)) date [^*]*"), r"\1"),
         (re.compile(r"(; DRILL file KiCad \S+) date \S+"), r"\1"),
         (re.compile(r'\n\s*"CreationDate": "[^"]*",?'), "")]

def write_fab(pcb):
    """JLCPCB's files in fab/ beside the board, as tools/make_multiserial.py writes them: Gerbers and
    drill file with their dates taken out (the same bytes on every run), and the BOM and placement
    list of the parts JLCPCB fits. Parts with no confirmed number are listed apart, fitted by hand."""
    fab = os.path.join(os.path.dirname(os.path.abspath(pcb)), "fab")
    os.makedirs(fab, exist_ok=True)
    run = lambda *a: subprocess.run(["kicad-cli", "pcb"] + list(a), check=True,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    run("export", "gerbers", "-l", FAB_LAYERS, "--no-protel-ext", "-o", fab + "/", pcb)
    run("export", "drill", "--format", "excellon", "--excellon-units", "mm", "-o", fab + "/", pcb)
    pos = os.path.join(fab, "pos.tmp.csv")
    run("export", "pos", "--format", "csv", "--units", "mm", "--side", "both", "-o", pos, pcb)
    for f in sorted(os.listdir(fab)):
        if f.endswith((".gbr", ".gbrjob", ".drl")):
            text = open(os.path.join(fab, f)).read()
            for rx, rep_ in DATED: text = rx.sub(rep_, text)
            open(os.path.join(fab, f), "w").write(text)
    rows = list(csv.DictReader(open(pos)))
    os.remove(pos)
    packages = {r["Ref"]: r["Package"] for r in rows}
    key = lambda r: (re.match(r"[A-Z]+", r).group(), int(re.search(r"\d+", r).group()))
    groups, hand = {}, []
    for ref, sym, value, fp, pins, place, bom in PARTS:
        if not bom: continue
        c, status = supplier(bom)
        if c == "unconfirmed": hand.append((ref, bom, status)); continue
        groups.setdefault((bom, c), []).append(ref)
    with open(os.path.join(fab, NAME + "-bom.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for (bom, c), refs in sorted(groups.items(), key=lambda kv: key(sorted(kv[1], key=key)[0])):
            refs = sorted(refs, key=key)
            w.writerow([bom, ",".join(refs), packages[refs[0]], c])
    fitted = {r for refs in groups.values() for r in refs}
    with open(os.path.join(fab, NAME + "-cpl.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for r in sorted(rows, key=lambda r: key(r["Ref"])):
            if r["Ref"] not in fitted: continue
            w.writerow([r["Ref"], "%.3fmm" % float(r["PosX"]), "%.3fmm" % float(r["PosY"]),
                        "Top" if r["Side"] == "top" else "Bottom", "%g" % (float(r["Rot"]) % 360)])
    with open(os.path.join(fab, NAME + "-hand-assembled.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Designator", "Part", "LCSC Part #", "Why"])
        for ref, bom, status in sorted(hand, key=lambda h: key(h[0])):
            w.writerow([ref, bom, "unconfirmed", status])
    print("%s: Gerbers, drill, %d BOM lines, %d placements, %d parts by hand" % (fab, len(groups), len(fitted), len(hand)))

def make_bom(out):
    """The JLCPCB parts list: one row per supplier number, with its stock status."""
    rows = {}
    for ref, sym, value, fp, pins, place, bom in PARTS:
        if not bom: continue
        c, status = supplier(bom)
        key = (bom, fp.split(":")[1], c)
        rows.setdefault(key, (value, status, []))[2].append(ref)
    nat = lambda r: (re.match(r"[A-Z]+", r).group(), int(re.search(r"\d+", r).group()))
    s = io.StringIO()
    w = csv.writer(s, lineterminator="\n")
    w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #", "Quantity", "Status"])
    for (bom, fpn, c), (value, status, refs) in sorted(rows.items(), key=lambda kv: nat(sorted(kv[1][2], key=nat)[0])):
        refs = sorted(refs, key=nat)
        w.writerow([bom, ",".join(refs), fpn, c, len(refs), status])
    open(out, "w").write(s.getvalue())
    print("%s: %d lines" % (out, len(rows)))

def render(outdir):
    sys.path.insert(0, HERE)
    import tempfile
    from render_atari800xl_schematic import theme
    hw = os.path.join(ROOT, "hardware", NAME)
    os.makedirs(outdir, exist_ok=True)
    with tempfile.TemporaryDirectory() as cfg:
        colors = os.path.join(cfg, "kicad", "10.0", "colors"); os.makedirs(colors)
        json.dump(theme("dark"), open(os.path.join(colors, "fujibench-dark.json"), "w"), indent=1)
        env = dict(os.environ, KICAD_CONFIG_HOME=os.path.join(cfg, "kicad"), XDG_CONFIG_HOME=cfg)
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(["kicad-cli", "sch", "export", "svg", "--theme", "fujibench-dark", "-o", tmp,
                            os.path.join(hw, NAME + ".kicad_sch")], env=env, check=True, capture_output=True)
            svg = os.path.join(tmp, sorted(os.listdir(tmp))[0])
            subprocess.run(["rsvg-convert", "-w", "6000", "-b", "#0d1117", "-o", os.path.join(outdir, "schematic-dark.png"), svg], check=True)
            subprocess.run(["cp", svg, os.path.join(outdir, "schematic-dark.svg")], check=True)
    pcb = os.path.join(hw, NAME + ".kicad_pcb")
    for side, extra in (("top", []), ("bottom", ["--back"])):
        subprocess.run([sys.executable, os.path.join(HERE, "render_board.py"), pcb, os.path.join(outdir, "board-%s.svg" % side)]
                       + extra + ["--png", os.path.join(outdir, "board-%s.png" % side)], check=True)
    print("rendered to", outdir)

if __name__ == "__main__":
    a = sys.argv[1:]
    if a and a[0] == "compare" and len(a) == 3: compare(a[1], a[2])
    elif len(a) == 2 and a[0] == "fab": write_fab(a[1])
    elif len(a) == 2 and a[0] in ("sch", "pcb", "placed", "bom", "render"):
        if a[0] in ("pcb", "placed"): make_board(a[1], routed=a[0] == "pcb")
        else: {"sch": make_schematic, "bom": make_bom, "render": render}[a[0]](a[1])
    else: sys.exit(__doc__)
