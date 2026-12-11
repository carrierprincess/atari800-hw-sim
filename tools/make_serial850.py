#!/usr/bin/env python3
"""Build serial850, our own Atari 850-compatible interface board, as a KiCad project: schematic and
placed board, both from the one description of the circuit in this file.

usage: make_serial850.py sch     hardware/serial850/serial850.kicad_sch
       make_serial850.py pcb     hardware/serial850/serial850.kicad_pcb     (placed, not routed)
       make_serial850.py bom     hardware/serial850/serial850-bom.csv
       make_serial850.py compare <netlist exported from the schematic> hardware/serial850/serial850.kicad_pcb
       make_serial850.py render  <output folder>                          (schematic in the dark style, board top)
       make_serial850.py rotcheck <cache folder>     (each assembled footprint against JLCPCB's, for the placement list)

The circuit: an RP2040 answers on the Atari SIO bus as the 850 Interface Module (device $50-$53 and
the boot poll), and drives four RS-232 ports through six SP3232 transceivers. Port 1 has every
line of a PC COM port (TXD, RXD, RTS, CTS, DTR, DSR, DCD, RI) and two more drivers so that, wired as
a modem, it can give a computer DCD and RI; ports 2-4 have the 850's set for ports 2 and 3 (TXD,
RXD, DTR, DSR). Each port has a shunt block between its transceiver and its DE-9 that selects
MODEM wiring (the port is a computer: straight cable to a modem) or COMPUTER wiring (the port is a
modem: straight cable to a PC, an Apple II Super Serial Card or another computer). The SIO side is
the FujiNet's arrangement: an open-drain hex buffer between the bus and the microcontroller, a
pull-up on DATA IN to the computer's +5 V, an ESD diode on each line, and two SIO sockets wired in
parallel. Power comes from USB-C or a 5 V barrel jack, never from the SIO +5 V pin.

Symbols and footprints are KiCad's. The SIO socket footprint is the FujiNet board's
(hardware/fujinet/fujinet.kicad_pcb, J3), moved from the bottom to the top side; it is written to
hardware/serial850/serial850.pretty so the project carries it. Both outputs are the same bytes on
every run."""
import csv, io, json, math, os, re, subprocess, sys, uuid

SYMS = "/usr/share/kicad/symbols"
FPS = "/usr/share/kicad/footprints"
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
FUJINET_PCB = os.path.join(ROOT, "hardware", "fujinet", "fujinet.kicad_pcb")
NS = uuid.UUID("5e7a1850-0000-4000-8000-66756a696e65")
NAME = "serial850"
TITLE = "serial850: Atari 850-compatible interface"
REV = "0.1"
NC = None

# ------------------------------------------------------------------------------------------
# Supplier numbers, as found on LCSC/JLCPCB on 2026-12-11 (stock is what the search showed that day)
# ------------------------------------------------------------------------------------------
LCSC = {
    "RP2040":            ("C2040",   "extended", 49356),
    "W25Q16JVSSIQ":      ("C131025", "extended", 2085),
    "SP3232EEY":         ("C13482",  "basic",    274265),
    "74LVC07A":          ("C7659",   "extended", 5159),     # SN74LVC07ADR
    "AMS1117-3.3":       ("C6186",   "basic",    792982),
    "B5819W":            ("C8598",   "basic",    1723189),
    "ESD5Z5.0T1G":       ("C82044",  "extended", 161393),
    "USBLC6-2SC6":       ("C2827654", "extended", 170645),
    "12MHz":             ("C9002",   "basic",    309704),   # X322512MSB4SI, 20 pF load
    "USB-C":             ("C165948", "extended", 200760),   # HRO TYPE-C-31-M-12
    "DC-005":            ("C16214",  "extended", 108637),
    "DE-9 male":         ("C75750",  "extended", 7608),     # DS1037-09MNAKT74-0CC; footprint fit not checked against its drawing
    "TS-1187A":          ("C318884", "basic",    341676),
    "Header 2x10":       ("C5383109", "extended", 5846),    # 2541WV-2x10P
    "Header 2x8":        ("C68234",  "extended", 11652),    # 2.54-2*8PPin
    "LED red":           ("C2286",   "basic",    9764385),  # KT-0603R
    "LED yellow":        ("C2287",   "extended", 104522),   # KT-0603Y
    "LED yellow-green":  ("C2289",   "extended", 93423),    # KT-0603YG
    "10k":               ("C25744",  "basic",    31971775),
    "1k":                ("C11702",  "basic",    24207383),
    "4k7":               ("C25900",  "basic",    12263703),
    "5k1":               ("C25905",  "basic",    5634908),
    "15k":               ("C25756",  "basic",    1558227),
    "27":                ("C25100",  "extended", 373410),
    "100n":              ("C1525",   "basic",    36793446),
    "1u":                ("C52923",  "basic",    12895267),
    "10u":               ("C15850",  "basic",    8564694),  # 0805 25 V
    "33p":               ("C1562",   "basic",    1634117),
}
UNCONFIRMED = {
    "SIO socket": "no supplier number: the FujiNet parts list gives AT60-202-2031 with no JLCPCB number; LCSC C6126021 "
                  "carries that maker number (Amphenol ICC) but is described as a housing contact, so it is not taken as this part",
}
FIT_UNCHECKED = {   # the number is confirmed; the KiCad footprint has not been checked against the maker's drawing
    "DE-9 male": "KiCad's housed 9.9 mm / 25 mm-hole pattern",
    "DC-005": "KiCad's generic BarrelJack_Horizontal",
    "Header 2x10": "", "Header 2x8": "",
    "TS-1187A": "",
}
SHUNTS = ("C5305", "extended", 821298)       # 2.54 mm jumper shunt, loose: fitted by hand, not by the assembler

