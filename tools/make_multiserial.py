#!/usr/bin/env python3
"""Build multiserial, our own SIO-to-everything serial board for the Atari, as a KiCad project:
schematic and board, both from the one description of the circuit in this file.

usage: make_multiserial.py sch     hardware/multiserial/multiserial.kicad_sch
       make_multiserial.py placed  hardware/multiserial/multiserial.kicad_pcb   (placed, not routed: input to the router)
       make_multiserial.py pcb     hardware/multiserial/multiserial.kicad_pcb   (placed and routed from multiserial.ses)
       make_multiserial.py bom     hardware/multiserial/multiserial-bom.csv
       make_multiserial.py fab     hardware/multiserial/multiserial.kicad_pcb   (JLCPCB files in hardware/multiserial/fab)
       make_multiserial.py compare <netlist exported from the schematic> hardware/multiserial/multiserial.kicad_pcb
       make_multiserial.py render  <output folder>

The circuit: an RP2350B answers on the Atari SIO bus as an 850 Interface Module (R1:-R4:) and owns
every port: four RS-232 ports on PC-pinout DE-9 plugs, a TTL serial header at 3.3 V or 5 V, RS-422/485,
infrared, the Qwiic bus and the USB-C port. An ESP32-S3 module (8 MB flash, 8 MB PSRAM) gives it
Wi-Fi, and runs the CAN controller (TWAI) and MIDI. The two talk over a UART with hardware flow
control; the RP2350B is the only USB device and passes a second USB serial channel through to the
ESP32's boot UART, with its EN and IO0 lines, so both chips are programmed over the one USB-C port.

Each RS-232 port is wired as a computer (MODEM: straight cable to a modem) or as a modem (COMPUTER:
straight cable to a PC) by the microcontroller, with no jumpers: every pin of the plug that changes
direction has a driver and a receiver, in two groups of MAX3221 transceivers (one driver and one
receiver each, driver shut off by FORCEOFF, receiver output off by EN). The port's MODE line turns
one group on and the other off; a 74HC04 makes the second polarity, so both groups can never drive
together. The setting is a command from the Atari or from the bench block's face, kept per port.

Symbols and footprints are KiCad's, except two kept in hardware/multiserial/multiserial.pretty: the
SIO socket (the FujiNet board's, J3, moved to the top side) and the DIN-504 MIDI socket (converted
from LCSC/EasyEDA and corrected to the maker's drawing; see the footprint's description). Every
output is the same bytes on every run."""
import csv, io, json, math, os, re, subprocess, sys, uuid

SYMS = "/usr/share/kicad/symbols"
FPS = "/usr/share/kicad/footprints"
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
FUJINET_PCB = os.path.join(ROOT, "hardware", "fujinet", "fujinet.kicad_pcb")
NS = uuid.UUID("5e7a1850-0000-4000-8000-6d756c746973")
NAME = "multiserial"
TITLE = "multiserial: SIO to RS-232, TTL, RS-422/485, CAN, MIDI, IR, Qwiic and Wi-Fi"
REV = "0.1"
NC = None

# ------------------------------------------------------------------------------------------
# Supplier numbers, as found on LCSC/JLCPCB on 2026-12-11 (stock is what the search showed that day)
# ------------------------------------------------------------------------------------------
LCSC = {
    "RP2350B":           ("C42415655", "extended", 6486),
    "ESP32-S3-WROOM-1-N8R8": ("C2913201", "extended", 10486),
    "W25Q128JVSIQ":      ("C97521",  "basic",    69183),
    "MAX3221CPWR":       ("C109444", "extended", 5297),
    "TCA9555PWR":        ("C465732", "extended", 17017),
    "74HC04D":           ("C5590",   "extended", 124642),   # 74HC04D,653
    "74LVC07A":          ("C7659",   "extended", 5159),     # SN74LVC07ADR
    "SN74LVC2T45DCUR":   ("C15741",  "extended", 36765),
    "TPS2116DRLR":       ("C3235557", "extended", 39416),
    "SN65HVD230DR":      ("C12084",  "extended", 101376),
    "TS5A23157DGSR":     ("C11133",  "extended", 11359),
    "SP3491EN-L/TR":     ("C26737",  "extended", 2189),
    "H11L1":             ("C78588",  "extended", 2180),     # DIP-6
    "TSOP38238":         ("C141632", "extended", 70115),
    "IR333C-A":          ("C5130",   "extended", 12082),    # 940 nm, 5 mm
    "AO3400A":           ("C20917",  "basic",    1396630),
    "1N4148W":           ("C81598",  "basic",    3232259),
    "AMS1117-3.3":       ("C6186",   "basic",    792982),
    "B5819W":            ("C8598",   "basic",    1723189),
    "ESD5Z5.0T1G":       ("C82044",  "extended", 161393),
    "USBLC6-2SC6":       ("C2827654", "extended", 170645),
    "12MHz":             ("C9002",   "basic",    309704),   # X322512MSB4SI, 20 pF load
    "3.3uH":             ("C98331",  "extended", 5532),     # MPL2012S3R3MHT, 900 mA
    "USB-C":             ("C165948", "extended", 200760),   # HRO TYPE-C-31-M-12
    "DC-005":            ("C16214",  "extended", 108637),
    "DE-9 male":         ("C75750",  "extended", 7608),     # DS1037-09MNAKT74-0CC
    "DIN-504":           ("C23689428", "extended", 3964),
    "SM04B-SRSS-TB":     ("C160404", "extended", 32950),    # Qwiic
    "SM05B-SRSS-TB":     ("C136657", "extended", 34309),    # TTL serial
    "SM04B-GHS-TB":      ("C189895", "extended", 85742),    # CAN
    "Header 1x5":        ("C32713271", "extended", 37107),  # HX PZ2.54-1x5P ZZ
    "Header 2x14":       ("C42372522", "extended", 347),    # HX PZ2.54-2x14P ZZ
    "TS-1187A":          ("C318884", "basic",    341676),
    "LED red":           ("C2286",   "basic",    9764385),  # KT-0603R
    "LED yellow":        ("C2287",   "extended", 104522),   # KT-0603Y
    "LED yellow-green":  ("C2289",   "extended", 93423),    # KT-0603YG
    "10k":               ("C25744",  "basic",    31971775),
    "1k":                ("C11702",  "basic",    24207383),
    "4k7":               ("C25900",  "basic",    12263703),
    "5k1":               ("C25905",  "basic",    5634908),
    "15k":               ("C25756",  "basic",    1558227),
    "27":                ("C25100",  "extended", 373410),
    "33":                ("C25105",  "basic",    4031465),
    "10":                ("C25077",  "basic",    2402612),
    "100":               ("C25076",  "basic",    7364324),
    "120":               ("C25079",  "basic",    2812837),
    "220":               ("C25091",  "basic",    1624840),
    "47 0805":           ("C17714",  "basic",    729833),
    "100n":              ("C1525",   "basic",    36793446),
    "1u":                ("C52923",  "basic",    12895267),
    "4u7":               ("C7503507", "extended", 168475),  # 0603 10 V X5R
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
    "Header 1x5": "", "Header 2x14": "", "TS-1187A": "",
    "TSOP38238": "KiCad's Vishay MINICAST pattern, from the symbol's own footprint",
    "DIN-504": "LCSC/EasyEDA footprint corrected to the maker's drawing; check against a sample before ordering",
}

