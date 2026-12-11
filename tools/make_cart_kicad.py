#!/usr/bin/env python3
"""Build the cartridge board as a KiCad project: schematic and routed board, both from the one
description of the circuit in this file.

usage: make_cart_kicad.py sch    hardware/cart/cart.kicad_sch
       make_cart_kicad.py pcb    hardware/cart/cart.kicad_pcb   (routed, with fab files in fab/)
       make_cart_kicad.py placed placed.kicad_pcb               (placed, not routed: for the router)
       make_cart_kicad.py check  exported.net          (a netlist exported from the schematic)
       make_cart_kicad.py silk   hardware/cart/cart.kicad_pcb  (tidy the reference text)
       make_cart_kicad.py rotcheck <cache folder>     (each fitted footprint against JLCPCB's, for the placement list)

The board is routed by Freerouting (tools/route_cart.py, from the placed board); its session file
is kept beside the board (hardware/cart/cart.ses) and read back by the pcb step, so the board is
the same on every run. Only the routing step needs Java and Freerouting.

The circuit: the image is in two 512K parallel flash chips that drive the computer's bus
directly. A microcontroller watches the cartridge control page ($D5xx), and chooses the bank
each window shows by driving the flash chips' upper address lines; it also tells the computer
which windows are occupied (RD4, RD5). Two gate packages make the flash chip enables and the
write strobe, so the microcontroller is never in the path of a memory read. A radio module is
connected to the microcontroller for the network.

Symbols and footprints come from the KiCad libraries; the edge connector footprint is from
the Atari library by binkul (github.com/binkul/Atari_KiCad_libraries)."""
import csv, json, math, os, re, subprocess, sys, uuid

HERE = os.path.dirname(os.path.abspath(__file__))
SES = os.path.join(HERE, "..", "hardware", "cart", "cart.ses")
NS = uuid.UUID("6f1c2d4e-8b1a-5c3e-9d27-0c4a7f51e2b9")   # stable ids for the board's items

SYMS = "/usr/share/kicad/symbols"
FPS = "/usr/share/kicad/footprints"
ATARI_FPS = "/home/user/dev/vendor/Atari_KiCad_libraries/Atari.pretty"

# ------------------------------------------------------------------------------------------
# The circuit
# ------------------------------------------------------------------------------------------
NC = None
PARTS = []      # (ref, symbol, value, footprint, {pin name or number: net}, placement)

def part(ref, sym, value, fp, pins, **place):
    PARTS.append((ref, sym, value, fp, pins, place))

R0402 = "Resistor_SMD:R_0402_1005Metric"
C0402 = "Capacitor_SMD:C_0402_1005Metric"
C0603 = "Capacitor_SMD:C_0603_1608Metric"
C0805 = "Capacitor_SMD:C_0805_2012Metric"

# The edge connector, as the computer numbers it: 1-15 on one side, A-S on the other.
EDGE = {"1": "S4_N", "2": "A3", "3": "A2", "4": "A1", "5": "A0", "6": "D4", "7": "D5", "8": "D2",
        "9": "D1", "10": "D0", "11": "D6", "12": "S5_N", "13": "CART_5V", "14": "RD5", "15": "CCTL_N",
        "A": "RD4", "B": "GND", "C": "A4", "D": "A5", "E": "A6", "F": "A7", "H": "A8", "J": "A9",
        "K": "A12", "L": "D3", "M": "D7", "N": "A11", "P": "A10", "R": "RW", "S": "PHI2"}
part("J1", "fujibench:Atari_Cartridge_Edge", "Cartridge edge", "Atari:Cartridge", EDGE,
     at=(33.0, 47.0, 180))

mcu = {"GND": "GND", "IOVDD": "+3V3", "QSPI_IOVDD": "+3V3", "USB_OTP_VDD": "+3V3", "ADC_AVDD": "+3V3",
       "DVDD": "+1V1", "VREG_VIN": "+3V3", "VREG_AVDD": "VREG_AVDD", "VREG_LX": "VREG_LX",
       "VREG_FB": "+1V1", "VREG_PGND": "GND",
       "XIN": "XIN", "XOUT": "XOUT", "SWCLK": "SWCLK", "SWDIO": "SWDIO", "RUN": "RUN",
       "USB_DP": "USB_DP", "USB_DM": "USB_DM",
       "~{QSPI_SS}": "QSPI_SS", "QSPI_SCLK": "QSPI_SCLK", "QSPI_SD0": "QSPI_SD0", "QSPI_SD1": "QSPI_SD1",
       "QSPI_SD2": "QSPI_SD2", "QSPI_SD3": "QSPI_SD3"}
for i in range(8):
    mcu["GPIO%d" % i] = "D%d" % i               # the data bus, read and (for $D5xx reads) driven
    mcu["GPIO%d" % (8 + i)] = "A%d" % i         # the low address byte, to decode $D5xx
mcu.update({"GPIO16": "CCTL_N", "GPIO17": "RW", "GPIO18": "PHI2", "GPIO19": "S4_N", "GPIO20": "S5_N",
            "GPIO21": "RD4", "GPIO22": "RD5", "GPIO23": NC,
            # the bank: flash address lines 13-18, and which of the two chips
            "GPIO24": "FA13", "GPIO25": "FA14", "GPIO26": "FA15", "GPIO27": "FA16", "GPIO28": "FA17",
            "GPIO29": "FA18", "GPIO30": "FA19", "GPIO31": "FA19_N",
            "GPIO32": "WREN_N", "GPIO33": "LED", "GPIO34": "ESP_IO4", "GPIO35": "ESP_IO5",
            "GPIO36": "ESP_RX", "GPIO37": "ESP_TX", "GPIO38": "ESP_EN", "GPIO39": "ESP_IO9"})
for i in range(8):
    mcu["GPIO%d/ADC%d" % (40 + i, i)] = NC
part("U1", "MCU_RaspberryPi:RP2350B", "RP2350B", "Package_DFN_QFN:QFN-80-1EP_10x10mm_P0.4mm_EP3.4x3.4mm",
     mcu, at=(45.0, 24.0, 0))

part("U2", "Memory_Flash:W25Q32JVSS", "W25Q32JVSS", "Package_SO:SOIC-8_5.3x5.3mm_P1.27mm",
     {"~{CS}": "QSPI_SS", "DO/IO_{1}": "QSPI_SD1", "~{WP}/IO_{2}": "QSPI_SD2", "GND": "GND",
      "DI/IO_{0}": "QSPI_SD0", "CLK": "QSPI_SCLK", "~{HOLD}/~{RESET}/IO_{3}": "QSPI_SD3", "VCC": "+3V3"},
     at=(33.0, 14.5, 0))   # low enough to leave the stamp room above it

def flash(ref, ce, x):
    pins = {"VCC": "VSYS", "GND": "GND", "CE": ce, "OE": "OE_N", "PGM": "WE_N"}   # pin 31 is WE#
    for i in range(13): pins["A%d" % i] = "A%d" % i
    for i in range(13, 19): pins["A%d" % i] = "FA%d" % i
    for i in range(8): pins["D%d" % i] = "D%d" % i
    part(ref, "Memory_Flash:SST39SF040", "SST39SF040", "Package_LCC:PLCC-32_11.4x14.0mm_P1.27mm", pins,
         at=(x, 34.5, 0))
flash("U3", "CE0_N", 9.0)
flash("U4", "CE1_N", 23.5)

