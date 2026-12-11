"""Jezebel sheet "USB and radios": the USB host and its hub, the USB-C device port for the core-bus
bridge, the USB helper (an RP2350B that works with the module absent), FujiNet on the board, and the
second radio (ESP32-C6: Wi-Fi 6, Bluetooth LE, Zigbee, Thread).

A sheet module for tools/make_jezebel.py (see the sheet contract): build(g) adds the parts; the tables
below tell the integrator which nets need pins on the board FPGA, the module and the service controller.

Sources read for this sheet (PDFs in the scratchpad jz-ds folder):
  Microchip USB3320 DS00001792E   pins (table 2-1), REFSEL table 5-10, RVBUS table 5-7, table 8-1 values
  Microchip USB3300 DS00001783C   pin notes (regulator capacitors, ID, EXTVBUS, RBIAS 12k)
  Microchip USB2514B DS00001692C  strap table 5-1, VBUS_DET, RBIAS 12.0k, CRFILT and PLLFILT
  Espressif ESP32-C6-WROOM-1 v1.4 pin table 3-1, strapping pins (table 4-1)
  Raspberry Pi "Hardware design with RP2350"   core regulator parts, crystal circuit, flash and USB_BOOT
  FujiNet FN32ROV 1.7.1, as tools/make_fujinet_sio.py holds it   the whole FujiNet circuit
  ALINX AC7Z020 manual (bank 501 is 1.8 V) and the module pin table (no USB transceiver on the module;
  MIO28 to MIO39 come out on J30)
Pin numbers of parts drawn with KiCad's own symbols (USB3300-EZK, USB2514B, RP2350B, CP2102N, AP2171W,
INA3221, TCA9535, USBLC6-2SC6, W25Q128JVS) are KiCad 10's."""

KEY = "usb"
TITLE = "USB and radios"

# Supplier numbers from the JLCPCB mirror on 2026-12-11 (stock that day in the comment)
LCSC = {
    "USB3300-EZK-TR": "C108383",            # 18,937
    "USB2514B-AEZC-TR": "C16251",           # 12,232
    "RP2350B": "C42415655",                 # 6,617
    "ESP32-WROVER-IE-N16R8": "C701352",     # 1,929
    "ESP32-C6-WROOM-1-N4": "C6034714",      # 650
    "AP2171WG-7": "C110466",                # 91,882
    "USBLC6-2SC6-ES": "C5180249",           # 97,917
    "TYPE-C 16PIN 2MD(073)": "C2765186",    # 1,066,783
    "AF 90 WJDG": "C456018",                # 129,182 (type-A socket, right angle, through hole)
    "X1E0000210129": "C255917",             # 11,012 (24 MHz, 12 pF, 3225)
    "X322512MOB4SI": "C70565",              # 119,641 (12 MHz, 12 pF, 3225)
    "W25Q128JVSIQ": "C97521",               # 69,118
    "PIM201610-3R3MTS00": "C5137211",       # 2,797
    "SN74CBT3245CPWR": "C2871035",          # 589
    "SN74LS07DR": "C371970",                # 4,777
    "CP2102N-A02-GQFN24R": "C969151",       # 10,968 by the FujiNet parts list in this repository
    "UMH3N": "C62892",                      # 32,028
    "XC6220B331MR": "C3040644",             # 20,555 by the FujiNet parts list in this repository
    "DMP2035U-7": "C110499",                # 194,075
    "DMG2302UK-7-ES": "C5224188",           # 61,689
    "TF-01A": "C91145",                     # 90,798
    "MST22D18G2 125": "C2906280",           # 81,383 (DPDT slide switch)
    "TS-1187A-B-A-B": "C318884",            # 393,235
    "INA3221AIRGVR": "C181255",             # 4,031
    "TCA9535PWR": "C130204",                # 7,117
    "SVC1A151M0505": "C52722391",           # 5,582 (150 uF 10 V)
}

UNCONFIRMED = {
    "USB3320C-EZK-TR": "not at JLCPCB (searches for USB3320, USB3320C and six other 1.8 V ULPI transceivers found nothing): bought elsewhere and supplied or hand-fitted",
    "AOTA-B201610S3R3-101-T": "Raspberry Pi's required inductor for the RP2350 core regulator is not at JLCPCB; PIM201610-3R3MTS00 is the same value and size but has no polarity mark and is not validated by Raspberry Pi",
    "X322512MOB4SI": "Raspberry Pi specifies the ABM8-272-T3 (10 pF) with 15 pF and 1k; this stocked 12 MHz crystal is 12 pF, so the capacitor values are not tuned",
    "X1E0000210129": "24 MHz, 12 pF: the 18 pF load capacitors are estimated (2 x (12 - 3) pF), not from a data sheet",
    "SN74CBT3245CPWR": "pin order is the standard '245 order with pin 1 not connected, from memory; data sheet not read. Only 589 in stock",
    "MST22D18G2 125": "pin order of the slide switch not read; drawn as two poles of common, on, off",
    "AF 90 WJDG": "footprint not matched to this exact type-A socket",
    "SVC1A151M0505": "ESR not checked against the port switch's needs",
    "R 20mR": "shunt value estimated for 1 A ports and for the radios",
    "USB2514B unused port": "the root hub's port 4 is disabled by pulling both its lines to 3.3 V (PRT_DIS straps): from memory of the data sheet, not re-read; the hub's supply current is not added to the sheet's +3V3 figure",
    "USB2514B pin 28": "pulled low for NON_REM0 = 0 (all ports removable); how the hub reads the same pin as LOCAL_PWR afterwards in the default configuration is not checked",
    "RP2350B pin functions": "SPI0 on GPIO16-19 and UART0 on GPIO0/1 are from the RP2040's function table, from memory; any pin can be reassigned in firmware",
    "ESP32-WROVER-IE pin names": "pin numbers and nets are the FujiNet board's (FN32ROV 1.7.1, WROVER-E); the GPIO names written on the symbol are from memory of the module's pin table",
    "USB3320 RVBUS": "1k as table 5-7 gives for an OTG-capable port; the host-only row was not read",
    "C values": "decoupling counts at the RP2350B, the hub and the transceivers are typical, not counted from reference designs",
}

# Nets that need pins. The integrator assigns them.
FPGA_SIGNALS = (
    [("USB_DEV_CLK", "3V3", "in", "60 MHz ULPI clock from the device-port transceiver U4015; needs a clock-capable pin"),
     ("USB_DEV_DIR", "3V3", "in", "ULPI"), ("USB_DEV_NXT", "3V3", "in", "ULPI"), ("USB_DEV_STP", "3V3", "out", "ULPI"),
     ("USB_DEV_RESET", "3V3", "out", "transceiver reset, active high; pulled low")]
    + [("USB_DEV_D%d" % i, "3V3", "io", "ULPI data; keep the twelve ULPI pins in one bank") for i in range(8)]
    + [("USB_HID_SCK", "3V3", "out", "SPI to the USB helper U4020 (the FPGA is the master)"),
       ("USB_HID_MOSI", "3V3", "out", "SPI"), ("USB_HID_MISO", "3V3", "in", "SPI"), ("USB_HID_CS", "3V3", "out", "SPI"),
       ("USB_HID_IRQ", "3V3", "in", "the helper has keyboard, mouse or pad data")])

