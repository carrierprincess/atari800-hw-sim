#!/usr/bin/env python3
"""Build FujiSID, our own SID sound cartridge for the Atari XL/XE, as a KiCad project: schematic
and board, both from the one description of the circuit in this file.

usage: make_fujisid.py sch     hardware/fujisid/fujisid.kicad_sch
       make_fujisid.py placed  hardware/fujisid/fujisid.kicad_pcb   (placed, not routed: input to the router)
       make_fujisid.py pcb     hardware/fujisid/fujisid.kicad_pcb   (placed and routed from fujisid.ses)
       make_fujisid.py bom     hardware/fujisid/fujisid-bom.csv
       make_fujisid.py compare <netlist exported from the schematic> hardware/fujisid/fujisid.kicad_pcb
       make_fujisid.py render  <output folder>
       make_fujisid.py rotcheck <cache folder>   (each assembled footprint against JLCPCB's: JLC_CORRECTION)
       make_fujisid.py fab     hardware/fujisid/fujisid.kicad_pcb   (Gerbers, drill, BOM and CPL in fab/)

The circuit: a cartridge with a pass-through slot on its top edge. A DIP-28 socket takes a real
MOS 6581 or 8580, or a pin-compatible replacement (ARMSID). The SID cannot run from the Atari's
PHI2 (1.77-1.79 MHz; the 6581's clock cycle is 1-20 us), so an RP2350B sits between the two: it
watches the cartridge control page ($D5xx: CCTL, A0-A7, D0-D7, R/W, PHI2), and replays each write
to the socket on the SID's own clean clock (985248 Hz PAL, 1022727 Hz NTSC) from its PIO, and it
reads POTX/POTY/OSC3/ENV3 back so the Atari can read them. It also plays a second SID of its own
(SID2, emulated) through a PCM5102A DAC, and SID1 as well when the socket is empty.

The SID's supply pin 28 (Vdd) comes from a 1x3 jumper: 12 V (6581), 9 V (8580), or no jumper.
ARMSID runs from pin 25 (5 V) alone and only measures pin 28 to choose what it plays: above
10.5 V a 6581, below an 8580 (nobomi.cz/8bit/armsid, 2026). The filter capacitors are chosen by
a 2x3 jumper: 470 pF (6581) or 22 nF (8580). A dual op-amp mixes the socket's AUDIO OUT with the
DAC: left is SID1, right is SID2, to a 3.5 mm line-out jack, and both, attenuated to the level of
the computer's own audio input, to a 2-pin lead for SIO pin 11 (AUDIO IN).

Symbols and footprints are KiCad's, except: the SID symbol (SID_CHIP from bwack's C64C 250469
replica library, CERN-OHL 1.2, pin types corrected to the 6581 data sheet), the cartridge edge
symbol (drawn here, as tools/make_cart_kicad.py), the edge fingers (binkul's Atari library), the
PJ-320D jack (LCSC C431535, from EasyEDA by easyeda2kicad, pads renamed to the jack's contacts)
and the Sullins EBC15DCAN pass-through socket (drawn here from Sullins' drawing; see
SULLINS_NOTE). Every output is the same bytes on every run."""
import csv, io, json, math, os, re, subprocess, sys, uuid
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import jlc_rotcheck                     # beside this script

SYMS = "/usr/share/kicad/symbols"
FPS = "/usr/share/kicad/footprints"
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
ATARI_FPS = "/home/user/dev/vendor/Atari_KiCad_libraries/Atari.pretty"
SID_SYMS = "/home/user/dev/vendor/commodore/C64C-250469-KiCAD-Replica/c64c-symbol-library.kicad_sym"
NS = uuid.UUID("5e7a1850-0000-4000-8000-66756a697369")
NAME = "fujisid"
TITLE = "FujiSID: a SID sound cartridge for the Atari XL/XE"
REV = "0.1"
NC = None

# ------------------------------------------------------------------------------------------
# Supplier numbers, as found on JLCPCB's parts search on 2026-12-11 (stock is what it showed that day)
# ------------------------------------------------------------------------------------------
LCSC = {
    "RP2350B":           ("C42415655", "extended", 6486),
    "W25Q128JVSIQ":      ("C97521",  "basic",    68970),
    "12MHz":             ("C9002",   "basic",    263414),   # X322512MSB4SI, 20 pF load
    "3.3uH":             ("C98331",  "extended", 5532),     # MPL2012S3R3MHT, 900 mA
    "AMS1117-3.3":       ("C6186",   "basic",    784743),
    "B5819W":            ("C8598",   "basic",    1715884),
    "USB-C":             ("C165948", "extended", 199354),   # HRO TYPE-C-31-M-12
    "TS-1187A":          ("C318884", "basic",    384073),
    "LED red":           ("C2286",   "basic",    9701884),  # KT-0603R
    "PCM5102APWR":       ("C107671", "extended", 3765),
    "TLV9062IDR":        ("C398355", "extended", 170227),
    "MT3608":            ("C84817",  "extended", 82626),
    "22uH":              ("C83472",  "extended", 24574),    # SWPA4030S220MT, 1.3 A
    "L78L09ACUTR":       ("C377943", "extended", 395),
    "DIP-28 socket":     ("C6540056", "extended", 21),      # Amphenol DILB28P-223TLF, 15.24 mm rows
    "PJ-320D":           ("C431535", "extended", 25508),
    "S2B-PH-K-S":        ("C173752", "extended", 121246),   # JST PH, 2 pins, side entry
    "Header 1x3":        ("C2937625", "extended", 724289),  # PZ254V-11-03P
    "Header 2x3":        ("C65114",  "extended", 53226),    # 2.54-2*3P
    "10k":               ("C25744",  "basic",    31813680),
    "1k":                ("C11702",  "basic",    24026855),
    "5k1":               ("C25905",  "basic",    5633965),
    "27":                ("C25100",  "extended", 371340),
    "33":                ("C25105",  "basic",    3981700),
    "100":               ("C25076",  "basic",    7346057),
    "100k":              ("C25741",  "basic",    14455865),
    "191k":              ("C270632", "extended", 20751),
    "20k":               ("C25765",  "basic",    3739350),
    "15k":               ("C25756",  "basic",    1539220),
    "33k":               ("C25779",  "basic",    1750129),
    "12k":               ("C25752",  "basic",    1100775),
    "47k":               ("C25792",  "basic",    4358582),
    "100n":              ("C1525",   "basic",    36295291),
    "1u":                ("C52923",  "basic",    12533983),
    "4u7":               ("C7503507", "extended", 168475),  # 0603 10 V X5R
    "10u":               ("C15850",  "basic",    8532232),  # 0805 25 V
    "22u 25V":           ("C12891",  "basic",    2806166),  # 1206 25 V X5R
    "33p":               ("C1562",   "basic",    1628115),
    "470p C0G":          ("C36252",  "extended", 62569),    # 0603CG471J500NT
    "22n C0G":           ("C77069",  "extended", 47917),    # GRM21B5C1H223JA01L, 0805
    "2n2 C0G":           ("C2991172", "extended", 46034),   # 0603CG222J500NT
    "2u2":               ("C326606", "extended", 250464),   # CC0402KRX5R6BB225, 10 V X5R
    "470":               ("C25117",  "basic",    2266160),
}
# Not stocked for assembly: ordered through JLCPCB's global sourcing (parts pre-order) by its LCSC number.
SOURCED = {
    "EBC15DCAN": ("C4547376", "not in stock at JLCPCB or LCSC on 2026-12-11; order through JLCPCB global sourcing "
                  "(USD 5.37 each for 1-199, minimum 2; lead time not shown on its page); footprint drawn from Sullins' "
                  "drawing, fit not checked"),
}
UNCONFIRMED = {}
# KiCad and JLCPCB number some pads apart (as tools/make_cart_kicad.py): the HRO USB-C's shared pads
PAD_MAP = {"C165948": {"A1": ("A1B12",), "B12": ("A1B12",), "A4": ("A4B9",), "B9": ("A4B9",),
                       "A9": ("B4A9",), "B4": ("B4A9",), "A12": ("B1A12",), "B1": ("B1A12",),
                       "SH": ("1", "2", "3", "4")},
           # PJ-320D (C431535): our pads carry the contact names; LCSC numbers them 1-4
           "C431535": {"S": ("1",), "R2": ("2",), "R1": ("3",), "T": ("4",)},
           # AMS1117 SOT-223 (C6186): KiCad numbers the tab 2, as the middle pin; LCSC numbers it 4
           "C6186": {"2": ("2", "4")},
           # TS-1187A (C318884): KiCad numbers each contact's two pads 1 and 2; LCSC numbers all four
           "C318884": {"1": ("1", "2"), "2": ("3", "4")}}