# ------------------------------------------------------------------------------------------
# The circuit
# ------------------------------------------------------------------------------------------
PARTS = []      # (ref, symbol, value, footprint, {pin name or number: net}, placement, bom key)

def part(ref, sym, value, fp, pins, bom=None, **place):
    PARTS.append((ref, sym, value, fp, pins, place, bom if bom is not None else value))

R0402 = "Resistor_SMD:R_0402_1005Metric"
R0805 = "Resistor_SMD:R_0805_2012Metric"
C0402 = "Capacitor_SMD:C_0402_1005Metric"
C0603 = "Capacitor_SMD:C_0603_1608Metric"
C0805 = "Capacitor_SMD:C_0805_2012Metric"
LED0603 = "LED_SMD:LED_0603_1608Metric"
TP = "TestPoint:TestPoint_Pad_D1.0mm"
SIO_FP = NAME + ":SIO_Receptacle_Lrg_ThruHole"
DIN_FP = NAME + ":DIN-504_Legion_C23689428"
DSUB_FP = "Connector_Dsub:DSUB-9_Pins_Horizontal_P2.77x2.84mm_EdgePinOffset9.90mm_Housed_MountingHolesOffset11.32mm"
TSSOP16 = "Package_SO:TSSOP-16_4.4x5mm_P0.65mm"
ESP_FP = "RF_Module:ESP32-S3-WROOM-1"

BOARD_W, BOARD_H = 180.0, 125.0
ORIGIN = (100.0, 50.0)
PORT_X = [24.0, 58.0, 92.0, 126.0]               # port centers along the top (rear) edge

_n = {"R": 0, "C": 0, "D": 0, "TP": 0, "LED": 0, "U": 0}
def res(value, a, b, fp=R0402, bom=None, **place):
    _n["R"] += 1
    part("R%d" % _n["R"], "Device:R", value, fp, {"1": a, "2": b}, bom=bom, **place)
def cap(value, net, fp=C0402, other="GND", **place):
    _n["C"] += 1
    part("C%d" % _n["C"], "Device:C", value, fp, {"1": net, "2": other}, **place)
def tp(net, **place):
    _n["TP"] += 1
    part("TP%d" % _n["TP"], "Connector:TestPoint", net, TP, {"1": net}, bom="", **place)
def esd(net, **place):
    _n["D"] += 1
    part("D%d" % _n["D"], "Diode:ESD5Zxx", "ESD5Z5.0T1G", "Diode_SMD:D_SOD-523", {"K": net, "A": "GND"}, **place)
def uref():
    _n["U"] += 1
    return "U%d" % _n["U"]

# --- RP2350B: SIO, the RS-232 ports, TTL, RS-422/485, IR, Qwiic, USB (the design note repeats the map) ---
RP_GPIO = {
    0: "DIN_3V3", 1: "DOUT_3V3",                     # UART0: SIO data
    2: "CMD_3V3", 3: "MOTOR_3V3",
    4: "LINK_TX", 5: "LINK_RX", 6: "LINK_CTS", 7: "LINK_RTS",   # UART1 with flow control: the ESP32 link
    8: "PROC_3V3", 9: "INT_3V3", 10: "ESP_EN", 11: "ESP_IO0",
    12: "P1_TXD", 13: "P1_RXD", 14: "P1_RTS", 15: "P1_CTS",     # PIO from here to GPIO34
    16: "P2_TXD", 17: "P2_RXD", 18: "P2_RTS", 19: "P2_CTS",
    20: "P3_TXD", 21: "P3_RXD", 22: "P3_RTS", 23: "P3_CTS",
    24: "P4_TXD", 25: "P4_RXD", 26: "P4_RTS", 27: "P4_CTS",
    28: "TTL_TX", 29: "TTL_RX", 30: "TTL_RTS", 31: "TTL_CTS",
    32: "RS485_DI", 33: "RS485_RO", 34: "RS485_DE",
    35: "IR_TX", 36: "IR_RX",                        # PWM carrier, edge interrupt
    37: "EXP_INT", 38: "EXP_SDA", 39: "EXP_SCL",     # I2C1: the expander
    40: "QWIIC_SDA", 41: "QWIIC_SCL",                # I2C0: Qwiic
    42: "SIO_5V_SENSE", 43: "LED_SIO",
    44: "RP_GPIO44", 45: "RP_GPIO45", 46: "RP_GPIO46", 47: "RP_GPIO47",   # to the GPIO header
}
# --- ESP32-S3: Wi-Fi, the link, CAN (TWAI), MIDI (UART1); the rest to the GPIO header ---
ESP_IO = {"RXD0": "LINK_TX", "TXD0": "LINK_RX", "IO15": "LINK_CTS", "IO16": "LINK_RTS",
          "EN": "ESP_EN", "IO0": "ESP_IO0", "IO17": "CAN_TXD", "IO18": "CAN_RXD", "IO8": "CAN_TERM",
          "IO9": "MIDI_TX", "IO10": "MIDI_RX", "IO48": "LED_WIFI",
          "IO3": NC, "IO45": NC, "IO46": NC,                     # strapping pins: left to their defaults
          "IO35": NC, "IO36": NC, "IO37": NC}                    # taken by the octal PSRAM on the N8R8
ESP_SPARE = ["IO1", "IO2", "IO4", "IO5", "IO6", "IO7", "IO11", "IO12", "IO13", "IO14", "IO21",
             "IO38", "IO39", "IO40", "IO41", "IO42", "IO47", "USB_D-", "USB_D+"]
for n in ESP_SPARE: ESP_IO[n] = "ESP_" + n.replace("USB_D-", "IO19").replace("USB_D+", "IO20")
# --- TCA9555 expander on I2C1: slow lines ---
EXP = {"P00": "MODE1", "P01": "MODE2", "P02": "MODE3", "P03": "MODE4",
       "P04": "P1_DTR", "P05": "P1_DSR", "P06": "P1_DCD", "P07": "P1_DCD_OUT",
       "P10": "P2_DTR", "P11": "P2_DSR", "P12": "P2_DCD", "P13": "P2_DCD_OUT",
       "P14": "TTL_5V", "P15": "QWIIC_PU", "P16": "RS485_RE_N", "P17": NC}

mcu = {"IOVDD": "+3V3", "USB_OTP_VDD": "+3V3", "QSPI_IOVDD": "+3V3", "ADC_AVDD": "+3V3",
       "DVDD": "+1V1", "VREG_VIN": "+3V3", "VREG_AVDD": "VREG_AVDD", "VREG_LX": "VREG_LX",
       "VREG_FB": "+1V1", "VREG_PGND": "GND", "GND": "GND", "XIN": "XIN", "XOUT": "XOUT",
       "SWCLK": "SWCLK", "SWDIO": "SWDIO", "RUN": "RUN", "USB_DP": "USB_DP", "USB_DM": "USB_DM",
       "~{QSPI_SS}": "QSPI_SS", "QSPI_SCLK": "QSPI_SCLK", "QSPI_SD0": "QSPI_SD0", "QSPI_SD1": "QSPI_SD1",
       "QSPI_SD2": "QSPI_SD2", "QSPI_SD3": "QSPI_SD3"}