# 74HCT, not HC: several inputs come from the 3.3 V microcontroller.
part("U5", "74xx:74HCT00", "74HCT00", "Package_SO:SOIC-14_3.9x8.7mm_P1.27mm",
     {"1": "PHI2", "2": "PHI2", "3": "PHI2_N",          # PHI2 inverted
      "4": "RW", "5": "RW", "6": "OE_N",                # flash output enable: low on a read
      "9": "S4_N", "10": "S5_N", "8": "SEL",            # either window addressed
      "12": "SEL", "13": "SEL", "11": "SEL_N",
      "14": "VSYS", "7": "GND"}, at=(35.5, 36.5, 0))
part("U6", "74xx:74LS32", "74HCT32", "Package_SO:SOIC-14_3.9x8.7mm_P1.27mm",
     {"1": "SEL_N", "2": "FA19", "3": "CE0_N",          # chip enables
      "4": "SEL_N", "5": "FA19_N", "6": "CE1_N",
      "9": "PHI2_N", "10": "RW", "8": "WSTB_N",         # low while PHI2 is high on a write
      "12": "WSTB_N", "13": "WREN_N", "11": "WE_N",     # and only if the microcontroller allows it
      "14": "VSYS", "7": "GND"}, at=(59.5, 33.5, 0))

part("U7", "Regulator_Linear:AP2112K-3.3", "AP2112K-3.3", "Package_TO_SOT_SMD:SOT-23-5",
     {"VIN": "VSYS", "GND": "GND", "EN": "VSYS", "NC": NC, "VOUT": "+3V3"}, at=(61.8, 4.5, 0))

esp = {"3V3": "+3V3", "GND": "GND", "EN": "ESP_EN", "IO9": "ESP_IO9", "IO8": "ESP_IO8", "IO2": "ESP_IO2",
       "IO20/RXD": "ESP_RX", "IO21/TXD": "ESP_TX", "IO4": "ESP_IO4", "IO5": "ESP_IO5"}
for n in ("IO6", "IO7", "IO10", "IO18", "IO19", "IO3", "IO1", "IO0"): esp[n] = NC
part("U8", "RF_Module:ESP32-C3-WROOM-02", "ESP32-C3-WROOM-02", "RF_Module:ESP32-C3-WROOM-02", esp,
     at=(11.0, 14.5, 0))

part("J2", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C", "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12",
     {"GND": "GND", "VBUS": "VBUS", "CC1": "CC1", "CC2": "CC2", "D+": "USB_CDP", "D-": "USB_CDM",
      "SBU1": NC, "SBU2": NC, "SHIELD": "GND"}, at=(51.0, 4.2, "mouth-up"))
part("J3", "Connector_Generic:Conn_01x04", "SWD", "Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical",
     {"1": "SWCLK", "2": "GND", "3": "SWDIO", "4": "RUN"}, at=(63.4, 17.0, 0))

part("Y1", "Device:Crystal_GND24", "12MHz", "Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm",
     {"1": "XIN", "3": "XTAL_R", "2": "GND", "4": "GND"}, at=(45.0, 33.8, 0))
part("SW1", "Switch:SW_Push", "BOOTSEL", "Button_Switch_SMD:SW_SPST_EVQP0", {"1": "BOOT_SW", "2": "GND"},
     at=(59.5, 42.3, 0))
part("L1", "Device:L", "3.3uH", "Inductor_SMD:L_0805_2012Metric", {"1": "VREG_LX", "2": "+1V1"}, near=("U1", "63", 2.6))
part("D1", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "CART_5V", "K": "VSYS"}, at=(40.5, 43.0, 0))
part("D2", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "VBUS", "K": "VSYS"}, at=(61.5, 9.5, 0))
part("D3", "Device:LED", "LED", "LED_SMD:LED_0603_1608Metric", {"A": "LED_A", "K": "GND"}, at=(52.5, 43.5, 0))

_n = {"R": 0, "C": 0}
def res(value, a, b, **place):
    _n["R"] += 1
    part("R%d" % _n["R"], "Device:R", value, R0402, {"1": a, "2": b}, **place)
def cap(value, net, fp=C0402, **place):
    _n["C"] += 1
    part("C%d" % _n["C"], "Device:C", value, fp, {"1": net, "2": "GND"}, **place)

res("27", "USB_DP", "USB_CDP", near=("U1", "67", 3.2))
res("27", "USB_DM", "USB_CDM", near=("U1", "66", 3.2))
res("5k1", "CC1", "GND", near=("J2", "A5", 3.0))
res("5k1", "CC2", "GND", near=("J2", "B5", 3.0))
res("1k", "XOUT", "XTAL_R", near=("Y1", "3", 2.0))
res("1k", "QSPI_SS", "BOOT_SW", near=("SW1", "1", 3.0))
res("33", "+3V3", "VREG_AVDD", near=("U1", "61", 3.0))
res("10k", "RD4", "GND", near=("U1", "21", 3.0))        # no cartridge until the microcontroller says so
res("10k", "RD5", "GND", near=("U1", "22", 3.0))
res("10k", "WREN_N", "+3V3", near=("U6", "13", 2.5))    # no flash writes until it says so
res("10k", "ESP_EN", "+3V3", near=("U8", "2", 2.5))
res("10k", "ESP_IO9", "+3V3", near=("U8", "8", 2.5))
res("10k", "ESP_IO8", "+3V3", near=("U8", "7", 2.5))
res("10k", "ESP_IO2", "+3V3", near=("U8", "16", 2.5))
res("1k", "LED", "LED_A", near=("D3", "2", 2.0))

cap("15p", "XIN", near=("Y1", "1", 2.0))
cap("15p", "XTAL_R", near=("Y1", "3", 2.6))
for pin in ("5", "15", "24", "29", "41", "50", "60", "76", "59", "68", "69"):
    cap("100n", "+3V3", near=("U1", pin, 2.2))
for pin in ("10", "32", "51"):
    cap("100n", "+1V1", near=("U1", pin, 2.2))
cap("4u7", "+3V3", C0603, near=("U1", "64", 3.0))
cap("4u7", "VREG_AVDD", C0603, near=("U1", "61", 3.6))
cap("4u7", "+1V1", C0603, near=("L1", "2", 2.0))
cap("4u7", "+1V1", C0603, near=("U1", "65", 3.4))
cap("100n", "+3V3", near=("U2", "8", 2.0))
cap("100n", "VSYS", near=("U3", "32", 2.2))
cap("100n", "VSYS", near=("U4", "32", 2.2))
cap("100n", "VSYS", near=("U5", "14", 2.0))
cap("100n", "VSYS", near=("U6", "14", 2.0))
cap("1u", "VSYS", C0603, near=("U7", "1", 2.2))
cap("1u", "+3V3", C0603, near=("U7", "5", 2.2))
cap("10u", "VSYS", C0805, near=("D1", "1", 2.6))
cap("100n", "+3V3", near=("U8", "1", 2.2))
cap("10u", "+3V3", C0805, near=("U8", "1", 3.6))
cap("1u", "ESP_EN", C0603, near=("U8", "2", 3.6))