FIT_UNCHECKED = {
    "DIP-28 socket": "KiCad's DIP-28 W15.24mm socket pattern",
    "PJ-320D": "LCSC/EasyEDA footprint, pads renamed T/R1/R2/S by their place against KiCad's PJ320D",
    "Header 1x3": "", "Header 2x3": "", "TS-1187A": "", "S2B-PH-K-S": "",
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
C1206 = "Capacitor_SMD:C_1206_3216Metric"
LED0603 = "LED_SMD:LED_0603_1608Metric"
TP = "TestPoint:TestPoint_Pad_D1.0mm"
EDGE_FP = "Atari:Cartridge"
SLOT_FP = NAME + ":Sullins_EBC15DCAN"
JACK_FP = NAME + ":AUDIO-SMD_PJ-320D-1"

BOARD_W, BODY_H, TAB_W, TAB_H = 80.0, 66.0, 39.4, 13.0      # mm; the tab carries the edge fingers
BOARD_H = BODY_H + TAB_H                                    # the outline's full height, the tab included
ORIGIN = (100.0, 50.0)

_n = {"R": 0, "C": 0, "TP": 0}
def res(value, a, b, fp=R0402, bom=None, **place):
    _n["R"] += 1
    part("R%d" % _n["R"], "Device:R", value, fp, {"1": a, "2": b}, bom=bom, **place)
def cap(value, net, fp=C0402, other="GND", bom=None, **place):
    _n["C"] += 1
    part("C%d" % _n["C"], "Device:C", value, fp, {"1": net, "2": other}, bom=bom, **place)
def tp(net, **place):
    _n["TP"] += 1
    part("TP%d" % _n["TP"], "Connector:TestPoint", net, TP, {"1": net}, bom="", **place)

# --- the cartridge edge (J1) and the pass-through slot (J2): the same 30 lines, finger for finger ---
EDGE = {"1": "S4_N", "2": "A3", "3": "A2", "4": "A1", "5": "A0", "6": "D4", "7": "D5", "8": "D2",
        "9": "D1", "10": "D0", "11": "D6", "12": "S5_N", "13": "CART_5V", "14": "RD5", "15": "CCTL_N",
        "A": "RD4", "B": "GND", "C": "A4", "D": "A5", "E": "A6", "F": "A7", "H": "A8", "J": "A9",
        "K": "A12", "L": "D3", "M": "D7", "N": "A11", "P": "A10", "R": "RW", "S": "PHI2"}
part("J1", "fujisid:Atari_Cartridge_Edge", "Cartridge edge", EDGE_FP, EDGE, bom="", edge_fingers=True)
part("J2", "fujisid:Atari_Cartridge_Edge", "Pass-through slot", SLOT_FP, EDGE, bom="EBC15DCAN", slot=True)

# --- RP2350B: the Atari's bus on GPIO0-18 (PIO window 0-31), the SID's bus on GPIO19-35 (window 16-47) ---
RP_GPIO = {16: "CCTL_N", 17: "RW", 18: "PHI2",
           32: "SID_CS_N", 33: "SID_RW", 34: "SID_PHI2", 35: "SID_RES_N", 36: "LED",
           37: NC, 38: NC, 39: NC,
           40: "I2S_BCK", 41: "I2S_LRCK", 42: "I2S_DIN", 43: "DAC_XSMT",
           44: "VDD_SENSE", 45: "CART5V_SENSE", 46: NC, 47: NC}
for i in range(8):
    RP_GPIO[i] = "D%d" % i
    RP_GPIO[8 + i] = "A%d" % i
    RP_GPIO[19 + i] = "SD%d" % i
for i in range(5):
    RP_GPIO[27 + i] = "SA%d" % i
mcu = {"IOVDD": "+3V3", "USB_OTP_VDD": "+3V3", "QSPI_IOVDD": "+3V3", "ADC_AVDD": "+3V3",
       "DVDD": "+1V1", "VREG_VIN": "+3V3", "VREG_AVDD": "VREG_AVDD", "VREG_LX": "VREG_LX",
       "VREG_FB": "+1V1", "VREG_PGND": "GND", "GND": "GND", "XIN": "XIN", "XOUT": "XOUT",
       "SWCLK": "SWCLK", "SWDIO": "SWDIO", "RUN": "RUN", "USB_DP": "USB_DP", "USB_DM": "USB_DM",
       "~{QSPI_SS}": "QSPI_SS", "QSPI_SCLK": "QSPI_SCLK", "QSPI_SD0": "QSPI_SD0", "QSPI_SD1": "QSPI_SD1",
       "QSPI_SD2": "QSPI_SD2", "QSPI_SD3": "QSPI_SD3"}
for g, net in RP_GPIO.items():
    mcu["GPIO%d" % g if g < 40 else "GPIO%d/ADC%d" % (g, g - 40)] = net
part("U1", "MCU_RaspberryPi:RP2350B", "RP2350B", "Package_DFN_QFN:QFN-80-1EP_10x10mm_P0.4mm_EP3.4x3.4mm", mcu,
     at=(13.0, 27.0, 0))
part("U2", "Memory_Flash:W25Q128JVS", "W25Q128JVSIQ", "Package_SO:SOIC-8_5.3x5.3mm_P1.27mm",
     {"~{CS}": "QSPI_SS", "DO/IO_{1}": "QSPI_SD1", "~{WP}/IO_{2}": "QSPI_SD2", "GND": "GND",
      "DI/IO_{0}": "QSPI_SD0", "CLK": "QSPI_SCLK", "~{HOLD}/~{RESET}/IO_{3}": "QSPI_SD3", "VCC": "+3V3"},
     at=(8.0, 45.0, 90))
part("Y1", "Device:Crystal_GND24", "12MHz", "Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm",
     {"1": "XIN", "3": "XTAL_R", "2": "GND", "4": "GND"}, at=(15.0, 38.5, 0))
part("L1", "Device:L", "3.3uH", "Inductor_SMD:L_0805_2012Metric", {"1": "VREG_LX", "2": "+1V1"}, near=("U1", "63", 2.6))

# --- the SID socket: bus from the RP2350B, Vdd from the jumper, filter capacitors from the jumper ---
sid = {"CAP1A": "CAP1A", "CAP1B": "CAP1B", "CAP2A": "CAP2A", "CAP2B": "CAP2B", "~{RES}": "SID_RES_N",
       "PHI2": "SID_PHI2", "R/~{W}": "SID_RW", "~{CS}": "SID_CS_N", "GND": "GND", "VCC": "CART_5V",
       "VDD": "SID_VDD", "EXT_IN": "SID_EXT", "AUDIO_OUT": "SID_OUT", "POTX": NC, "POTY": NC}
for i in range(8): sid["D%d" % i] = "SD%d" % i
for i in range(5): sid["A%d" % i] = "SA%d" % i
part("U3", "fujisid:SID_CHIP", "6581 / 8580 / ARMSID", "Package_DIP:DIP-28_W15.24mm_Socket", sid,
     bom="DIP-28 socket", at=(38.0, 53.0, 90))
cap("100n", "CART_5V", near=("U3", "25", 2.5))
cap("100n", "SID_VDD", near=("U3", "28", 2.5))
cap("10u", "SID_VDD", C0805, near=("U3", "28", 4.5))
res("1k", "SID_OUT", "GND", near=("U3", "27", 3.0))              # the source resistor the data sheet asks for
cap("100n", "SID_EXT", near=("U3", "26", 3.0))                   # EXT IN to ground through 0.1 uF
for i in range(8):                                               # an empty socket reads 0
    res("100k", "SD%d" % i, "GND", near=("U3", str(15 + i), 2.5))
part("J5", "Connector_Generic:Conn_01x03", "SID VDD", "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical",
     {"1": "+12V", "2": "SID_VDD", "3": "+9V"}, bom="Header 1x3", at=(58.0, 18.8, 90))
res("10k", "SID_VDD", "GND", near=("J5", "2", 3.0))              # no jumper: pin 28 reads 0 V
res("100k", "SID_VDD", "VDD_SENSE", near=("U1", "55", 4.0))      # 12 V -> 2.0 V at the ADC
res("20k", "VDD_SENSE", "GND", near=("U1", "55", 5.0))
# filter capacitors: one row per capacitor pair, 6581 value on the left, 8580 value on the right
part("J6", "Connector_Generic:Conn_02x03_Odd_Even", "SID filter caps",
     "Connector_PinHeader_2.54mm:PinHeader_2x03_P2.54mm_Vertical",
     {"1": "C1_6581", "3": "CAP1B", "5": "C1_8580", "2": "C2_6581", "4": "CAP2B", "6": "C2_8580"},
     bom="Header 2x3", at=(58.0, 26.8, 90))
cap("470p", "CAP1A", C0603, other="C1_6581", bom="470p C0G", near=("U3", "1", 3.0))
cap("22n", "CAP1A", C0805, other="C1_8580", bom="22n C0G", near=("U3", "1", 5.0))
cap("470p", "CAP2A", C0603, other="C2_6581", bom="470p C0G", near=("U3", "3", 3.0))
cap("22n", "CAP2A", C0805, other="C2_8580", bom="22n C0G", near=("U3", "3", 5.0))

# --- SID supplies: 12 V from a boost converter, 9 V from it through a 78L09 ---
part("U7", "Regulator_Switching:MT3608", "MT3608", "Package_TO_SOT_SMD:SOT-23-6",
     {"SW": "BOOST_SW", "GND": "GND", "FB": "BOOST_FB", "EN": "VSYS", "IN": "VSYS", "NC": NC}, at=(67.0, 3.5, 0))
part("L2", "Device:L", "22uH", "Inductor_SMD:L_Sunlord_SWPA4030S", {"1": "VSYS", "2": "BOOST_SW"}, at=(75.5, 3.5, 0))
part("D3", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "BOOST_SW", "K": "+12V"}, at=(67.5, 9.5, 0))
res("191k", "+12V", "BOOST_FB", near=("U7", "3", 2.5))           # 0.6 V x (1 + 191/10) = 12.06 V
res("10k", "BOOST_FB", "GND", near=("U7", "3", 4.0))
cap("10u", "VSYS", C0805, near=("U7", "5", 3.0))
cap("22u", "+12V", C1206, bom="22u 25V", near=("D3", "1", 3.0))
part("U8", "Regulator_Linear:L78L09_SOT89", "L78L09ACUTR", "Package_TO_SOT_SMD:SOT-89-3",
     {"IN": "+12V", "OUT": "+9V", "GND": "GND"}, at=(76.0, 12.5, 90))