for g, net in RP_GPIO.items():
    mcu["GPIO%d" % g if g < 40 else "GPIO%d/ADC%d" % (g, g - 40)] = net
part("U1", "MCU_RaspberryPi:RP2350B", "RP2350B", "Package_DFN_QFN:QFN-80-1EP_10x10mm_P0.4mm_EP3.4x3.4mm", mcu,
     at=(92.0, 66.0, 0))
part("U2", "Memory_Flash:W25Q128JVS", "W25Q128JVSIQ", "Package_SO:SOIC-8_5.3x5.3mm_P1.27mm",
     {"~{CS}": "QSPI_SS", "DO/IO_{1}": "QSPI_SD1", "~{WP}/IO_{2}": "QSPI_SD2", "GND": "GND",
      "DI/IO_{0}": "QSPI_SD0", "CLK": "QSPI_SCLK", "~{HOLD}/~{RESET}/IO_{3}": "QSPI_SD3", "VCC": "+3V3"},
     at=(91.0, 53.0, 90))                       # over the QSPI pins
part("Y1", "Device:Crystal_GND24", "12MHz", "Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm",
     {"1": "XIN", "3": "XTAL_R", "2": "GND", "4": "GND"}, at=(91.5, 77.5, 0))     # under XIN
part("L1", "Device:L", "3.3uH", "Inductor_SMD:L_0805_2012Metric", {"1": "VREG_LX", "2": "+1V1"}, near=("U1", "63", 3.8))
esp = {"3V3": "+3V3", "GND": "GND"}
esp.update(ESP_IO)
part("U3", "RF_Module:ESP32-S3-WROOM-1", "ESP32-S3-WROOM-1-N8R8", "RF_Module:ESP32-S3-WROOM-1", esp,
     edge=("left", 72.0))
exp = {"VCC": "+3V3", "GND": "GND", "SDA": "EXP_SDA", "SCL": "EXP_SCL", "~{INT}": "EXP_INT",
       "A0": "GND", "A1": "GND", "A2": "GND"}
exp.update(EXP)
part("U4", "Interface_Expansion:TCA9555PWR", "TCA9555PWR", "Package_SO:TSSOP-24_4.4x7.8mm_P0.65mm", exp,
     at=(111.0, 69.0, 0))                      # beside the RP2350B's I2C1 pins, toward TTL, CAN and RS-485
# MODE_N for each port; the two spare inverters have their inputs held low
inv = {"1": "MODE1", "2": "MODE1_N", "3": "MODE2", "4": "MODE2_N", "5": "MODE3", "6": "MODE3_N",
       "9": "MODE4", "8": "MODE4_N", "11": "GND", "10": NC, "13": "GND", "12": NC, "14": "+3V3", "7": "GND"}
part("U5", "74xx:74HC04", "74HC04D", "Package_SO:SOIC-14_3.9x8.7mm_P1.27mm", inv, at=(74.0, 54.0, 90))
_n["U"] = 5

# --- SIO: as the FujiNet: open-drain buffers, pull-up on DATA IN to the computer's 5 V, ESD on each line ---
SIO = {"1": "SIO_CKI", "2": "SIO_CKO", "3": "SIO_DATA_IN", "4": "GND", "5": "SIO_DATA_OUT", "6": "GND",
       "7": "SIO_CMD", "8": "SIO_MOTOR", "9": "SIO_PROCEED", "10": "SIO_5V", "11": "SIO_AUDIO",
       "12": "SIO_12V", "13": "SIO_INTERRUPT"}
part("J1", "Connector_Generic:Conn_01x13", "SIO (computer)", SIO_FP, SIO, bom="SIO socket", edge=("bottom", 22.0))
part("J2", "Connector_Generic:Conn_01x13", "SIO (next device)", SIO_FP, SIO, bom="SIO socket", edge=("bottom", 56.0))
part("U6", "74xx:74LS07", "74LVC07A", "Package_SO:SOIC-14_3.9x8.7mm_P1.27mm",
     {"1": "DIN_3V3", "2": "SIO_DATA_IN", "3": "PROC_3V3", "4": "SIO_PROCEED", "5": "INT_3V3",
      "6": "SIO_INTERRUPT", "9": "SIO_CMD", "8": "CMD_3V3", "11": "SIO_DATA_OUT", "10": "DOUT_3V3",
      "13": "SIO_MOTOR", "12": "MOTOR_3V3", "7": "GND", "14": "+3V3"}, at=(52.0, 92.0, 0))
res("4k7", "SIO_DATA_IN", "SIO_5V", near=("U6", "2", 3.0))
res("10k", "CMD_3V3", "+3V3", near=("U6", "8", 3.0))
res("10k", "DOUT_3V3", "+3V3", near=("U6", "10", 3.0))
res("10k", "MOTOR_3V3", "+3V3", near=("U6", "12", 3.0))
res("10k", "SIO_MOTOR", "GND", near=("U6", "13", 3.0))
res("10k", "SIO_5V", "SIO_5V_SENSE", near=("U1", "53", 4.0))          # computer on: 5 V x 15/25 = 3.0 V
res("15k", "SIO_5V_SENSE", "GND", near=("U1", "53", 5.0))
cap("100n", "+3V3", near=("U6", "14", 2.0))
for i, line in enumerate(("SIO_DATA_IN", "SIO_DATA_OUT", "SIO_CMD", "SIO_MOTOR", "SIO_PROCEED", "SIO_INTERRUPT", "SIO_5V")):
    esd(line, at=(58.0 + 3.0 * i, 99.0, 90))
    tp(line, at=(58.0 + 3.0 * i, 94.5, 0))
tp("GND", at=(79.0, 94.5, 0))

# --- power: USB-C or a 5 V jack, never the SIO +5 V ---
part("J3", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C", "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12",
     {"GND": "GND", "VBUS": "VBUS", "CC1": "CC1", "CC2": "CC2", "D+": "USB_CDP", "D-": "USB_CDM",
      "SBU1": NC, "SBU2": NC, "SHIELD": "GND"}, edge=("bottom", 88.0))
part("J4", "Connector:Barrel_Jack_Switch", "5V DC", "Connector_BarrelJack:BarrelJack_Horizontal",
     {"1": "DC_IN", "2": "GND", "3": "GND"}, bom="DC-005", edge=("right", 100.0))
part("U7", "Regulator_Linear:AMS1117-3.3", "AMS1117-3.3", "Package_TO_SOT_SMD:SOT-223-3_TabPin2",
     {"VI": "VIN", "VO": "+3V3", "GND": "GND"}, at=(162.0, 114.0, 0))
