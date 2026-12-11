#!/usr/bin/env python3
"""Build FujiMesh, our LoRa mesh radio and GNSS board for FujiNet, as a KiCad project: schematic
and board, both from the one description of the circuit in this file.

usage: make_fujimesh.py sch      hardware/fujimesh/fujimesh.kicad_sch
       make_fujimesh.py placed   hardware/fujimesh/fujimesh.kicad_pcb   (placed, not routed: input to the router)
       make_fujimesh.py pcb      hardware/fujimesh/fujimesh.kicad_pcb   (placed and routed from fujimesh.ses)
       make_fujimesh.py fab      hardware/fujimesh/fujimesh.kicad_pcb   (Gerbers, drill, BOM and CPL into fab/)
       make_fujimesh.py compare  <netlist exported from the schematic> hardware/fujimesh/fujimesh.kicad_pcb
       make_fujimesh.py rotcheck <cache folder>   (each fitted footprint against the part's JLCPCB/EasyEDA footprint)
       make_fujimesh.py render   <output folder>

The circuit started from the Hackaday Supercon 2025 Communicator badge's main board
(github.com/Hack-a-Day/2025-Communicator_Badge, hardware/communicator_pcb, MIT license: the notice is
hardware/fujimesh/LICENSE-communicator.txt; every change is listed in hardware/fujimesh/README.md). Kept from it: the
ESP32-S3-WROOM-1 with its radio pin map (the upstream Meshtastic variant hackaday-communicator uses
it), the MCP73831 charger, the P-FET battery path, the AP2112K regulator behind a slide switch, the
USB-C port wired to the ESP32-S3's own USB, the I2C pins and the active-low LED on IO1. Replaced or
added: the radio module (Ebyte E22-900M22S, SX1262 with TCXO, for the Seeed Wio-SX1262, which JLCPCB
does not stock), a Quectel L76KB-A58 GNSS receiver on its own switched regulator, u.FL connectors for
both antennas, an ID EEPROM, a battery voltage divider, a BOOT button and the 20-pin connector to the
FujiNet. Removed: the keyboard, its controller, the display connector, the SAO and expansion
headers, the backlight driver and the RF attenuator.

As an add-on the board takes 5 V from the FujiNet on the 20-pin connector, and the FujiNet's
ESP32-S3 drives the radio and GNSS directly over the same pins (SPI, LoRa control, GNSS UART, I2C)
while holding this board's ESP32-S3 in reset on ESP_EN. Stand-alone, its own ESP32-S3 runs the mesh
firmware from USB-C or a Li-ion cell. Symbols and footprints are KiCad's, except the radio and GNSS
modules, taken from LCSC/EasyEDA by supplier number with easyeda2kicad (hardware/fujimesh/fujimesh.pretty,
fujimesh.kicad_sym). Every output is the same bytes on every run."""
import csv, io, json, math, os, re, subprocess, sys, uuid

SYMS = "/usr/share/kicad/symbols"
FPS = "/usr/share/kicad/footprints"
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
NS = uuid.UUID("5e7a1850-0000-4000-8000-66756a696d65")
NAME = "fujimesh"
HW = os.path.join(ROOT, "hardware", NAME)
TITLE = "FujiMesh: LoRa mesh radio and GNSS for FujiNet"
REV = "0.1"
NC = None

# ------------------------------------------------------------------------------------------
# Supplier numbers, as found on JLCPCB's parts search on 2026-12-11 (stock is what it showed that day)
# ------------------------------------------------------------------------------------------
LCSC = {
    "ESP32-S3-WROOM-1-N8R8": ("C2913201", "extended", 10531),
    "E22-900M22S":       ("C411293",  "extended", 1355),     # Ebyte, SX1262 + TCXO, 22 dBm, 850-930 MHz
    "L76KB-A58":         ("C2916234", "extended", 2511),     # Quectel, GPS/BeiDou/GLONASS/QZSS
    "MCP73831T-2ATI/OT": ("C14879",   "extended", 1860),
    "AP2112K-3.3":       ("C51118",   "extended", 12317),    # AP2112K-3.3TRG1
    "ME6211C33M5G-N":    ("C82942",   "extended", 156505),
    "M24C02-RMN6TP":     ("C83836",   "extended", 189281),
    "BAT54C":            ("C37704",   "extended", 390948),   # BAT54C,215 (Nexperia)
    "AO3401A":           ("C15127",   "basic",    802532),
    "B5819W":            ("C8598",    "basic",    1715884),
    "USB-C":             ("C165948",  "extended", 199369),   # HRO TYPE-C-31-M-12
    "U.FL":              ("C88374",   "extended", 365076),   # Hirose U.FL-R-SMT-1(80)
    "MSK12C02":          ("C431540",  "extended", 246141),
    "TS-1187A":          ("C318884",  "basic",    384083),
    "JST PH 2 side":     ("C173752",  "extended", 121246),   # JST S2B-PH-K-S(LF)(SN)
    "Header 2x10":       ("C5383109", "extended", 5846),     # BOOMELE 2541WV-2x10P, 2.54 mm
    "47nH":              ("C97998",   "extended", 35814),    # Murata LQG15HS47NJ02D
    "LED red":           ("C2286",    "basic",    9701934),  # KT-0603R
    "10":                ("C25077",   "basic",    2369902),  # UNI-ROYAL 0402WGF100JTCE
    "1k":                ("C11702",   "basic",    24027105),
    "2k":                ("C4109",    "basic",    8727421),
    "5k1":               ("C25905",   "basic",    5634745),
    "10k":               ("C25744",   "basic",    31814315),
    "100k":              ("C25741",   "basic",    14457678),
    "0R":                ("C17168",   "basic",    8836926),
    "100n":              ("C1525",    "basic",    36295199),
    "1u":                ("C52923",   "basic",    12534094),
    "10u":               ("C19702",   "basic",    11593168), # 0603 10 V X5R
}
UNCONFIRMED = {}
FIT_UNCHECKED = {   # the number is confirmed; the KiCad footprint has not been checked against the maker's drawing
}
DNP = {"0R host 3V3"}   # fitted by hand only when the board is to run from the FujiNet's 3.3 V (U5 then removed)

# ------------------------------------------------------------------------------------------
# The circuit
# ------------------------------------------------------------------------------------------
PARTS = []      # (ref, symbol, value, footprint, {pin name or number: net}, placement, bom key)

def part(ref, sym, value, fp, pins, bom=None, **place):
    PARTS.append((ref, sym, value, fp, pins, place, bom if bom is not None else value))

R0402 = "Resistor_SMD:R_0402_1005Metric"
C0402 = "Capacitor_SMD:C_0402_1005Metric"
C0603 = "Capacitor_SMD:C_0603_1608Metric"
L0402 = "Inductor_SMD:L_0402_1005Metric"
LED0603 = "LED_SMD:LED_0603_1608Metric"
TP = "TestPoint:TestPoint_Pad_D1.0mm"
ESP_FP = "RF_Module:ESP32-S3-WROOM-1"
E22_FP = NAME + ":Ebyte_E22-900M22S_C411293"
GNSS_FP = NAME + ":Quectel_L76KB-A58_C2916234"
UFL_FP = "Connector_Coaxial:U.FL_Hirose_U.FL-R-SMT-1_Vertical"
HDR_FP = "Connector_PinHeader_2.54mm:PinHeader_2x10_P2.54mm_Vertical"
SOT235 = "Package_TO_SOT_SMD:SOT-23-5"
SOT23 = "Package_TO_SOT_SMD:SOT-23"