cap("10u", "+9V", C0805, near=("U8", "1", 3.0))

# --- DAC: SID2 always, SID1 when the socket is empty ---
part("U5", "Audio:PCM5102A", "PCM5102APWR", "Package_SO:TSSOP-20_4.4x6.5mm_P0.65mm",
     {"CPVDD": "+3V3", "CAPP": "DAC_CAPP", "CPGND": "GND", "CAPM": "DAC_CAPM", "VNEG": "DAC_VNEG",
      "OUTL": "DAC_L", "OUTR": "DAC_R", "AVDD": "+3V3", "AGND": "GND", "DEMP": "GND", "FLT": "GND",
      "SCK": "GND", "BCK": "I2S_BCK", "DIN": "I2S_DIN", "LRCK": "I2S_LRCK", "FMT": "GND", "XSMT": "DAC_XSMT",
      "LDOO": "DAC_LDOO", "DGND": "GND", "DVDD": "+3V3"}, at=(31.0, 23.0, 0))
cap("2u2", "DAC_CAPP", other="DAC_CAPM", near=("U5", "2", 2.5))   # 2.2 uF: the PCM510xA data sheet's
cap("2u2", "DAC_VNEG", near=("U5", "5", 2.5))                        # typical application circuit (SLAS859C)
cap("100n", "DAC_LDOO", near=("U5", "18", 2.5))                    # 0.1 uF (data sheet, table 12)
for pin in ("1", "8", "20"):                                         # CPVDD, AVDD, DVDD: 0.1 uF + 10 uF each
    cap("100n", "+3V3", near=("U5", pin, 2.2))
    cap("10u", "+3V3", C0805, near=("U5", pin, 4.5))
res("10k", "DAC_XSMT", "GND", near=("U5", "17", 3.0))           # muted until the firmware says so

# --- mixer: TLV9062 on VSYS, inverting summers around half the supply ---
part("U6", "Amplifier_Operational:TLV9062xD", "TLV9062IDR", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
     {"1": "MIX_L", "2": "SUM_L", "3": "VREF", "4": "GND", "5": "VREF", "6": "SUM_R", "7": "MIX_R", "8": "VSYS"},
     at=(45.0, 23.0, 0))
cap("100n", "VSYS", near=("U6", "8", 2.2))
res("10k", "VSYS", "VREF", near=("U6", "3", 3.0))
res("10k", "VREF", "GND", near=("U6", "3", 4.5))
cap("10u", "VREF", C0805, near=("U6", "3", 6.0))
cap("10u", "SID_OUT", C0805, other="SID_AC", near=("U6", "2", 5.0))   # SID1: 3 Vpp at about 6 V DC
res("15k", "SID_AC", "SUM_L", near=("U6", "2", 3.0))           # x 10/15: 2 Vpp at full volume
res("470", "DAC_L", "DAC_LF", near=("U5", "6", 3.0))             # the data sheet's 470 ohm / 2.2 nF output filter
cap("2n2", "DAC_LF", C0603, bom="2n2 C0G", near=("U5", "6", 4.5))
res("470", "DAC_R", "DAC_RF", near=("U5", "7", 3.0))
cap("2n2", "DAC_RF", C0603, bom="2n2 C0G", near=("U5", "7", 4.5))
cap("1u", "DAC_LF", other="DAC_LAC", near=("U5", "6", 6.0))
res("33k", "DAC_LAC", "SUM_L", near=("U6", "2", 4.5))          # DAC full scale 5.9 Vpp x 10/33
res("10k", "SUM_L", "MIX_L", near=("U6", "1", 3.0))
cap("1u", "DAC_RF", other="DAC_RAC", near=("U5", "7", 6.0))
res("33k", "DAC_RAC", "SUM_R", near=("U6", "6", 3.0))
res("10k", "SUM_R", "MIX_R", near=("U6", "7", 3.0))
cap("10u", "MIX_L", C0805, other="OUT_L", near=("U6", "1", 5.0))
cap("10u", "MIX_R", C0805, other="OUT_R", near=("U6", "7", 5.0))
res("100", "OUT_L", "LINE_L", near=("U6", "1", 7.0))
res("100", "OUT_R", "LINE_R", near=("U6", "7", 7.0))
res("47k", "LINE_L", "GND", near=("U6", "1", 8.5))
res("47k", "LINE_R", "GND", near=("U6", "7", 8.5))
part("J3", "Connector_Audio:AudioJack4", "LINE OUT", JACK_FP,
     {"T": "LINE_L", "R1": "LINE_R", "R2": "GND", "S": "GND"}, bom="PJ-320D", edge=("right", 40.0))
# SIO pin 11: both channels through 12k each into the computer's audio input (about 1k there):
# 2 Vpp -> about 150 mVpp at the computer's mixing node
res("12k", "LINE_L", "SIO_AUDIO", near=("J3", "T", 4.0))
res("12k", "LINE_R", "SIO_AUDIO", near=("J3", "R1", 4.0))
part("J4", "Connector_Generic:Conn_01x02", "SIO AUDIO", "Connector_JST:JST_PH_S2B-PH-K_1x02_P2.00mm_Horizontal",
     {"1": "SIO_AUDIO", "2": "GND"}, bom="S2B-PH-K-S", edge=("right", 53.0))

# --- power: the computer's 5 V through a Schottky, or USB-C for programming ---
part("J7", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C", "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12",
     {"GND": "GND", "VBUS": "VBUS", "CC1": "CC1", "CC2": "CC2", "D+": "USB_CDP", "D-": "USB_CDM",
      "SBU1": NC, "SBU2": NC, "SHIELD": "GND"}, edge=("left", 56.0))
part("D1", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "CART_5V", "K": "VSYS"}, at=(15.0, 63.0, 0))
part("D2", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"A": "VBUS", "K": "VSYS"}, at=(12.5, 50.0, 90))
part("U9", "Regulator_Linear:AMS1117-3.3", "AMS1117-3.3", "Package_TO_SOT_SMD:SOT-223-3_TabPin2",
     {"VI": "VSYS", "VO": "+3V3", "GND": "GND"}, at=(8.0, 6.5, 0))