_n["D"] = 7
part("D8", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "VBUS", "K": "VIN"}, at=(96.0, 110.0, 90))
part("D9", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "DC_IN", "K": "VIN"}, at=(157.0, 101.0, 90))
part("U8", "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6", "Package_TO_SOT_SMD:SOT-23-6",
     {"I/O1": "USB_CDP", "I/O2": "USB_CDM", "GND": "GND", "VBUS": "VBUS"}, at=(88.0, 110.0, 0))
res("5k1", "CC1", "GND", near=("J3", "A5", 3.0))
res("5k1", "CC2", "GND", near=("J3", "B5", 3.0))
res("27", "USB_DP", "USB_CDP", near=("U1", "67", 4.2))
res("27", "USB_DM", "USB_CDM", near=("U1", "66", 4.2))
cap("10u", "VIN", C0805, near=("U7", "3", 3.0))
cap("10u", "+3V3", C0805, near=("U7", "2", 3.5))
cap("100n", "+3V3", near=("U7", "2", 5.0))

# --- RP2350B support (as the cartridge board) ---
res("1k", "XOUT", "XTAL_R", near=("Y1", "3", 2.0))
cap("33p", "XIN", near=("Y1", "1", 2.0))
cap("33p", "XTAL_R", near=("Y1", "3", 2.6))
for pin in ("5", "15", "24", "29", "41", "50", "60", "76", "59", "68", "69"):
    cap("100n", "+3V3", near=("U1", pin, 3.6))   # outside the fanout ring: the 0.4 mm pins escape to vias first
for pin in ("10", "32", "51"):
    cap("100n", "+1V1", near=("U1", pin, 3.6))
res("33", "+3V3", "VREG_AVDD", near=("U1", "61", 4.2))
cap("4u7", "+3V3", C0603, near=("U1", "64", 4.4))
cap("4u7", "VREG_AVDD", C0603, near=("U1", "61", 5.0))
cap("4u7", "+1V1", C0603, near=("L1", "2", 2.0))
cap("4u7", "+1V1", C0603, near=("U1", "65", 4.8))
cap("100n", "+3V3", near=("U2", "8", 2.0))
res("10k", "RUN", "+3V3", near=("U1", "35", 4.2))
res("1k", "QSPI_SS", "BOOT_SW", near=("U2", "1", 3.0))
part("SW1", "Switch:SW_Push", "BOOT", "Button_Switch_SMD:SW_Push_1P1T_XKB_TS-1187A", {"1": "BOOT_SW", "2": "GND"},
     bom="TS-1187A", at=(112.0, 78.0, 0))
part("SW2", "Switch:SW_Push", "RESET", "Button_Switch_SMD:SW_Push_1P1T_XKB_TS-1187A", {"1": "RUN", "2": "GND"},
     bom="TS-1187A", at=(112.0, 85.0, 0))
tp("SWCLK", near=("U1", "33", 4.0))
tp("SWDIO", near=("U1", "34", 4.5))

# --- ESP32-S3 support: EN delay, boot strap pulled up, decoupling ---
res("10k", "ESP_EN", "+3V3", near=("U3", "3", 3.0))
cap("1u", "ESP_EN", near=("U3", "3", 4.0))
res("10k", "ESP_IO0", "+3V3", near=("U3", "27", 3.0))
cap("10u", "+3V3", C0805, near=("U3", "2", 3.0))
cap("100n", "+3V3", near=("U3", "2", 4.5))

# --- expander and inverter support ---
res("4k7", "EXP_SDA", "+3V3", near=("U4", "23", 2.5))
res("4k7", "EXP_SCL", "+3V3", near=("U4", "22", 2.5))
res("10k", "EXP_INT", "+3V3", near=("U4", "1", 2.5))
cap("100n", "+3V3", near=("U4", "24", 2.0))
cap("100n", "+3V3", near=("U5", "14", 2.0))
for p in range(1, 5):                                     # every port starts as MODEM until told otherwise
    res("10k", "MODE%d" % p, "+3V3", near=("U4", str(3 + p), 3.0))
res("10k", "TTL_5V", "GND", near=("U4", "17", 3.0))       # TTL header starts at 3.3 V
res("10k", "RS485_RE_N", "GND", near=("U4", "19", 3.0))   # RS-485 receiver starts on

# --- lights: power, SIO, Wi-Fi; each port's TXD and RXD from its logic line ---
LEDS = [("PWR", "red", "+3V3", "GND"), ("SIO", "yellow", "+3V3", "LED_SIO"), ("WIFI", "yellow", "+3V3", "LED_WIFI")]
for p in range(1, 5):
    for kind, color in (("TXD", "yellow"), ("RXD", "yellow-green")):
        LEDS.append(("%d%s" % (p, kind[0]), color, "+3V3", "P%d_%s" % (p, kind)))
for i, (name, color, a, k) in enumerate(LEDS):
    ref = "LED%d" % (i + 1)
    part(ref, "Device:LED", color, LED0603, {"A": ref + "_A", "K": k}, bom="LED " + color, at=(118.0 + 2.6 * i, 92.0, 90))
    res("1k", a, ref + "_A", near=(ref, "2", 2.0))

# --- the RS-232 ports ------------------------------------------------------------------------
def db(p, pin): return "P%d_DB%d" % (p, pin)           # a DE-9 pin

def max3221(ref, p, group, drv, rcv, at):
    """One MAX3221: drv = (logic net, DE-9 pin) or None, rcv = (DE-9 pin, logic net) or None.
    group M is on in MODEM mode (MODE high), group C in COMPUTER mode (MODE low)."""
    on, off = ("MODE%d" % p, "MODE%d_N" % p) if group == "M" else ("MODE%d_N" % p, "MODE%d" % p)
    pins = {"~{FORCEOFF}": on, "~{EN}": off, "FORCEON": "+3V3", "~{INVALID}": NC,
            "C1+": ref + "_C1P", "C1-": ref + "_C1N", "C2+": ref + "_C2P", "C2-": ref + "_C2N",
            "V+": ref + "_VP", "V-": ref + "_VN", "VCC": "+3V3", "GND": "GND"}
    pins["DIN"], pins["DOUT"] = (drv[0], db(p, drv[1])) if drv else ("GND", NC)
    pins["RIN"], pins["ROUT"] = (db(p, rcv[0]), rcv[1]) if rcv else (NC, NC)
    part(ref, "Interface_UART:MAX3221", "MAX3221CPWR", TSSOP16, pins, at=at)
    cap("100n", ref + "_C1P", other=ref + "_C1N", near=(ref, "2", 1.6))
    cap("100n", ref + "_C2P", other=ref + "_C2N", near=(ref, "5", 1.6))
    cap("100n", ref + "_VP", near=(ref, "3", 1.6))
    cap("100n", ref + "_VN", near=(ref, "7", 1.6))
    cap("100n", "+3V3", near=(ref, "15", 1.6))