# Supplier numbers, each read from JLCPCB's parts search on 2026-12-11 with its stock then:
# value -> (LCSC number, maker part number, status). "assembled" parts go to JLCPCB's BOM and
# placement files; the rest are listed in fab/cart-hand-assembled.csv.
STOCK_DATE = "2026-12-11"
SUPPLY = {
    "RP2350B": ("C42415655", "Raspberry Pi RP2350B", "assembled; extended; 6481 in stock"),
    "W25Q32JVSS": ("C82344", "Winbond W25Q32JVSSIQ", "assembled; extended; 1802 in stock"),
    "SST39SF040": ("C632846", "Microchip SST39SF040-55-4C-NHE-T", "assembled; extended; 17 in stock (two per board)"),
    "74HCT00": ("C6764", "TI SN74HCT00DR", "assembled; extended; 743 in stock"),
    "74HCT32": ("C5985", "Nexperia 74HCT32D,653", "assembled; extended; 2669 in stock"),
    "AP2112K-3.3": ("C51118", "Diodes AP2112K-3.3TRG1", "assembled; extended; 12262 in stock"),
    "ESP32-C3-WROOM-02": ("C2934560", "Espressif ESP32-C3-WROOM-02-N4", "assembled; extended; 2175 in stock"),
    "USB-C": ("C165948", "Korean Hroparts TYPE-C-31-M-12", "assembled; extended; 199258 in stock"),
    "12MHz": ("C20625731", "Abracon ABM8-272-T3 (10 pF load, as the RP2350 data sheet uses)",
              "assembled; extended; 12016 in stock"),
    "BOOTSEL": ("C713479", "Panasonic EVQ-P0N02B", "assembled; extended; 1211 in stock"),
    "3.3uH": ("C98331", "TDK MPL2012S3R3MHT (900 mA, for the core regulator)", "assembled; extended; 5532 in stock"),
    "B5819W": ("C8598", "B5819W SL", "assembled; basic; 1717638 in stock"),
    "LED": ("C2286", "Hubei KENTO KT-0603R (red)", "assembled; basic; 9716073 in stock"),
    "27": ("C25100", "UNI-ROYAL 0402WGF270JTCE", "assembled; extended; 371340 in stock"),
    "5k1": ("C25905", "UNI-ROYAL 0402WGF5101TCE", "assembled; basic; 10124266 in stock"),
    "1k": ("C11702", "UNI-ROYAL 0402WGF1001TCE", "assembled; basic; 24023902 in stock"),
    "33": ("C25105", "UNI-ROYAL 0402WGF330JTCE", "assembled; basic; 4977934 in stock"),
    "10k": ("C25744", "UNI-ROYAL 0402WGF1002TCE", "assembled; basic; 31788908 in stock"),
    "15p": ("C1548", "FH 0402CG150J500NT", "assembled; basic; 1146899 in stock"),
    "100n": ("C1525", "Samsung CL05B104KO5NNNC", "assembled; basic; 36233085 in stock"),
    "4u7": ("C19666", "Samsung CL10A475KO8NNNC", "assembled; basic; 3826297 in stock"),
    "1u": ("C15849", "Samsung CL10A105KB8NNNC", "assembled; basic; 15160828 in stock"),
    "10u": ("C15850", "Samsung CL21A106KAYNNNE", "assembled; basic; 8424007 in stock"),
    "SWD": ("", "1x4 2.54 mm pin header", "not assembled: programming header, fitted by hand when wanted"),
    "Cartridge edge": ("", "edge fingers of the board itself", "not a part"),
}

# The turn (degrees, added to the board's) and the offset (mm, in the footprint's own frame) that take
# each KiCad footprint to JLCPCB's footprint for the part, found by "make_cart_kicad.py rotcheck"
# (the same check as tools/make_fujimesh.py). The placement list applies them; a fitted part with no
# line here stops the build.
JLC_CORRECTION = {   # supplier number: (turn, dx, dy), checked 2026-12-11
    "C713479": (0, -0.000, -0.000),   # SW_SPST_EVQP0: 4 pads within 0.320 mm
    "C1548": (0, -0.000, -0.000),   # C_0402_1005Metric: 2 pads within 0.060 mm
    "C1525": (0, -0.000, -0.000),   # C_0402_1005Metric: 2 pads within 0.060 mm
    "C19666": (0, -0.000, -0.000),   # C_0603_1608Metric: 2 pads within 0.075 mm
    "C15849": (0, -0.000, -0.000),   # C_0603_1608Metric: 2 pads within 0.075 mm
    "C15850": (0, -0.000, -0.000),   # C_0805_2012Metric: 2 pads within 0.050 mm
    "C165948": (0, -0.000, -1.575),   # USB_C_Receptacle_HRO_TYPE-C-31-M-12: 16 pads within 0.050 mm; 4 shared-number pads within 0.155 mm
    "C20625731": (0, -0.000, -0.000),   # Crystal_SMD_3225-4Pin_3.2x2.5mm: 4 pads within 0.000 mm
    "C8598": (0, -0.000, -0.000),   # D_SOD-123: 2 pads within 0.050 mm
    "C98331": (0, -0.000, -0.000),   # L_0805_2012Metric: 2 pads within 0.093 mm
    "C2286": (180, 0.000, -0.000),   # LED_0603_1608Metric: 2 pads within 0.037 mm
    "C42415655": (0, -0.000, -0.000),   # QFN-80-1EP_10x10mm_P0.4mm_EP3.4x3.4mm: 81 pads within 0.040 mm
    "C632846": (0, 0.003, -0.000),   # PLCC-32_11.4x14.0mm_P1.27mm: 32 pads within 0.030 mm
    "C6764": (270, -0.000, -0.000),   # SOIC-14_3.9x8.7mm_P1.27mm: 14 pads within 0.145 mm
    "C5985": (270, -0.000, -0.000),   # SOIC-14_3.9x8.7mm_P1.27mm: 14 pads within 0.145 mm
    "C82344": (270, -0.000, -0.000),   # SOIC-8_5.3x5.3mm_P1.27mm: 8 pads within 0.058 mm
    "C51118": (270, 0.033, -0.000),   # SOT-23-5: 5 pads within 0.195 mm
    "C2934560": (0, -0.000, -0.000),   # ESP32-C3-WROOM-02: 18 pads within 0.000 mm; 13 shared-number pads within 0.550 mm
    "C25100": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25905": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C11702": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25105": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25744": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
}
# Pads numbered differently in JLCPCB's footprint: KiCad pad -> the JLCPCB pads it may lie on.
# EVQ-P0 (C713479): KiCad numbers each contact's two pads 1 and 2; LCSC names them A, A' and B, B'.
# TYPE-C-31-M-12 (C165948): LCSC names each doubled pad for both its pins (A1B12, A4B9, B4A9, B1A12)
# and numbers the shell tabs 1-4; KiCad gives each pin its own pad number and calls the tabs SH.
PAD_MAP = {"C713479": {"1": ("A", "A'"), "2": ("B", "B'")},
           "C165948": {"A1": ("A1B12",), "B12": ("A1B12",), "A4": ("A4B9",), "B9": ("A4B9",),
                       "A9": ("B4A9",), "B4": ("B4A9",), "A12": ("B1A12",), "B1": ("B1A12",),
                       "SH": ("1", "2", "3", "4")}}

POWER_FLAGS = ["GND", "VSYS", "+1V1", "VREG_AVDD", "VBUS", "CART_5V"]
POWER_NETS = ["+3V3", "+1V1", "VSYS", "VBUS", "CART_5V", "VREG_AVDD", "VREG_LX", "GND"]

BOARD_W, BODY_H, TAB_W, TAB_H = 66.0, 46.0, 39.4, 13.0      # mm; the tab carries the edge fingers
ORIGIN = (100.0, 50.0)
NAME_AT = (34.5, 4.0)           # the board's name, on the back (mm from the board's corner)
STAMP_ROOM = (25.5, 0.5, 45.5, 7.5)     # kept free of vias for fujibench.com and the code name
EDGE_KEEP = 0.4                 # no tracks or vias this close to the outline (the rule is 0.3 mm)
J1_COURTYARD = (-19.7, -13.4, 19.7, 2.1)    # closed, around the fingers (the library's is open)
MIN_TRACK = 0.1                 # mm: the board's minimum track width (JLCPCB's four-layer minimum is 0.09)
CLASSES = {"Default": (0.15, 0.15, 0.5, 0.3), "Power": (0.3, 0.15, 0.6, 0.3)}   # width, clearance, via, drill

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
    if isinstance(x, Q): return '"' + x.replace("\\", "\\\\").replace('"', '\\"') + '"'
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