cap("10u", "VSYS", C0805, near=("U9", "3", 3.0))
cap("10u", "+3V3", C0805, near=("U9", "2", 3.5))
cap("10u", "CART_5V", C0805, near=("D1", "1", 3.0))
res("5k1", "CC1", "GND", near=("J7", "A5", 3.0))
res("5k1", "CC2", "GND", near=("J7", "B5", 3.0))
res("27", "USB_DP", "USB_CDP", near=("U1", "67", 3.0))
res("27", "USB_DM", "USB_CDM", near=("U1", "66", 3.0))
res("10k", "CART_5V", "CART5V_SENSE", near=("U1", "56", 4.0))   # computer on: 5 V x 15/25 = 3.0 V
res("15k", "CART5V_SENSE", "GND", near=("U1", "56", 5.0))

# --- RP2350B support (as the cartridge and multiserial boards) ---
res("1k", "XOUT", "XTAL_R", near=("Y1", "3", 2.0))
cap("33p", "XIN", near=("Y1", "1", 2.0))
cap("33p", "XTAL_R", near=("Y1", "3", 2.6))
for pin in ("5", "15", "24", "29", "41", "50", "60", "76", "59", "68", "69"):
    cap("100n", "+3V3", near=("U1", pin, 2.2))
for pin in ("10", "32", "51"):
    cap("100n", "+1V1", near=("U1", pin, 2.2))
res("33", "+3V3", "VREG_AVDD", near=("U1", "61", 3.0))
cap("4u7", "+3V3", C0603, near=("U1", "64", 3.0))
cap("4u7", "VREG_AVDD", C0603, near=("U1", "61", 3.6))
cap("4u7", "+1V1", C0603, near=("L1", "2", 2.0))
cap("4u7", "+1V1", C0603, near=("U1", "65", 3.4))
cap("100n", "+3V3", near=("U2", "8", 2.0))
res("10k", "RUN", "+3V3", near=("U1", "35", 3.0))
res("1k", "QSPI_SS", "BOOT_SW", near=("U2", "1", 3.0))
part("SW1", "Switch:SW_Push", "BOOT", "Button_Switch_SMD:SW_Push_1P1T_XKB_TS-1187A", {"1": "BOOT_SW", "2": "GND"},
     bom="TS-1187A", at=(4.0, 15.5, 90))
part("D4", "Device:LED", "LED red", LED0603, {"A": "LED_A", "K": "GND"}, at=(64.0, 63.0, 0))
res("1k", "LED", "LED_A", near=("D4", "1", 2.0))
tp("SWCLK", near=("U1", "33", 4.0))
tp("SWDIO", near=("U1", "34", 4.5))
tp("RUN", near=("U1", "35", 5.0))

POWER_FLAGS = ["GND", "VSYS", "VBUS", "CART_5V", "+1V1", "VREG_AVDD", "+12V", "SID_VDD"]
# Supply nets: "Power" (0.4 mm) away from the RP2350B; "Supply" (0.25 mm) for the nets that must
# enter its 0.4 mm-pitch QFN pads (a 0.4 mm track cannot, and Freerouting does not neck down).
POWER_NETS = ["VSYS", "VBUS", "CART_5V", "+12V", "+9V", "SID_VDD", "BOOST_SW"]
SUPPLY_NETS = ["+3V3", "+1V1", "GND", "VREG_AVDD", "VREG_LX"]

# --- routing: net classes (width, clearance, via diameter, via drill), as multiserial ---
# Clearance 0.127 mm in every class (5 mil; JLCPCB's 4-layer minimum is 0.09 mm) is what the board is
# checked against. The router is given ROUTER_CLEARANCE instead (tools/route_fujisid.py), so it keeps
# 0.15 mm everywhere and the margin covers a wire it necked past a pad, which add_routes widens to 0.1 mm.
ROUTER_CLEARANCE = 0.15
CLASSES = {"Default": (0.15, 0.127, 0.45, 0.25), "Supply": (0.25, 0.127, 0.45, 0.25), "Power": (0.4, 0.127, 0.8, 0.4)}
CLASS_OF = dict([(n, "Power") for n in POWER_NETS] + [(n, "Supply") for n in SUPPLY_NETS])
SES = os.path.join(ROOT, "hardware", NAME, NAME + ".ses")
# JLCPCB's multilayer capabilities (jlcpcb.com/capabilities/pcb-capabilities, as multiserial)
JLC_4LAYER = {"min_clearance": 0.09, "min_track_width": 0.09, "min_via_diameter": 0.25,
              "min_through_hole_diameter": 0.15, "min_via_annular_width": 0.05, "min_copper_edge_clearance": 0.2,
              "min_hole_clearance": 0.2, "min_hole_to_hole": 0.2}
STITCH = 5.0

# The pass-through socket. Sullins Connector Solutions, Female Card Edge, .100" contact centers,
# catalog pages 54-55 (LCSC C4547376 data sheet, kept in research/references/atari8bit/sid-board/sullins/):
# EBC15DCAN = 15/30 positions, dual readout, CA right-angle termination (.025" square posts,
# fits a .043" [1.09 mm] hole, rows .150" [3.81 mm] apart), N no mounting ears; insulator .610"
# [15.49 mm] deep (along the card), C = 1.760" [44.70 mm] long; the mating card's center is
# .275" [6.98 mm] above the board. The drawing does not give the posts' distance from the
# insulator's rear face; 2.54 mm is assumed here. The odd contacts (the lower row, nearer the
# board) touch the face of the card above that faces this board, which is the face with the
# numbered fingers 1-15 when that card is turned as this one is; the even contacts touch A-S.
# Each pad is named for the finger it reaches, so the slot uses the edge connector's symbol.
SULLINS_NOTE = ("Sullins EBC15DCAN right-angle card edge socket, drawn from Sullins' catalog drawing; "
                "post-to-rear distance assumed 2.54 mm; FIT NOT CHECKED against a sample")
SLOT_BODY = (44.70, 15.49)
SLOT_ROW_REAR, SLOT_ROW_PITCH = 2.54, 3.81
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
        path = SID_SYMS if lib == "c64c-symbol-library" else "%s/%s.kicad_sym" % (SYMS, lib)
        _libs[lib] = parse(open(path).read())
    sym = next(s for s in find(_libs[lib], "symbol") if s[1] == name)
    ext = first(sym, "extends")
    if ext:
        parent = library_symbol(lib, str(ext[1]))       # the parent may itself be derived
        own = {p[1]: p for p in find(sym, "property")}
        out = ["symbol", Q("%s:%s" % (lib, name))]
        for item in parent[2:]:
            if item[0] == "property":
                out.append(own.pop(item[1], item))
            elif item[0] == "symbol":
                out.append(["symbol", Q(name + item[1][len(str(ext[1])):])] + item[2:])
            else:
                out.append(item)
        return out
    return ["symbol", Q("%s:%s" % (lib, name))] + sym[2:]

def edge_symbol():
    """The cartridge edge: numbers down the left, letters down the right, named by signal (as make_cart_kicad.py)."""
    f = lambda s: ["effects", ["font", ["size", "1.27", "1.27"]]] + ([["hide", "yes"]] if s else [])
    sym = ["symbol", Q("fujisid:Atari_Cartridge_Edge"), ["exclude_from_sim", "no"], ["in_bom", "yes"],
           ["on_board", "yes"],
           ["property", Q("Reference"), Q("J"), ["at", "0", "22.86", "0"], f(0)],
           ["property", Q("Value"), Q("Atari_Cartridge_Edge"), ["at", "0", "-22.86", "0"], f(0)],
           ["property", Q("Footprint"), Q(EDGE_FP), ["at", "0", "0", "0"], f(1)],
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

# Pin types corrected in the schematic's own copy of a library symbol, where the part's data sheet
# says otherwise. The C64C replica's SID_CHIP types every pin as an input; the MOS 6581 data sheet
# (pin description, pages 7-8) has D0-D7 bidirectional, AUDIO OUT an (open-source) output, Vcc,
# Vdd and GND supplies, and the filter capacitor, EXT IN and POT pins analog.
PIN_TYPE = {("fujisid:SID_CHIP", n): "bidirectional" for n in ("D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7")}
PIN_TYPE.update({("fujisid:SID_CHIP", "AUDIO_OUT"): "output",
                 ("fujisid:SID_CHIP", "VCC"): "power_in", ("fujisid:SID_CHIP", "VDD"): "power_in",
                 ("fujisid:SID_CHIP", "GND"): "power_in"})
PIN_TYPE.update({("fujisid:SID_CHIP", n): "passive" for n in ("CAP1A", "CAP1B", "CAP2A", "CAP2B", "EXT_IN", "POTX", "POTY")})

def symbol_def(symname):
    lib, name = symname.split(":")
    if symname == "fujisid:Atari_Cartridge_Edge": return edge_symbol()
    if symname == "fujisid:SID_CHIP":           # bwack's symbol, kept under this project's library name
        sdef = library_symbol("c64c-symbol-library", name)
        sdef[1] = Q(symname)
    else:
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
    if key in SOURCED: return SOURCED[key]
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
            fitted = not ref.startswith(("#", "TP")) and bom != ""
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
            ["comment", "1", Q("SID socket (6581, 8580, ARMSID) behind an RP2350B bus bridge; SID2 emulated through a PCM5102A")],
            ["comment", "2", Q("J5 SID VDD: 12V = 6581 or ARMSID as 6581; 9V = 8580 or ARMSID as 8580; no jumper = ARMSID as 8580 only")],
            ["comment", "3", Q("J6 filter caps: left pair 470p = 6581, right pair 22n = 8580; J2 Sullins EBC15DCAN fit not checked")],
            ["comment", "4", Q("Generated by tools/make_fujisid.py; see hardware/fujisid/README.md")]],
           lib_symbols] + items + [["sheet_instances", ["path", Q("/"), ["page", Q("1")]]]]
    open(out, "w").write(dump(sch) + "\n")
    write_project(out)
    print("%s: %d parts, %d nets" % (out, len(PARTS), len(nets)))