def chips(p):
    t, r, rts, cts = "P%d_TXD" % p, "P%d_RXD" % p, "P%d_RTS" % p, "P%d_CTS" % p
    m = [((t, 3), (2, r)), ((rts, 7), (8, cts))]           # a computer: TXD on 3, RTS on 7, reads 2 and 8
    c = [((t, 2), (3, r)), ((rts, 8), (7, cts))]           # a modem: TXD on 2, RTS on 8, reads 3 and 7
    if p <= 2:
        dtr, dsr, dcd, dcdo = "P%d_DTR" % p, "P%d_DSR" % p, "P%d_DCD" % p, "P%d_DCD_OUT" % p
        m += [((dtr, 4), (6, dsr)), (None, (1, dcd))]      # DTR on 4, reads DSR 6 and DCD 1
        c += [((dtr, 6), (4, dsr)), ((dcdo, 1), None)]     # DTR on 6 (the far DSR), DCD driven on 1, reads 4
    return m, c

MAXES = []
_n["U"] = 8                                               # U1-U8 are named above
for p in range(1, 5):
    m, c = chips(p)
    X = PORT_X[p - 1]
    cols = [X - 13.5, X - 4.5, X + 4.5, X + 13.5] if p <= 2 else [X - 4.5, X + 4.5]
    for group, row, y in (("M", m, 26.0), ("C", c, 38.0)):
        for (drv, rcv), x in zip(row, cols):
            ref = uref()
            MAXES.append((ref, p, group))
            max3221(ref, p, group, drv, rcv, at=(x, y, 90))
    dsub = {str(k): db(p, k) for k in range(1, 10)}
    dsub["5"], dsub["9"], dsub["SH"] = "GND", NC, "GND"
    if p > 2:
        for k in (1, 4, 6): dsub[str(k)] = NC
    part("J%d" % (4 + p), "Connector:DE9_Pins_MountingHoles", "Port %d" % p, DSUB_FP, dsub, bom="DE-9 male",
         edge=("top", X))

# --- TTL serial header: 3.3 V or 5 V, chosen by the expander through a power mux ---
part(uref(), "Power_Management:TPS2116DRL", "TPS2116DRLR", "Package_TO_SOT_SMD:SOT-583-8",
     {"VIN1": "VIN", "VIN2": "+3V3", "VOUT": "TTL_VCC", "PR1": "TTL_5V", "MODE": "+3V3", "ST": NC, "GND": "GND"},
     at=(110.0, 106.0, 0))
U_TPS = "U%d" % _n["U"]
cap("1u", "TTL_VCC", near=(U_TPS, "2", 2.0))
part(uref(), "Logic_LevelTranslator:SN74LVC2T45DCUR", "SN74LVC2T45DCUR", "Package_SO:VSSOP-8_2.3x2mm_P0.5mm",
     {"VCCA": "+3V3", "VCCB": "TTL_VCC", "DIR": "+3V3", "A1": "TTL_TX", "A2": "TTL_RTS",
      "B1": "TTL_TX_O", "B2": "TTL_RTS_O", "GND": "GND"}, at=(104.0, 101.0, 0))     # A to B: outputs
U_T1 = "U%d" % _n["U"]
part(uref(), "Logic_LevelTranslator:SN74LVC2T45DCUR", "SN74LVC2T45DCUR", "Package_SO:VSSOP-8_2.3x2mm_P0.5mm",
     {"VCCA": "+3V3", "VCCB": "TTL_VCC", "DIR": "GND", "A1": "TTL_RX", "A2": "TTL_CTS",
      "B1": "TTL_RX_I", "B2": "TTL_CTS_I", "GND": "GND"}, at=(115.0, 101.0, 0))     # B to A: inputs
U_T2 = "U%d" % _n["U"]
for u in (U_T1, U_T2):
    cap("100n", "+3V3", near=(u, "1", 1.6))
    cap("100n", "TTL_VCC", near=(u, "8", 1.6))
res("10k", "TTL_RX_I", "TTL_VCC", near=(U_T2, "7", 2.0))      # inputs idle high when nothing is plugged in
res("10k", "TTL_CTS_I", "GND", near=(U_T2, "6", 2.0))                              # CTS reads clear when not wired
part("J9", "Connector_Generic_MountingPin:Conn_01x05_MountingPin", "TTL serial",
     "Connector_JST:JST_SH_SM05B-SRSS-TB_1x05-1MP_P1.00mm_Horizontal",
     {"1": "GND", "2": "TTL_TX_O", "3": "TTL_RX_I", "4": "TTL_RTS_O", "5": "TTL_CTS_I", "MP": "GND"},
     bom="SM05B-SRSS-TB", edge=("bottom", 110.0))

# --- Qwiic: 3.3 V, pull-ups the expander can switch off ---
part("J10", "Connector_Generic_MountingPin:Conn_01x04_MountingPin", "Qwiic",
     "Connector_JST:JST_SH_SM04B-SRSS-TB_1x04-1MP_P1.00mm_Horizontal",
     {"1": "GND", "2": "+3V3", "3": "QWIIC_SDA", "4": "QWIIC_SCL", "MP": "GND"}, bom="SM04B-SRSS-TB", edge=("bottom", 100.0))
res("4k7", "QWIIC_SDA", "QWIIC_PU", near=("J10", "3", 3.0))
res("4k7", "QWIIC_SCL", "QWIIC_PU", near=("J10", "4", 3.0))

# --- CAN: the ESP32's TWAI through a 3.3 V transceiver; a 120 ohm terminator behind an analog switch ---
part(uref(), "Interface_CAN_LIN:SN65HVD230", "SN65HVD230DR", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
     {"D": "CAN_TXD", "R": "CAN_RXD", "Rs": "GND", "Vref": NC, "CANH": "CANH", "CANL": "CANL",
      "VCC": "+3V3", "GND": "GND"}, at=(122.0, 101.0, 0))
U_CAN = "U%d" % _n["U"]
cap("100n", "+3V3", near=(U_CAN, "3", 2.0))
part(uref(), "Analog_Switch:TS5A23157DGS", "TS5A23157DGSR", "Package_SO:TSSOP-10_3x3mm_P0.5mm",
     {"1": "CAN_TERM", "2": "CAN_T", "10": "CANH", "9": NC, "5": "GND", "4": NC, "6": NC, "7": NC,
      "8": "+3V3", "3": "GND"}, at=(131.0, 106.0, 0))
U_SW = "U%d" % _n["U"]
cap("100n", "+3V3", near=(U_SW, "8", 1.6))
res("120", "CAN_T", "CANL", near=(U_SW, "2", 2.0))
res("10k", "CAN_TERM", "GND", near=(U_SW, "1", 2.5))            # terminator off until asked
part("J11", "Connector_Generic_MountingPin:Conn_01x04_MountingPin", "CAN",
     "Connector_JST:JST_GH_SM04B-GHS-TB_1x04-1MP_P1.25mm_Horizontal",
     {"1": NC, "2": "CANH", "3": "CANL", "4": "GND", "MP": "GND"}, bom="SM04B-GHS-TB", edge=("bottom", 121.0))