# The turn (degrees, added to the board's) and the offset (mm, in the footprint's own frame) that take
# each footprint on the board to JLCPCB's footprint for the part, found by "make_serial850.py rotcheck"
# (tools/jlc_rotcheck.py) on 2026-12-11, for the placement list once the board is routed.
JLC_CORRECTION = {   # supplier number: (turn, dx, dy)
    "C16214": (0, -3.050, 2.333),   # BarrelJack_Horizontal: 3 pads within 0.203 mm
    "C1525": (0, -0.000, -0.000),   # C_0402_1005Metric: 2 pads within 0.060 mm
    "C52923": (0, -0.000, -0.000),   # C_0402_1005Metric: 2 pads within 0.060 mm
    "C1562": (0, -0.000, -0.000),   # C_0402_1005Metric: 2 pads within 0.060 mm
    "C15850": (0, -0.000, -0.000),   # C_0805_2012Metric: 2 pads within 0.050 mm
    "C9002": (0, -0.000, -0.000),   # Crystal_SMD_3225-4Pin_3.2x2.5mm: 4 pads within 0.000 mm
    "C75750": (0, 5.538, 1.420),   # DSUB-9_Pins_Horizontal_P2.77x2.84mm_EdgePinOffset9.90mm_Housed_MountingHolesOffset11.32mm: 9 pads within 0.003 mm; 2 shared-number pads within 0.002 mm
    "C8598": (0, -0.000, -0.000),   # D_SOD-123: 2 pads within 0.050 mm
    "C82044": (0, -0.000, -0.000),   # D_SOD-523: 2 pads within 0.014 mm
    "C2287": (180, 0.000, -0.000),   # LED_0603_1608Metric: 2 pads within 0.037 mm
    "C2286": (180, 0.000, -0.000),   # LED_0603_1608Metric: 2 pads within 0.037 mm
    "C2289": (0, -0.000, -0.000),   # LED_0603_1608Metric: 2 pads within 0.037 mm
    "C68234": (270, 1.270, 8.890),   # PinHeader_2x08_P2.54mm_Vertical: 16 pads within 0.000 mm
    "C5383109": (270, 1.270, 11.430),   # PinHeader_2x10_P2.54mm_Vertical: 20 pads within 0.000 mm
    "C2040": (0, -0.000, -0.002),   # QFN-56-1EP_7x7mm_P0.4mm_EP3.2x3.2mm: 57 pads within 0.018 mm
    "C25744": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C11702": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25905": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25900": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25100": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25756": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C7659": (270, -0.000, -0.000),   # SOIC-14_3.9x8.7mm_P1.27mm: 14 pads within 0.145 mm
    "C131025": (270, -0.000, -0.000),   # SOIC-8_5.3x5.3mm_P1.27mm: 8 pads within 0.058 mm
    "C6186": (180, 0.000, -0.000),   # SOT-223-3_TabPin2: 2 pads within 0.180 mm; 2 shared-number pads within 0.180 mm
    "C2827654": (270, -0.000, -0.000),   # SOT-23-6: 6 pads within 0.012 mm
    "C318884": (0, -0.000, -0.000),   # SW_Push_1P1T_XKB_TS-1187A: 0 pads within 0.000 mm; 4 shared-number pads within 0.025 mm
    "C13482": (270, -0.000, -0.001),   # TSSOP-16_4.4x5mm_P0.65mm: 16 pads within 0.010 mm
    "C165948": (0, -0.000, -1.575),   # USB_C_Receptacle_HRO_TYPE-C-31-M-12: 16 pads within 0.050 mm; 4 shared-number pads within 0.155 mm
}
# Pads numbered differently in JLCPCB's footprint: KiCad pad -> the JLCPCB pads it may lie on.
PAD_MAP = {
    "C318884": {"1": ("1", "2"), "2": ("3", "4")},       # TS-1187A: KiCad numbers each contact's pair 1 and 2
    "C6186": {"2": ("2", "4")},                          # AMS1117 SOT-223: KiCad numbers the tab 2, LCSC 4
    "C75750": {"SH": ("10", "11")},                      # DE-9: the shell's mounting pads
    "C16214": {"1": ("4",), "2": ("3",), "3": ("2",)},   # DC-005: by position (LCSC numbers 2-4, KiCad 1-3)
    "C165948": {"A1": ("A1B12",), "B12": ("A1B12",), "A4": ("A4B9",), "B9": ("A4B9",),   # USB-C: doubled pads,
                "A9": ("B4A9",), "B4": ("B4A9",), "A12": ("B1A12",), "B1": ("B1A12",),   # and the shell tabs
                "SH": ("1", "2", "3", "4")},
}

# ------------------------------------------------------------------------------------------
# The circuit
# ------------------------------------------------------------------------------------------
PARTS = []      # (ref, symbol, value, footprint, {pin name or number: net}, placement, bom key)

def part(ref, sym, value, fp, pins, bom=None, **place):
    PARTS.append((ref, sym, value, fp, pins, place, bom if bom is not None else value))

R0402 = "Resistor_SMD:R_0402_1005Metric"
C0402 = "Capacitor_SMD:C_0402_1005Metric"
C0603 = "Capacitor_SMD:C_0603_1608Metric"
C0805 = "Capacitor_SMD:C_0805_2012Metric"
LED0603 = "LED_SMD:LED_0603_1608Metric"
TP = "TestPoint:TestPoint_Pad_D1.0mm"
SIO_FP = "serial850:SIO_Receptacle_Lrg_ThruHole"
DSUB_FP = "Connector_Dsub:DSUB-9_Pins_Horizontal_P2.77x2.84mm_EdgePinOffset9.90mm_Housed_MountingHolesOffset11.32mm"

BOARD_W, BOARD_H = 140.0, 100.0
ORIGIN = (100.0, 50.0)
PORT_X = [20.0, 53.33, 86.67, 120.0]            # port centers along the top (rear) edge

# --- microcontroller pin map (the design note repeats it) --------------------------------
GPIO = {
    0: "P1_TXD", 1: "P1_RXD", 2: "P1_CTS", 3: "P1_RTS",          # UART0 with hardware flow control
    4: "P1_DTR", 5: "P1_DSR", 6: "P1_DCD", 7: "P1_RI", 8: "P1_DCD_OUT", 9: "P1_RI_OUT",
    10: "P2_TXD", 11: "P2_RXD", 12: "P2_DTR", 13: "P2_DSR",
    14: "P3_TXD", 15: "P3_RXD", 16: "P3_DTR", 17: "P3_DSR",
    18: "P4_TXD", 19: "P4_RXD", 20: "P4_DTR", 21: "P4_DSR",
    22: "CMD_3V3", 23: "MOTOR_3V3", 24: "DIN_3V3", 25: "DOUT_3V3",  # 24/25 = UART1 TX/RX
    26: "PROC_3V3", 27: "INT_3V3", 28: "SIO_5V_SENSE", 29: "LED_SIO",
}