def write_project(path):
    """The project file, its own symbol and footprint libraries' tables, and tables for every KiCad
    library the circuit uses, so the project opens and checks the same with no global tables."""
    d = os.path.dirname(os.path.abspath(path))
    syms = sorted({sym.split(":")[0] for r, sym, *_ in PARTS} | {"power"})
    fps = sorted({fp.split(":")[0] for r, s_, v, fp, *_ in PARTS})
    rows = []
    for lib in syms:
        uri = "${KIPRJMOD}/fujisid.kicad_sym" if lib == NAME else "${KICAD10_SYMBOL_DIR}/%s.kicad_sym" % lib
        rows.append('  (lib (name "%s")(type "KiCad")(uri "%s")(options "")(descr ""))' % (lib, uri))
    open(os.path.join(d, "sym-lib-table"), "w").write("(sym_lib_table\n  (version 7)\n" + "\n".join(rows) + "\n)\n")
    rows = []
    for lib in fps:
        if lib == NAME: uri, descr = "${KIPRJMOD}/fujisid.pretty", "Sullins EBC15DCAN drawn from its catalog drawing; PJ-320D from LCSC/EasyEDA"
        elif lib == "Atari": uri, descr = ATARI_FPS, "binkul Atari library"
        else: uri, descr = "${KICAD10_FOOTPRINT_DIR}/%s.pretty" % lib, ""
        rows.append('  (lib (name "%s")(type "KiCad")(uri "%s")(options "")(descr "%s"))' % (lib, uri, descr))
    open(os.path.join(d, "fp-lib-table"), "w").write("(fp_lib_table\n  (version 7)\n" + "\n".join(rows) + "\n)\n")
    lib = ["kicad_symbol_lib", ["version", "20231120"], ["generator", Q("fujibench")], ["generator_version", Q("1")]]
    for symname in ("fujisid:Atari_Cartridge_Edge", "fujisid:SID_CHIP"):
        sdef = list(symbol_def(symname))
        sdef[1] = Q(symname.split(":")[1])
        lib.append(sdef)
    open(os.path.join(d, NAME + ".kicad_sym"), "w").write(dump(lib) + "\n")
    pro = {"board": {"design_settings": {"rules": JLC_4LAYER}},
           "net_settings": pro_net_settings(),
           "meta": {"filename": NAME + ".kicad_pro", "version": 3}}
    open(os.path.join(d, NAME + ".kicad_pro"), "w").write(json.dumps(pro, indent=2) + "\n")
# ------------------------------------------------------------------------------------------
# Board
# ------------------------------------------------------------------------------------------
def project_footprints(pcbnew, libdir):
    """The project's own library: the Sullins slot drawn from its drawing, the PJ-320D jack from
    LCSC/EasyEDA (as easyeda2kicad wrote it into the project library) with its pads named for its contacts."""
    os.makedirs(libdir, exist_ok=True)
    io_ = pcbnew.PCB_IO_MGR.FindPlugin(pcbnew.PCB_IO_MGR.KICAD_SEXP)
    mm = pcbnew.FromMM
    fp = pcbnew.FOOTPRINT(None)
    fp.SetFPID(pcbnew.LIB_ID(NAME, "Sullins_EBC15DCAN"))
    fp.SetLibDescription(SULLINS_NOTE)
    fp.SetReference("J**"); fp.SetValue("EBC15DCAN")
    fp.SetAttributes(pcbnew.FP_THROUGH_HOLE)
    w, d = SLOT_BODY
    # origin: the middle of the mouth (the board's top edge); the body runs down into the board
    numbered = [str(i) for i in range(1, 16)]
    lettered = list("ABCDEFHJKLMNPRS")
    for k in range(15):
        x = 17.78 - 2.54 * k                    # as the edge fingers once turned 180: finger 1 / A at +17.78
        for name, y in ((numbered[k], d - SLOT_ROW_REAR - SLOT_ROW_PITCH), (lettered[k], d - SLOT_ROW_REAR)):
            p = pcbnew.PAD(fp)
            p.SetNumber(name)
            p.SetAttribute(pcbnew.PAD_ATTRIB_PTH)
            p.SetShape(pcbnew.PAD_SHAPE_RECT if name == "1" else pcbnew.PAD_SHAPE_CIRCLE)
            p.SetSize(pcbnew.VECTOR2I(mm(1.7), mm(1.7)))
            p.SetDrillSize(pcbnew.VECTOR2I(mm(1.1), mm(1.1)))
            p.SetLayerSet(pcbnew.PAD.PTHMask())
            p.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
            fp.Add(p)
    def line(layer, a, b, width):
        s = pcbnew.PCB_SHAPE(fp)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetLayer(layer); s.SetWidth(mm(width))
        s.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1]))); s.SetEnd(pcbnew.VECTOR2I(mm(b[0]), mm(b[1])))
        fp.Add(s)
    box = [(-w / 2, 0), (w / 2, 0), (w / 2, d), (-w / 2, d)]
    for a, b in zip(box, box[1:] + box[:1]):
        line(pcbnew.F_Fab, a, b, 0.1)
        line(pcbnew.F_CrtYd, (a[0] * (w / 2 + 0.25) / (w / 2), a[1] if a[1] else -0.25),
             (b[0] * (w / 2 + 0.25) / (w / 2), b[1] if b[1] else -0.25), 0.05)
    for a, b in (((-w / 2, 1.0), (-w / 2, d)), ((-w / 2, d), (w / 2, d)), ((w / 2, d), (w / 2, 1.0))):
        line(pcbnew.F_SilkS, a, b, 0.15)
    note = pcbnew.PCB_TEXT(fp)
    note.SetText("EBC15DCAN: drawn from Sullins' drawing, FIT NOT CHECKED")
    note.SetLayer(pcbnew.F_Fab)
    note.SetTextSize(pcbnew.VECTOR2I(mm(1.0), mm(1.0))); note.SetTextThickness(mm(0.15))
    note.SetPosition(pcbnew.VECTOR2I(mm(0), mm(d - 1.0)))
    fp.Add(note)
    io_.FootprintSave(libdir, fp)
    # the jack: EasyEDA's pads 1-4, renamed by matching their places to KiCad's PJ320D (S, R2, R1, T)
    jack = pcbnew.FootprintLoad(libdir, "AUDIO-SMD_PJ-320D-1")    # kept in the project library as fetched
    for p in jack.Pads():
        if p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH and p.GetNumber() == "":
            p.SetAttribute(pcbnew.PAD_ATTRIB_NPTH)   # EasyEDA's locating-peg holes: plated with no copper ring
            p.SetLayerSet(pcbnew.PAD.UnplatedHoleMask())
        p.SetNumber({"1": "S", "2": "R2", "3": "R1", "4": "T"}.get(p.GetNumber(), p.GetNumber()))
    if not any(g.GetLayer() == pcbnew.F_CrtYd for g in jack.GraphicalItems()):
        b = jack.GetBoundingBox(False)                 # EasyEDA gives no courtyard: the body and pads, plus 0.25 mm
        x0, y0 = pcbnew.ToMM(b.GetLeft()) - 0.25, pcbnew.ToMM(b.GetTop()) - 0.25
        x1, y1 = pcbnew.ToMM(b.GetRight()) + 0.25, pcbnew.ToMM(b.GetBottom()) + 0.25
        r = pcbnew.PCB_SHAPE(jack)
        r.SetShape(pcbnew.SHAPE_T_RECT); r.SetLayer(pcbnew.F_CrtYd); r.SetWidth(mm(0.05))
        r.SetStart(pcbnew.VECTOR2I(mm(x0), mm(y0))); r.SetEnd(pcbnew.VECTOR2I(mm(x1), mm(y1)))
        jack.Add(r)
    jack.SetFPID(pcbnew.LIB_ID(NAME, "AUDIO-SMD_PJ-320D-1"))
    jack.SetLibDescription("PJ-320D 3.5 mm jack, LCSC C431535, from EasyEDA by easyeda2kicad; pads named T/R1/R2/S")
    io_.FootprintSave(libdir, jack)
    for f in os.listdir(libdir):
        p = os.path.join(libdir, f)
        k = [0]
        def fix(m):
            k[0] += 1
            return '(uuid "%s")' % uuid.uuid5(NS, "fp %s %d" % (f, k[0]))
        text = re.sub(r'\(uuid "[0-9a-f-]+"\)', fix, open(p).read())
        open(p, "w").write(text)