_ULPI_MIO = {"D4": 28, "DIR": 29, "STP": 30, "NXT": 31, "D0": 32, "D1": 33, "D2": 34, "D3": 35, "CLK": 36, "D5": 37, "D6": 38, "D7": 39}
SOM_SIGNALS = (
    [("USB_HOST_%s" % k, "1V8", "io" if k[0] == "D" and k != "DIR" else ("out" if k == "STP" else "in"),
      "PS MIO%d (USB0 ULPI; fixed pin, bank 501 at 1.8 V)" % m) for k, m in sorted(_ULPI_MIO.items(), key=lambda x: x[1])]
    + [("USB_HOST_RESET_N", "1V8", "out", "PS MIO, any free pin of bank 501 (1.8 V); pulled low, so the transceiver stays off with no module")]
    + [("RAD_C6_SDIO_CLK", "3V3", "out", "PL pin, SD1 through EMIO"), ("RAD_C6_SDIO_CMD", "3V3", "io", "PL, EMIO SD1"),
       ("RAD_C6_SDIO_D0", "3V3", "io", "PL, EMIO SD1"), ("RAD_C6_SDIO_D1", "3V3", "io", "PL, EMIO SD1"),
       ("RAD_C6_SDIO_D2", "3V3", "io", "PL, EMIO SD1"), ("RAD_C6_SDIO_D3", "3V3", "io", "PL, EMIO SD1"),
       ("RAD_C6_TXD", "3V3", "in", "PL, EMIO UART: the radio's serial output"),
       ("RAD_C6_RXD", "3V3", "out", "PL, EMIO UART: the radio's serial input"),
       ("RAD_C6_HS", "3V3", "in", "PL: the radio's data-ready line")])

SVC_SIGNALS = [("SVC_SDA", "service bus: U4050 and U4051 (INA3221) and U4052 (TCA9535) sit on it"),
               ("SVC_SCL", "service bus"),
               ("SVC_XINT", "the expander's interrupt output joins the existing open-drain interrupt line of U93")]

RAILS = {"+5V": 4.6, "+3V3": 0.75, "+1V8": 0.06, "+3V3_AON": 0.005}

SVC_ADDRESSES = [("0x42", "U4050 INA3221", "5 V current and voltage of host ports 1, 2 and 3"),
                 ("0x43", "U4051 INA3221", "host port 4, the FujiNet's 5 V feed, the second radio's 3.3 V feed"),
                 ("0x21", "U4052 TCA9535", "five port fault lines, FujiNet switch, both cable-present lines")]

# Supply nets on this sheet that no regulator output pin drives (they come through a shunt, an inductor,
# a connector or a part's own regulator): the integrator adds a power flag for each.
POWER_FLAGS = (["USB_P%d_5V" % i for i in range(1, 5)]
               + ["USB_DEV_VBUS", "USB_RP_1V1", "USB_RP_AVDD", "RAD_FN_VCC", "RAD_FN_USB_5V", "RAD_FN_CP_VDD", "RAD_C6_3V3", "RAD_C6_VBUS"])

README = [
    "## USB and radios (`tools/jezebel_sheets/usb.py`)",
    "",
    "| Block | Parts | Reaches |",
    "| --- | --- | --- |",
    "| USB host | U4001 USB3320C transceiver, root hub U4060 (USB2514B: port 1 the hub U4002, port 2 the cellular socket, port 3 the radio socket, port 4 not used), U4002 USB2514B hub, four type-A ports J4001 to J4004, each with its own AP2171 power switch (1 A), 150 uF and a USBLC6 | the module's processor (USB0, MIO28 to MIO39) |",
    "| USB-C device port J4010 | U4015 USB3300 transceiver | the board FPGA (ULPI, 13 pins): the core-bus bridge of specification section 3.3, as a device core in the FPGA |",
    "| USB helper | U4020 RP2350B, its flash, one type-A port J4020 | the board FPGA over SPI (5 pins), so a keyboard, mouse or pad works with the module absent |",
    "| FujiNet | U4030 ESP32-WROVER-IE with the FujiNet board's own circuit: two 74LS07 buffers, buffer supply switch, card socket, three buttons, three lights, CP2102N and USB-C J4030 | the SIO jack's nets on the Atari core sheet, through an 8-way bus switch U4033 |",
    "| Second radio | U4040 ESP32-C6-WROOM-1, USB-C J4040 on its own USB pins, spare pins on J4041 | the module's fabric (SDIO, serial, one ready line: 9 pins) |",
    "| Monitoring | U4050 and U4051 INA3221, U4052 TCA9535, all on +3V3_AON | the service bus |",
    "",
    "**The host transceiver is a USB3320C, not the USB3300 named in the plan.** The module carries no USB transceiver, "
    "and its processor's USB pins (bank 501) run at 1.8 V; the USB3300's logic is 3.3 V only. The USB3320 takes 1.8 V "
    "logic (data sheet: VDDIO 1.6 to 3.6 V). It is not at JLCPCB, so it is bought elsewhere. The stocked USB3300 is "
    "used where 3.3 V logic exists: the device port on the board FPGA.",
    "",
    "**FujiNet switch SW4030** (two poles). On: the FujiNet's 3.3 V regulator runs and the bus switch joins its eight "
    "lines to the SIO jack's. Off: the regulator stops and the eight lines are open. The audio line is not switched: "
    "it stays joined through 10k and 4.7 uF, and the 5 V sense divider (1k2 and 2k) stays on the jack's +5V/READY pin, "
    "as on a FujiNet that is plugged in and turned off. The buffers and their "
    "supply switch are the FujiNet board's, part for part, so the bus sees what a plugged-in FujiNet presents.",
    "",
    "**Flashing.** FujiNet: USB-C J4030 through the CP2102N with the FujiNet's own reset pair. Second radio: USB-C J4040 "
    "on the ESP32-C6's built-in USB serial port; button SW4040 holds IO9 low for download mode. USB helper: the USB_BOOT "
    "button and port J4020 (a type-A to type-A cable), or the three-pin SWD header J4021.",
    "",
    "**Housekeeping on the helper.** The RP2350B also holds the hub's reset, both radios' enable lines and the second "
    "radio's boot line (each through 1k, so the buttons and the reset pair still work), and reads the port fault lines.",
    "",
    "**Bluetooth** audio, keyboards, mice and pads, Zigbee and Thread are firmware on the two radios. No hardware is "
    "drawn for them beyond the radios themselves. The ESP32 on the FujiNet has classic Bluetooth; the ESP32-C6 has "
    "Bluetooth LE only.",
    "",
    "**Antennas.** U4030 is the -IE module (connector for an outside antenna); U4040 has a board antenna and needs a "
    "copper-free area under and beside its antenna end at the board edge, away from the FPGA and the converters. "
    "Not placed yet.",
    "",
    "**Service bus addresses used here:** " + "; ".join("%s %s (%s)" % a for a in SVC_ADDRESSES) + ". "
    "The port switch (AP2171) reports a fault line only, so port current is measured by 20 mR shunts ahead of the "
    "switches. The helper's own port J4020 has a fault line and no current reading (the two monitors' six channels are used).",
    "",
    "**Not drawn or not verified:** no USB power delivery on either USB-C port (5 V is only sensed); the hub is strapped "
    "for its default configuration and its SMBus is not connected; no battery-charging mode on the host ports; "
    "the antenna areas; every item in this module's UNCONFIRMED table.",
]