mcu = {"IOVDD": "+3V3", "USB_VDD": "+3V3", "ADC_AVDD": "+3V3", "VREG_VIN": "+3V3", "VREG_VOUT": "+1V1",
       "DVDD": "+1V1", "GND": "GND", "TESTEN": "GND", "XIN": "XIN", "XOUT": "XOUT", "SWCLK": "SWCLK",
       "SWDIO": "SWDIO", "RUN": "RUN", "USB_DP": "USB_DP", "USB_DM": "USB_DM",
       "~{QSPI_SS}": "QSPI_SS", "QSPI_SCLK": "QSPI_SCLK", "QSPI_SD0": "QSPI_SD0", "QSPI_SD1": "QSPI_SD1",
       "QSPI_SD2": "QSPI_SD2", "QSPI_SD3": "QSPI_SD3"}
for g, net in GPIO.items():
    mcu["GPIO%d" % g if g < 26 else "GPIO%d/ADC%d" % (g, g - 26)] = net
part("U1", "MCU_RaspberryPi:RP2040", "RP2040", "Package_DFN_QFN:QFN-56-1EP_7x7mm_P0.4mm_EP3.2x3.2mm", mcu,
     at=(72.0, 58.0, 0))
part("U2", "Memory_Flash:W25Q16JVSS", "W25Q16JVSSIQ", "Package_SO:SOIC-8_5.3x5.3mm_P1.27mm",
     {"~{CS}": "QSPI_SS", "DO/IO_{1}": "QSPI_SD1", "~{WP}/IO_{2}": "QSPI_SD2", "GND": "GND",
      "DI/IO_{0}": "QSPI_SD0", "CLK": "QSPI_SCLK", "~{HOLD}/~{RESET}/IO_{3}": "QSPI_SD3", "VCC": "+3V3"},
     at=(84.0, 52.0, 90))
part("Y1", "Device:Crystal_GND24", "12MHz", "Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm",
     {"1": "XIN", "3": "XTAL_R", "2": "GND", "4": "GND"}, at=(64.0, 66.0, 0))

# --- SIO -----------------------------------------------------------------------------------
SIO = {"1": "SIO_CKI", "2": "SIO_CKO", "3": "SIO_DATA_IN", "4": "GND", "5": "SIO_DATA_OUT", "6": "GND",
       "7": "SIO_CMD", "8": "SIO_MOTOR", "9": "SIO_PROCEED", "10": "SIO_5V", "11": "SIO_AUDIO",
       "12": "SIO_12V", "13": "SIO_INTERRUPT"}
part("J1", "Connector_Generic:Conn_01x13", "SIO (computer)", SIO_FP, SIO, bom="SIO socket", edge=("bottom", 24.0))
part("J2", "Connector_Generic:Conn_01x13", "SIO (next device)", SIO_FP, SIO, bom="SIO socket", edge=("bottom", 58.0))
# 74LVC07A: open-drain, 5 V tolerant, powered off it does not load the bus (Ioff); the FujiNet uses 74LS07.
part("U3", "74xx:74LS07", "74LVC07A", "Package_SO:SOIC-14_3.9x8.7mm_P1.27mm",
     {"1": "DIN_3V3", "2": "SIO_DATA_IN", "3": "PROC_3V3", "4": "SIO_PROCEED", "5": "INT_3V3",
      "6": "SIO_INTERRUPT", "9": "SIO_CMD", "8": "CMD_3V3", "11": "SIO_DATA_OUT", "10": "DOUT_3V3",
      "13": "SIO_MOTOR", "12": "MOTOR_3V3", "7": "GND", "14": "+3V3"}, at=(49.0, 70.0, 90))

_n = {"R": 0, "C": 0, "D": 0, "TP": 0, "LED": 0}
def res(value, a, b, **place):
    _n["R"] += 1
    part("R%d" % _n["R"], "Device:R", value, R0402, {"1": a, "2": b}, **place)
def cap(value, net, fp=C0402, other="GND", **place):
    _n["C"] += 1
    part("C%d" % _n["C"], "Device:C", value, fp, {"1": net, "2": other}, **place)
def tp(net, **place):
    _n["TP"] += 1
    part("TP%d" % _n["TP"], "Connector:TestPoint", net, TP, {"1": net}, bom="", **place)
def esd(net, **place):
    _n["D"] += 1
    part("D%d" % _n["D"], "Diode:ESD5Zxx", "ESD5Z5.0T1G", "Diode_SMD:D_SOD-523", {"K": net, "A": "GND"}, **place)

res("4k7", "SIO_DATA_IN", "SIO_5V", near=("U3", "2", 3.0))           # as the FujiNet (R16)
res("10k", "CMD_3V3", "+3V3", near=("U3", "8", 3.0))                   # pull-ups on the open-drain outputs
res("10k", "DOUT_3V3", "+3V3", near=("U3", "10", 3.0))
res("10k", "MOTOR_3V3", "+3V3", near=("U3", "12", 3.0))
res("10k", "SIO_MOTOR", "GND", near=("U3", "13", 3.0))                # motor line: defined when nothing drives it
res("10k", "SIO_5V", "SIO_5V_SENSE", near=("U1", "41", 4.0))          # computer on: 5 V x 15/25 = 3.0 V
res("15k", "SIO_5V_SENSE", "GND", near=("U1", "41", 5.0))
cap("100n", "+3V3", near=("U3", "14", 2.0))
for i, line in enumerate(("SIO_DATA_IN", "SIO_DATA_OUT", "SIO_CMD", "SIO_MOTOR", "SIO_PROCEED", "SIO_INTERRUPT", "SIO_5V")):
    esd(line, at=(14.0 + 3.0 * i, 77.0, 90))
    tp(line, at=(14.0 + 3.0 * i, 72.5, 0))
tp("GND", at=(35.0, 72.5, 0))

# --- power ---------------------------------------------------------------------------------
part("J3", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C", "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12",
     {"GND": "GND", "VBUS": "VBUS", "CC1": "CC1", "CC2": "CC2", "D+": "USB_CDP", "D-": "USB_CDM",
      "SBU1": NC, "SBU2": NC, "SHIELD": "GND"}, edge=("bottom", 116.0))
part("J4", "Connector:Barrel_Jack_Switch", "5V DC", "Connector_BarrelJack:BarrelJack_Horizontal",
     {"1": "DC_IN", "2": "GND", "3": "GND"}, bom="DC-005", edge=("right", 86.0))