def edge_symbol():
    """The edge connector: numbers down the left, letters down the right, named by signal."""
    f = lambda s: ["effects", ["font", ["size", "1.27", "1.27"]]] + ([["hide", "yes"]] if s else [])
    sym = ["symbol", Q("fujibench:Atari_Cartridge_Edge"), ["exclude_from_sim", "no"], ["in_bom", "yes"],
           ["on_board", "yes"],
           ["property", Q("Reference"), Q("J"), ["at", "0", "22.86", "0"], f(0)],
           ["property", Q("Value"), Q("Atari_Cartridge_Edge"), ["at", "0", "-22.86", "0"], f(0)],
           ["property", Q("Footprint"), Q("Atari:Cartridge"), ["at", "0", "0", "0"], f(1)],
           ["property", Q("Datasheet"), Q(""), ["at", "0", "0", "0"], f(1)],
           ["property", Q("Description"), Q("Atari 8-bit cartridge edge connector, 2x15"), ["at", "0", "0", "0"], f(1)]]
    body = ["symbol", Q("Atari_Cartridge_Edge_0_1"),
            ["rectangle", ["start", "-10.16", "20.32"], ["end", "10.16", "-20.32"],
             ["stroke", ["width", "0.254"], ["type", "default"]], ["fill", ["type", "background"]]]]
    pins = ["symbol", Q("Atari_Cartridge_Edge_1_1")]
    nums = [str(i) for i in range(1, 16)]
    for side, names in ((0, nums), (1, list("ABCDEFHJKLMNPRS"))):
        for i, num in enumerate(names):
            y = 17.78 - 2.54 * i
            pins.append(["pin", "passive", "line", ["at", "%.2f" % (-12.7 if side == 0 else 12.7), "%.2f" % y,
                                                   "0" if side == 0 else "180"], ["length", "2.54"],
                         ["name", Q(EDGE[num]), f(0)], ["number", Q(num), f(0)]])
    return sym + [body, pins]

def symbol_def(symname):
    lib, name = symname.split(":")
    return edge_symbol() if lib == "fujibench" else library_symbol(lib, name)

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
    sp = symbol_pins(sdef)
    out, used = {}, set()
    for unit, num, name, *_ in sp:
        if num in pins: out[num] = pins[num]; used.add(num)
        elif name in pins: out[num] = pins[name]; used.add(name)
        else: sys.exit("%s: pin %s (%s) has no net" % (ref, num, name))
    extra = set(pins) - used
    if extra: sys.exit("%s: no such pins: %s" % (ref, sorted(extra)))
    return out

def netlist():
    """{net: {(ref, pin number)}} for the whole circuit, and each part's resolved pins."""
    nets, resolved = {}, {}
    for ref, sym, value, fp, pins, place in PARTS:
        r = resolve(ref, symbol_def(sym), pins)
        resolved[ref] = r
        for num, net in r.items():
            if net is not None: nets.setdefault(net, set()).add((ref, num))
    return nets, resolved

# ------------------------------------------------------------------------------------------
# Schematic
# ------------------------------------------------------------------------------------------
def uid(): return Q(str(uuid.uuid4()))
def num(v):
    s = "%.2f" % v
    return s.rstrip("0").rstrip(".") if "." in s else s