# --- RS-422/485: full-duplex transceiver; for half duplex join Y-A and Z-B; receiver switchable ---
part(uref(), "Interface_UART:ADM3491ExR", "SP3491EN-L/TR", "Package_SO:SOIC-14_3.9x8.7mm_P1.27mm",
     {"RO": "RS485_RO", "~{RE}": "RS485_RE_N", "DE": "RS485_DE", "DI": "RS485_DI", "Y": "RS485_Y", "Z": "RS485_Z",
      "A": "RS485_A", "B": "RS485_B", "VCC": "+3V3", "GND": "GND", "NC": NC}, at=(163.0, 72.0, 90))
U_485 = "U%d" % _n["U"]
cap("100n", "+3V3", near=(U_485, "13", 2.0))
res("10k", "RS485_DE", "GND", near=(U_485, "4", 2.5))          # driver off until asked
part("J12", "Connector_Generic:Conn_01x05", "RS-422/485", "Connector_PinHeader_2.54mm:PinHeader_1x05_P2.54mm_Vertical",
     {"1": "RS485_Y", "2": "RS485_Z", "3": "RS485_A", "4": "RS485_B", "5": "GND"}, bom="Header 1x5", at=(173.0, 72.0, 0))

# --- IR: a 940 nm LED switched by a MOSFET from a PWM pin, and a 38 kHz receiver, on the front edge ---
part("D10", "Device:LED", "IR333C-A", "LED_THT:LED_D5.0mm_Horizontal_O1.27mm_Z3.0mm", {"A": "IR_A", "K": "IR_K"},
     edge=("bottom", 134.0))
part("Q1", "Transistor_FET:AO3400A", "AO3400A", "Package_TO_SOT_SMD:SOT-23", {"G": "IR_G", "S": "GND", "D": "IR_K"},
     near=("D10", "2", 4.0))
res("47", "VIN", "IR_A", fp=R0805, bom="47 0805", near=("D10", "1", 4.0))    # about 70 mA peaks from 5 V
res("100", "IR_TX", "IR_G", near=("Q1", "1", 2.0))
res("10k", "IR_G", "GND", near=("Q1", "1", 3.0))
part(uref(), "Interface_Optical:TSOP382xx", "TSOP38238", "OptoDevice:Vishay_MINICAST-3Pin",
     {"OUT": "IR_RX", "GND": "GND", "Vs": "IR_VS"}, edge=("bottom", 144.0))
U_IR = "U%d" % _n["U"]
res("100", "+3V3", "IR_VS", near=(U_IR, "3", 3.0))
cap("100n", "IR_VS", near=(U_IR, "3", 4.0))

# --- MIDI on DIN-5: out from 3.3 V per the MIDI 3.3 V spec, in through an opto-isolator ---
part("J13", "Connector:DIN-5", "MIDI IN", DIN_FP,
     {"1": NC, "2": NC, "3": NC, "4": "MIDI_IN4", "5": "MIDI_IN5"}, bom="DIN-504", edge=("right", 22.0))
part("J14", "Connector:DIN-5", "MIDI OUT", DIN_FP,
     {"1": NC, "2": "GND", "3": NC, "4": "MIDI_OUT4", "5": "MIDI_OUT5"}, bom="DIN-504", edge=("right", 47.0))
part(uref(), "Isolator:H11L1", "H11L1", "Package_DIP:DIP-6_W7.62mm",
     {"1": "MIDI_A", "2": "MIDI_IN5", "3": NC, "4": "MIDI_RX", "5": "GND", "6": "+3V3"}, at=(149.0, 24.0, 0))
U_OPTO = "U%d" % _n["U"]
res("220", "MIDI_IN4", "MIDI_A", near=(U_OPTO, "1", 3.0))
part("D11", "Device:D", "1N4148W", "Diode_SMD:D_SOD-123", {"K": "MIDI_A", "A": "MIDI_IN5"}, near=(U_OPTO, "2", 3.5))
res("1k", "MIDI_RX", "+3V3", near=(U_OPTO, "4", 3.0))
cap("100n", "+3V3", near=(U_OPTO, "6", 3.0))
res("33", "+3V3", "MIDI_OUT4", near=("J14", "4", 4.0))
res("10", "MIDI_TX", "MIDI_OUT5", near=("J14", "5", 4.0))

# --- GPIO header: the spare pins of both chips through 100 ohm resistors, with 3.3 V and ground ---
HDR = ["ESP_" + n.replace("USB_D-", "IO19").replace("USB_D+", "IO20") for n in ESP_SPARE] + \
      ["RP_GPIO%d" % g for g in (44, 45, 46, 47)]
hdr = {}
for i, net in enumerate(HDR):
    hdr[str(i + 1)] = "H_" + net
hdr.update({"24": "+3V3", "25": "+3V3", "26": "GND", "27": "GND", "28": "GND"})
part("J15", "Connector_Generic:Conn_02x14_Odd_Even", "GPIO", "Connector_PinHeader_2.54mm:PinHeader_2x14_P2.54mm_Vertical",
     hdr, bom="Header 2x14", at=(152.0, 78.0, 0))
for i, net in enumerate(HDR):
    res("100", net, "H_" + net, near=("J15", str(i + 1), 3.5))
for p in range(1, 5):
    tp("P%d_TXD" % p, at=(PORT_X[p - 1] - 2.0, 46.0, 0))
    tp("P%d_RXD" % p, at=(PORT_X[p - 1] + 2.0, 46.0, 0))

POWER_FLAGS = ["GND", "VIN", "VBUS", "DC_IN", "SIO_5V", "+1V1", "VREG_AVDD", "IR_VS"]
POWER_NETS = ["+3V3", "+1V1", "VIN", "VBUS", "DC_IN", "GND", "VREG_AVDD", "VREG_LX", "TTL_VCC", "IR_A", "IR_K"]

# --- routing: net classes (width, clearance, via diameter, via drill) as the C64 FujiNet board ---
# Supply nets that must enter the RP2350B's 0.4 mm-pitch QFN pads (or other 0.5 mm-pitch pads) are a 0.25 mm "Supply" class (a
# wider track cannot end on those pads, and Freerouting does not neck down); the other supplies are
# "Power", 0.4 mm. Signal tracks are 0.15 mm and vias 0.45 / 0.25 mm, so each QFN pin can fan out
# to a via (as the FujiSID board).
# Vias placed with the parts (board mm): part, pad (its largest copper), via positions
POWER_ENTRY = [("U7", "2", [(167.5, 113.0), (167.5, 115.0)])]      # beside the AMS1117's output tab
SUPPLY_NETS = ["+3V3", "+1V1", "GND", "VREG_AVDD", "VREG_LX",
               "VIN", "TTL_VCC"]                     # these two end on the TPS2116's and SN74LVC2T45s' 0.5 mm-pitch pads