BOARD_W, BOARD_H = 60.0, 46.0
ORIGIN = (100.0, 50.0)

_n = {"R": 0, "C": 0, "TP": 0}
def res(value, a, b, fp=R0402, bom=None, **place):
    _n["R"] += 1
    part("R%d" % _n["R"], "Device:R", value, fp, {"1": a, "2": b}, bom=bom, **place)
def cap(value, net, fp=C0402, other="GND", **place):
    _n["C"] += 1
    part("C%d" % _n["C"], "Device:C", value, fp, {"1": net, "2": other}, **place)
def tp(net, **place):
    _n["TP"] += 1
    part("TP%d" % _n["TP"], "Connector:TestPoint", net, TP, {"1": net}, bom="", **place)

# --- ESP32-S3: the Communicator's radio pins (Meshtastic variant hackaday-communicator), GNSS on IO4-IO7 ---
ESP_IO = {"IO0": "ESP_IO0", "IO1": "LED_USER", "IO2": "VBAT_SENSE",
          "IO3": "LORA_MOSI", "IO8": "LORA_SCK", "IO9": "LORA_MISO", "IO17": "LORA_CS", "IO18": "LORA_RST",
          "IO16": "LORA_DIO1", "IO15": "LORA_BUSY", "IO10": "LORA_RXEN",
          "IO4": "GNSS_EN", "IO5": "GNSS_RX", "IO6": "GNSS_TX", "IO7": "GNSS_PPS",
          "IO47": "I2C_SDA", "IO14": "I2C_SCL",
          "USB_D-": "USB_DM", "USB_D+": "USB_DP", "TXD0": "ESP_TXD0", "RXD0": "ESP_RXD0", "EN": "ESP_EN",
          "3V3": "+3V3", "GND": "GND"}
for n in ("IO11", "IO12", "IO13", "IO21", "IO38", "IO39", "IO40", "IO41", "IO42", "IO48",   # free
          "IO45", "IO46",                                                                    # strapping pins: defaults
          "IO35", "IO36", "IO37"):                                                           # the N8R8's octal PSRAM
    ESP_IO[n] = NC
part("U1", "RF_Module:ESP32-S3-WROOM-1", "ESP32-S3-WROOM-1-N8R8", ESP_FP, ESP_IO, at=(13.0, 12.75, 0))
res("10k", "ESP_EN", "+3V3", near=("U1", "3", 2.5))
cap("1u", "ESP_EN", near=("U1", "3", 3.5))
res("10k", "ESP_IO0", "+3V3", near=("U1", "27", 2.5))
cap("10u", "+3V3", C0603, near=("U1", "2", 2.5))
cap("100n", "+3V3", near=("U1", "2", 3.5))
part("SW2", "Switch:SW_Push", "RESET", "Button_Switch_SMD:SW_Push_1P1T_XKB_TS-1187A", {"1": "ESP_EN", "2": "GND"},
     bom="TS-1187A", at=(4.2, 31.0, 0))
part("SW3", "Switch:SW_Push", "BOOT", "Button_Switch_SMD:SW_Push_1P1T_XKB_TS-1187A", {"1": "ESP_IO0", "2": "GND"},
     bom="TS-1187A", at=(12.1, 31.0, 0))
part("D4", "Device:LED", "LED red", LED0603, {"K": "LED_USER", "A": "LED_USER_A"}, at=(25.0, 8.0, 0))
res("1k", "+3V3", "LED_USER_A", near=("D4", "2", 2.0))
tp("ESP_TXD0", near=("U1", "37", 2.5))
tp("ESP_RXD0", near=("U1", "36", 2.5))

# --- LoRa: Ebyte E22-900M22S. DIO2 switches the module's TX path (TXEN), the ESP32 drives RXEN ---
part("U2", NAME + ":E22-900M22S", "E22-900M22S", E22_FP,
     {"VCC": "+3V3", "GND": "GND", "RXEN": "LORA_RXEN", "TXEN": "LORA_TXEN", "DIO2": "LORA_TXEN",
      "DIO1": "LORA_DIO1", "BUSY": "LORA_BUSY", "NRST": "LORA_RST", "MISO": "LORA_MISO", "MOSI": "LORA_MOSI",
      "SCK": "LORA_SCK", "NSS": "LORA_CS", "ANT": "LORA_ANT"}, at=(49.0, 17.0, 180))
cap("10u", "+3V3", C0603, near=("U2", "9", 2.5))
cap("100n", "+3V3", near=("U2", "9", 3.5))
res("10k", "LORA_CS", "+3V3", near=("U2", "19", 2.5))          # radio not selected while the SPI master boots
part("J3", "Connector:Conn_Coaxial", "LoRa", UFL_FP, {"1": "LORA_ANT", "2": "GND"}, bom="U.FL", at=(56.0, 3.4, 90))

# --- GNSS: Quectel L76KB-A58 on its own regulator, switched by GNSS_EN; backup supply from +3V3 ---
part("U3", NAME + ":L76KB-A58", "L76KB-A58", GNSS_FP,
     {"VCC": "GNSS_3V3", "V_BCKP": "+3V3", "GND": "GND", "TXD": "GNSS_TX", "RXD": "GNSS_RX", "1PPS": "GNSS_PPS",
      "RF_IN": "GNSS_ANT", "VDD_RF": "GNSS_VDD_RF", "WAKE_UP": NC, "RESERVED": NC, "RESET_N": NC, "ANTON": NC,
      "SET": NC}, at=(49.0, 37.0, 0))
part("U6", "Regulator_Linear:ME6211C33M5", "ME6211C33M5G-N", SOT235,
     {"V_{IN}": "VSYS", "V_{SS}": "GND", "CE": "GNSS_EN", "NC": NC, "V_{OUT}": "GNSS_3V3"}, at=(40.5, 42.5, 0))
cap("1u", "VSYS", near=("U6", "1", 2.0))
cap("1u", "GNSS_3V3", near=("U6", "5", 2.0))
res("100k", "GNSS_EN", "GND", near=("U6", "3", 2.5))           # GNSS off until the firmware turns it on
cap("10u", "GNSS_3V3", C0603, near=("U3", "8", 2.5))
cap("100n", "GNSS_3V3", near=("U3", "8", 3.5))
cap("100n", "+3V3", near=("U3", "6", 2.5))
res("10", "GNSS_VDD_RF", "GNSS_BIAS", at=(56.6, 33.9, 90))  # active antenna feed, as Quectel's L76 reference
part("L1", "Device:L", "47nH", L0402, {"1": "GNSS_BIAS", "2": "GNSS_ANT"}, at=(56.6, 36.3, 90))
part("J4", "Connector:Conn_Coaxial", "GNSS", UFL_FP, {"1": "GNSS_ANT", "2": "GND"}, bom="U.FL", at=(57.6, 40.3, 0))

# --- ID EEPROM on the I2C bus (0x50), pull-ups as the Communicator's ---
part("U7", "Memory_EEPROM:M24C02-RMN", "M24C02-RMN6TP", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
     {"E0": "GND", "E1": "GND", "E2": "GND", "VSS": "GND", "SDA": "I2C_SDA", "SCL": "I2C_SCL", "~{WC}": "GND",
      "VCC": "+3V3"}, at=(29.5, 20.5, 0))