def make_schematic(out):
    root = str(uuid.uuid4())
    nets, resolved = netlist()
    lib_symbols, items, seen = ["lib_symbols"], [], {}
    x, y, shelf = 30.0, 40.0, 0.0
    font = ["effects", ["font", ["size", "1.27", "1.27"]]]
    LABEL = {0: (180, "right"), 180: (0, "left"), 90: (270, "right"), 270: (90, "left")}

    def place(ref, symname, value, fp, table, flag_net=None):
        nonlocal x, y, shelf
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
            mx, my = (30.0 if horiz else 6.0), (30.0 if vert else 9.0)
            x0, x1 = min(p[3] for p in mine) - mx, max(p[3] for p in mine) + mx
            y0, y1 = min(-p[4] for p in mine) - my, max(-p[4] for p in mine) + my
            w, h = x1 - x0, y1 - y0
            if x + w > 810.0: x, y, shelf = 30.0, y + shelf + 6.0, 0.0
            sx = round((x - x0) / 2.54) * 2.54
            sy = round((y - y0) / 2.54) * 2.54
            x += w + 4.0
            shelf = max(shelf, h)
            top = min(-p[4] for p in mine)
            inst = ["symbol", ["lib_id", Q(symname)], ["at", num(sx), num(sy), "0"], ["unit", str(unit)],
                    ["exclude_from_sim", "no"], ["in_bom", "yes"], ["on_board", "yes"], ["dnp", "no"], ["uuid", uid()],
                    ["property", Q("Reference"), Q(ref), ["at", num(sx), num(sy + top - 6.35), "0"], font],
                    ["property", Q("Value"), Q(value), ["at", num(sx), num(sy + top - 3.81), "0"], font],
                    ["property", Q("Footprint"), Q(fp), ["at", num(sx), num(sy), "0"],
                     ["effects", ["font", ["size", "1.27", "1.27"]], ["hide", "yes"]]],
                    ["instances", ["project", Q("cart"), ["path", Q("/" + root), ["reference", Q(ref)], ["unit", str(unit)]]]]]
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

    for ref, sym, value, fp, pins, _ in PARTS:
        place(ref, sym, value, fp, resolved[ref])
    for i, net in enumerate(POWER_FLAGS):
        place("#FLG%02d" % (i + 1), "power:PWR_FLAG", "PWR_FLAG", "", None, flag_net=net)

    sch = ["kicad_sch", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")],
           ["uuid", Q(root)], ["paper", Q("A1")],
           ["title_block", ["title", Q("Fujibench cartridge")], ["rev", Q("0.1")], ["company", Q("fujibench.com")],
            ["comment", "1", Q("Two 512K flash chips on the bus; RP2350B chooses the bank; ESP32-C3 for the network")]],
           lib_symbols] + items + [["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    open(out, "w").write(dump(sch) + "\n")
    print("%s: %d parts, %d nets" % (out, len(PARTS), len(nets)))

def check(netfile):
    """Compare a netlist exported from the schematic with the circuit in this file."""
    want, _ = netlist()
    t = parse(open(netfile).read())
    got = {}
    for net in find(first(t, "nets"), "net"):
        name = str(first(net, "name")[1]).lstrip("/")
        nodes = {(str(first(n, "ref")[1]), str(first(n, "pin")[1])) for n in find(net, "node")}
        nodes = {n for n in nodes if not n[0].startswith("#")}
        if nodes: got[name] = nodes
    got = {k: v for k, v in got.items() if not k.startswith("unconnected-")}
    bad = 0
    for name in sorted(set(want) | set(got)):
        if want.get(name) != got.get(name):
            bad += 1
            print("DIFFERENT %s: only in file %s, only in schematic %s" % (
                name, sorted(want.get(name, set()) - got.get(name, set())),
                sorted(got.get(name, set()) - want.get(name, set()))))
    print("schematic netlist: %d nets, %d pins, %d different from the circuit description" % (
        len(got), sum(len(v) for v in got.values()), bad))
    sys.exit(1 if bad else 0)

# ------------------------------------------------------------------------------------------
# Board
# ------------------------------------------------------------------------------------------
def close_courtyard(fp, pcbnew):
    """The edge connector's library courtyard is three lines, open at the fingers: replace it with
    a closed rectangle around the fingers on both sides (footprint coordinates, before placing)."""
    for g in list(fp.GraphicalItems()):
        if g.GetLayer() in (pcbnew.F_CrtYd, pcbnew.B_CrtYd): fp.Remove(g)
    x0, y0, x1, y1 = J1_COURTYARD
    for layer in (pcbnew.F_CrtYd, pcbnew.B_CrtYd):
        r = pcbnew.PCB_SHAPE(fp)
        r.SetShape(pcbnew.SHAPE_T_RECT)
        r.SetStart(pcbnew.VECTOR2I(pcbnew.FromMM(x0), pcbnew.FromMM(y0)))
        r.SetEnd(pcbnew.VECTOR2I(pcbnew.FromMM(x1), pcbnew.FromMM(y1)))
        r.SetLayer(layer); r.SetWidth(pcbnew.FromMM(0.05))
        fp.Add(r)

def set_netclasses(board, pcbnew):
    ns = board.GetDesignSettings().m_NetSettings
    for name, (w, c, vd, vh) in CLASSES.items():
        nc = ns.GetDefaultNetclass() if name == "Default" else pcbnew.NETCLASS(name)
        nc.SetTrackWidth(pcbnew.FromMM(w)); nc.SetClearance(pcbnew.FromMM(c))
        nc.SetViaDiameter(pcbnew.FromMM(vd)); nc.SetViaDrill(pcbnew.FromMM(vh))
        if name != "Default": ns.SetNetclass(name, nc)
    for net in POWER_NETS: ns.SetNetclassPatternAssignment(net, "Power")
    ns.RecomputeEffectiveNetclasses()
    board.SynchronizeNetsAndNetClasses(True)

def rule_area(board, pcbnew, pts, tracks):
    """A keep-out on every copper layer: no vias, and no tracks either if `tracks`."""
    z = pcbnew.ZONE(board)
    z.SetIsRuleArea(True)
    z.SetLayerSet(pcbnew.LSET.AllCuMask())
    z.SetDoNotAllowVias(True); z.SetDoNotAllowTracks(tracks)
    z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
    try: z.SetDoNotAllowZoneFills(False)
    except AttributeError: z.SetDoNotAllowCopperPour(False)
    o = z.Outline(); o.NewOutline()
    for x, y in pts: o.Append(pcbnew.FromMM(ORIGIN[0] + x), pcbnew.FromMM(ORIGIN[1] + y))
    board.Add(z)

def add_routes(board, pcbnew, netinfo, path):
    """The wires and vias of a Freerouting session, added to the board."""
    ses = parse(open(path).read())
    routes = first(ses, "routes")
    res = first(routes, "resolution")
    unit = {"um": 1000.0, "mil": 25400.0, "mm": 1e6}[str(res[1])] / float(res[2])
    pt = lambda x, y: pcbnew.VECTOR2I(int(round(float(x) * unit)), int(round(-float(y) * unit)))
    layers = {"F.Cu": pcbnew.F_Cu, "In1.Cu": pcbnew.In1_Cu, "In2.Cu": pcbnew.In2_Cu, "B.Cu": pcbnew.B_Cu}
    added = [0, 0]
    for net in find(first(routes, "network_out"), "net"):
        ni = netinfo[str(net[1])]
        for w in find(net, "wire"):
            p = first(w, "path")
            layer, width, xy = layers[str(p[1])], int(round(float(p[2]) * unit)), p[3:]
            width = max(width, pcbnew.FromMM(MIN_TRACK))    # the router's narrow exit pieces, to the board's minimum
            pts = [pt(xy[i], xy[i + 1]) for i in range(0, len(xy), 2)]
            for a, b in zip(pts, pts[1:]):
                if a == b: continue
                t = pcbnew.PCB_TRACK(board)
                t.SetStart(a); t.SetEnd(b); t.SetWidth(width); t.SetLayer(layer); t.SetNet(ni)
                board.Add(t); added[0] += 1
        for v in find(net, "via"):
            d, h = re.search(r"_(\d+):(\d+)_um", str(v[1])).groups()
            via = pcbnew.PCB_VIA(board)
            via.SetPosition(pt(v[2], v[3])); via.SetWidth(pcbnew.FromMM(int(d) / 1000.0))
            via.SetDrill(pcbnew.FromMM(int(h) / 1000.0)); via.SetNet(ni)
            board.Add(via); added[1] += 1
    return added

def make_board(out, routed=True):
    import pcbnew
    mm = lambda v: pcbnew.FromMM(float(v))
    P = lambda x, y: pcbnew.VECTOR2I(mm(ORIGIN[0] + x), mm(ORIGIN[1] + y))
    nets, resolved = netlist()
    board = pcbnew.BOARD()
    board.SetCopperLayerCount(4)
    board.SetLayerType(pcbnew.In1_Cu, pcbnew.LT_POWER)    # the ground plane: the router keeps signals off it
    netinfo = {}
    for name in sorted(nets):
        n = pcbnew.NETINFO_ITEM(board, name)
        board.Add(n)
        netinfo[name] = n

    tx0, tx1 = (BOARD_W - TAB_W) / 2, (BOARD_W + TAB_W) / 2
    outline = [(0, 0), (BOARD_W, 0), (BOARD_W, BODY_H), (tx1, BODY_H), (tx1, BODY_H + TAB_H),
               (tx0, BODY_H + TAB_H), (tx0, BODY_H), (0, BODY_H)]
    for a, b in zip(outline, outline[1:] + outline[:1]):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(P(*a)); s.SetEnd(P(*b))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        board.Add(s)

    placed, boxes = {}, []
    def box_of(fp, margin=0.12):
        fp.BuildCourtyardCaches()
        c = fp.GetCourtyard(pcbnew.F_CrtYd).BBox()
        if c.GetWidth() <= 0: c = fp.GetBoundingBox(False)
        return (pcbnew.ToMM(c.GetLeft()) - margin, pcbnew.ToMM(c.GetTop()) - margin,
                pcbnew.ToMM(c.GetRight()) + margin, pcbnew.ToMM(c.GetBottom()) + margin)
    def clash(b):
        return any(b[0] < o[2] and o[0] < b[2] and b[1] < o[3] and o[1] < b[3] for o in boxes)
    def load(ref, value, fpname, table):
        lib, name = fpname.split(":")
        fp = pcbnew.FootprintLoad(ATARI_FPS if lib == "Atari" else "%s/%s.pretty" % (FPS, lib), name)
        if fp is None: sys.exit("%s: footprint %s not found" % (ref, fpname))
        fp.SetReference(ref); fp.SetValue(value)
        fp.SetFPID(pcbnew.LIB_ID(lib, name))
        if ref == "J1": close_courtyard(fp, pcbnew)
        lcsc, mpn, status = SUPPLY[value]
        for fname, text in (("LCSC", lcsc), ("MPN", mpn), ("LCSC status", "%s (JLCPCB, %s)" % (status, STOCK_DATE))):
            fp.SetField(fname, text)
            next(f for f in fp.GetFields() if f.GetName() == fname).SetVisible(False)
        numbers = {p.GetNumber() for p in fp.Pads()}
        for pnum, net in table.items():
            if pnum not in numbers: sys.exit("%s: footprint %s has no pad %s" % (ref, fpname, pnum))
        for p in fp.Pads():
            net = table.get(p.GetNumber())
            if net is not None: p.SetNet(netinfo[net])
        board.Add(fp)
        return fp
    def pad_xy(ref, pnum):
        fp = placed[ref]
        pts = [p.GetPosition() for p in fp.Pads() if p.GetNumber() == pnum]
        return (pcbnew.ToMM(pts[0].x) - ORIGIN[0], pcbnew.ToMM(pts[0].y) - ORIGIN[1])

    for ref, sym, value, fpname, pins, place in PARTS:
        if "at" not in place: continue
        fp = load(ref, value, fpname, resolved[ref])
        x, y, rot = place["at"]
        if rot == "mouth-up":           # a connector: contacts toward the board, opening at the top edge
            fp.SetPosition(pcbnew.VECTOR2I(0, 0))
            sig = [p.GetPosition().y for p in fp.Pads() if re.match(r"[AB]\d", p.GetNumber())]
            rot = 0 if sum(sig) / len(sig) > fp.GetBoundingBox(False).GetCenter().y else 180
        fp.SetOrientationDegrees(rot)
        fp.SetPosition(P(x, y))
        placed[ref] = fp
        if ref == "U8":     # the module's courtyard includes the clear space its antenna wants on
            xs = [pcbnew.ToMM(q.GetPosition().x) for q in fp.Pads()]      # both sides; keep parts off
            ys = [pcbnew.ToMM(q.GetPosition().y) for q in fp.Pads()]      # the module and above it only
            boxes.append((min(xs) - 1.2, ORIGIN[1] - 5, max(xs) + 1.2, max(ys) + 1.2))
        else:
            boxes.append(box_of(fp))

    for ref, sym, value, fpname, pins, place in PARTS:
        if "near" not in place: continue
        tref, tpin, dist = place["near"]
        fp = load(ref, value, fpname, resolved[ref])
        tx, ty = pad_xy(tref, tpin)
        c = placed[tref].GetPosition()
        cx, cy = pcbnew.ToMM(c.x) - ORIGIN[0], pcbnew.ToMM(c.y) - ORIGIN[1]
        d = math.hypot(tx - cx, ty - cy) or 1.0
        wx, wy = tx + (tx - cx) / d * dist, ty + (ty - cy) / d * dist
        tnet = next(p.GetNetname() for p in placed[tref].Pads() if p.GetNumber() == tpin)
        best = None
        for rot in (0, 90, 180, 270):
            fp.SetOrientationDegrees(rot)
            for iy in range(-88, 89):
                for ix in range(-88, 89):
                    x, y = wx + ix * 0.25, wy + iy * 0.25
                    cost = math.hypot(x - wx, y - wy)
                    if best and cost >= best[0]: continue
                    fp.SetPosition(P(x, y))
                    b = box_of(fp)
                    if b[0] < ORIGIN[0] + 0.6 or b[2] > ORIGIN[0] + BOARD_W - 0.6: continue
                    if b[1] < ORIGIN[1] + 0.6 or b[3] > ORIGIN[1] + BODY_H - 0.6: continue
                    if clash(b): continue
                    # the pad on the target's net should be the one facing it
                    same = [p for p in fp.Pads() if p.GetNetname() == tnet]
                    if same:
                        q = same[0].GetPosition()
                        cost += 0.3 * math.hypot(pcbnew.ToMM(q.x) - ORIGIN[0] - tx, pcbnew.ToMM(q.y) - ORIGIN[1] - ty)
                    if not best or cost < best[0]: best = (cost, rot, x, y)
        if not best: sys.exit("%s: no room near %s pad %s" % (ref, tref, tpin))
        fp.SetOrientationDegrees(best[1])
        fp.SetPosition(P(best[2], best[3]))
        placed[ref] = fp
        boxes.append(box_of(fp))

    for fp in board.GetFootprints():           # small reference text, values on the fabrication layer
        fp.Reference().SetTextSize(pcbnew.VECTOR2I(mm(0.7), mm(0.7)))
        fp.Reference().SetTextThickness(mm(0.12))
        fp.Value().SetLayer(pcbnew.F_Fab)

    mark(board, pcbnew)
    k = EDGE_KEEP                                # keep copper off the outline: strips along each edge
    for (ax, ay), (bx, by) in zip(outline, outline[1:] + outline[:1]):
        x0, x1, y0, y1 = min(ax, bx), max(ax, bx), min(ay, by), max(ay, by)
        rule_area(board, pcbnew, [(x0 - k, y0 - k), (x1 + k, y0 - k), (x1 + k, y1 + k), (x0 - k, y1 + k)], True)
    x0, y0, x1, y1 = STAMP_ROOM
    rule_area(board, pcbnew, [(x0, y0), (x1, y0), (x1, y1), (x0, y1)], False)
    set_netclasses(board, pcbnew)
    routing = ""
    if routed:
        if not os.path.exists(SES): sys.exit("%s: no routing session; run tools/route_cart.py" % SES)
        wires, vias = add_routes(board, pcbnew, netinfo, SES)
        routing = "; routed: %d segments, %d vias" % (wires, vias)
    z = pcbnew.ZONE(board)                       # ground plane on the first inner layer
    z.SetLayer(pcbnew.In1_Cu)
    z.SetNet(netinfo["GND"])
    z.SetZoneName("GND")
    o = z.Outline(); o.NewOutline()
    for a in outline: o.Append(mm(ORIGIN[0] + a[0]), mm(ORIGIN[1] + a[1]))
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
    board.Add(z)
    if routed:
        body = [(0, 0), (BOARD_W, 0), (BOARD_W, BODY_H), (0, BODY_H)]
        for layer in (pcbnew.F_Cu, pcbnew.B_Cu):     # and ground poured on the outer layers around the routes,
            z = pcbnew.ZONE(board)
            z.SetLayer(layer)
            z.SetNet(netinfo["GND"])
            z.SetZoneName("GND")
            z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
            z.SetAssignedPriority(1)
            o = z.Outline(); o.NewOutline()           # in the body only: nothing between the edge fingers
            for a in body: o.Append(mm(ORIGIN[0] + a[0]), mm(ORIGIN[1] + a[1]))
            board.Add(z)
        pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    fix_ids(board, pcbnew)
    pcbnew.SaveBoard(out, board)

    classes = [{"name": "Default", "clearance": 0.15, "track_width": 0.15, "via_diameter": 0.5, "via_drill": 0.3,
                "microvia_diameter": 0.3, "microvia_drill": 0.1, "diff_pair_width": 0.2, "diff_pair_gap": 0.25,
                "diff_pair_via_gap": 0.25, "wire_width": 6, "bus_width": 12, "line_style": 0,
                "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)", "priority": 2147483647},
               {"name": "Power", "clearance": 0.15, "track_width": 0.3, "via_diameter": 0.6, "via_drill": 0.3,
                "microvia_diameter": 0.3, "microvia_drill": 0.1, "diff_pair_width": 0.2, "diff_pair_gap": 0.25,
                "diff_pair_via_gap": 0.25, "wire_width": 6, "bus_width": 12, "line_style": 0,
                "pcb_color": "rgba(0, 0, 0, 0.000)", "schematic_color": "rgba(0, 0, 0, 0.000)", "priority": 0}]
    pro = {"board": {"design_settings": {"rules": {"min_clearance": 0.1, "min_track_width": 0.1,
                                                    "min_via_diameter": 0.45, "min_through_hole_diameter": 0.2,
                                                    "min_via_annular_width": 0.075, "min_copper_edge_clearance": 0.3,
                                                    "min_hole_clearance": 0.2, "min_hole_to_hole": 0.25}}},
           "net_settings": {"classes": classes, "meta": {"version": 4},
                            "netclass_patterns": [{"netclass": "Power", "pattern": n} for n in POWER_NETS]},
           "meta": {"filename": out.rsplit("/", 1)[-1].replace(".kicad_pcb", ".kicad_pro"), "version": 3}}
    open(out.replace(".kicad_pcb", ".kicad_pro"), "w").write(json.dumps(pro, indent=2) + "\n")
    print("%s: %d footprints, %d nets%s" % (out, len(board.GetFootprints()), len(nets), routing))
    if routed:
        sys.stdout.flush()
        place_silk(out)
        subprocess.run([sys.executable, os.path.join(HERE, "stamp_fujibench.py"), "--move", out], check=True)
        stable_ids(out)
        write_fab(out)

FAB_LAYERS = "F.Cu,In1.Cu,In2.Cu,B.Cu,F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts"
DATED = [(re.compile(r"^%TF\.CreationDate,.*\n", re.M), ""), (re.compile(r"^; #@! TF\.CreationDate,.*\n", re.M), ""),
         (re.compile(r"(G04 Created by KiCad \(PCBNEW [^)]*\)) date [^*]*"), r"\1"),
         (re.compile(r"(; DRILL file KiCad \S+) date \S+"), r"\1"),
         (re.compile(r'\n\s*"CreationDate": "[^"]*",?'), "")]

def write_fab(out):
    """JLCPCB's files, in fab/ beside the board: Gerbers and drill file from kicad-cli with their
    dates taken out (the same bytes on every run), and the BOM and placement lists of the parts
    JLCPCB fits, in its column names. Parts fitted by hand are listed apart."""
    fab = os.path.join(os.path.dirname(os.path.abspath(out)), "fab")
    os.makedirs(fab, exist_ok=True)
    name = os.path.basename(out)[:-len(".kicad_pcb")]
    run = lambda *a: subprocess.run(["kicad-cli", "pcb"] + list(a), check=True,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    run("export", "gerbers", "-l", FAB_LAYERS, "--no-protel-ext", "-o", fab + "/", out)
    run("export", "drill", "--format", "excellon", "--excellon-units", "mm", "-o", fab + "/", out)
    pos = os.path.join(fab, "pos.tmp.csv")
    run("export", "pos", "--format", "csv", "--units", "mm", "--side", "both", "-o", pos, out)
    for f in sorted(os.listdir(fab)):
        if f.endswith((".gbr", ".gbrjob", ".drl")):
            text = open(os.path.join(fab, f)).read()
            for rx, rep in DATED: text = rx.sub(rep, text)
            open(os.path.join(fab, f), "w").write(text)
    rows = {r["Ref"]: r for r in csv.DictReader(open(pos))}
    os.remove(pos)
    key = lambda r: (re.match(r"[A-Z]+", r).group(), int(re.search(r"\d+", r).group()))
    groups = {}
    for ref, sym, value, fp, pins, place in PARTS: groups.setdefault(value, []).append(ref)
    with open(os.path.join(fab, name + "-bom.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for value, refs in groups.items():
            lcsc, mpn, status = SUPPLY[value]
            if status.startswith("assembled"):
                refs = sorted(refs, key=key)
                w.writerow([mpn, ",".join(refs), rows[refs[0]]["Package"], lcsc])
    with open(os.path.join(fab, name + "-cpl.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        fitted = {r for value, refs in groups.items() if SUPPLY[value][2].startswith("assembled") for r in refs}
        lcsc_of = {r: SUPPLY[value][0] for value, refs in groups.items() for r in refs}
        for ref in sorted(rows, key=key):
            if ref not in fitted: continue
            r = rows[ref]
            if r["Side"] != "top": sys.exit("%s: on the back; the JLCPCB corrections are worked out for the front" % ref)
            dr, dx, dy = JLC_CORRECTION.get(lcsc_of[ref], (None, 0.0, 0.0))
            if dr is None: sys.exit("%s: part %s has no JLCPCB rotation check (run rotcheck)" % (ref, lcsc_of[ref]))
            x, y, rot = float(r["PosX"]), float(r["PosY"]), float(r["Rot"])   # y up, as in the placement file
            a = math.radians(rot)                     # the footprint's own offset, turned with it
            mx = x + dx * math.cos(a) + dy * math.sin(a)
            my = y + dx * math.sin(a) - dy * math.cos(a)
            w.writerow([ref, "%.3fmm" % mx, "%.3fmm" % my, "Top", "%g" % ((rot + dr) % 360)])
    with open(os.path.join(fab, name + "-hand-assembled.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Designator", "Part", "LCSC Part #", "Why"])
        for value, refs in groups.items():
            lcsc, mpn, status = SUPPLY[value]
            if not status.startswith("assembled") and status != "not a part":
                w.writerow([",".join(sorted(refs, key=key)), mpn, lcsc, status])

def rotcheck(cache):
    """Each fitted footprint against the part's footprint in JLCPCB's library (EasyEDA's, fetched by
    supplier number with easyeda2kicad into cache): the turn and offset that lay the KiCad pads on
    JLCPCB's pads. Prints the table JLC_CORRECTION holds, with the worst pad's distance; a part
    whose footprint cannot be fetched or matched is printed as not checked."""
    import pcbnew, time
    os.makedirs(cache, exist_ok=True)
    seen = {}
    for ref, sym, value, fpname, pins, place in PARTS:
        lcsc, mpn, status = SUPPLY[value]
        if status.startswith("assembled"): seen.setdefault(lcsc, fpname)
    for c, fpname in sorted(seen.items(), key=lambda kv: kv[1]):
        lib, name = fpname.split(":")
        kfp = pcbnew.FootprintLoad(ATARI_FPS if lib == "Atari" else "%s/%s.pretty" % (FPS, lib), name)
        out = os.path.join(cache, c)
        for attempt in range(4):                     # EasyEDA's API turns away quick runs of requests for a while
            if os.path.isdir(out + ".pretty"): break
            subprocess.run(["easyeda2kicad", "--footprint", "--lcsc_id=%s" % c, "--output", out, "--overwrite"],
                           capture_output=True)
            if not os.path.isdir(out + ".pretty"): time.sleep(20)
        mods = [f for f in os.listdir(out + ".pretty") if f.endswith(".kicad_mod")] if os.path.isdir(out + ".pretty") else []
        if not mods:
            print("    # %s (%s): JLCPCB footprint not fetched, not checked" % (c, fpname)); continue
        efp = pcbnew.FootprintLoad(out + ".pretty", mods[0][:-len(".kicad_mod")])
        epads = [(p.GetNumber(), pcbnew.ToMM(p.GetPosition().x), pcbnew.ToMM(p.GetPosition().y)) for p in efp.Pads()]
        pm = PAD_MAP.get(c, {})
        best = None
        for r in (0, 90, 180, 270):
            kfp.SetOrientationDegrees(r)
            pairs = []                                # each numbered KiCad pad and the JLCPCB pads it may lie on
            counts = {}
            for p in kfp.Pads(): counts[p.GetNumber()] = counts.get(p.GetNumber(), 0) + 1
            missing = sorted({p.GetNumber() for p in kfp.Pads() if p.GetNumber()
                              and not any(en in pm.get(p.GetNumber(), (p.GetNumber(),)) for en, ex, ey in epads)})
            for p in kfp.Pads():
                n = p.GetNumber()
                if not n: continue
                same = [(ex, ey) for en, ex, ey in epads if en in pm.get(n, (n,))]
                if same: pairs.append(((pcbnew.ToMM(p.GetPosition().x), pcbnew.ToMM(p.GetPosition().y)), same, counts[n] == 1))
            if not pairs: continue
            # the offset comes from pads whose number is theirs alone where there are any: a group of
            # pads under one number (a module's ground pad split for vias) is laid out differently
            # by each library and would pull the average
            ref_pairs = [q for q in pairs if q[2]] or pairs
            (kx, ky), first_same, _ = ref_pairs[0]
            for ex, ey in first_same:
                t = (ex - kx, ey - ky)
                near = [min(s, key=lambda q: math.hypot(x + t[0] - q[0], y + t[1] - q[1])) for (x, y), s, u in ref_pairs]
                t = (sum(q[0] - x for ((x, y), s, u), q in zip(ref_pairs, near)) / len(ref_pairs),       # pad centers on average
                     sum(q[1] - y for ((x, y), s, u), q in zip(ref_pairs, near)) / len(ref_pairs))
                e = max(min(math.hypot(x + t[0] - sx, y + t[1] - sy) for sx, sy in s) for (x, y), s, u in ref_pairs)
                eg = max([min(math.hypot(x + t[0] - sx, y + t[1] - sy) for sx, sy in s) for (x, y), s, u in pairs if not u] or [0.0])
                if not best or e < best[0] - 1e-9: best = (e, r, t, len(ref_pairs), eg, len(pairs) - len(ref_pairs), missing)
        if best is None:
            print("    # %s (%s): no pad numbers in common with JLCPCB's footprint, not checked" % (c, fpname)); continue
        e, r, t, n, eg, ng, missing = best
        a = math.radians(r)                           # where JLCPCB's origin is in the KiCad footprint's own frame
        dx = -(t[0] * math.cos(a) - t[1] * math.sin(a))
        dy = -(t[0] * math.sin(a) + t[1] * math.cos(a))
        note = "; %d shared-number pads within %.3f mm" % (ng, eg) if ng else ""
        if missing: note += "; not in JLCPCB's footprint: %s" % " ".join(missing)
        print('    "%s": (%d, %.3f, %.3f),   # %s: %d pads within %.3f mm%s' % (c, (-r) % 360, dx, dy, name, n, e, note))

def fix_ids(board, pcbnew, kind="item"):
    """Ids made from each item's place on the board (KiCad orders some items by id when it saves)."""
    n = [0]
    def one(item):
        n[0] += 1
        item.SetUuid(pcbnew.KIID(str(uuid.uuid5(NS, "%s %d" % (kind, n[0])))))
    for fp in sorted(board.GetFootprints(), key=lambda f: f.GetReference()):
        one(fp)
        for item in list(fp.Pads()) + list(fp.GraphicalItems()) + list(fp.GetFields()): one(item)
    for item in list(board.GetDrawings()) + list(board.GetTracks()) + list(board.Zones()): one(item)

def stable_ids(out):
    """Every item's id made from its place in the file, so the board is the same bytes on every run."""
    count = [0]
    def one(m):
        count[0] += 1
        return '(uuid "%s")' % uuid.uuid5(NS, "pcb %d" % count[0])
    text = re.sub(r'\(uuid "[0-9a-f-]+"\)', one, open(out).read())
    open(out, "w").write(text)

def mark(board, pcbnew):
    """Whose board this is: the board's name on the back silkscreen and in the title block.
    fujibench.com and the code name go on the front, where tools/stamp_fujibench.py finds room."""
    mm = pcbnew.FromMM
    for t in list(board.GetDrawings()):
        if t.GetClass() == "PCB_TEXT" and t.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS): board.Remove(t)
    t = pcbnew.PCB_TEXT(board)
    t.SetText("cartridge rev 0.1")
    t.SetLayer(pcbnew.B_SilkS)
    t.SetMirrored(True)
    t.SetTextSize(pcbnew.VECTOR2I(mm(1.5), mm(1.5)))
    t.SetTextThickness(mm(0.24))
    t.SetPosition(pcbnew.VECTOR2I(mm(ORIGIN[0] + NAME_AT[0]), mm(ORIGIN[1] + NAME_AT[1])))
    board.Add(t)
    tb = board.GetTitleBlock()
    tb.SetTitle("Fujibench cartridge")
    tb.SetCompany("fujibench.com")
    tb.SetRevision("0.1")

def place_silk(path):
    """Put each reference where it covers no pad, no other part and no other text; a part with no
    such place nearby has its reference moved to the fabrication layer. Copper is not touched."""
    import pcbnew
    mm = pcbnew.FromMM
    board = pcbnew.LoadBoard(path)
    edge = board.GetBoardEdgesBoundingBox()
    def rect(bb, grow=0.0):
        g = mm(grow)
        return (bb.GetLeft() - g, bb.GetTop() - g, bb.GetRight() + g, bb.GetBottom() + g)
    def hits(a, b): return a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]
    mark(board, pcbnew)
    fix_ids(board, pcbnew, "silk")
    fps = sorted(board.GetFootprints(), key=lambda f: -f.GetBoundingBox(False).GetWidth() * f.GetBoundingBox(False).GetHeight())
    bodies = {f.GetReference(): rect(f.GetBoundingBox(False), 0.1) for f in fps}
    pads = [rect(p.GetBoundingBox(), 0.15) for f in fps for p in f.Pads()]
    vias = [rect(t.GetBoundingBox(), 0.1) for t in board.GetTracks() if t.Type() == pcbnew.PCB_VIA_T]
    texts, shown = [rect(t.GetBoundingBox(), 0.2) for t in board.GetDrawings() if t.GetClass() == "PCB_TEXT"], 0
    for f in fps:
        ref = f.Reference()
        ref.SetLayer(pcbnew.F_SilkS)
        ref.SetVisible(True)
        ref.SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8)))
        ref.SetTextThickness(mm(0.15))
        ref.SetKeepUpright(True)
        body = f.GetBoundingBox(False)
        cx, cy = body.GetCenter().x, body.GetCenter().y
        best = None
        for ang in (0, 90):
            ref.SetTextAngleDegrees(ang)
            ref.SetPosition(pcbnew.VECTOR2I(cx, cy))
            tb = ref.GetBoundingBox()
            hw, hh = tb.GetWidth() // 2, tb.GetHeight() // 2
            if ang == 0 and f.GetReference() != "J1" and body.GetWidth() > mm(8) and body.GetHeight() > mm(8):
                for dy in (0, -body.GetHeight() // 3, body.GetHeight() // 3):   # a big part: inside its outline
                    x, y = cx, cy + dy
                    r = (x - hw, y - hh, x + hw, y + hh)
                    if not best and not any(hits(r, o) for o in pads) and not any(hits(r, o) for o in texts):
                        best = (-1, 0, x, y, r)
            for gap in (() if f.GetReference() == "J1" else (0.25, 0.6, 1.0, 1.5, 2.2, 3.0)):
                g = mm(gap)
                for x, y in ((cx, body.GetTop() - g - hh), (cx, body.GetBottom() + g + hh),
                             (body.GetLeft() - g - hw, cy), (body.GetRight() + g + hw, cy)):
                    r = (x - hw, y - hh, x + hw, y + hh)
                    if r[0] < edge.GetLeft() + mm(0.5) or r[2] > edge.GetRight() - mm(0.5): continue
                    if r[1] < edge.GetTop() + mm(0.5) or r[3] > edge.GetTop() + mm(BODY_H - 0.5): continue
                    if any(hits(r, o) for o in pads) or any(hits(r, o) for o in vias) or any(hits(r, o) for o in texts): continue
                    if any(hits(r, o) for k, o in bodies.items() if k != f.GetReference()): continue
                    cost = gap + (0.4 if ang else 0)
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
    pcbnew.SaveBoard(path, board)
    print("%s: %d references on the silkscreen, %d on the fabrication layer only" % (path, shown, len(fps) - shown))

if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in ("sch", "pcb", "placed", "check", "silk", "rotcheck"): sys.exit(__doc__)
    if sys.argv[1] in ("pcb", "placed"): make_board(sys.argv[2], routed=sys.argv[1] == "pcb")
    else: {"sch": make_schematic, "check": check, "silk": place_silk, "rotcheck": rotcheck}[sys.argv[1]](sys.argv[2])