def make_board(out, routed=False):
    import pcbnew
    mm = lambda v: pcbnew.FromMM(float(v))
    P = lambda x, y: pcbnew.VECTOR2I(mm(ORIGIN[0] + x), mm(ORIGIN[1] + y))
    nets, resolved = netlist()
    for ref, sym, value, fp, pins, place, bom in PARTS:
        names = {num_: name for unit, num_, name, *_ in symbol_pins(symbol_def(sym))}
        for num_, net in list(resolved[ref].items()):
            if net is None:
                nm = names[num_]
                net = "unconnected-(%s-%sPad%s)" % (ref, "" if nm in ("", "~", num_) else nm.replace("/", "{slash}") + "-", num_)
                resolved[ref][num_] = net
                nets.setdefault(net, set()).add((ref, num_))
    board = pcbnew.BOARD()
    board.SetCopperLayerCount(4)                       # signal / ground / power / signal
    board.SetLayerType(pcbnew.In1_Cu, pcbnew.LT_POWER)
    board.SetLayerType(pcbnew.In2_Cu, pcbnew.LT_MIXED)    # 3.3 V pour, and tracks: two outer layers are not
                                                          # enough room around the QFN-80 (30 nets open)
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

    tx0, tx1 = (BOARD_W - TAB_W) / 2, (BOARD_W + TAB_W) / 2
    outline = [(0, 0), (BOARD_W, 0), (BOARD_W, BODY_H), (tx1, BODY_H), (tx1, BODY_H + TAB_H),
               (tx0, BODY_H + TAB_H), (tx0, BODY_H), (0, BODY_H)]
    for a, b in zip(outline, outline[1:] + outline[:1]):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(P(*a)); s.SetEnd(P(*b))
        s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
        board.Add(s)

    libdir = os.path.join(ROOT, "hardware", NAME, NAME + ".pretty")
    project_footprints(pcbnew, libdir)

    placed, boxes, owners = {}, [], []
    def box_of(fp, margin=0.15):
        fp.BuildCourtyardCaches()
        c = fp.GetCourtyard(pcbnew.F_CrtYd).BBox()
        if c.GetWidth() <= 0: c = fp.GetBoundingBox(False)
        return (pcbnew.ToMM(c.GetLeft()) - margin, pcbnew.ToMM(c.GetTop()) - margin,
                pcbnew.ToMM(c.GetRight()) + margin, pcbnew.ToMM(c.GetBottom()) + margin)
    def clash(b):
        return any(b[0] < o[2] and o[0] < b[2] and b[1] < o[3] and o[1] < b[3] for o in boxes)
    def clash_with(b):
        return [owners[i] for i, o in enumerate(boxes) if b[0] < o[2] and o[0] < b[2] and b[1] < o[3] and o[1] < b[3]]
    def load(ref, value, fpname, table):
        lib, name = fpname.split(":")
        if lib == NAME: fp = pcbnew.FootprintLoad(libdir, name)
        elif lib == "Atari": fp = pcbnew.FootprintLoad(ATARI_FPS, name)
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

    keepouts = []
    # 0. the edge fingers (as the cartridge board: origin 1 mm below the body, turned 180) and the slot
    for ref, (value, fpname, table, place) in by_ref.items():
        if place.get("edge_fingers"):
            fp = load(ref, value, fpname, table)
            # the library's courtyard is three lines, open at the fingers: a closed rectangle around them
            # (as tools/make_cart_kicad.py); and its finger labels A/S/1/15 sit on the gold at the outline
            for g in list(fp.GraphicalItems()):
                if g.GetLayer() in (pcbnew.F_CrtYd, pcbnew.B_CrtYd): fp.Remove(g)
                elif isinstance(g, pcbnew.PCB_TEXT) and g.GetText() in ("A", "S", "1", "15"): fp.Remove(g)
            for layer in (pcbnew.F_CrtYd, pcbnew.B_CrtYd):
                r = pcbnew.PCB_SHAPE(fp)
                r.SetShape(pcbnew.SHAPE_T_RECT); r.SetLayer(layer); r.SetWidth(mm(0.05))
                r.SetStart(pcbnew.VECTOR2I(mm(-19.7), mm(-13.4))); r.SetEnd(pcbnew.VECTOR2I(mm(19.7), mm(2.1)))
                fp.Add(r)
            fp.SetOrientationDegrees(180)
            fp.SetPosition(P(BOARD_W / 2, BODY_H + 1.0))
            placed[ref] = fp
            boxes.append((ORIGIN[0] + tx0, ORIGIN[1] + BODY_H - 1.2, ORIGIN[0] + tx1, ORIGIN[1] + BODY_H + TAB_H)); owners.append(ref)
            keepouts.append((tx0 - 0.5, BODY_H - 1.0, tx1 + 0.5, BODY_H + TAB_H))
        elif place.get("slot"):
            fp = load(ref, value, fpname, table)
            fp.SetOrientationDegrees(0)
            fp.SetPosition(P(BOARD_W / 2, 0))
            placed[ref] = fp
            boxes.append(box_of(fp)); owners.append(ref)

    # 1. connectors on the edges: the side the body reaches out to faces the edge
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
        if side == "bottom": fp.SetPosition(P(along - bx[0], BODY_H - (b[3] - ORIGIN[1])))
        elif side == "top": fp.SetPosition(P(along - bx[0], -(b[1] - ORIGIN[1])))
        elif side == "right": fp.SetPosition(P(BOARD_W - (b[2] - ORIGIN[0]), along - bx[1]))
        else: fp.SetPosition(P(-(b[0] - ORIGIN[0]), along - bx[1]))
        nb = box_of(fp)
        if clash(nb): sys.exit("%s: placed on top of %s" % (ref, clash_with(nb)))
        placed[ref] = fp
        boxes.append(nb); owners.append(ref)

    # 2. parts with a place of their own: (x, y) is the body's center
    for ref, (value, fpname, table, place) in by_ref.items():
        if "at" not in place: continue
        fp = load(ref, value, fpname, table)
        x, y, rot = place["at"]
        fp.SetOrientationDegrees(rot)
        fp.SetPosition(P(0, 0))
        b = box_of(fp, 0)
        c = pcbnew.ToMM(fp.GetPosition().x), pcbnew.ToMM(fp.GetPosition().y)
        fp.SetPosition(P(x - ((b[0] + b[2]) / 2 - c[0]), y - ((b[1] + b[3]) / 2 - c[1])))
        nb = box_of(fp)
        if nb[0] < ORIGIN[0] or nb[2] > ORIGIN[0] + BOARD_W or nb[1] < ORIGIN[1] or nb[3] > ORIGIN[1] + BODY_H:
            sys.exit("%s: off the board at %s" % (ref, place["at"]))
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
                if b[1] < ORIGIN[1] + 0.5 or b[3] > ORIGIN[1] + BODY_H - 0.5: continue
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
        if not fp.GetReference().startswith("TP") and bom != "":
            lcsc = supplier(bom)
            for name, text in (("LCSC", lcsc[0]), ("LCSC status", lcsc[1])):
                fp.SetField(name, text)
                next(f for f in fp.GetFields() if f.GetName() == name).SetVisible(False)
        if fp.GetReference() == "J1":
            fp.SetExcludedFromBOM(True); fp.SetExcludedFromPosFiles(True)

    print("silkscreen items cut back from the board edge: %d" % trim_silk(board, pcbnew, mm))
    silk(board, pcbnew, placed, P, mm)
    shown = place_references(board, pcbnew, mm)
    for k in keepouts:                                 # the edge fingers: no pour, no vias between them
        z = pcbnew.ZONE(board)
        z.SetIsRuleArea(True)
        z.SetDoNotAllowTracks(False); z.SetDoNotAllowVias(True); z.SetDoNotAllowZoneFills(True)
        z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
        z.SetLayerSet(pcbnew.LSET.AllCuMask())
        z.SetZoneName("edge fingers")
        o = z.Outline(); o.NewOutline()
        for x, y in ((k[0], k[1]), (k[2], k[1]), (k[2], k[3]), (k[0], k[3])):
            o.Append(mm(ORIGIN[0] + x), mm(ORIGIN[1] + y))
        board.Add(z)
    set_netclasses(board, pcbnew)
    routing = ""
    if routed:
        if not os.path.exists(SES): sys.exit("%s: no routing session; run tools/route_fujisid.py" % SES)
        wires, vias = add_routes(board, pcbnew, netinfo, SES, stable_id)
        stitched = stitch(board, pcbnew, netinfo, stable_id, ORIGIN[0], ORIGIN[1], ORIGIN[0] + BOARD_W, ORIGIN[1] + BODY_H - 1.5)
        routing = "; routed: %d segments and %d vias from the session, %d ground vias" % (wires, vias, stitched)
    # The router is given only the ground plane (In1). Pours on the routing layers would be taken by
    # Freerouting as copper that already joins every pad of their net, and KiCad's fill does not keep
    # that promise once tracks cut it up; so +3V3 and the outer grounds are routed as wires, and the
    # pours are added around the finished routes.
    pours = ((pcbnew.F_Cu, "GND"), (pcbnew.In1_Cu, "GND"), (pcbnew.In2_Cu, "+3V3"), (pcbnew.B_Cu, "GND"))
    for layer, net in (pours if routed else pours[1:2]):
        z = pcbnew.ZONE(board)
        z.SetLayer(layer)
        z.SetNet(netinfo[net])
        z.SetZoneName(net)
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)    # machine assembled: solid joins, as the cartridge board
        z.SetMinThickness(mm(0.1))
        o = z.Outline(); o.NewOutline()
        for a in outline: o.Append(mm(ORIGIN[0] + a[0]), mm(ORIGIN[1] + a[1]))
        board.Add(z)
    tb = board.GetTitleBlock()
    tb.SetTitle(TITLE); tb.SetCompany("fujibench.com"); tb.SetRevision(REV)
    board.BuildConnectivity()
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
    """The jumper settings beside the jumpers, connector names, the board's name on the back."""
    def text(s, x, y, size=0.8, layer=None, angle=0, left=False):
        t = pcbnew.PCB_TEXT(board)
        t.SetText(s)
        t.SetLayer(layer if layer is not None else pcbnew.F_SilkS)
        t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
        t.SetTextThickness(mm(0.15))
        t.SetTextAngleDegrees(angle)
        if left: t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_LEFT)
        if t.GetLayer() == pcbnew.B_SilkS: t.SetMirrored(True)
        t.SetPosition(P(x, y))
        board.Add(t)
        return t
    def pads_of(ref):
        return [(pcbnew.ToMM(q.GetPosition().x) - ORIGIN[0], pcbnew.ToMM(q.GetPosition().y) - ORIGIN[1])
                for q in placed[ref].Pads()]
    for ref, s in (("J3", "LINE OUT  L / R"), ("J4", "SIO AUDIO, pin 11"), ("J7", "USB")):
        placed[ref].BuildCourtyardCaches()
        c = placed[ref].GetCourtyard(pcbnew.F_CrtYd).BBox()
        if c.GetWidth() <= 0: c = placed[ref].GetBoundingBox(False)     # the EasyEDA jack has no courtyard
        x0, x1 = pcbnew.ToMM(c.GetLeft()) - ORIGIN[0], pcbnew.ToMM(c.GetRight()) - ORIGIN[0]
        y = (pcbnew.ToMM(c.GetTop()) + pcbnew.ToMM(c.GetBottom())) / 2 - ORIGIN[1]
        text(s, x0 - 1.0 if ref != "J7" else x1 + 1.0, y, 0.8, angle=90)
    # each jumper's settings in a block to its right, moved down in 0.25 mm steps until the block
    # clears every front pad, the parts' silkscreen and the blocks already placed
    def boxes_mm(items):
        return [(pcbnew.ToMM(b.GetLeft()), pcbnew.ToMM(b.GetTop()), pcbnew.ToMM(b.GetRight()), pcbnew.ToMM(b.GetBottom()))
                for b in (i.GetBoundingBox() for i in items)]
    taken = boxes_mm([q for fp in board.GetFootprints() for q in fp.Pads() if q.IsOnLayer(pcbnew.F_Cu)])
    taken += boxes_mm([g for fp in board.GetFootprints() for g in fp.GraphicalItems() if g.GetLayer() == pcbnew.F_SilkS])
    taken += boxes_mm([d for d in board.GetDrawings() if d.GetLayer() == pcbnew.F_SilkS])
    for ref, lines in SILK_NOTES.items():
        pads = pads_of(ref)
        x0, y0 = max(x for x, y in pads) + 1.8, min(y for x, y in pads) - 1.0
        spots = sorted(((dx * 0.5, dy * 0.25) for dx in range(-60, 21) for dy in range(-40, 81)),
                       key=lambda d: (abs(d[0]) + abs(d[1]), d))
        for dx, dy in spots:
            made = [text(s, x0 + dx, y0 + dy + i * 1.3, 0.8, left=True) for i, s in enumerate(lines)]
            mine = boxes_mm(made)
            inside = all(b[0] > ORIGIN[0] + 0.5 and b[1] > ORIGIN[1] + 0.5 and b[2] < ORIGIN[0] + BOARD_W - 0.5
                         and b[3] < ORIGIN[1] + BODY_H - 0.5 for b in mine)
            if inside and not any(a[0] < o[2] + 0.2 and o[0] < a[2] + 0.2 and a[1] < o[3] + 0.2 and o[1] < a[3] + 0.2
                                  for a in mine for o in taken):
                taken += mine
                break
            for t in made: board.Remove(t)
        else:
            sys.exit("%s: no room for its settings on the silkscreen" % ref)
    text("%s rev %s" % ("FujiSID", REV), BOARD_W / 2, BODY_H / 2, 1.5, pcbnew.B_SilkS)
    text("SID1 = socket (left), SID2 = emulated (right)", BOARD_W / 2, BODY_H / 2 + 3.0, 1.0, pcbnew.B_SilkS)