cap("100n", "+3V3", near=("U7", "8", 2.0))
res("5k1", "I2C_SDA", "+3V3", near=("U7", "5", 2.5))
res("5k1", "I2C_SCL", "+3V3", near=("U7", "6", 2.5))

# --- power: USB-C or the FujiNet's 5 V, each through a Schottky diode; the cell takes over through Q1 ---
part("J2", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C", "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12",
     {"GND": "GND", "VBUS": "VBUS", "CC1": "CC1", "CC2": "CC2", "D+": "USB_DP", "D-": "USB_DM",
      "SBU1": NC, "SBU2": NC, "SHIELD": "GND"}, edge=("bottom", 12.0))
res("5k1", "CC1", "GND", near=("J2", "A5", 3.0))
res("5k1", "CC2", "GND", near=("J2", "B5", 3.0))
part("D1", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "VBUS", "K": "VSYS"}, at=(19.5, 40.5, 90))
part("D2", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "HOST_5V", "K": "VSYS"}, at=(26.0, 27.5, 0))
part("D3", "Diode:BAT54C", "BAT54C", SOT23, {"1": "VBUS", "2": "HOST_5V", "3": "EXT_PWR"}, at=(31.0, 27.5, 0))
res("100k", "EXT_PWR", "GND", near=("D3", "3", 2.0))
part("Q1", "Transistor_FET:AO3401A", "AO3401A", SOT23, {"G": "EXT_PWR", "S": "VSYS", "D": "VBAT"}, at=(36.0, 27.5, 0))
part("U4", "Battery_Management:MCP73831-2-OT", "MCP73831T-2ATI/OT", SOT235,
     {"V_{DD}": "VBUS", "V_{BAT}": "VBAT", "STAT": "CHG_STAT", "PROG": "CHG_PROG", "V_{SS}": "GND"}, at=(34.0, 42.0, 0))
res("2k", "CHG_PROG", "GND", near=("U4", "5", 2.0))           # 500 mA charge current
cap("10u", "VBUS", C0603, near=("U4", "4", 2.5))
cap("10u", "VBAT", C0603, near=("U4", "3", 2.5))
part("D5", "Device:LED", "LED red", LED0603, {"K": "CHG_STAT", "A": "LED_CHG_A"}, near=("U4", "1", 3.5))
res("1k", "VBUS", "LED_CHG_A", near=("D5", "2", 1.8))
part("J5", "Connector_Generic:Conn_01x02", "Li-ion", "Connector_JST:JST_PH_S2B-PH-K_1x02_P2.00mm_Horizontal",
     {"1": "GND", "2": "VBAT"}, bom="JST PH 2 side", edge=("bottom", 27.0))
res("100k", "VBAT", "VBAT_SENSE", near=("Q1", "3", 3.0))      # half the cell voltage to IO2 (ADC1)
res("100k", "VBAT_SENSE", "GND", near=("Q1", "3", 4.0))
cap("100n", "VBAT_SENSE", near=("Q1", "3", 5.0))
part("U5", "Regulator_Linear:AP2112K-3.3", "AP2112K-3.3", SOT235,
     {"VIN": "VSYS", "GND": "GND", "EN": "LDO_EN", "NC": NC, "VOUT": "+3V3"}, at=(37.0, 21.5, 0))
cap("1u", "VSYS", near=("U5", "1", 2.0))
cap("1u", "+3V3", near=("U5", "5", 2.0))
cap("10u", "+3V3", C0603, near=("U5", "5", 3.2))
res("100k", "VSYS", "LDO_EN", near=("U5", "3", 2.5))
part("SW1", "Switch:SW_SPDT", "POWER", "Button_Switch_SMD:SW_SPDT_Shouhan_MSK12C02",
     {"A": "GND", "B": "LDO_EN", "C": NC}, bom="MSK12C02", edge=("left", 40.0))

# --- the 20-pin connector to the FujiNet; pin order in hardware/fujimesh/README.md ---
HDR = {"1": "HOST_5V", "2": "HOST_3V3", "3": "GND", "4": "ESP_EN", "5": "LORA_SCK", "6": "GND",
       "7": "LORA_MOSI", "8": "LORA_MISO", "9": "LORA_CS", "10": "LORA_BUSY", "11": "LORA_DIO1", "12": "LORA_RST",
       "13": "LORA_RXEN", "14": "GND", "15": "GNSS_TX", "16": "GNSS_RX", "17": "GNSS_PPS", "18": "GNSS_EN",
       "19": "I2C_SDA", "20": "I2C_SCL"}
part("J1", "Connector_Generic:Conn_02x10_Odd_Even", "FujiNet", HDR_FP, HDR, bom="Header 2x10", at=(29.5, 32.95, 90))
res("0R", "HOST_3V3", "+3V3", bom="0R host 3V3", near=("J1", "2", 2.5))
cap("10u", "HOST_5V", C0603, near=("J1", "1", 2.5))
tp("GND", near=("U1", "1", 3.0))

POWER_FLAGS = ["GND", "VBUS", "HOST_5V", "VSYS"]
POWER_NETS = ["VBUS", "HOST_5V", "VSYS", "VBAT", "+3V3", "GNSS_3V3", "GND"]
RF_NETS = ["LORA_ANT", "GNSS_ANT"]

# --- routing: net classes (width, clearance, via diameter, via drill) ---
# RF: a 0.37 mm microstrip over the ground plane on In1 (JLC04161H-7628: 0.2104 mm prepreg, er 4.4) is
# about 50 ohm by the Hammerstad-Jensen formula (see rf_impedance()); both RF lines are a few mm long.
CLASSES = {"Default": (0.2, 0.15, 0.6, 0.3), "Power": (0.4, 0.15, 0.6, 0.3), "RF": (0.37, 0.25, 0.6, 0.3)}
CLASS_OF = {n: "Power" for n in POWER_NETS}
CLASS_OF.update({n: "RF" for n in RF_NETS})
SES = os.path.join(HW, NAME + ".ses")
# JLCPCB's multilayer capabilities (jlcpcb.com/capabilities/pcb-capabilities, as tools/make_multiserial.py):
# trace/space 0.09/0.09 mm at 1 oz, via 0.15 mm hole / 0.25 mm diameter, routed edge to copper 0.2 mm.
JLC_4LAYER = {"min_clearance": 0.09, "min_track_width": 0.09, "min_via_diameter": 0.25,
              "min_through_hole_diameter": 0.15, "min_via_annular_width": 0.05, "min_copper_edge_clearance": 0.2,
              "min_hole_clearance": 0.2, "min_hole_to_hole": 0.2}
STITCH = 3.0

def rf_impedance(w=0.37, h=0.2104, t=0.035, er=4.4):
    """Microstrip impedance (Hammerstad and Jensen, with the usual thickness correction)."""
    we = w + t / math.pi * math.log(4 * math.e / math.sqrt((t / h) ** 2 + (t / (w * math.pi + 1.1 * t * math.pi)) ** 2)) * (1 + 1 / er) / 2
    u = we / h
    a = 1 + math.log((u ** 4 + (u / 52) ** 2) / (u ** 4 + 0.432)) / 49 + math.log(1 + (u / 18.1) ** 3) / 18.7
    b = 0.564 * ((er - 0.9) / (er + 3)) ** 0.053
    ee = (er + 1) / 2 + (er - 1) / 2 * (1 + 10 / u) ** (-a * b)
    f = 6 + (2 * math.pi - 6) * math.exp(-(30.666 / u) ** 0.7528)
    return 60 / math.sqrt(ee) * math.log(f / u + math.sqrt(1 + (2 / u) ** 2))