part("U4", "Regulator_Linear:AMS1117-3.3", "AMS1117-3.3", "Package_TO_SOT_SMD:SOT-223-3_TabPin2",
     {"VI": "VIN", "VO": "+3V3", "GND": "GND"}, at=(117.0, 74.0, 0))
part("D8", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "VBUS", "K": "VIN"}, at=(110.0, 82.0, 0))
part("D9", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "DC_IN", "K": "VIN"}, at=(128.0, 76.0, 90))
part("U5", "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6", "Package_TO_SOT_SMD:SOT-23-6",
     {"I/O1": "USB_CDP", "I/O2": "USB_CDM", "GND": "GND", "VBUS": "VBUS"}, at=(104.0, 88.0, 0))
res("5k1", "CC1", "GND", near=("J3", "A5", 3.0))
res("5k1", "CC2", "GND", near=("J3", "B5", 3.0))
res("27", "USB_DP", "USB_CDP", near=("U1", "47", 3.0))
res("27", "USB_DM", "USB_CDM", near=("U1", "46", 3.0))
cap("10u", "VIN", C0805, near=("U4", "3", 3.0))
cap("10u", "+3V3", C0805, near=("U4", "2", 3.5))
cap("100n", "+3V3", near=("U4", "2", 5.0))
part("LED1", "Device:LED", "red", LED0603, {"A": "LED1_A", "K": "GND"}, bom="LED red", at=(76.0, 96.5, 90))
res("1k", "+3V3", "LED1_A", near=("LED1", "2", 2.0))

# --- microcontroller support ---------------------------------------------------------------
res("1k", "XOUT", "XTAL_R", near=("Y1", "3", 2.0))
cap("33p", "XIN", near=("Y1", "1", 2.0))
cap("33p", "XTAL_R", near=("Y1", "3", 2.6))
for pin in ("1", "10", "22", "33", "42", "49"):
    cap("100n", "+3V3", near=("U1", pin, 2.0))
cap("100n", "+3V3", near=("U1", "48", 2.4))            # USB_VDD
cap("100n", "+3V3", near=("U1", "43", 2.4))            # ADC_AVDD
cap("1u", "+3V3", near=("U1", "44", 2.6))              # VREG_VIN
cap("1u", "+1V1", near=("U1", "45", 2.6))              # VREG_VOUT
cap("100n", "+1V1", near=("U1", "23", 2.0))
cap("100n", "+1V1", near=("U1", "50", 2.0))
cap("100n", "+3V3", near=("U2", "8", 2.0))
res("10k", "RUN", "+3V3", near=("U1", "26", 3.0))
res("1k", "QSPI_SS", "BOOT_SW", near=("U2", "1", 3.0))
part("SW1", "Switch:SW_Push", "BOOT", "Button_Switch_SMD:SW_Push_1P1T_XKB_TS-1187A", {"1": "BOOT_SW", "2": "GND"},
     bom="TS-1187A", at=(133.0, 52.0, 90))
part("SW2", "Switch:SW_Push", "RESET", "Button_Switch_SMD:SW_Push_1P1T_XKB_TS-1187A", {"1": "RUN", "2": "GND"},
     bom="TS-1187A", at=(133.0, 62.0, 90))
tp("SWCLK", near=("U1", "24", 4.0))
tp("SWDIO", near=("U1", "25", 4.5))

# --- activity lights along the front edge: SIO from a pin, the ports from their logic lines --
part("LED2", "Device:LED", "yellow", LED0603, {"A": "LED2_A", "K": "LED_SIO"}, bom="LED yellow", at=(79.5, 96.5, 90))
res("1k", "+3V3", "LED2_A", near=("LED2", "2", 2.0))
LEDS = []
for p in range(1, 5):
    for kind, color in (("TXD", "yellow"), ("RXD", "yellow-green")):
        LEDS.append((p, kind, color))
for i, (p, kind, color) in enumerate(LEDS):
    ref = "LED%d" % (3 + i)
    # off while the line idles high, lit by each start bit and each 0 bit
    part(ref, "Device:LED", color, LED0603, {"A": "%s_A" % ref, "K": "P%d_%s" % (p, kind)}, bom="LED " + color,
         at=(83.0 + 2.6 * i + (1.0 if i >= 2 else 0) + (1.0 if i >= 4 else 0) + (1.0 if i >= 6 else 0), 96.5, 90))
    res("1k", "+3V3", "%s_A" % ref, near=(ref, "2", 2.0))

# --- the RS-232 ports ------------------------------------------------------------------------
def sp3232(ref, t1, t2, r1, r2, port_x, dx):
    """t = (logic net, RS-232 net), r = (RS-232 net, logic net); None for an unused channel."""
    pins = {"C1+": ref + "_C1P", "C1-": ref + "_C1N", "C2+": ref + "_C2P", "C2-": ref + "_C2N",
            "VS+": ref + "_VP", "VS-": ref + "_VN", "VCC": "+3V3", "GND": "GND"}
    for (i, o), (pi, po) in ((t1 or ("GND", NC), ("T1IN", "T1OUT")), (t2 or ("GND", NC), ("T2IN", "T2OUT"))):
        pins[pi], pins[po] = i, o                          # an unused driver input is tied low
    for (i, o), (pi, po) in ((r1 or (NC, NC), ("R1IN", "R1OUT")), (r2 or (NC, NC), ("R2IN", "R2OUT"))):
        pins[pi], pins[po] = i, o
    part(ref, "Interface_UART:MAX3232", "SP3232EEY", "Package_SO:TSSOP-16_4.4x5mm_P0.65mm", pins,
         at=(port_x + dx, 33.0, 0))
    cap("100n", ref + "_C1P", other=ref + "_C1N", near=(ref, "1", 2.2))
    cap("100n", ref + "_C2P", other=ref + "_C2N", near=(ref, "4", 2.4))
    cap("100n", ref + "_VP", near=(ref, "2", 2.6))
    cap("100n", ref + "_VN", near=(ref, "6", 2.6))
    cap("100n", "+3V3", near=(ref, "16", 2.2))

def rs(p, name): return "P%d_%s_RS" % (p, name)        # an RS-232 level line at the transceiver
def db(p, pin): return "P%d_DB%d" % (p, pin)           # a DE-9 pin