# The root hub's four downstream ports (D+, D-)
ROOT_PORTS = [("USB_R1_DP", "USB_R1_DM"), ("CELL_USB_DP", "CELL_USB_DM"), ("CARD_M2E_USB_DP", "CARD_M2E_USB_DM"), ("USB_RH_P4_DP", "USB_RH_P4_DM")]

def build(g):
    part, box = g.part, g.box_symbol
    S = KEY
    AON = "+3V3_AON"
    n = {"R": 4000, "C": 4000, "D": 4000}
    R1206 = "Resistor_SMD:R_1206_3216Metric"
    QFN32 = "Package_DFN_QFN:QFN-32-1EP_5x5mm_P0.5mm_EP3.1x3.1mm"
    SOT235 = "Package_TO_SOT_SMD:SOT-23-5"
    SOT236 = "Package_TO_SOT_SMD:SOT-23-6"
    XTAL = "Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm"
    USBA = "Connector_USB:USB_A_Molex_67643_Horizontal"
    USBC = "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12"

    def r(value, a, b, fp=None):
        part(S, "R%d" % n["R"], "Device:R", value, fp or g.R0603, {"1": a, "2": b}, bom="R " + value); n["R"] += 1
    def c(value, a, b="GND", count=1):
        for _ in range(count):
            part(S, "C%d" % n["C"], "Device:C", value, g.C0805 if "u" in value else g.C0603, {"1": a, "2": b}, bom="C " + value); n["C"] += 1
    def bulk(net):
        part(S, "C%d" % n["C"], "Device:C_Polarized", "150uF 10V", "Capacitor_SMD:CP_Elec_5x5.4", {"1": net, "2": "GND"}, bom="SVC1A151M0505"); n["C"] += 1
    def led(name, a, k):
        part(S, "D%d" % n["D"], "Device:LED", name, "LED_SMD:LED_0603_1608Metric", {"A": a, "K": k}, bom="LED 0603"); n["D"] += 1
    def button(ref, name, net):
        part(S, ref, "Switch:SW_Push", name, "Button_Switch_SMD:SW_SPST_TL3342", {"1": net, "2": "GND"}, bom="TS-1187A-B-A-B")
    def crystal(ref, value, a, b, bom):
        part(S, ref, "Device:Crystal_GND24", value, XTAL, {"1": a, "3": b, "G": "GND"}, bom=bom)
    def guard(ref, dp, dm, vbus):
        part(S, ref, "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6", SOT236,
             {"1": dp, "6": dp, "3": dm, "4": dm, "2": "GND", "5": vbus}, bom="USBLC6-2SC6-ES")
    def usbc(ref, name, vbus, cc1, cc2, dp, dm):
        part(S, ref, "Connector:USB_C_Receptacle_USB2.0_16P", name, USBC,
             {"GND": "GND", "VBUS": vbus, "CC1": cc1, "CC2": cc2, "D+": dp, "D-": dm, "SBU1": None, "SBU2": None, "SHIELD": "GND"},
             bom="TYPE-C 16PIN 2MD(073)")
        r("5k1", cc1, "GND"); r("5k1", cc2, "GND"); c("1uF", vbus)
    def port(sw, jack, grd, name, feed, en, flt, dp, dm):
        """One type-A host port: AP2171 switch (EN high = on, FLG open drain), 150 uF, USBLC6, socket."""
        vb = "USB_%s_VBUS" % name
        part(S, sw, "Power_Management:AP2171W", "AP2171W", SOT235, {"IN": feed, "GND": "GND", "EN": en, "~{FLG}": flt, "OUT": vb}, bom="AP2171WG-7")
        c("1uF", feed); r("100k", en, "GND"); r("10k", "+3V3", flt); bulk(vb); c("100nF", vb)
        guard(grd, dp, dm, vb)
        part(S, jack, "Connector:USB_A", "USB " + name, USBA, {"VBUS": vb, "D-": dm, "D+": dp, "GND": "GND", "Shield": "GND"}, bom="AF 90 WJDG")

    # ------------------------------------------------------------------------------------------
    # USB host: USB3320C transceiver on the module's USB0 (1.8 V ULPI), then a four-port hub.
    # USB3320 (DS00001792E table 2-1): 1 CLKOUT, 2 NXT, 3-7 DATA0-4, 8 REFSEL0, 9 DATA5, 10 DATA6,
    # 11 REFSEL1, 12 N/C, 13 DATA7, 14 REFSEL2, 15 SPK_L, 16 SPK_R, 17 CPEN, 18 DP, 19 DM, 20 VDD33
    # (regulator output, 2.2 uF), 21 VBAT (3.1 to 5.5 V), 22 VBUS through RVBUS, 23 ID (grounded for an
    # A device), 24 RBIAS 8.06k 1 %, 25 XO, 26 REFCLK, 27 RESETB, 28 and 30 VDD18, 29 STP, 31 DIR,
    # 32 VDDIO, pad ground. REFSEL = 111 selects a 24 MHz reference (table 5-10); the transceiver makes
    # the 60 MHz ULPI clock on CLKOUT, as the Zynq's USB needs.
    # ------------------------------------------------------------------------------------------
    names = ["CLKOUT", "NXT", "DATA0", "DATA1", "DATA2", "DATA3", "DATA4", "REFSEL0", "DATA5", "DATA6", "REFSEL1", "NC", "DATA7",
             "REFSEL2", "SPK_L", "SPK_R", "CPEN", "DP", "DM", "VDD33", "VBAT", "VBUS", "ID", "RBIAS", "XO", "REFCLK", "RESETB",
             "VDD18A", "STP", "VDD18B", "DIR", "VDDIO", "GND"]
    phy = box("USB3320C", [(i + 1, nm) for i, nm in enumerate(names)])
    pins = {"CLKOUT": "USB_HOST_CLK", "NXT": "USB_HOST_NXT", "STP": "USB_HOST_STP", "DIR": "USB_HOST_DIR",
            "REFSEL0": "+1V8", "REFSEL1": "+1V8", "REFSEL2": "+1V8", "NC": None, "SPK_L": None, "SPK_R": None, "CPEN": None,
            "DP": "USB_UP_DP", "DM": "USB_UP_DM", "VDD33": "USB_HOST_VDD33", "VBAT": "+5V", "VBUS": "USB_HOST_VBUS_R", "ID": "GND",
            "RBIAS": "USB_HOST_RBIAS", "XO": "USB_HOST_XO", "REFCLK": "USB_HOST_XI", "RESETB": "USB_HOST_RESET_N",
            "VDD18A": "+1V8", "VDD18B": "+1V8", "VDDIO": "+1V8", "GND": "GND"}
    for i in range(8): pins["DATA%d" % i] = "USB_HOST_D%d" % i
    part(S, "U4001", phy, "USB3320C", QFN32, pins, bom="USB3320C-EZK-TR")
    c("2.2uF", "USB_HOST_VDD33"); c("100nF", "+1V8", count=3); c("1uF", "+5V"); c("100nF", "+5V")
    r("8k06", "USB_HOST_RBIAS", "GND"); r("1k", "+5V", "USB_HOST_VBUS_R"); r("10k", "USB_HOST_RESET_N", "GND")
    crystal("Y4001", "24MHz", "USB_HOST_XI", "USB_HOST_XO", "X1E0000210129"); c("18pF", "USB_HOST_XI"); c("18pF", "USB_HOST_XO")

    # Hub: USB2514B in its default configuration (table 5-1: CFG_SEL1 = CFG_SEL0 = 0: straps on, self-powered,
    # each port switched and sensed on its own). NON_REM = 00: all ports removable. VBUS_DET to 3.3 V, as the
    # data sheet says for a host that is always attached. RBIAS 12.0k 1 %. 100 nF on CRFILT and PLLFILT.
    hub = {"VDDA33": "+3V3", "VDD33": "+3V3", "VSS": "GND", "TEST": "GND", "CRFILT": "USB_HUB_CRFILT", "PLLFILT": "USB_HUB_PLLFILT",
           "RBIAS": "USB_HUB_RBIAS", "XTALIN/CLKIN": "USB_HUB_XI", "XTALOUT": "USB_HUB_XO", "RESET_N": "USB_HUB_RESET_N",
           "VBUS_DET": "+3V3", "USBDP_UP": "USB_R1_DP", "USBDM_UP": "USB_R1_DM",
           "SDA/SMBDATA/NON_REM1": "USB_HUB_NR1", "SCL/SMBCLK/CFG_SEL0": "USB_HUB_CS0", "HS_IND/CFG_SEL1": "USB_HUB_CS1",
           "SUSP_IND/LOCAL_PWR/NON_REM0": "USB_HUB_NR0"}
    for i in range(1, 5):
        hub["USBDP_DN%d/PRT_DIS_P%d" % (i, i)] = "USB_P%d_DP" % i; hub["USBDM_DN%d/PRT_DIS_M%d" % (i, i)] = "USB_P%d_DM" % i
        hub["PRTPWR%d/BC_EN%d" % (i, i)] = "USB_P%d_EN" % i; hub["OCS_N%d" % i] = "USB_P%d_FAULT" % i
    part(S, "U4002", "Interface_USB:USB2514B_Bi", "USB2514B", "Package_DFN_QFN:QFN-36-1EP_6x6mm_P0.5mm_EP3.7x3.7mm", hub, bom="USB2514B-AEZC-TR")
    c("100nF", "+3V3", count=6); c("4.7uF", "+3V3"); c("100nF", "USB_HUB_CRFILT"); c("100nF", "USB_HUB_PLLFILT")
    r("12k", "USB_HUB_RBIAS", "GND")
    for net in ("USB_HUB_NR1", "USB_HUB_CS0", "USB_HUB_CS1", "USB_HUB_NR0"): r("100k", net, "GND")
    r("10k", "+3V3", "USB_HUB_RESET_N"); c("100nF", "USB_HUB_RESET_N")
    crystal("Y4002", "24MHz", "USB_HUB_XI", "USB_HUB_XO", "X1E0000210129"); c("18pF", "USB_HUB_XI"); c("18pF", "USB_HUB_XO")
    # Root hub: a second USB2514B between the transceiver and the hub above, strapped the same way, for the two
    # card sockets that are USB devices of the module. Port 1 is the hub above (the three rear sockets and, through
    # its port 4, the front-panel hub), port 2 the cellular socket, port 3 the radio (M.2 key E) socket, port 4 is
    # not used: both its lines to 3.3 V through 10k, which is how the hub is told a port is absent (PRT_DIS straps,
    # as remembered from the data sheet, NOT re-read). The sockets' supplies have their own switches on their own
    # sheets, so the hub's port power outputs are left open and its overcurrent inputs are pulled high.
    root = {"VDDA33": "+3V3", "VDD33": "+3V3", "VSS": "GND", "TEST": "GND", "CRFILT": "USB_RH_CRFILT", "PLLFILT": "USB_RH_PLLFILT",
            "RBIAS": "USB_RH_RBIAS", "XTALIN/CLKIN": "USB_RH_XI", "XTALOUT": "USB_RH_XO", "RESET_N": "USB_HUB_RESET_N",
            "VBUS_DET": "+3V3", "USBDP_UP": "USB_UP_DP", "USBDM_UP": "USB_UP_DM",
            "SDA/SMBDATA/NON_REM1": "USB_RH_NR1", "SCL/SMBCLK/CFG_SEL0": "USB_RH_CS0", "HS_IND/CFG_SEL1": "USB_RH_CS1",
            "SUSP_IND/LOCAL_PWR/NON_REM0": "USB_RH_NR0"}
    for i, (dp, dm) in enumerate(ROOT_PORTS, 1):
        root["USBDP_DN%d/PRT_DIS_P%d" % (i, i)] = dp; root["USBDM_DN%d/PRT_DIS_M%d" % (i, i)] = dm
        root["PRTPWR%d/BC_EN%d" % (i, i)] = None; root["OCS_N%d" % i] = "USB_RH_OCS%d" % i
        r("10k", "+3V3", "USB_RH_OCS%d" % i)
    part(S, "U4060", "Interface_USB:USB2514B_Bi", "USB2514B", "Package_DFN_QFN:QFN-36-1EP_6x6mm_P0.5mm_EP3.7x3.7mm", root, bom="USB2514B-AEZC-TR")
    c("100nF", "+3V3", count=6); c("4.7uF", "+3V3"); c("100nF", "USB_RH_CRFILT"); c("100nF", "USB_RH_PLLFILT")
    r("12k", "USB_RH_RBIAS", "GND")
    for net in ("USB_RH_NR1", "USB_RH_CS0", "USB_RH_CS1", "USB_RH_NR0"): r("100k", net, "GND")
    r("10k", "+3V3", "USB_RH_P4_DP"); r("10k", "+3V3", "USB_RH_P4_DM")
    crystal("Y4060", "24MHz", "USB_RH_XI", "USB_RH_XO", "X1E0000210129"); c("18pF", "USB_RH_XI"); c("18pF", "USB_RH_XO")
    for i in range(1, 5):
        r("20mR", "+5V", "USB_P%d_5V" % i, R1206)
        port("U%d" % (4002 + i), "J%d" % (4000 + i), "U%d" % (4006 + i), "P%d" % i, "USB_P%d_5V" % i,
             "USB_P%d_EN" % i, "USB_P%d_FAULT" % i, "USB_P%d_DP" % i, "USB_P%d_DM" % i)

    # ------------------------------------------------------------------------------------------
    # USB-C device port to a PC: USB3300 transceiver, 3.3 V ULPI to the board FPGA.
    # USB3300 (DS00001783C): REG_EN high runs the two 1.8 V regulators; pins 15 and 26 are joined with
    # 100 nF and 4.7 uF; pin 29 has its own 100 nF and 4.7 uF and is not joined to them. RBIAS 12k 1 %.
    # ID floats (not an OTG port), EXTVBUS is not used, RESET is active high.
    # ------------------------------------------------------------------------------------------
    usbc("J4010", "PC (core bus)", "USB_DEV_VBUS", "USB_DEV_CC1", "USB_DEV_CC2", "USB_DEV_DP", "USB_DEV_DM")
    guard("U4016", "USB_DEV_DP", "USB_DEV_DM", "USB_DEV_VBUS")
    pins = {"GND": "GND", "CPEN": None, "VBUS": "USB_DEV_VBUS", "ID": None, "VDD3.3": "+3V3", "DP": "USB_DEV_DP", "DM": "USB_DEV_DM",
            "RESET": "USB_DEV_RESET", "EXTVBUS": "GND", "NXT": "USB_DEV_NXT", "DIR": "USB_DEV_DIR", "STP": "USB_DEV_STP",
            "CLKOUT": "USB_DEV_CLK", "VDD1.8": "USB_DEV_1V8", "XO": "USB_DEV_XO", "XI": "USB_DEV_XI", "VDDA1.8": "USB_DEV_1V8A",
            "REG_EN": "+3V3", "RBIAS": "USB_DEV_RBIAS"}
    for i in range(8): pins["DATA%d" % i] = "USB_DEV_D%d" % i
    # drawn as our own rectangle with KiCad's pin numbers: KiCad's symbol marks pins 15 and 26 both as supply
    # outputs, and the data sheet joins them
    n33 = ["GND", "GND", "CPEN", "VBUS", "ID", "VDD3.3", "DP", "DM", "RESET", "EXTVBUS", "NXT", "DIR", "STP", "CLKOUT", "VDD1.8", "VDD3.3",
           "DATA7", "DATA6", "DATA5", "DATA4", "DATA3", "DATA2", "DATA1", "DATA0", "VDD3.3", "VDD1.8", "XO", "XI", "VDDA1.8", "VDD3.3",
           "REG_EN", "RBIAS", "GND"]
    part(S, "U4015", box("USB3300", [(i + 1, nm) for i, nm in enumerate(n33)]), "USB3300", QFN32, pins, bom="USB3300-EZK-TR")
    c("100nF", "+3V3", count=4); c("100nF", "USB_DEV_1V8", count=2); c("4.7uF", "USB_DEV_1V8"); c("100nF", "USB_DEV_1V8A"); c("4.7uF", "USB_DEV_1V8A")
    r("12k", "USB_DEV_RBIAS", "GND"); r("10k", "USB_DEV_RESET", "GND")
    crystal("Y4010", "24MHz", "USB_DEV_XI", "USB_DEV_XO", "X1E0000210129"); c("18pF", "USB_DEV_XI"); c("18pF", "USB_DEV_XO")
    r("100k", "USB_DEV_VBUS", "USB_DEV_PRESENT"); r("100k", "USB_DEV_PRESENT", "GND")

    # ------------------------------------------------------------------------------------------
    # USB helper: RP2350B. Its own USB port is a host port for a keyboard, mouse or pad; the board FPGA
    # reads it over SPI. Circuit as "Hardware design with RP2350": core regulator with 3.3 uH and
    # 4.7 uF, VREG_AVDD through 33 ohm and 4.7 uF, 12 MHz crystal with 15 pF and 1k, W25Q128JV flash,
    # USB_BOOT button through 1k on QSPI_SS, 27 ohm in each USB line.
    # ------------------------------------------------------------------------------------------
    gp = {0: "USB_RP_TX", 1: "USB_RP_RX", 2: "USB_HUB_RESET_K", 3: "USB_P5_EN", 4: "USB_P5_FAULT", 5: "RAD_C6_EN_K", 6: "RAD_C6_BOOT_K",
          7: "RAD_FN_EN_K", 8: "RAD_FN_ON", 9: "USB_DEV_PRESENT", 10: "USB_P1_FAULT", 11: "USB_P2_FAULT", 12: "USB_P3_FAULT",
          13: "USB_P4_FAULT", 16: "USB_HID_MOSI", 17: "USB_HID_CS", 18: "USB_HID_SCK", 19: "USB_HID_MISO", 20: "USB_HID_IRQ", 21: "USB_RP_LED"}
    spare = [22, 23, 24, 25, 26, 27, 28, 29]
    for i, k in enumerate(spare): gp[k] = "USB_RP_IO%d" % i
    pins = {"IOVDD": "+3V3", "QSPI_IOVDD": "+3V3", "USB_OTP_VDD": "+3V3", "ADC_AVDD": "+3V3", "DVDD": "USB_RP_1V1", "GND": "GND",
            "VREG_VIN": "+3V3", "VREG_AVDD": "USB_RP_AVDD", "VREG_PGND": "GND", "VREG_LX": "USB_RP_LX", "VREG_FB": "USB_RP_1V1",
            "XIN": "USB_RP_XIN", "XOUT": "USB_RP_XOUT", "SWCLK": "USB_RP_SWCLK", "SWDIO": "USB_RP_SWDIO", "RUN": "USB_RP_RUN",
            "USB_DP": "USB_RP_DP", "USB_DM": "USB_RP_DM", "QSPI_SCLK": "USB_RP_Q_CLK", "QSPI_SD0": "USB_RP_Q_D0", "QSPI_SD1": "USB_RP_Q_D1",
            "QSPI_SD2": "USB_RP_Q_D2", "QSPI_SD3": "USB_RP_Q_D3", "~{QSPI_SS}": "USB_RP_Q_CS"}
    for k in range(48): pins["GPIO%d" % k if k < 40 else "GPIO%d/ADC%d" % (k, k - 40)] = gp.get(k)
    part(S, "U4020", "MCU_RaspberryPi:RP2350B", "RP2350B", "Package_DFN_QFN:QFN-80-1EP_10x10mm_P0.4mm_EP3.4x3.4mm", pins, bom="RP2350B")
    c("100nF", "+3V3", count=10); c("4.7uF", "+3V3"); c("4.7uF", "USB_RP_1V1", count=2); c("100nF", "USB_RP_1V1", count=3)
    r("33R", "+3V3", "USB_RP_AVDD"); c("4.7uF", "USB_RP_AVDD")
    part(S, "L4020", "Device:L", "3.3uH", g.OWN + "L_0806_2016Metric", {"1": "USB_RP_LX", "2": "USB_RP_1V1"}, bom="AOTA-B201610S3R3-101-T")
    crystal("Y4020", "12MHz", "USB_RP_XIN", "USB_RP_XOUT_X", "X322512MOB4SI"); c("15pF", "USB_RP_XIN"); c("15pF", "USB_RP_XOUT_X")
    r("1k", "USB_RP_XOUT", "USB_RP_XOUT_X")
    part(S, "U4021", "Memory_Flash:W25Q128JVS", "W25Q128JVSIQ", "Package_SO:SOIC-8_5.3x5.3mm_P1.27mm",
         {"~{CS}": "USB_RP_Q_CS", "DO/IO_{1}": "USB_RP_Q_D1", "~{WP}/IO_{2}": "USB_RP_Q_D2", "GND": "GND", "DI/IO_{0}": "USB_RP_Q_D0",
          "CLK": "USB_RP_Q_CLK", "~{HOLD}/~{RESET}/IO_{3}": "USB_RP_Q_D3", "VCC": "+3V3"}, bom="W25Q128JVSIQ")
    c("100nF", "+3V3"); r("10k", "+3V3", "USB_RP_Q_CS"); r("1k", "USB_RP_Q_CS", "USB_RP_BOOT"); button("SW4020", "USB BOOT", "USB_RP_BOOT")
    r("10k", "+3V3", "USB_RP_RUN"); button("SW4021", "HELPER RUN", "USB_RP_RUN")
    part(S, "J4021", "Connector_Generic:Conn_01x03", "SWD", "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical",
         {"1": "USB_RP_SWCLK", "2": "GND", "3": "USB_RP_SWDIO"}, bom="header 1x3")
    hp = {"1": "+3V3", "2": "GND", "3": "USB_RP_TX", "4": "USB_RP_RX"}
    for i in range(8): hp[str(5 + i)] = "USB_RP_IO%d" % i
    part(S, "J4022", "Connector_Generic:Conn_02x06_Odd_Even", "Helper I/O", "Connector_PinHeader_2.54mm:PinHeader_2x06_P2.54mm_Vertical", hp, bom="header 2x6")
    r("27R", "USB_RP_DP", "USB_P5_DP"); r("27R", "USB_RP_DM", "USB_P5_DM")
    port("U4022", "J4020", "U4023", "P5", "+5V", "USB_P5_EN", "USB_P5_FAULT", "USB_P5_DP", "USB_P5_DM")
    r("1k", "USB_RP_LED", "USB_RP_LED_A"); led("HELPER", "USB_RP_LED_A", "GND")
    # housekeeping lines: each only pulls low, through 1k, so buttons and the FujiNet's reset pair still work
    r("1k", "USB_HUB_RESET_K", "USB_HUB_RESET_N"); r("1k", "RAD_C6_EN_K", "RAD_C6_EN"); r("1k", "RAD_C6_BOOT_K", "RAD_C6_IO9")
    r("1k", "RAD_FN_EN_K", "RAD_FN_EN")

    # ------------------------------------------------------------------------------------------
    # FujiNet: the FN32ROV 1.7.1 circuit as tools/make_fujinet_sio.py holds it, with the board's own
    # nets in place of its SIO plug. 5 V comes from the board through a shunt, not from the SIO jack
    # or the USB socket. SW4030 runs the regulator and closes the bus switch.
    # ------------------------------------------------------------------------------------------
    F = "RAD_FN_"
    r("20mR", "+5V", F + "VCC", R1206); c("4.7uF", F + "VCC")
    sw = box("SW_DPDT", [(1, "1ON"), (2, "1COM"), (3, "1OFF"), (4, "2OFF"), (5, "2COM"), (6, "2ON")], ref="SW")
    part(S, "SW4030", sw, "FUJINET", g.OWN + "SW_DPDT_MST22D18G2", {"1ON": F + "VCC", "1COM": F + "REG_EN", "1OFF": None,
                                                                   "2ON": "GND", "2COM": F + "BUS_OE", "2OFF": None}, bom="MST22D18G2 125")
    r("10k", F + "REG_EN", "GND"); r("10k", "+5V", F + "BUS_OE")
    r("100k", F + "REG_EN", "RAD_FN_ON"); r("100k", "RAD_FN_ON", "GND")
    part(S, "U4031", "Regulator_Linear:XC6220B331MR", "XC6220B331MR", SOT235,
         {"VIN": F + "VCC", "GND": "GND", "CE": F + "REG_EN", "NC": None, "VOUT": F + "3V3"}, bom="XC6220B331MR")
    c("4.7uF", F + "3V3", count=2)
    wrov = ["GND", "3V3", "EN", "IO36", "IO39", "IO34", "IO35", "IO32", "IO33", "IO25", "IO26", "IO27", "IO14", "IO12", "GND2", "IO13",
            "NC17", "NC18", "NC19", "NC20", "NC21", "NC22", "IO15", "IO2", "IO0", "IO4", "NC27", "NC28", "IO5", "IO18", "IO19", "NC32",
            "IO21", "RXD0", "TXD0", "IO22", "IO23", "GND3", "GND4"]
    esp = {"GND": "GND", "GND2": "GND", "GND3": "GND", "GND4": "GND", "3V3": F + "3V3", "EN": "RAD_FN_EN", "IO36": F + "MCTRL", "IO39": F + "CMD",
           "IO34": F + "BUTTON_B", "IO35": F + "5V_SENSE", "IO32": F + "CKOUT", "IO33": F + "DATOUT", "IO25": F + "AUDIO", "IO26": F + "INT",
           "IO27": F + "CKIN", "IO14": F + "SAFE_RESET", "IO12": None, "IO13": F + "LED3", "IO15": F + "SD_DET", "IO2": F + "LED1", "IO0": F + "IO0",
           "IO4": F + "LED2", "IO5": F + "SD_CS", "IO18": F + "SD_CLK", "IO19": F + "SD_MISO", "IO21": F + "DATIN", "RXD0": F + "USB_TXO",
           "TXD0": F + "USB_RXI", "IO22": F + "PROC", "IO23": F + "SD_MOSI"}
    for nm in wrov:
        if nm.startswith("NC"): esp[nm] = None
    part(S, "U4030", box("ESP32-WROVER-IE", [(i + 1, nm) for i, nm in enumerate(wrov)]), "ESP32-WROVER-IE-N16R8",
         g.OWN + "ESP32-WROVER-E", esp, bom="ESP32-WROVER-IE-N16R8")
    c("4.7uF", "RAD_FN_EN"); r("10k", F + "3V3", "RAD_FN_EN"); r("10k", F + "3V3", F + "IO0"); r("10k", F + "3V3", F + "BUTTON_B")
    r("10k", F + "3V3", F + "SAFE_RESET"); r("10k", F + "3V3", F + "MCTRL"); r("10k", F + "3V3", F + "CMD")
    button("SW4031", "FN A", F + "IO0"); button("SW4032", "FN B", F + "BUTTON_B"); button("SW4033", "FN RESET", F + "SAFE_RESET")
    r("1k2", "READY_+5V", F + "5V_SENSE"); r("2k", F + "5V_SENSE", "GND")
    r("10k", F + "AUDIO_AC", F + "AUDIO"); c("4.7uF", "SIO_AUDIO", F + "AUDIO_AC")
    for name, value, io in (("WIFI", "1k", "LED1"), ("BT", "1k", "LED3"), ("SIO", "1k2", "LED2")):
        led("FN " + name, F + "3V3", F + io + "_K"); r(value, F + io + "_K", F + io)
    part(S, "J4031", "Connector:Micro_SD_Card_Det1", "FUJINET CARD", g.OWN + "microSD_TF-01A",
         {"DAT2": F + "SD_DAT2", "DAT3/CD": F + "SD_CS", "CMD": F + "SD_MOSI", "VDD": F + "3V3", "CLK": F + "SD_CLK", "VSS": "GND",
          "DAT0": F + "SD_MISO", "DAT1": F + "SD_DAT1", "DET": F + "SD_DET", "SHIELD": "GND"}, bom="TF-01A")
    for net in ("SD_MISO", "SD_MOSI", "SD_CS", "SD_DET", "SD_DAT1", "SD_DAT2"): r("10k", F + net, F + "3V3")
    # buffer supply switch and the two open-collector buffers, as the FujiNet board has them
    part(S, "Q4030", "Transistor_FET:Q_PMOS_GSD", "DMP2035U", g.SOT23, {"G": F + "BUF_GATE", "S": F + "VCC", "D": F + "VCC_BUF"}, bom="DMP2035U-7")
    part(S, "Q4031", "Transistor_FET:2N7002", "DMG2302UK", g.SOT23, {"G": F + "BUF_EN", "S": "GND", "D": F + "BUF_GATE"}, bom="DMG2302UK-7-ES")
    r("10k", F + "VCC", F + "BUF_GATE"); r("1k", F + "BUF_EN", F + "3V3"); c("100nF", F + "VCC_BUF", count=2)
    ls07 = box("74LS07", [(1, "1A"), (2, "1Y"), (3, "2A"), (4, "2Y"), (5, "3A"), (6, "3Y"), (7, "GND"), (8, "4Y"), (9, "4A"), (10, "5Y"),
                          (11, "5A"), (12, "6Y"), (13, "6A"), (14, "VCC")])
    part(S, "U4034", ls07, "SN74LS07", g.SOIC14,
         {"1A": F + "B_CMD", "1Y": F + "CMD", "2A": F + "B_MCTL", "2Y": F + "MCTRL", "3A": F + "PROC", "3Y": F + "B_PROC", "GND": "GND",
          "4Y": F + "B_INT", "4A": F + "INT", "5Y": None, "5A": "GND", "6Y": None, "6A": "GND", "VCC": F + "VCC_BUF"}, bom="SN74LS07DR")
    part(S, "U4035", ls07, "SN74LS07", g.SOIC14,
         {"1A": F + "CKIN", "1Y": F + "B_CKIN", "2A": F + "B_CKOUT", "2Y": F + "CKOUT", "3A": F + "DATIN", "3Y": F + "B_DATAIN", "GND": "GND",
          "4Y": F + "DATOUT", "4A": F + "B_DATAOUT", "5Y": None, "5A": "GND", "6Y": None, "6A": "GND", "VCC": F + "VCC_BUF"}, bom="SN74LS07DR")
    r("4k7", F + "B_DATAIN", "READY_+5V"); r("2k", F + "B_MCTL", "GND")
    # the bus switch between the FujiNet's buffers and the SIO jack's nets (the Atari core sheet's names)
    cbt = box("74CBT3245", [(1, "NC"), (2, "A1"), (3, "A2"), (4, "A3"), (5, "A4"), (6, "A5"), (7, "A6"), (8, "A7"), (9, "A8"), (10, "GND"),
                            (11, "B8"), (12, "B7"), (13, "B6"), (14, "B5"), (15, "B4"), (16, "B3"), (17, "B2"), (18, "B1"), (19, "~{OE}"), (20, "VCC")])
    pairs = [("B_CKIN", "C301_2"), ("B_CKOUT", "C302_2"), ("B_DATAIN", "C303_2"), ("B_DATAOUT", "C304_2"), ("B_CMD", "COMMAND"),
             ("B_MCTL", "MOTOR_CONTROL"), ("B_PROC", "PROCEED"), ("B_INT", "INTERRUPT")]
    pins = {"NC": None, "GND": "GND", "VCC": "+5V", "~{OE}": F + "BUS_OE"}
    for i, (a, b) in enumerate(pairs): pins["A%d" % (i + 1)] = F + a; pins["B%d" % (i + 1)] = b
    part(S, "U4033", cbt, "SN74CBT3245C", g.TSSOP20, pins, bom="SN74CBT3245CPWR"); c("100nF", "+5V")
    # the FujiNet's own USB serial port, for flashing and its console
    usbc("J4030", "FUJINET USB", F + "USB_5V", F + "CC1", F + "CC2", F + "USB_DP", F + "USB_DM")
    guard("U4036", F + "USB_DP", F + "USB_DM", F + "USB_5V")
    part(S, "U4032", "Interface_USB:CP2102N-Axx-xQFN24", "CP2102N", "Package_DFN_QFN:QFN-24-1EP_4x4mm_P0.5mm_EP2.6x2.6mm",
         {"1": None, "2": "GND", "3": F + "USB_DP", "4": F + "USB_DM", "5": F + "CP_VDD", "6": F + "CP_VDD", "7": F + "USB_5V",
          "8": F + "CP_VBUS", "9": F + "CP_RESET", "10": None, "11": None, "12": None, "13": None, "14": None, "15": None, "16": None,
          "17": None, "18": None, "19": F + "RTS", "20": F + "USB_RXI", "21": F + "USB_TXO", "22": None, "23": F + "DTR", "24": None,
          "25": "GND"}, bom="CP2102N-A02-GQFN24R")
    c("4.7uF", F + "CP_VDD"); c("100nF", F + "CP_VDD"); c("4.7uF", F + "USB_5V"); c("100nF", F + "USB_5V")
    r("47k5", F + "CP_VBUS", "GND"); r("22k1", F + "CP_VBUS", F + "USB_5V"); r("1k", F + "CP_RESET", F + "CP_VDD")
    part(S, "Q4032", "Transistor_BJT:UMH3N", "UMH3N", "Package_TO_SOT_SMD:SOT-363_SC-70-6",
         {"1": F + "DTR", "2": F + "RTS", "3": "RAD_FN_EN", "4": F + "RTS", "5": F + "DTR", "6": F + "IO0"}, bom="UMH3N")

    # ------------------------------------------------------------------------------------------
    # Second radio: ESP32-C6-WROOM-1 (data sheet v1.4, table 3-1). SDIO slave on IO18 to IO23, UART0 on
    # TXD0/RXD0, USB serial and JTAG on IO12 (D-) and IO13 (D+). IO9 low at reset is download mode;
    # IO8 is pulled high as download mode needs. Its 3.3 V comes through a shunt for the service bus.
    # ------------------------------------------------------------------------------------------
    C6 = "RAD_C6_"
    r("20mR", "+3V3", C6 + "3V3", R1206); c("22uF", C6 + "3V3"); c("100nF", C6 + "3V3")
    c6n = ["GND", "3V3", "EN", "IO4", "IO5", "IO6", "IO7", "IO0", "IO1", "IO8", "IO10", "IO11", "IO12", "IO13", "IO9", "IO18", "IO19", "IO20",
           "IO21", "IO22", "IO23", "NC", "IO15", "RXD0", "TXD0", "IO3", "IO2", "GND2", "EPAD"]
    sp = ["IO0", "IO1", "IO3", "IO4", "IO5", "IO6", "IO7", "IO10", "IO11", "IO15"]
    pins = {"GND": "GND", "GND2": "GND", "EPAD": "GND", "3V3": C6 + "3V3", "EN": C6 + "EN", "NC": None, "IO8": C6 + "IO8", "IO9": C6 + "IO9",
            "IO12": C6 + "USB_DM", "IO13": C6 + "USB_DP", "IO18": C6 + "SDIO_CMD_M", "IO19": C6 + "SDIO_CLK_M", "IO20": C6 + "SDIO_D0_M",
            "IO21": C6 + "SDIO_D1_M", "IO22": C6 + "SDIO_D2_M", "IO23": C6 + "SDIO_D3_M", "RXD0": C6 + "RXD_M", "TXD0": C6 + "TXD_M", "IO2": C6 + "HS_M"}
    for nm in sp: pins[nm] = C6 + nm
    part(S, "U4040", box("ESP32-C6-WROOM-1", [(i + 1, nm) for i, nm in enumerate(c6n)]), "ESP32-C6-WROOM-1-N4",
         g.OWN + "ESP32-C6-WROOM-1", pins, bom="ESP32-C6-WROOM-1-N4")
    r("10k", C6 + "3V3", C6 + "EN"); c("1uF", C6 + "EN"); r("10k", C6 + "3V3", C6 + "IO8"); r("10k", C6 + "3V3", C6 + "IO9")
    button("SW4040", "C6 BOOT", C6 + "IO9"); button("SW4041", "C6 RESET", C6 + "EN")
    for nm in ("SDIO_CMD", "SDIO_CLK", "SDIO_D0", "SDIO_D1", "SDIO_D2", "SDIO_D3", "RXD", "TXD", "HS"):
        r("33R", C6 + nm + "_M", C6 + nm)
    for nm in ("SDIO_CMD", "SDIO_D0", "SDIO_D1", "SDIO_D2", "SDIO_D3"): r("10k", C6 + "3V3", C6 + nm + "_M")
    usbc("J4040", "RADIO USB", C6 + "VBUS", C6 + "CC1", C6 + "CC2", C6 + "USB_DP", C6 + "USB_DM")
    guard("U4041", C6 + "USB_DP", C6 + "USB_DM", C6 + "VBUS")
    r("100k", C6 + "VBUS", C6 + "PRESENT"); r("100k", C6 + "PRESENT", "GND")
    hp = {"1": C6 + "3V3", "2": "GND"}
    for i, nm in enumerate(sp): hp[str(3 + i)] = C6 + nm
    part(S, "J4041", "Connector_Generic:Conn_02x06_Odd_Even", "Radio I/O", "Connector_PinHeader_2.54mm:PinHeader_2x06_P2.54mm_Vertical", hp, bom="header 2x6")

    # ------------------------------------------------------------------------------------------
    # Monitoring for the service controller, on the always-on supply and the service bus.
    # INA3221 address by A0: GND 0x40, VS 0x41 (both used on the Power sheet), SDA 0x42, SCL 0x43.
    # TCA9535 at 0x21 (A0 high). Its interrupt output is open drain and joins U93's line.
    # ------------------------------------------------------------------------------------------
    for u, a0, chans in (("U4050", "SVC_SDA", [("+5V", "USB_P1_5V"), ("+5V", "USB_P2_5V"), ("+5V", "USB_P3_5V")]),
                         ("U4051", "SVC_SCL", [("+5V", "USB_P4_5V"), ("+5V", F + "VCC"), ("+3V3", C6 + "3V3")])):
        pins = {"GND": "GND", "VS": AON, "A0": a0, "SCL": "SVC_SCL", "SDA": "SVC_SDA", "WARNING": None, "CRITICAL": None, "PV": None,
                "TC": None, "VPU": AON, "EP": "GND"}
        for i, (hi, lo) in enumerate(chans): pins["IN+%d" % (i + 1)], pins["IN-%d" % (i + 1)] = hi, lo
        part(S, u, "Power_Management:INA3221", "INA3221", "Package_DFN_QFN:Texas_RGV0016A_VQFN-16-1EP_4x4mm_P0.65mm_EP2.1x2.1mm", pins, bom="INA3221AIRGVR")
        c("100nF", AON)
    pins = {"VCC": AON, "GND": "GND", "A0": AON, "A1": "GND", "A2": "GND", "SCL": "SVC_SCL", "SDA": "SVC_SDA", "~{INT}": "SVC_XINT",
            "P00": "USB_P1_FAULT", "P01": "USB_P2_FAULT", "P02": "USB_P3_FAULT", "P03": "USB_P4_FAULT", "P04": "USB_P5_FAULT",
            "P05": "RAD_FN_ON", "P06": "USB_DEV_PRESENT", "P07": C6 + "PRESENT"}
    for k in range(8): pins["P1%d" % k] = None
    part(S, "U4052", "Interface_Expansion:TCA9535DBR", "TCA9535", g.TSSOP24, pins, bom="TCA9535PWR"); c("100nF", AON)