SILK_NOTES = {
    "J5": ["J5 SID VDD: 12V | VDD | 9V",
           "12V: 6581, ARMSID as 6581",
           "9V: 8580, ARMSID as 8580",
           "none: ARMSID as 8580"],
    "J6": ["J6 FILTER: left 470p = 6581",
           "right 22n = 8580",
           "ARMSID: either"],
}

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
    layers = {"F.Cu": pcbnew.F_Cu, "In2.Cu": pcbnew.In2_Cu, "B.Cu": pcbnew.B_Cu}
    added = [0, 0]
    for net in find(first(routes, "network_out"), "net"):
        ni = netinfo[str(net[1])]
        for w in find(net, "wire"):
            path_ = first(w, "path")
            layer, width, xy = layers[str(path_[1])], int(round(float(path_[2]) * unit)), path_[3:]
            # Freerouting necks a wire down to half its width where it squeezes past a pad; JLCPCB's
            # minimum is 0.09 mm, so such a neck is widened to 0.1 mm (DRC checks the clearance)
            width = max(width, pcbnew.FromMM(0.1))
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
    n = 0
    y = y0 + 1.5
    while y < y1 - 1.0:
        x = x0 + 1.5
        while x < x1 - 1.0:
            at = pcbnew.VECTOR2I(pcbnew.FromMM(x), pcbnew.FromMM(y))
            if not any(o.Collide(at, clear) for o in obstacles):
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

def make_bom(out):
    """The JLCPCB parts list: one row per supplier number, with its stock status."""
    rows = {}
    for ref, sym, value, fp, pins, place, bom in PARTS:
        if ref.startswith("TP") or bom == "": continue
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