# connector and button names on the front silkscreen: (part, text, offset from its position in mm)
SILK_NAMES = [("J3", "LoRa", -3.6, 0.0), ("J4", "GNSS", -0.4, 2.8), ("J2", "USB", 0.0, -5.8), ("J5", "BATT", 0.0, -2.6),
              ("SW1", "POWER", 0.8, -5.0), ("SW2", "RESET", 0.0, -3.6), ("SW3", "BOOT", 0.0, -3.6)]

# The turn (degrees, added to the board's) and the offset (mm, in the footprint's own frame) that take
# each KiCad footprint to JLCPCB's footprint for the part, found by "make_fujimesh.py rotcheck" on 2026-12-11.
JLC_CORRECTION = {   # supplier number: (turn, dx, dy)
    "C318884": (0, -0.000, -0.000),   # SW_Push_1P1T_XKB_TS-1187A: 4 pads within 0.025 mm
    "C431540": (0, -0.000, -0.250),   # SW_SPDT_Shouhan_MSK12C02: 3 pads within 0.000 mm
    "C52923": (0, -0.000, -0.000),   # C_0402_1005Metric: 2 pads within 0.060 mm
    "C1525": (0, -0.000, -0.000),   # C_0402_1005Metric: 2 pads within 0.060 mm
    "C19702": (0, -0.000, -0.000),   # C_0603_1608Metric: 2 pads within 0.075 mm
    "C88374": (270, -0.762, 0.000),   # U.FL_Hirose_U.FL-R-SMT-1_Vertical: 3 pads within 0.005 mm
    "C173752": (180, 1.000, -0.000),   # JST_PH_S2B-PH-K_1x02_P2.00mm_Horizontal: 2 pads within 0.000 mm
    "C5383109": (270, 1.270, 11.430),   # PinHeader_2x10_P2.54mm_Vertical: 20 pads within 0.000 mm
    "C165948": (0, -0.000, -1.575),   # USB_C_Receptacle_HRO_TYPE-C-31-M-12: 8 pads within 0.000 mm
    "C8598": (0, -0.000, -0.000),   # D_SOD-123: 2 pads within 0.050 mm
    "C97998": (0, -0.000, -0.000),   # L_0402_1005Metric: 2 pads within 0.065 mm
    "C2286": (180, 0.000, -0.000),   # LED_0603_1608Metric: 2 pads within 0.037 mm
    "C83836": (270, -0.000, -0.000),   # SOIC-8_3.9x4.9mm_P1.27mm: 8 pads within 0.125 mm
    "C37704": (180, 0.101, -0.000),   # SOT-23: 3 pads within 0.403 mm
    "C15127": (180, 0.071, -0.000),   # SOT-23: 3 pads within 0.283 mm
    "C82942": (270, 0.002, -0.000),   # SOT-23-5: 5 pads within 0.015 mm
    "C14879": (180, 0.033, -0.000),   # SOT-23-5: 5 pads within 0.195 mm
    "C51118": (270, 0.033, -0.000),   # SOT-23-5: 5 pads within 0.195 mm
    "C2913201": (0, 0.079, 3.705),   # ESP32-S3-WROOM-1: 53 pads within 0.630 mm
    "C25744": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C11702": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25741": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25077": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25905": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C4109": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C411293": (0, -0.000, -0.000),   # Ebyte_E22-900M22S_C411293: 22 pads within 0.000 mm
    "C2916234": (0, -0.000, -0.000),   # Quectel_L76KB-A58_C2916234: 18 pads within 0.000 mm
}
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
    if lib not in _libs:
        path = os.path.join(HW, NAME + ".kicad_sym") if lib == NAME else "%s/%s.kicad_sym" % (SYMS, lib)
        _libs[lib] = parse(open(path).read())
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

# Pin types for the two module symbols from LCSC/EasyEDA, which come with every pin "unspecified":
# set from the modules' pin descriptions (Ebyte E22-900M22S and Quectel L76KB-A58 data sheets).
VENDOR_PIN_TYPE = {"GND": "power_in", "VCC": "power_in", "V_BCKP": "power_in", "VDD_RF": "power_out",
                   "TXD": "output", "1PPS": "output", "RXD": "input", "RF_IN": "passive", "ANT": "passive",
                   "NSS": "input", "SCK": "input", "MOSI": "input", "MISO": "output", "NRST": "input",
                   "BUSY": "output", "DIO1": "output", "DIO2": "output", "TXEN": "input", "RXEN": "input",
                   "WAKE_UP": "input", "RESET_N": "input", "ANTON": "output", "SET": "passive", "RESERVED": "passive"}