CLASSES = {"Default": (0.15, 0.15, 0.45, 0.25), "Supply": (0.25, 0.15, 0.45, 0.25), "Power": (0.4, 0.15, 0.8, 0.4)}
CLASS_OF = dict([(n, "Power") for n in POWER_NETS if n not in SUPPLY_NETS] + [(n, "Supply") for n in SUPPLY_NETS])
SES = os.path.join(ROOT, "hardware", NAME, NAME + ".ses")
# JLCPCB's multilayer capabilities (jlcpcb.com/capabilities/pcb-capabilities, read 2026-12-11):
# trace/space 0.09/0.09 mm at 1 oz, via 0.15 mm hole / 0.25 mm diameter, PTH from 0.15 mm, via hole
# to hole 0.2 mm, routed edge to copper 0.2 mm. The board's own classes stay wider (see CLASSES).
JLC_4LAYER = {"min_clearance": 0.09, "min_track_width": 0.09, "min_via_diameter": 0.25,
              "min_through_hole_diameter": 0.15, "min_via_annular_width": 0.05, "min_copper_edge_clearance": 0.2,
              "min_hole_clearance": 0.2, "min_hole_to_hole": 0.2}
STITCH = 5.0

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

# Pin types corrected in the schematic's own copy of a library symbol, where the part's data sheet
# says otherwise. MAX3221 ROUT: "Low input [on EN] enables receiver ROUT output. High input sets
# ROUT to high impedance" (TI MAX3221 data sheet SLLS348P, pin functions, page 3; function table,
# page 12). KiCad's symbol types it as a plain output; the two groups' receivers share their outputs.
PIN_TYPE = {("Interface_UART:MAX3221", "ROUT"): "tri_state"}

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
            ["comment", "1", Q("RP2350B on SIO and every port; ESP32-S3 for Wi-Fi, CAN and MIDI; RS-232 MODEM/COMPUTER wiring chosen in software")],
            ["comment", "2", Q("Generated by tools/make_multiserial.py; pin map and modes in hardware/multiserial/README.md")]],
           lib_symbols] + items + [["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    open(out, "w").write(dump(sch) + "\n")
    write_project(out)
    print("%s: %d parts, %d nets" % (out, len(PARTS), len(nets)))

def write_project(path):
    """The project file and the footprint library table (for the SIO socket)."""
    d = os.path.dirname(os.path.abspath(path))
    open(os.path.join(d, "fp-lib-table"), "w").write(
        '(fp_lib_table\n  (version 7)\n  (lib (name "multiserial")(type "KiCad")(uri "${KIPRJMOD}/multiserial.pretty")'
        '(options "")(descr "SIO socket from the FujiNet board; DIN-504 corrected to its drawing"))\n)\n')
    classes = [{"name": name, "clearance": c, "track_width": w, "via_diameter": vd, "via_drill": vh,
                "microvia_diameter": 0.3, "microvia_drill": 0.1, "diff_pair_width": 0.2, "diff_pair_gap": 0.25,
                "diff_pair_via_gap": 0.25, "wire_width": 6, "bus_width": 12, "line_style": 0,
                "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)",
                "priority": 2147483647 if name == "Default" else k}
               for k, (name, (w, c, vd, vh)) in enumerate(CLASSES.items())]
    pro = {"board": {"design_settings": {"rules": JLC_4LAYER}},
           "net_settings": {"classes": classes, "meta": {"version": 4},
                            "netclass_patterns": [{"netclass": c, "pattern": n}
                                                  for n, c in sorted(CLASS_OF.items())]},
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
    board.SetCopperLayerCount(4)                       # signal / ground / power / signal
    board.SetLayerType(pcbnew.In1_Cu, pcbnew.LT_POWER)
    board.SetLayerType(pcbnew.In2_Cu, pcbnew.LT_MIXED)    # 3.3 V pour, and tracks: the two outer layers are
                                                          # not enough room around the QFN-80 (26 open)
    ds = board.GetDesignSettings()
    ds.m_TrackMinWidth = mm(JLC_4LAYER["min_track_width"]); ds.m_MinClearance = mm(JLC_4LAYER["min_clearance"])
    ds.m_ViasMinSize = mm(JLC_4LAYER["min_via_diameter"]); ds.m_MinThroughDrill = mm(JLC_4LAYER["min_through_hole_diameter"])
    ds.m_ViasMinAnnularWidth = mm(JLC_4LAYER["min_via_annular_width"])
    ds.m_CopperEdgeClearance = mm(JLC_4LAYER["min_copper_edge_clearance"])
    ds.m_HoleClearance = mm(JLC_4LAYER["min_hole_clearance"]); ds.m_HoleToHoleMin = mm(JLC_4LAYER["min_hole_to_hole"])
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
    libdir = os.path.join(ROOT, "hardware", NAME, NAME + ".pretty")      # the project's own library, wherever the board is written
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
    keepouts = []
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
        if fpname == ESP_FP:
            # Espressif's layout guide: the antenna end of the module flush with the board edge, no copper
            # beside or under the antenna; the footprint's courtyard is that clear area (15 mm out, 15 mm aside)
            if side != "left": sys.exit("%s: the ESP32 is only placed on the left edge" % ref)
            fp.SetOrientationDegrees(90)                       # the antenna (the footprint's top) to the left
            fp.SetPosition(P(12.75, along))
            keepouts.append((0.0, along - 24.0, 6.0, along + 24.0))
            placed[ref] = fp
            boxes.append(box_of(fp)); owners.append(ref)
            continue
        if fpname == DIN_FP:
            # the socket's front face is the footprint's left side (x = -8.45): turn it to the edge, flush
            rot, front = {"right": (180, 8.45), "left": (0, 8.45)}[side]
            fp.SetOrientationDegrees(rot)
            fp.SetPosition(P(BOARD_W - front if side == "right" else front, along))
            placed[ref] = fp
            boxes.append(box_of(fp)); owners.append(ref)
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

    print("silkscreen items cut back from the board edge: %d" % trim_silk(board, pcbnew, mm))
    silk(board, pcbnew, placed, P, mm)
    shown = place_references(board, pcbnew, mm)
    # The regulator's output gets its own vias into the 3.3 V pour on In2 before routing, locked so
    # the router keeps them: left to the router, the whole board's 3.3 V left U7 on a 0.09 mm track.
    for ref, pad, vias in POWER_ENTRY:
        tab = max((q for q in placed[ref].Pads() if q.GetNumber() == pad), key=lambda q: q.GetSize().x * q.GetSize().y)
        tx = tab.GetPosition().x
        for vx, vy in vias:
            at = P(vx, vy)
            t = pcbnew.PCB_TRACK(board)
            t.SetStart(pcbnew.VECTOR2I(tx, at.y)); t.SetEnd(at); t.SetWidth(mm(0.8)); t.SetLayer(pcbnew.F_Cu)
            t.SetNet(tab.GetNet()); t.SetLocked(True); stable_id(t); board.Add(t)
            v = pcbnew.PCB_VIA(board)
            v.SetPosition(at); v.SetWidth(mm(0.6)); v.SetDrill(mm(0.3)); v.SetNet(tab.GetNet())
            v.SetLocked(True); stable_id(v); board.Add(v)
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
        if not os.path.exists(SES): sys.exit("%s: no routing session; run tools/route_multiserial.py" % SES)
        wires, vias = add_routes(board, pcbnew, netinfo, SES, stable_id)
        stitched = stitch(board, pcbnew, netinfo, stable_id, ORIGIN[0], ORIGIN[1], ORIGIN[0] + BOARD_W, ORIGIN[1] + BOARD_H)
        routing = "; routed: %d segments and %d vias from the session, %d ground vias" % (wires, vias, stitched)
    # The router is given only the ground plane (In1). Pours on the routing layers would be taken by
    # Freerouting as copper that already joins every pad of their net, and KiCad's fill does not keep
    # that promise once tracks cut them up; so +3V3 and the outer grounds are routed as wires, and the
    # pours (3.3 V on In2, ground on both outsides) are added around the finished routes, as FujiSID.
    pours = ((pcbnew.F_Cu, "GND"), (pcbnew.In1_Cu, "GND"), (pcbnew.In2_Cu, "+3V3"), (pcbnew.B_Cu, "GND"))
    for layer, net in (pours if routed else pours[1:2]):
        z = pcbnew.ZONE(board)
        z.SetLayer(layer)
        z.SetNet(netinfo[net])
        z.SetZoneName(net)
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)    # machine assembled: solid joins, as FujiSID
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
    print("%s: %d footprints, %d nets; %d references on the silkscreen, %d on the fabrication layer only%s" % (
        out, len(board.GetFootprints()), len(nets), shown, len(board.GetFootprints()) - shown, routing))
    sys.stdout.flush()
    os._exit(0)                                 # skip the library's teardown

def silk(board, pcbnew, placed, P, mm):
    """Connector names, the lights' names, the board's name on the back."""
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
    def pads_of(ref):
        return [(pcbnew.ToMM(q.GetPosition().x) - ORIGIN[0], pcbnew.ToMM(q.GetPosition().y) - ORIGIN[1])
                for q in placed[ref].Pads()]
    for p in range(1, 5):
        text("PORT %d" % p, PORT_X[p - 1], 20.0, 1.0)
    for ref, name in (("J1", "SIO IN"), ("J2", "SIO CHAIN")):
        pads = pads_of(ref)
        text(name, sum(x for x, y in pads) / len(pads), min(y for x, y in pads) - 2.6, 1.0)
    for i, (name, color, a, k) in enumerate(LEDS):
        q = placed["LED%d" % (i + 1)].GetPosition()
        text(name, pcbnew.ToMM(q.x) - ORIGIN[0], 87.0, 0.8, angle=90)
    text("%s rev %s" % (NAME, REV), 100.0, 50.0, 1.5, pcbnew.B_SilkS)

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

def pro_net_settings():
    classes = []
    for i, (name, (w, c, vd, vh)) in enumerate(CLASSES.items()):
        classes.append({"name": name, "track_width": w, "clearance": c, "via_diameter": vd, "via_drill": vh,
                        "microvia_diameter": 0.3, "microvia_drill": 0.1, "diff_pair_gap": 0.25,
                        "diff_pair_via_gap": 0.25, "diff_pair_width": 0.2, "bus_width": 12, "wire_width": 6,
                        "line_style": 0, "pcb_color": "rgba(0, 0, 0, 0.000)",
                        "schematic_color": "rgba(0, 0, 0, 0.000)",
                        "priority": 2147483647 if name == "Default" else i})
    return {"classes": classes, "meta": {"version": 5}, "net_colors": {}, "netclass_assignments": {},
            "netclass_patterns": [{"netclass": c, "pattern": n} for n, c in sorted(CLASS_OF.items())]}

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
        else:
            have.add((t.GetNetname(), "via", (t.GetPosition().x, t.GetPosition().y)))
    layers = {"F.Cu": pcbnew.F_Cu, "In2.Cu": pcbnew.In2_Cu, "B.Cu": pcbnew.B_Cu}
    added = [0, 0]
    for net in find(first(routes, "network_out"), "net"):
        ni = netinfo[str(net[1])]
        for w in find(net, "wire"):
            path_ = first(w, "path")
            layer, width, xy = layers[str(path_[1])], int(round(float(path_[2]) * unit)), path_[3:]
            # Freerouting necks a track down to reach a pad; not below the fab's minimum (DRC checks the
            # clearance of the result)
            width = max(width, pcbnew.FromMM(JLC_4LAYER["min_track_width"]))
            pts = [pt(xy[i], xy[i + 1]) for i in range(0, len(xy), 2)]
            for a, b in zip(pts, pts[1:]):
                key = (str(net[1]), layer, min((a.x, a.y), (b.x, b.y)), max((a.x, a.y), (b.x, b.y)))
                if a == b or key in have: continue
                t = pcbnew.PCB_TRACK(board)
                t.SetStart(a); t.SetEnd(b); t.SetWidth(width); t.SetLayer(layer); t.SetNet(ni)
                stable_id(t); board.Add(t); added[0] += 1
        for v in find(net, "via"):
            d, h = re.search(r"_(\d+):(\d+)_um", str(v[1])).groups()
            at = pt(v[2], v[3])
            if (str(net[1]), "via", (at.x, at.y)) in have: continue
            via = pcbnew.PCB_VIA(board)
            via.SetPosition(pt(v[2], v[3])); via.SetWidth(pcbnew.FromMM(int(d) / 1000.0))
            via.SetDrill(pcbnew.FromMM(int(h) / 1000.0)); via.SetNet(ni)
            stable_id(via); board.Add(via); added[1] += 1
    return added

def stitch(board, pcbnew, netinfo, stable_id, x0, y0, x1, y1):
    """Ground vias on a grid wherever one fits clear of all other copper, holes, the outline and
    the silkscreen, so the two ground pours are tied together across the board."""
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
    # rule areas that forbid vias, the board's and the footprints' own (the ESP32's antenna keep-out)
    keep = [z for z in list(board.Zones()) + [z for fp in board.GetFootprints() for z in fp.Zones()]
            if z.GetIsRuleArea() and z.GetDoNotAllowVias()]
    n = 0
    y = y0 + 1.5
    while y < y1 - 1.0:
        x = x0 + 1.5
        while x < x1 - 1.0:
            at = pcbnew.VECTOR2I(pcbnew.FromMM(x), pcbnew.FromMM(y))
            if not any(o.Collide(at, clear) for o in obstacles) and not any(k.Outline().Collide(at, clear) for k in keep):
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

FAB_LAYERS = "F.Cu,In1.Cu,In2.Cu,B.Cu,F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts"
DATED = [(re.compile(r"^%TF\.CreationDate,.*\n", re.M), ""), (re.compile(r"^; #@! TF\.CreationDate,.*\n", re.M), ""),
         (re.compile(r"(G04 Created by KiCad \(PCBNEW [^)]*\)) date [^*]*"), r"\1"),
         (re.compile(r"(; DRILL file KiCad \S+) date \S+"), r"\1"),
         (re.compile(r'\n\s*"CreationDate": "[^"]*",?'), "")]

def write_fab(pcb):
    """JLCPCB's files in fab/ beside the board, as tools/make_fujinet_c64.py writes them: Gerbers and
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
        if ref.startswith("TP"): continue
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