# port 1: three transceivers (TXD RTS | RXD CTS), (DTR DCD_OUT | DSR DCD), (RI_OUT | RI)
x = PORT_X[0]
sp3232("U6", ("P1_TXD", rs(1, "TXD")), ("P1_RTS", rs(1, "RTS")), (rs(1, "RXD"), "P1_RXD"), (rs(1, "CTS"), "P1_CTS"), x, -10.0)
sp3232("U7", ("P1_DTR", rs(1, "DTR")), ("P1_DCD_OUT", rs(1, "DCD_OUT")), (rs(1, "DSR"), "P1_DSR"), (rs(1, "DCD"), "P1_DCD"), x, 0.0)
sp3232("U8", ("P1_RI_OUT", rs(1, "RI_OUT")), None, (rs(1, "RI"), "P1_RI"), None, x, 10.0)
for p, ref in ((2, "U9"), (3, "U10"), (4, "U11")):
    sp3232(ref, ("P%d_TXD" % p, rs(p, "TXD")), ("P%d_DTR" % p, rs(p, "DTR")),
           (rs(p, "RXD"), "P%d_RXD" % p), (rs(p, "DSR"), "P%d_DSR" % p), PORT_X[p - 1], 0.0)

# The shunt blocks. A 2-row header is a row of 2x2 squares: pins (4s+1, 4s+3) on one row and
# (4s+2, 4s+4) on the other. MODEM = both shunts along the rows (1-3, 2-4); COMPUTER = both shunts
# across (1-2, 3-4). Each square is (top left, top right, bottom left, bottom right) = pins
# (4s+1, 4s+3, 4s+2, 4s+4); None is a parking pin with nothing on it.
def squares(p):
    sq = [(rs(p, "TXD"), db(p, 3), db(p, 2), rs(p, "RXD")),         # TXD on 3 (modem) or 2 (computer)
          (rs(p, "DTR"), db(p, 4), db(p, 6), rs(p, "DSR"))]         # DTR on 4 or 6
    if p == 1:
        sq += [(rs(p, "RTS"), db(p, 7), db(p, 8), rs(p, "CTS")),    # RTS on 7 or 8
               (db(p, 1), rs(p, "DCD"), rs(p, "DCD_OUT"), None),    # pin 1: DCD read, or DCD driven
               (db(p, 9), rs(p, "RI"), rs(p, "RI_OUT"), None)]      # pin 9: RI read, or RI driven
    else:
        sq += [(db(p, 1), None, rs(p, "DTR"), None),                # computer wiring: DCD follows our DTR
               (db(p, 7), None, db(p, 8), None)]                    # computer wiring: RTS looped to CTS
    return sq

for p in range(1, 5):
    sq = squares(p)
    pins = {}
    for s, (tl, tr, bl, br) in enumerate(sq):
        pins.update({str(4 * s + 1): tl, str(4 * s + 3): tr, str(4 * s + 2): bl, str(4 * s + 4): br})
    n = 2 * len(sq)
    part("JP%d" % p, "Connector_Generic:Conn_02x%02d_Odd_Even" % n, "Port %d MODEM/COMPUTER" % p,
         "Connector_PinHeader_2.54mm:PinHeader_2x%02d_P2.54mm_Vertical" % n, pins, bom="Header 2x%d" % n,
         at=(PORT_X[p - 1], 18.5, 90))
    dsub = {str(k): db(p, k) for k in range(1, 10)}
    dsub["5"] = "GND"
    for k in (1, 7, 8, 9):
        if p > 1 and k == 9: dsub["9"] = NC                       # ports 2-4: no RI
    dsub["SH"] = "GND"
    part("J%d" % (4 + p), "Connector:DE9_Pins_MountingHoles", "Port %d" % p, DSUB_FP, dsub, bom="DE-9 male",
         edge=("top", PORT_X[p - 1]))
    tp("P%d_TXD" % p, near=("U%d" % (6 if p == 1 else 7 + p), "11", 5.0))
    tp("P%d_RXD" % p, near=("U%d" % (6 if p == 1 else 7 + p), "12", 5.0))

POWER_FLAGS = ["GND", "VIN", "VBUS", "DC_IN", "SIO_5V"]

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

_libs = {}
def library_symbol(lib, name):
    """The symbol as a schematic stores it: named LIB:NAME, with a derived symbol flattened."""
    if lib not in _libs: _libs[lib] = parse(open("%s/%s.kicad_sym" % (SYMS, lib)).read())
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