def symbol_def(symname):
    lib, name = symname.split(":")
    sdef = library_symbol(lib, name)
    if lib == NAME:
        for sub in find(sdef, "symbol"):
            for p in find(sub, "pin"):
                p[1] = VENDOR_PIN_TYPE[str(first(p, "name")[1])]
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
            fitted = not ref.startswith(("#", "TP")) and bom not in DNP     # a part left off is not bought
            inst = ["symbol", ["lib_id", Q(symname)], ["at", num(sx), num(sy), "0"], ["unit", str(unit)],
                    ["exclude_from_sim", "no"], ["in_bom", "yes" if fitted else "no"], ["on_board", "yes"], ["dnp", "yes" if bom in DNP else "no"],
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
            ["comment", "1", Q("ESP32-S3, SX1262 (E22-900M22S) and L76K GNSS; add-on to FujiNet on a 20-pin connector, or stand-alone")],
            ["comment", "2", Q("From the Hackaday Supercon 2025 Communicator main board (MIT); changes in hardware/fujimesh/README.md")],
            ["comment", "3", Q("Generated by tools/make_fujimesh.py")]],
           lib_symbols] + items + [["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    open(out, "w").write(dump(sch) + "\n")
    write_project(out)
    print("%s: %d parts, %d nets" % (out, len(PARTS), len(nets)))

def write_project(path):
    """The project file and the library tables (the two module footprints and symbols)."""
    d = os.path.dirname(os.path.abspath(path))
    open(os.path.join(d, "fp-lib-table"), "w").write(
        '(fp_lib_table\n  (version 7)\n  (lib (name "fujimesh")(type "KiCad")(uri "${KIPRJMOD}/fujimesh.pretty")'
        '(options "")(descr "E22-900M22S and L76KB-A58 from LCSC/EasyEDA (easyeda2kicad)"))\n)\n')
    open(os.path.join(d, "sym-lib-table"), "w").write(
        '(sym_lib_table\n  (version 7)\n  (lib (name "fujimesh")(type "KiCad")(uri "${KIPRJMOD}/fujimesh.kicad_sym")'
        '(options "")(descr "E22-900M22S and L76KB-A58 from LCSC/EasyEDA (easyeda2kicad)"))\n)\n')
    # One thermal spoke is enough for a ground pad of a reflowed 0402/0603 part where tracks leave
    # room for only one; KiCad's default second spoke helps hand soldering only.
    pro = {"board": {"design_settings": {"rules": dict(JLC_4LAYER, min_resolved_spokes=1)}},
           "net_settings": pro_net_settings(),
           "meta": {"filename": NAME + ".kicad_pro", "version": 3}}
    open(os.path.join(d, NAME + ".kicad_pro"), "w").write(json.dumps(pro, indent=2) + "\n")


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
    board.SetCopperLayerCount(4)                       # signal / ground / power / signal
    board.SetLayerType(pcbnew.In1_Cu, pcbnew.LT_POWER)
    board.SetLayerType(pcbnew.In2_Cu, pcbnew.LT_POWER)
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

    R = 2.0                                            # corner radius of the outline
    outline = [(0, 0), (BOARD_W, 0), (BOARD_W, BOARD_H), (0, BOARD_H)]
    for (ax, ay), (bx, by) in ((((R, 0), (BOARD_W - R, 0))), ((BOARD_W, R), (BOARD_W, BOARD_H - R)),
                               ((BOARD_W - R, BOARD_H), (R, BOARD_H)), ((0, BOARD_H - R), (0, R))):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(P(ax, ay)); s.SetEnd(P(bx, by))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        board.Add(s)
    for cx, cy, sx, sy in ((R, R, 0, R), (BOARD_W - R, R, BOARD_W - R, 0), (BOARD_W - R, BOARD_H - R, BOARD_W, BOARD_H - R),
                           (R, BOARD_H - R, R, BOARD_H)):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_ARC)
        s.SetCenter(P(cx, cy)); s.SetStart(P(sx, sy)); s.SetArcAngleAndEnd(pcbnew.EDA_ANGLE(90, pcbnew.DEGREES_T), True)
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        board.Add(s)

    libdir = os.path.join(HW, NAME + ".pretty")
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
    def inside(b):
        return (b[0] >= ORIGIN[0] + 0.3 and b[2] <= ORIGIN[0] + BOARD_W - 0.3 and
                b[1] >= ORIGIN[1] + 0.3 and b[3] <= ORIGIN[1] + BOARD_H - 0.3)

    by_ref = {}
    for ref, sym, value, fpname, pins, place, bom in PARTS:
        by_ref[ref] = (value, fpname, resolved[ref], place)

    # 1. the ESP32-S3 module in the top left corner, its antenna end flush with the top edge (Espressif's
    #    layout guide: antenna on the edge, no copper under it). The footprint's courtyard holds the
    #    15 mm clear area beside and beyond the antenna: here it is two boxes, the module and the area
    #    beside the antenna, which runs off the board's top and left edges.
    value, fpname, table, place = by_ref["U1"]
    esp = load("U1", value, fpname, table)
    x, y, rot = place["at"]
    esp.SetOrientationDegrees(rot)
    esp.SetPosition(P(x, y))
    placed["U1"] = esp
    boxes.append((ORIGIN[0] + x - 9.9, ORIGIN[1] + y - 12.9, ORIGIN[0] + x + 9.9, ORIGIN[1] + y + 13.6)); owners.append("U1")
    boxes.append((ORIGIN[0] + x - 24.15, ORIGIN[1] + y - 27.9, ORIGIN[0] + x + 24.15, ORIGIN[1] + y - 6.6)); owners.append("U1 antenna")

    # 2. connectors on the edges: the side the body reaches out to faces the edge
    for ref, (value, fpname, table, place) in by_ref.items():
        if "edge" not in place: continue
        side, along = place["edge"]
        fp = load(ref, value, fpname, table)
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
        if side == "bottom": fp.SetPosition(P(along - bx[0], BOARD_H - (b[3] - ORIGIN[1])))
        elif side == "top": fp.SetPosition(P(along - bx[0], -(b[1] - ORIGIN[1])))
        elif side == "right": fp.SetPosition(P(BOARD_W - (b[2] - ORIGIN[0]), along - bx[1]))
        else: fp.SetPosition(P(-(b[0] - ORIGIN[0]), along - bx[1]))
        nb = box_of(fp)
        if clash_with(nb): sys.exit("%s: on the %s edge on top of %s" % (ref, side, clash_with(nb)))
        placed[ref] = fp
        boxes.append(nb); owners.append(ref)

    # 3. parts with a place of their own: (x, y) is the body's center
    for ref, (value, fpname, table, place) in by_ref.items():
        if "at" not in place or ref == "U1": continue
        fp = load(ref, value, fpname, table)
        x, y, rot = place["at"]
        fp.SetOrientationDegrees(rot)
        fp.SetPosition(P(0, 0))
        b = box_of(fp, 0)
        c = pcbnew.ToMM(fp.GetPosition().x), pcbnew.ToMM(fp.GetPosition().y)
        fp.SetPosition(P(x - ((b[0] + b[2]) / 2 - c[0]), y - ((b[1] + b[3]) / 2 - c[1])))
        nb = box_of(fp)
        if clash_with(nb): sys.exit("%s: placed on top of %s at %s" % (ref, clash_with(nb), place["at"]))
        if not inside(box_of(fp, 0)) and fpname != UFL_FP: sys.exit("%s: off the board at %s" % (ref, place["at"]))
        placed[ref] = fp
        boxes.append(nb); owners.append(ref)

    # 4. small parts beside the pin they serve: the nearest free spot, the pad on the pin's net facing it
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
                if not inside(b): continue
                if clash_with(b): continue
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
        if bom in DNP:
            fp.SetDNP(True); fp.SetExcludedFromBOM(True); fp.SetExcludedFromPosFiles(True)
        if not fp.GetReference().startswith("TP"):
            lcsc = supplier(bom)
            for name, text in (("LCSC", lcsc[0]), ("LCSC status", lcsc[1])):
                fp.SetField(name, text)
                next(f for f in fp.GetFields() if f.GetName() == name).SetVisible(False)
        else:
            fp.SetExcludedFromBOM(True); fp.SetExcludedFromPosFiles(True)

    print("silkscreen items cut back from the board edge: %d" % trim_silk(board, pcbnew, mm))
    silk(board, pcbnew, placed, P, mm)
    shown = place_references(board, pcbnew, mm)
    # the antenna's clear area: no copper, tracks or vias on any layer from the module's antenna end
    # to the board's top and left edges, as far as the footprint's courtyard reaches
    ex, ey = esp.GetPosition().x, esp.GetPosition().y
    z = pcbnew.ZONE(board)
    z.SetIsRuleArea(True)
    z.SetDoNotAllowTracks(True); z.SetDoNotAllowVias(True); z.SetDoNotAllowZoneFills(True)
    z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
    z.SetLayerSet(pcbnew.LSET.AllCuMask())
    z.SetZoneName("ESP32 antenna")
    o = z.Outline(); o.NewOutline()
    ax0, ax1 = -ORIGIN[0] + pcbnew.ToMM(ex) - 24.0, pcbnew.ToMM(ex) - ORIGIN[0] + 9.0
    ay1 = pcbnew.ToMM(ey) - ORIGIN[1] - 6.75
    for x, y in ((max(ax0, -1.0), -1.0), (ax1, -1.0), (ax1, ay1), (max(ax0, -1.0), ay1)):
        o.Append(mm(ORIGIN[0] + x), mm(ORIGIN[1] + y))
    board.Add(z)
    set_netclasses(board, pcbnew)
    rf_lines(board, pcbnew, placed, netinfo, stable_id, mm)
    routing = ""
    if routed:
        if not os.path.exists(SES): sys.exit("%s: no routing session; run tools/route_fujimesh.py" % SES)
        wires, vias = add_routes(board, pcbnew, netinfo, SES, stable_id)
        stitched = stitch(board, pcbnew, netinfo, stable_id, ORIGIN[0], ORIGIN[1], ORIGIN[0] + BOARD_W, ORIGIN[1] + BOARD_H)
        routing = "; routed: %d segments and %d vias from the session, %d ground vias" % (wires, vias, stitched)
    for layer, net in ((pcbnew.F_Cu, "GND"), (pcbnew.In1_Cu, "GND"), (pcbnew.In2_Cu, "+3V3"), (pcbnew.B_Cu, "GND")):
        z = pcbnew.ZONE(board)                         # ground plane, 3.3 V plane, ground pours on both outsides
        z.SetLayer(layer)
        z.SetNet(netinfo[net])
        z.SetZoneName(net)
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
        z.SetMinThickness(mm(0.2))
        z.SetLocalClearance(mm(0.25))
        o = z.Outline(); o.NewOutline()
        for a in outline: o.Append(mm(ORIGIN[0] + a[0]), mm(ORIGIN[1] + a[1]))
        board.Add(z)
    tb = board.GetTitleBlock()
    tb.SetTitle(TITLE); tb.SetCompany("fujibench.com"); tb.SetRevision(REV)
    if routed:
        routing += ", %d more where ground copper reached no plane" % ground_orphans(board, pcbnew, netinfo, stable_id, mm)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    pcbnew.SaveBoard(out, board)
    write_project(out)

    subprocess.run([sys.executable, os.path.join(HERE, "stamp_fujibench.py"), "--move", out], check=True)
    keep_stamp_on_board(out)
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

# The LoRa module's antenna pad lies between two ground pads in its row, so its line leaves the
# pad outward, clears the ground pad above it and turns in to the jack (board coordinates, mm).
RF_DETOUR = {"LORA_ANT": [(57.6, 9.27), (57.6, 5.6), (56.0, 5.6)]}

def keep_stamp_on_board(out, margin=0.5):
    """The stamp tool can center the text on a spot so near the edge that the text runs off it
    (here, on the top edge above the radio): the text is moved in until all of it is on the board
    with `margin` to spare."""
    text = open(out).read()
    m = re.search(r'\(gr_text "fujibench\.com"\n\t\t\(at ([-\d.]+) ([-\d.]+)( [-\d.]+)?\)(.*?)\(size ([\d.]+) ([\d.]+)\)', text, re.S)
    if not m: return
    x, y, h = float(m.group(1)), float(m.group(2)), float(m.group(6))
    w = len("fujibench.com") * 0.86 * h
    x = min(max(x, ORIGIN[0] + margin + w / 2), ORIGIN[0] + BOARD_W - margin - w / 2)
    y = min(max(y, ORIGIN[1] + margin + h / 2 + 0.2), ORIGIN[1] + BOARD_H - margin - h / 2 - 0.2)
    at = re.compile(r'(\(gr_text "fujibench\.com"\n\t\t\(at )[-\d.]+ [-\d.]+')
    text = at.sub(lambda q: q.group(1) + "%.3f %.3f" % (x, y), text, count=1)
    open(out, "w").write(text)

def rf_lines(board, pcbnew, placed, netinfo, stable_id, mm):
    """The two antenna lines drawn by hand on the top layer, at the RF class's width, before the
    router sees the board: module pad straight to the u.FL pin, with one bend at most."""
    w = mm(CLASSES["RF"][0])
    for net, a, b in (("LORA_ANT", ("U2", "21"), ("J3", "1")), ("GNSS_ANT", ("U3", "11"), ("J4", "1"))):
        pa = next(p for p in placed[a[0]].Pads() if p.GetNumber() == a[1]).GetPosition()
        pb = next(p for p in placed[b[0]].Pads() if p.GetNumber() == b[1]).GetPosition()
        pts = [pa, pb] if pa.x == pb.x or pa.y == pb.y else [pa, pcbnew.VECTOR2I(pb.x, pa.y), pb]
        if net in RF_DETOUR:                    # out past the module's ground pads, then up to the jack
            pts = [pa] + [pcbnew.VECTOR2I(mm(ORIGIN[0] + q[0]), mm(ORIGIN[1] + q[1])) for q in RF_DETOUR[net]] + [pb]
        for s, e in zip(pts, pts[1:]):
            t = pcbnew.PCB_TRACK(board)
            t.SetStart(s); t.SetEnd(e); t.SetWidth(w); t.SetLayer(pcbnew.F_Cu); t.SetNet(netinfo[net])
            t.SetLocked(True); stable_id(t); board.Add(t)

def silk(board, pcbnew, placed, P, mm):
    """Connector and button names, pin 1 of the FujiNet connector, the board's name on the back."""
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
    for ref, name, dx, dy in SILK_NAMES:
        c = placed[ref].GetPosition()
        text(name, pcbnew.ToMM(c.x) - ORIGIN[0] + dx, pcbnew.ToMM(c.y) - ORIGIN[1] + dy, 0.8)
    text("%s rev %s" % (NAME, REV), BOARD_W / 2, BOARD_H / 2 - 3.0, 1.5, pcbnew.B_SilkS)
    text("LoRa 868/915 MHz + GNSS", BOARD_W / 2, BOARD_H / 2, 1.0, pcbnew.B_SilkS)

def write_fab(out):
    """JLCPCB's files, in fab/ beside the board: Gerbers and drill file from kicad-cli with their dates
    taken out (so they are the same bytes on every run), the BOM, and the placement list with each
    footprint turned and moved to JLCPCB's own footprint for the part (JLC_CORRECTION, from rotcheck)."""
    fab = os.path.join(os.path.dirname(os.path.abspath(out)), "fab")
    os.makedirs(fab, exist_ok=True)
    run = lambda *a: subprocess.run(["kicad-cli", "pcb"] + list(a), check=True,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    layers = "F.Cu,In1.Cu,In2.Cu,B.Cu,F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts"
    run("export", "gerbers", "-l", layers, "--no-protel-ext", "-o", fab + "/", out)
    run("export", "drill", "--format", "excellon", "--excellon-units", "mm", "-o", fab + "/", out)
    dated = [(re.compile(r"^%TF\.CreationDate,.*\n", re.M), ""), (re.compile(r"^; #@! TF\.CreationDate,.*\n", re.M), ""),
             (re.compile(r"(G04 Created by KiCad \(PCBNEW [^)]*\)) date [^*]*"), r"\1"),
             (re.compile(r"(; DRILL file KiCad \S+) date \S+"), r"\1"),
             (re.compile(r'\n\s*"CreationDate": "[^"]*",?'), "")]
    for f in sorted(os.listdir(fab)):
        if f.endswith((".gbr", ".gbrjob", ".drl")):
            text = open(os.path.join(fab, f)).read()
            for rx, rep in dated: text = rx.sub(rep, text)
            open(os.path.join(fab, f), "w").write(text)
    b = parse(open(out).read())
    nat = lambda r: (re.match(r"[A-Z]+", r).group(), int(re.search(r"\d+", r).group()))
    fps = {}
    for fp in find(b, "footprint"):
        props = {str(p[1]): str(p[2]) for p in find(fp, "property")}
        at = first(fp, "at")
        fps[props["Reference"]] = (str(fp[1]), float(at[1]), float(at[2]), float(at[3]) if len(at) > 3 else 0.0,
                                   str(first(fp, "layer")[1]))
    rows = {}
    with open(os.path.join(fab, NAME + "-cpl.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for ref, sym, value, fpname, pins, place, bom in sorted(PARTS, key=lambda p: nat(p[0])):
            if ref.startswith("TP") or bom in DNP: continue
            c, status = supplier(bom)
            rows.setdefault((bom, c), []).append(ref)
            lib_id, x, y, rot, layer = fps[ref]
            dr, dx, dy = JLC_CORRECTION.get(c, (None, 0.0, 0.0))
            if dr is None: sys.exit("%s: part %s has no JLCPCB rotation check (run rotcheck)" % (ref, c))
            a = math.radians(rot)                     # the footprint's own offset, turned with it (y down)
            mx = x + dx * math.cos(a) + dy * math.sin(a)
            my = y - dx * math.sin(a) + dy * math.cos(a)
            w.writerow([ref, "%.3fmm" % mx, "%.3fmm" % -my, "Top" if layer == "F.Cu" else "Bottom",
                        "%g" % ((rot + dr) % 360)])
    with open(os.path.join(fab, NAME + "-bom.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for (bom, c), refs in sorted(rows.items(), key=lambda kv: nat(kv[1][0])):
            fpname = next(p[3] for p in PARTS if p[0] == refs[0])
            w.writerow([bom, ",".join(refs), fpname.split(":")[1], c])     # the part, not a silkscreen name
    print("%s: Gerbers, drill, %d BOM lines, %d placements" % (fab, len(rows), sum(len(r) for r in rows.values())))

# Pads numbered differently in JLCPCB's footprint: KiCad pad -> the JLCPCB pads it may lie on.
# TS-1187A: KiCad numbers each contact's pair of pads 1 and 2; LCSC numbers them 1-4 (1-2 and 3-4 joined).
PAD_MAP = {"C318884": {"1": ("1", "2"), "2": ("3", "4")},
           "C88374": {"2": ("2", "3")}}             # U.FL: KiCad numbers both ground pads 2, LCSC 2 and 3

def rotcheck(cache):
    """Each fitted footprint against the part's footprint in JLCPCB's library (EasyEDA's, fetched by
    supplier number with easyeda2kicad into cache): the turn and offset that lay the KiCad pads on
    JLCPCB's pads. Prints the table JLC_CORRECTION holds, with the worst pad's distance."""
    import pcbnew, time
    os.makedirs(cache, exist_ok=True)
    seen = {}
    for ref, sym, value, fpname, pins, place, bom in PARTS:
        if ref.startswith("TP") or bom in DNP: continue
        seen.setdefault(supplier(bom)[0], fpname)
    for c, fpname in sorted(seen.items(), key=lambda kv: kv[1]):
        lib, name = fpname.split(":")
        kfp = pcbnew.FootprintLoad(os.path.join(HW, NAME + ".pretty") if lib == NAME else "%s/%s.pretty" % (FPS, lib), name)
        out = os.path.join(cache, c)
        for attempt in range(4):                     # EasyEDA's API turns away quick runs of requests for a while
            if os.path.isdir(out + ".pretty"): break
            subprocess.run(["easyeda2kicad", "--footprint", "--lcsc_id=%s" % c, "--output", out, "--overwrite"],
                           capture_output=True)
            if not os.path.isdir(out + ".pretty"): time.sleep(20)
        if not os.path.isdir(out + ".pretty"):
            print("    # %s (%s): JLCPCB footprint not fetched, not checked" % (c, fpname)); continue
        mods = [f for f in os.listdir(out + ".pretty") if f.endswith(".kicad_mod")]
        efp = pcbnew.FootprintLoad(out + ".pretty", mods[0][:-len(".kicad_mod")])
        epads = [(p.GetNumber(), pcbnew.ToMM(p.GetPosition().x), pcbnew.ToMM(p.GetPosition().y)) for p in efp.Pads()]
        pm = PAD_MAP.get(c, {})
        best = None
        for r in (0, 90, 180, 270):
            kfp.SetOrientationDegrees(r)
            pairs = []                                # each numbered KiCad pad and the JLCPCB pads it may lie on
            for p in kfp.Pads():
                n = p.GetNumber()
                if not n: continue
                same = [(ex, ey) for en, ex, ey in epads if en in pm.get(n, (n,))]
                if same: pairs.append(((pcbnew.ToMM(p.GetPosition().x), pcbnew.ToMM(p.GetPosition().y)), same))
            if not pairs: continue
            (kx, ky), first_same = pairs[0]
            for ex, ey in first_same:
                t = (ex - kx, ey - ky)
                near = [min(s, key=lambda q: math.hypot(x + t[0] - q[0], y + t[1] - q[1])) for (x, y), s in pairs]
                t = (sum(q[0] - x for ((x, y), s), q in zip(pairs, near)) / len(pairs),       # pad centers on average
                     sum(q[1] - y for ((x, y), s), q in zip(pairs, near)) / len(pairs))
                e = max(min(math.hypot(x + t[0] - sx, y + t[1] - sy) for sx, sy in s) for (x, y), s in pairs)
                if not best or e < best[0] - 1e-9: best = (e, r, t, len(pairs))
        e, r, t, n = best
        # JLCPCB's part sits at its own origin; ours at KiCad's: where that origin is in the KiCad footprint's own frame
        a = math.radians(r)
        dx = -(t[0] * math.cos(a) - t[1] * math.sin(a))
        dy = -(t[0] * math.sin(a) + t[1] * math.cos(a))
        print('    "%s": (%d, %.3f, %.3f),   # %s: %d pads within %.3f mm' % (c, (-r) % 360, dx, dy, fpname.split(":")[1], n, e))
def trim_silk(board, pcbnew, mm, gap=0.5):
    """Footprint silkscreen that reaches past the board edge (connectors flush with it, the ESP32's
    antenna keep-out marks) is left off: a line that runs to the edge only shows where the part
    overhangs, and printed it would be cut by the router. The parts' copper and courtyards are not
    touched."""
    x0, y0 = mm(ORIGIN[0] + gap), mm(ORIGIN[1] + gap)
    x1, y1 = mm(ORIGIN[0] + BOARD_W - gap), mm(ORIGIN[1] + BOARD_H - gap)
    n = 0
    for fp in board.GetFootprints():
        for g in list(fp.GraphicalItems()):
            if g.GetLayer() not in (pcbnew.F_SilkS, pcbnew.B_SilkS) or g.GetClass() == "PCB_TEXT": continue
            bb = g.GetBoundingBox()
            if bb.GetLeft() >= x0 and bb.GetRight() <= x1 and bb.GetTop() >= y0 and bb.GetBottom() <= y1: continue
            n += 1
            if False:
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
    layers = {"F.Cu": pcbnew.F_Cu, "In1.Cu": pcbnew.In1_Cu, "In2.Cu": pcbnew.In2_Cu, "B.Cu": pcbnew.B_Cu}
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
    # no via inside a keep-out, the board's own or a footprint's (the module's antenna area), nor
    # where a keep-out stops the pours: there it would tie nothing together
    keepouts = [z for z in board.Zones() if z.GetIsRuleArea()]
    for fp in board.GetFootprints(): keepouts += [z for z in fp.Zones() if z.GetIsRuleArea()]
    n = 0
    y = y0 + 1.5
    while y < y1 - 1.0:
        x = x0 + 1.5
        while x < x1 - 1.0:
            at = pcbnew.VECTOR2I(pcbnew.FromMM(x), pcbnew.FromMM(y))
            if not any(o.Collide(at, clear) for o in obstacles) and \
                    not any(z.Outline().Collide(at, clear) for z in keepouts):
                via = pcbnew.PCB_VIA(board)
                via.SetPosition(at); via.SetWidth(pcbnew.FromMM(d)); via.SetDrill(pcbnew.FromMM(h))
                via.SetNet(netinfo["GND"]); stable_id(via); board.Add(via); n += 1
                obstacles.append(via.GetEffectiveShape(pcbnew.F_Cu))
            x += STITCH
        y += STITCH
    return n


def ground_orphans(board, pcbnew, netinfo, stable_id, mm):
    """After a fill, a ground pad whose copper (its spokes and the pour island they reach) gets to no
    via, hole or inner plane is joined to one: a short track to a ground hole or via close by, or a
    new via beside it on a short track. Returns the number of tracks and vias added."""
    gnd = netinfo["GND"]
    d, h, gap = 0.6, 0.3, 0.16                  # the default class's 0.15 mm clearance, and a little
    def obstacles(layer_list):
        obs = []
        for fp in board.GetFootprints():
            for p in fp.Pads():
                for layer in layer_list:
                    if p.IsOnLayer(layer) and p.GetNetname() != "GND": obs.append(({layer}, p.GetEffectiveShape(layer)))
                if p.GetDrillSizeX() > 0: obs.append((ALL, p.GetEffectiveHoleShape()))
            for z in fp.Zones():
                if z.GetIsRuleArea(): obs.append((ALL, z.Outline()))
        for z in board.Zones():
            if z.GetIsRuleArea(): obs.append((ALL, z.Outline()))
        for t in board.GetTracks():
            if t.GetNetname() == "GND" and t.GetClass() != "PCB_VIA": continue
            if t.GetClass() == "PCB_VIA": obs.append((ALL, t.GetEffectiveShape(pcbnew.F_Cu)))
            elif t.GetLayer() in layer_list + [pcbnew.In1_Cu, pcbnew.In2_Cu]: obs.append(({t.GetLayer()}, t.GetEffectiveShape(t.GetLayer())))
        return obs
    outer = [pcbnew.F_Cu, pcbnew.B_Cu]
    ALL = None
    def fits(at, obs, clear):                   # a via: clear of everything on every layer
        return not any(o.Collide(at, clear) for _, o in obs)
    def track_fits(seg, layer, obs, skip=None):  # a track: clear of what is on its own layer
        return not any(o.Collide(seg, mm(gap)) for ls, o in obs if (ls is ALL or layer in ls) and
                       not (skip is not None and o.Collide(skip, 0)))
    def add_via(at):
        v = pcbnew.PCB_VIA(board); v.SetPosition(at); v.SetWidth(mm(d)); v.SetDrill(mm(h))
        v.SetNet(gnd); stable_id(v); board.Add(v); return v
    added = 0
    for _ in range(4):
        pcbnew.ZONE_FILLER(board).Fill(board.Zones())
        anchors = [t.GetPosition() for t in board.GetTracks() if t.GetClass() == "PCB_VIA" and t.GetNetname() == "GND"]
        anchors += [p.GetPosition() for fp in board.GetFootprints() for p in fp.Pads()
                    if p.GetNetname() == "GND" and p.GetDrillSizeX() > 0]
        obs = obstacles(outer)
        clear = mm(d / 2 + gap)
        n0 = added
        # ground pads whose copper reaches no via, hole or plane
        board.BuildConnectivity()
        conn = board.GetConnectivity()
        fills = {}
        for z in board.Zones():
            if z.GetIsRuleArea() or z.GetNetname() != "GND": continue
            for layer in z.GetLayerSet().Seq(): fills[layer] = z.GetFilledPolysList(layer)
        for fp in board.GetFootprints():
            for p in fp.Pads():
                if p.GetNetname() != "GND" or p.GetDrillSizeX() > 0: continue
                layer = pcbnew.F_Cu if p.IsOnLayer(pcbnew.F_Cu) else pcbnew.B_Cu
                if layer not in fills: continue
                shape = p.GetEffectiveShape(layer)
                if any(t.GetNetname() == "GND" and t.GetClass() != "PCB_VIA" and t.GetLayer() == layer and
                       shape.Collide(t.GetEffectiveShape(layer), 0) for t in board.GetTracks()): continue
                if any(q.GetClass() == "PCB_VIA" or (q.GetClass() == "ZONE" and q.IsOnLayer(pcbnew.In1_Cu)) or
                       (q.GetClass() == "PAD" and q.GetDrillSizeX() > 0) for q in conn.GetConnectedItems(p)):
                    continue                    # it reaches the plane already
                c = p.GetPosition()
                # a ground hole or via close by takes a straight track, if one fits
                near = sorted((a for a in anchors if (a - c).EuclideanNorm() < mm(4.0)), key=lambda a: (a - c).EuclideanNorm())
                joined = False
                for a in near:
                    seg = pcbnew.SHAPE_SEGMENT(c, a, mm(0.25))
                    if not track_fits(seg, layer, obs, skip=a): continue
                    tr = pcbnew.PCB_TRACK(board); tr.SetStart(c); tr.SetEnd(a); tr.SetWidth(mm(0.25))
                    tr.SetLayer(layer); tr.SetNet(gnd); stable_id(tr); board.Add(tr)
                    obs.append(({layer}, tr.GetEffectiveShape(layer))); added += 1; joined = True
                    break
                if joined: continue
                best = None
                for r in (0.8, 1.0, 1.2, 1.5, 1.8, 2.2, 2.6, 3.0):
                    for k in range(24):
                        import math
                        a = 2 * math.pi * k / 24
                        at = pcbnew.VECTOR2I(int(c.x + mm(r) * math.cos(a)), int(c.y + mm(r) * math.sin(a)))
                        if not fits(at, obs, clear): continue
                        seg = pcbnew.SHAPE_SEGMENT(c, at, mm(0.25))
                        if not track_fits(seg, layer, obs): continue
                        best = at; break
                    if best: break
                if best is None: continue
                tr = pcbnew.PCB_TRACK(board); tr.SetStart(c); tr.SetEnd(best); tr.SetWidth(mm(0.25))
                tr.SetLayer(layer); tr.SetNet(gnd); stable_id(tr); board.Add(tr)
                obs.append((ALL, add_via(best).GetEffectiveShape(pcbnew.F_Cu))); added += 1
        if added == n0: break
    return added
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
    elif len(a) == 2 and a[0] in ("sch", "pcb", "placed", "fab", "rotcheck", "render"):
        if a[0] in ("pcb", "placed"): make_board(a[1], routed=a[0] == "pcb")
        else: {"sch": make_schematic, "fab": write_fab, "rotcheck": rotcheck, "render": render}[a[0]](a[1])
    else: sys.exit(__doc__)