# ------------------------------------------------------------------------------------------
# JLCPCB assembly files
# ------------------------------------------------------------------------------------------
JLC_CORRECTION = {   # supplier number: (turn, dx, dy); from "make_fujisid.py rotcheck", 2026-12-11
    "C431535": (0, -0.000, -0.000),   # AUDIO-SMD_PJ-320D-1: 4 pads within 0.000 mm
    "C1525": (0, -0.000, -0.000),   # C_0402_1005Metric: 2 pads within 0.060 mm
    "C52923": (0, -0.000, -0.000),   # C_0402_1005Metric: 2 pads within 0.060 mm
    "C1562": (0, -0.000, -0.000),   # C_0402_1005Metric: 2 pads within 0.060 mm
    "C326606": (0, -0.000, -0.000),   # C_0402_1005Metric: 2 pads within 0.060 mm
    "C7503507": (0, -0.000, -0.000),   # C_0603_1608Metric: 2 pads within 0.075 mm
    "C2991172": (0, -0.000, -0.000),   # C_0603_1608Metric: 2 pads within 0.075 mm
    "C36252": (0, -0.000, -0.000),   # C_0603_1608Metric: 2 pads within 0.075 mm
    "C15850": (0, -0.000, -0.000),   # C_0805_2012Metric: 2 pads within 0.050 mm
    "C77069": (0, -0.000, -0.000),   # C_0805_2012Metric: 2 pads within 0.050 mm
    "C12891": (0, -0.000, -0.000),   # C_1206_3216Metric: 2 pads within 0.115 mm
    "C9002": (0, -0.000, -0.000),   # Crystal_SMD_3225-4Pin_3.2x2.5mm: 4 pads within 0.000 mm
    "C8598": (0, -0.000, -0.000),   # D_SOD-123: 2 pads within 0.050 mm
    "C173752": (180, 1.000, -0.000),   # JST_PH_S2B-PH-K_1x02_P2.00mm_Horizontal: 2 pads within 0.000 mm
    "C2286": (180, 0.000, -0.000),   # LED_0603_1608Metric: 2 pads within 0.037 mm
    "C98331": (0, -0.000, -0.000),   # L_0805_2012Metric: 2 pads within 0.093 mm
    "C83472": (0, -0.000, -0.000),   # L_Sunlord_SWPA4030S: 2 pads within 0.300 mm
    "C2937625": (270, 0.000, 2.540),   # PinHeader_1x03_P2.54mm_Vertical: 3 pads within 0.000 mm
    "C65114": (270, 1.270, 2.540),   # PinHeader_2x03_P2.54mm_Vertical: 6 pads within 0.000 mm
    "C42415655": (0, -0.000, -0.000),   # QFN-80-1EP_10x10mm_P0.4mm_EP3.4x3.4mm: 81 pads within 0.040 mm
    "C25752": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25744": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C11702": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25100": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25076": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25741": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25105": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25792": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25117": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25779": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25765": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25756": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C270632": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C25905": (0, -0.000, -0.000),   # R_0402_1005Metric: 2 pads within 0.080 mm
    "C398355": (270, -0.000, -0.000),   # SOIC-8_3.9x4.9mm_P1.27mm: 8 pads within 0.235 mm
    "C97521": (270, -0.000, -0.000),   # SOIC-8_5.3x5.3mm_P1.27mm: 8 pads within 0.058 mm
    "C6186": (180, 0.000, -0.000),   # SOT-223-3_TabPin2: 2 pads within 0.180 mm; 2 shared-number pads within 0.180 mm
    "C84817": (270, -0.000, -0.000),   # SOT-23-6: 6 pads within 0.012 mm
    "C377943": (180, 0.000, 0.000),   # SOT-89-3: matched by hand on pins 1 and 3 (the check fits LCSC's tab anchor
                                      # to KiCad's pin 2); both footprints centered on the body; LCSC's pin pads sit
                                      # 0.59 mm further in. Confirm on JLCPCB's placement preview.
    "C318884": (0, -0.000, -0.000),   # SW_Push_1P1T_XKB_TS-1187A: 0 pads within 0.000 mm; 4 shared-number pads within 0.025 mm
    "C107671": (270, -0.000, -0.001),   # TSSOP-20_4.4x6.5mm_P0.65mm: 20 pads within 0.010 mm
    "C165948": (0, -0.000, -1.575),   # USB_C_Receptacle_HRO_TYPE-C-31-M-12: 16 pads within 0.050 mm; 4 shared-number pads within 0.155 mm
}
# Parts JLCPCB fits whose footprint its library could not give for the check: placed as KiCad has
# them, and to be confirmed on JLCPCB's placement preview before the order is paid.
JLC_UNCHECKED = {
    "C6540056": "DIP-28 socket: JLCPCB's library gave no footprint",
    "C4547376": "Sullins EBC15DCAN (global sourcing): JLCPCB's library gave no footprint",
}

FAB_LAYERS = "F.Cu,In1.Cu,In2.Cu,B.Cu,F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts"
DATED = [(re.compile(r"^%TF\.CreationDate,.*\n", re.M), ""), (re.compile(r"^; #@! TF\.CreationDate,.*\n", re.M), ""),
         (re.compile(r"(G04 Created by KiCad \(PCBNEW [^)]*\)) date [^*]*"), r"\1"),
         (re.compile(r"(; DRILL file KiCad \S+) date \S+"), r"\1"),
         (re.compile(r'\n\s*"CreationDate": "[^"]*",?'), "")]

def assembled():
    """{reference: (supplier number, BOM key)} for every part JLCPCB fits: all with a number, the
    globally sourced slot included."""
    out = {}
    for ref, sym, value, fp, pins, place, bom in PARTS:
        if ref.startswith("TP") or bom == "": continue
        c = (LCSC.get(bom) or SOURCED.get(bom) or (None,))[0]
        if c: out[ref] = (c, bom)
    return out

def rotcheck(cache):
    """Each assembled footprint on the board against JLCPCB's for its part number
    (tools/jlc_rotcheck.py): prints the lines JLC_CORRECTION holds, and any part it could not check."""
    items, board = jlc_rotcheck.board_parts(os.path.join(ROOT, "hardware", NAME, NAME + ".kicad_pcb"),
                                            {ref: v[0] for ref, v in assembled().items()})
    jlc_rotcheck.check(items, cache, PAD_MAP)
    sys.stdout.flush()
    os._exit(0)

def write_fab(out):
    """JLCPCB's files, in fab/ beside the board: Gerbers and drill file from kicad-cli with their
    dates taken out (the same bytes on every run), and the BOM and placement lists in its column names."""
    fab = os.path.join(os.path.dirname(os.path.abspath(out)), "fab")
    os.makedirs(fab, exist_ok=True)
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
    nat = lambda r: (re.match(r"[A-Z]+", r).group(), int(re.search(r"\d+", r).group()))
    fit = assembled()
    groups = {}
    for ref, (c, bom) in fit.items(): groups.setdefault((c, bom), []).append(ref)
    with open(os.path.join(fab, NAME + "-bom.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for (c, bom), refs in sorted(groups.items(), key=lambda kv: nat(sorted(kv[1], key=nat)[0])):
            refs = sorted(refs, key=nat)
            w.writerow([bom, ",".join(refs), rows[refs[0]]["Package"], c])
    with open(os.path.join(fab, NAME + "-cpl.csv"), "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for ref in sorted(fit, key=nat):
            r, c = rows[ref], fit[ref][0]
            if r["Side"] != "top": sys.exit("%s: on the back; the JLCPCB corrections are worked out for the front" % ref)
            if c in JLC_CORRECTION: corr = JLC_CORRECTION[c]
            elif c in JLC_UNCHECKED: corr = (0, 0.0, 0.0)
            else: sys.exit("%s: part %s has no JLCPCB rotation check (run rotcheck)" % (ref, c))
            mx, my, rot = jlc_rotcheck.placement(float(r["PosX"]), float(r["PosY"]), float(r["Rot"]), corr)
            w.writerow([ref, "%.3fmm" % mx, "%.3fmm" % my, "Top", "%g" % rot])
    print("%s: Gerbers, drill, %s-bom.csv (%d lines), %s-cpl.csv (%d parts)" % (fab, NAME, len(groups), NAME, len(fit)))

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
    elif len(a) == 2 and a[0] == "rotcheck": rotcheck(a[1])
    elif len(a) == 2 and a[0] == "fab": write_fab(a[1])
    elif len(a) == 2 and a[0] in ("sch", "pcb", "placed", "bom", "render"):
        if a[0] in ("pcb", "placed"): make_board(a[1], routed=a[0] == "pcb")
        else: {"sch": make_schematic, "bom": make_bom, "render": render}[a[0]](a[1])
    else: sys.exit(__doc__)