def symbol_def(symname):
    lib, name = symname.split(":")
    return library_symbol(lib, name)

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
        note = "confirmed: JLCPCB %s part, %d in stock on 2026-12-11" % (kind, stock)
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
            fitted = not ref.startswith(("#", "TP"))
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
                    items.append(["label", Q(net), ["at", num(wx), num(wy), str(la)],
                                  ["effects", ["font", ["size", "1.27", "1.27"]], ["justify", just, "bottom"]], ["uuid", uid()]])

    for ref, sym, value, fp, pins, _, bom in PARTS:
        place(ref, sym, value, fp, resolved[ref], bom)
    for i, net in enumerate(POWER_FLAGS):
        place("#FLG%02d" % (i + 1), "power:PWR_FLAG", "PWR_FLAG", "", None, "", flag_net=net)

    paper = ["paper", Q("User"), num(WIDTH + 30.0), num(pos["y"] + pos["shelf"] + 40.0)]
    sch = ["kicad_sch", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")],
           ["uuid", Q(root)], paper,
           ["title_block", ["title", Q(TITLE)], ["rev", Q(REV)], ["company", Q("fujibench.com")],
            ["comment", "1", Q("RP2040 as the 850 on the SIO bus; four RS-232 ports, each wired MODEM or COMPUTER by its shunt block")],
            ["comment", "2", Q("Generated by tools/make_serial850.py; pin map and modes in hardware/serial850/README.md")]],
           lib_symbols] + items + [["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    open(out, "w").write(dump(sch) + "\n")
    write_project(out)
    print("%s: %d parts, %d nets" % (out, len(PARTS), len(nets)))

def write_project(path):
    """The project file and the footprint library table (for the SIO socket)."""
    d = os.path.dirname(os.path.abspath(path))
    open(os.path.join(d, "fp-lib-table"), "w").write(
        '(fp_lib_table\n  (version 7)\n  (lib (name "serial850")(type "KiCad")(uri "${KIPRJMOD}/serial850.pretty")'
        '(options "")(descr "SIO socket footprint from the FujiNet board"))\n)\n')
    classes = [{"name": "Default", "clearance": 0.15, "track_width": 0.2, "via_diameter": 0.6, "via_drill": 0.3,
                "microvia_diameter": 0.3, "microvia_drill": 0.1, "diff_pair_width": 0.2, "diff_pair_gap": 0.25,
                "diff_pair_via_gap": 0.25, "wire_width": 6, "bus_width": 12, "line_style": 0,
                "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)", "priority": 2147483647},
               {"name": "Power", "clearance": 0.2, "track_width": 0.5, "via_diameter": 0.8, "via_drill": 0.4,
                "microvia_diameter": 0.3, "microvia_drill": 0.1, "diff_pair_width": 0.2, "diff_pair_gap": 0.25,
                "diff_pair_via_gap": 0.25, "wire_width": 6, "bus_width": 12, "line_style": 0,
                "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)", "priority": 0}]
    pro = {"board": {"design_settings": {"rules": {"min_clearance": 0.15, "min_track_width": 0.15,
                                                    "min_via_diameter": 0.5, "min_through_hole_diameter": 0.3,
                                                    "min_via_annular_width": 0.1, "min_copper_edge_clearance": 0.3,
                                                    "min_hole_clearance": 0.25, "min_hole_to_hole": 0.25}}},
           "net_settings": {"classes": classes, "meta": {"version": 4},
                            "netclass_patterns": [{"netclass": "Power", "pattern": n}
                                                  for n in ("+3V3", "+1V1", "VIN", "VBUS", "DC_IN", "GND")]},
           "meta": {"filename": NAME + ".kicad_pro", "version": 3}}
    open(os.path.join(d, NAME + ".kicad_pro"), "w").write(json.dumps(pro, indent=2) + "\n")

# ------------------------------------------------------------------------------------------
# Board
# ------------------------------------------------------------------------------------------
_keep = []
def sio_footprint(pcbnew, libdir):
    """The FujiNet board's SIO socket (J3, mounted on the bottom there), turned to the top side and
    written to the project's own library. Pads only: the FujiNet board has no outline for it."""
    fb = pcbnew.LoadBoard(FUJINET_PCB)                    # read only: this copy is never saved
    _keep.append(fb)
    src = next(f for f in fb.GetFootprints() if f.GetReference() == "J3")
    src.Flip(src.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)      # bottom side -> top side
    fp = pcbnew.FOOTPRINT(src)
    for p in fp.Pads(): p.SetNetCode(0)
    for t in list(fp.GetFields()) + [g for g in fp.GraphicalItems() if g.GetClass() == "PCB_TEXT"]:
        t.SetMirrored(False)
    fp.SetPosition(pcbnew.VECTOR2I(0, 0))
    fp.SetOrientationDegrees(0)
    p1 = next(p for p in fp.Pads() if p.GetNumber() == "1").GetPosition()
    fp.SetPosition(pcbnew.VECTOR2I(-p1.x, -p1.y))         # pad 1 at the origin
    return fp

def make_board(out):
    import pcbnew
    mm = lambda v: pcbnew.FromMM(float(v))
    P = lambda x, y: pcbnew.VECTOR2I(mm(ORIGIN[0] + x), mm(ORIGIN[1] + y))
    nets, resolved = netlist()
    board = pcbnew.BOARD()
    board.SetCopperLayerCount(2)
    netinfo = {}
    for name in sorted(nets):
        n = pcbnew.NETINFO_ITEM(board, name)
        board.Add(n)
        netinfo[name] = n
    ids = [0]
    def stable_id(item):
        ids[0] += 1
        item.SetUuid(pcbnew.KIID(str(uuid.uuid5(NS, "board %d" % ids[0]))))

    outline = [(0, 0), (BOARD_W, 0), (BOARD_W, BOARD_H), (0, BOARD_H)]
    for a, b in zip(outline, outline[1:] + outline[:1]):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(P(*a)); s.SetEnd(P(*b))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        board.Add(s)

    # the SIO socket footprint, kept in the project's library
    libdir = os.path.join(os.path.dirname(os.path.abspath(out)), NAME + ".pretty")
    os.makedirs(libdir, exist_ok=True)
    sio = sio_footprint(pcbnew, libdir)
    sio.SetFPID(pcbnew.LIB_ID(NAME, "SIO_Receptacle_Lrg_ThruHole"))
    sio.SetReference("J**"); sio.SetValue("SIO_Receptacle_Lrg_ThruHole")
    mod = os.path.join(libdir, "SIO_Receptacle_Lrg_ThruHole.kicad_mod")
    io_ = pcbnew.PCB_IO_MGR.FindPlugin(pcbnew.PCB_IO_MGR.KICAD_SEXP)
    io_.FootprintSave(libdir, sio)
    text = open(mod).read()
    k = [0]
    def fix(m):
        k[0] += 1
        return '(uuid "%s")' % uuid.uuid5(NS, "sio fp %d" % k[0])
    open(mod, "w").write(re.sub(r'\(uuid "[0-9a-f-]+"\)', fix, text))

    placed, boxes = {}, []
    def box_of(fp, margin=0.15):
        fp.BuildCourtyardCaches()
        c = fp.GetCourtyard(pcbnew.F_CrtYd).BBox()
        if c.GetWidth() <= 0: c = fp.GetBoundingBox(False)
        return (pcbnew.ToMM(c.GetLeft()) - margin, pcbnew.ToMM(c.GetTop()) - margin,
                pcbnew.ToMM(c.GetRight()) + margin, pcbnew.ToMM(c.GetBottom()) + margin)
    owners = []
    def clash(b):
        return any(b[0] < o[2] and o[0] < b[2] and b[1] < o[3] and o[1] < b[3] for o in boxes)
    def clash_with(b):
        return [owners[i] for i, o in enumerate(boxes) if b[0] < o[2] and o[0] < b[2] and b[1] < o[3] and o[1] < b[3]]
    def load(ref, value, fpname, table):
        lib, name = fpname.split(":")
        if lib == NAME: fp = pcbnew.FootprintLoad(libdir, name)
        else: fp = pcbnew.FootprintLoad("%s/%s.pretty" % (FPS, lib), name)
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
    def to_board(fp):
        return [(pcbnew.ToMM(p.GetPosition().x) - ORIGIN[0], pcbnew.ToMM(p.GetPosition().y) - ORIGIN[1]) for p in fp.Pads()]

    by_ref = {}
    for ref, sym, value, fpname, pins, place, bom in PARTS:
        by_ref[ref] = (value, fpname, resolved[ref], place)

    # 1. connectors on the edges: the side the body reaches out to faces the edge
    reserve = []
    for ref, (value, fpname, table, place) in by_ref.items():
        if "edge" not in place: continue
        side, along = place["edge"]
        fp = load(ref, value, fpname, table)
        if fpname == SIO_FP:
            # the FujiNet board has the socket's mouth 15.3 mm past its outer pad row (95.93 - 80.58)
            fp.SetOrientationDegrees(0)
            fp.SetPosition(P(0, 0))
            pads = to_board(fp)
            cx = (min(x for x, y in pads) + max(x for x, y in pads)) / 2
            fp.SetPosition(P(along - cx, BOARD_H - 15.35 - max(y for x, y in pads)))
            pads = to_board(fp)
            # no outline is known for the socket body: keep a clear area from its pads to the edge
            reserve.append((min(x for x, y in pads) - 4.0 + ORIGIN[0], min(y for x, y in pads) - 2.0 + ORIGIN[1],
                            max(x for x, y in pads) + 4.0 + ORIGIN[0], BOARD_H + ORIGIN[1]))
            placed[ref] = fp
            continue
        best = None
        for rot in (0, 90, 180, 270):
            fp.SetOrientationDegrees(rot)
            fp.SetPosition(P(0, 0))
            b = box_of(fp, 0)
            pads = to_board(fp)
            px = (min(x for x, y in pads), min(y for x, y in pads), max(x for x, y in pads), max(y for x, y in pads))
            reach = {"top": px[1] - (b[1] - ORIGIN[1]), "bottom": (b[3] - ORIGIN[1]) - px[3],
                     "left": px[0] - (b[0] - ORIGIN[0]), "right": (b[2] - ORIGIN[0]) - px[2]}[side]
            if not best or reach > best[0] + 1e-6: best = (reach, rot)
        fp.SetOrientationDegrees(best[1])
        fp.SetPosition(P(0, 0))
        b = box_of(fp, 0)
        bx = ((b[0] + b[2]) / 2 - ORIGIN[0], (b[1] + b[3]) / 2 - ORIGIN[1])
        if fpname == DSUB_FP:
            # the footprint's pin-PCB offset: the 6-9 row is 9.9 mm inside the edge (its mounting holes 11.32 mm)
            if side != "top": sys.exit("%s: the D-sub is only placed on the top edge" % ref)
            pads = {p.GetNumber(): xy for xy, p in zip(to_board(fp), fp.Pads()) if p.GetNumber() != "SH"}
            row69 = [pads[k][1] for k in "6789"]
            if max(row69) > min(pads[k][1] for k in "12345"): sys.exit("%s: pin row 6-9 is not toward the edge" % ref)
            pc = (min(x for x, y in pads.values()) + max(x for x, y in pads.values())) / 2
            fp.SetPosition(P(along - pc, 9.9 - row69[0]))
        else:                           # the body's front is flush with the edge
            if side == "bottom": fp.SetPosition(P(along - bx[0], BOARD_H - (b[3] - ORIGIN[1])))
            elif side == "top": fp.SetPosition(P(along - bx[0], -(b[1] - ORIGIN[1])))
            elif side == "right": fp.SetPosition(P(BOARD_W - (b[2] - ORIGIN[0]), along - bx[1]))
            else: fp.SetPosition(P(-(b[0] - ORIGIN[0]), along - bx[1]))
        placed[ref] = fp
        boxes.append(box_of(fp)); owners.append(ref)
        if os.environ.get("SHOW_BOXES"): print(ref, ["%.1f" % (v - ORIGIN[i % 2]) for i, v in enumerate(boxes[-1])])
    boxes.extend(reserve); owners.extend("reserve %d" % i for i in range(len(reserve)))
    if os.environ.get("SHOW_BOXES"):
        for r in reserve: print("reserve", ["%.1f" % (v - ORIGIN[i % 2]) for i, v in enumerate(r)])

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
        if clash(nb): sys.exit("%s: placed on top of %s at %s" % (ref, clash_with(nb), place["at"]))
        placed[ref] = fp
        boxes.append(nb); owners.append(ref)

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
                if clash(b): continue
                cost = math.hypot(dx, dy)
                if q0: cost += 0.3 * math.hypot(q0[0] + x - tx, q0[1] + y - ty)
                if not best or cost < best[0]: best = (cost, rot, x, y)
                break
        if not best: sys.exit("%s: no room near %s pad %s" % (ref, tref, tpin))
        fp.SetOrientationDegrees(best[1])
        fp.SetPosition(P(best[2], best[3]))
        placed[ref] = fp
        boxes.append(box_of(fp)); owners.append(ref)

    for fp in board.GetFootprints():
        stable_id(fp)
        fp.Value().SetLayer(pcbnew.F_Fab)
        bom = next(b for r, s, v, f, pn, pl, b in PARTS if r == fp.GetReference())
        if not fp.GetReference().startswith("TP"):
            lcsc = supplier(bom)
            for name, text in (("LCSC", lcsc[0]), ("LCSC status", lcsc[1])):
                fp.SetField(name, text)
                next(f for f in fp.GetFields() if f.GetName() == name).SetVisible(False)

    silk(board, pcbnew, placed, P, mm)
    shown = place_references(board, pcbnew, mm)
    for layer in (pcbnew.F_Cu, pcbnew.B_Cu):          # ground on both sides
        z = pcbnew.ZONE(board)
        z.SetLayer(layer)
        z.SetNet(netinfo["GND"])
        z.SetZoneName("GND")
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
        z.SetMinThickness(mm(0.2))
        o = z.Outline(); o.NewOutline()
        for a in outline: o.Append(mm(ORIGIN[0] + a[0]), mm(ORIGIN[1] + a[1]))
        board.Add(z)
    tb = board.GetTitleBlock()
    tb.SetTitle(TITLE); tb.SetCompany("fujibench.com"); tb.SetRevision(REV)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    pcbnew.SaveBoard(out, board)
    write_project(out)

    subprocess.run([sys.executable, os.path.join(HERE, "stamp_fujibench.py"), "--move", out], check=True)
    count = [0]
    def stable(m):
        count[0] += 1
        return '(uuid "%s")' % uuid.uuid5(NS, "pcb %d" % count[0])
    text = re.sub(r'\(uuid "[0-9a-f-]+"\)', stable, open(out).read())
    open(out, "w").write(text)
    print("%s: %d footprints, %d nets; %d references on the silkscreen, %d on the fabrication layer only" % (
        out, len(board.GetFootprints()), len(nets), shown, len(board.GetFootprints()) - shown))

def silk(board, pcbnew, placed, P, mm):
    """Port names and the shunt rule by each block, ticks between its 2x2 squares, the lights' names."""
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
    def line(a, b):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(P(*a)); s.SetEnd(P(*b))
        s.SetLayer(pcbnew.F_SilkS); s.SetWidth(mm(0.15))
        board.Add(s)
    for p in range(1, 5):
        fp = placed["JP%d" % p]
        pads = {q.GetNumber(): (pcbnew.ToMM(q.GetPosition().x) - ORIGIN[0], pcbnew.ToMM(q.GetPosition().y) - ORIGIN[1])
                for q in fp.Pads()}
        ys = [y for x, y in pads.values()]
        for s in range(1, len(pads) // 4):          # a tick below the block between squares (the D-sub is above)
            x = (pads[str(4 * s - 1)][0] + pads[str(4 * s + 1)][0]) / 2
            line((x, max(ys) + 2.0), (x, max(ys) + 2.9))
        text("P%d  MODEM: shunts =   COMPUTER: shunts ||" % p, PORT_X[p - 1], max(ys) + 4.0, 0.8)
    for ref, name in (("J1", "SIO IN"), ("J2", "SIO CHAIN")):
        fp = placed[ref]
        y = min(pcbnew.ToMM(q.GetPosition().y) for q in fp.Pads()) - ORIGIN[1] - 2.6
        x = sum(pcbnew.ToMM(q.GetPosition().x) for q in fp.Pads()) / len(list(fp.Pads())) - ORIGIN[0]
        text(name, x, y, 1.0)
    names = ["PWR", "SIO"] + ["%d%s" % (p, k[0]) for p, k, c in LEDS]
    for i, name in enumerate(names):
        q = placed["LED%d" % (i + 1)].GetPosition()
        text(name, pcbnew.ToMM(q.x) - ORIGIN[0], 91.0, 0.8, angle=90)
    text("serial850 rev %s" % REV, 70.0, 88.0, 1.0, pcbnew.B_SilkS)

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
            sch[(ref, pin)] = None if name.startswith("unconnected-") else name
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
    bad = [(k, sch.get(k, "absent"), pcb.get(k, "absent")) for k in keys if sch.get(k, "absent") != pcb.get(k, "absent")]
    for k, a, c in bad[:40]: print("DIFFERENT %s pin %s: schematic %s, board %s" % (k[0], k[1], a, c))
    named = {k: v for k, v in sch.items() if v}
    print("schematic: %d pins on %d nets; board: %d pads on %d nets; %d pins different" % (
        len(named), len(set(named.values())), sum(1 for v in pcb.values() if v), len({v for v in pcb.values() if v}), len(bad)))
    sys.exit(1 if bad else 0)

def make_bom(out):
    """The JLCPCB parts list: one row per supplier number, with its stock status."""
    rows = {}
    for ref, sym, value, fp, pins, place, bom in PARTS:
        if ref.startswith("TP"): continue
        c, status = supplier(bom)
        key = (bom, fp.split(":")[1], c)
        rows.setdefault(key, (value, status, []))[2].append(ref)
    nat = lambda r: (re.match(r"[A-Z]+", r).group(), int(re.search(r"\d+", r).group()))
    s = io.StringIO()
    w = csv.writer(s, lineterminator="\n")
    w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #", "Quantity", "Status"])
    for (bom, fpn, c), (value, status, refs) in sorted(rows.items(), key=lambda kv: nat(sorted(kv[1][2], key=nat)[0])):
        refs = sorted(refs, key=nat)
        w.writerow([bom if bom not in LCSC or bom in ("12MHz",) else bom, ",".join(refs), fpn, c, len(refs), status])
    c, kind, stock = SHUNTS
    w.writerow(["Jumper shunt 2.54 mm (loose, fitted by hand: 34 for all four blocks)", "", "", c, 34,
                "confirmed: JLCPCB %s part, %d in stock on 2026-12-11; not placed by the assembler" % (kind, stock)])
    open(out, "w").write(s.getvalue())
    print("%s: %d lines" % (out, len(rows) + 1))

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
    svg = os.path.join(outdir, "board-top.svg")
    subprocess.run(["kicad-cli", "pcb", "export", "svg", "--layers", "F.Cu,F.SilkS,Edge.Cuts,F.CrtYd",
                    "--mode-single", "--fit-page-to-board", "--exclude-drawing-sheet", "-o", svg, pcb], check=True, capture_output=True)
    subprocess.run(["rsvg-convert", "-w", "3000", "-b", "#ffffff", "-o", os.path.join(outdir, "board-top.png"), svg], check=True)
    print("rendered to", outdir)

def rotcheck(cache):
    """Each assembled footprint on the board against JLCPCB's for its part number
    (tools/jlc_rotcheck.py): prints the lines JLC_CORRECTION holds, and any part it could not check."""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import jlc_rotcheck
    fitted = {}
    for ref, sym, value, fp, pins, place, bom in PARTS:
        c = supplier(bom)[0]
        if c != "unconfirmed": fitted[ref] = c
    items, board = jlc_rotcheck.board_parts(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "hardware",
                                                         "serial850", "serial850.kicad_pcb"), fitted)
    jlc_rotcheck.check(items, cache, PAD_MAP)
    sys.stdout.flush()
    os._exit(0)

if __name__ == "__main__":
    a = sys.argv[1:]
    if a and a[0] == "compare" and len(a) == 3: compare(a[1], a[2])
    elif len(a) == 2 and a[0] == "rotcheck": rotcheck(a[1])
    elif len(a) == 2 and a[0] in ("sch", "pcb", "bom", "render"):
        {"sch": make_schematic, "pcb": make_board, "bom": make_bom, "render": render}[a[0]](a[1])
    else: sys.exit(__doc__)
