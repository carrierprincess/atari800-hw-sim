"""Jezebel sheet module: the headers a PC case plugs into, on the ATX main board.

Front-panel header (power switch, reset switch, power light, drive light), PC speaker header, two front
USB 2.0 headers behind a second hub, the front audio header, and four 4-pin fan headers with their
controllers and supply monitors (the io sheet's fan circuit, moved here).

Every header pinout on this sheet is FROM MEMORY of Intel's Front Panel I/O Connectivity Design Guide
and of the 4-wire fan specification; none was re-read. They are listed in UNCONFIRMED.
"""
KEY = "panel"
TITLE = "Case headers and fans"
BOARD = "main"

LCSC = {
    "A2541WV-2x5P": ("C225520", 7452),
    "470531000": ("C240840", 43660),
    "USB2514B-AEZC-TR": ("C16251", 12232),
    "AP2171WG-7": ("C110466", 91882),
    "SMD1812P110TF/33": ("C21000", 32778),
    "header 1x4": ("C124378", 71550),
}
UNCONFIRMED = {
    "front panel header": "2x5, pin 10 absent: 1 drive light +, 3 drive light -, 5 reset ground, 7 reset, 9 +5 V, 2 power light +, "
                          "4 power light -, 6 power switch, 8 power switch ground. From memory of Intel's front panel guide. The stocked "
                          "header (A2541WV-2x5P) has all ten pins: pin 10 is pulled before fitting",
    "speaker header": "1x4: 1 +5 V, 4 speaker (switched to ground), 2 and 3 unused. From memory",
    "front USB header": "2x5, pin 9 absent: 1 and 2 +5 V, 3 and 4 D-, 5 and 6 D+, 7 and 8 ground, 10 not connected. From memory of "
                        "Intel's front panel guide; pin 9 is pulled before fitting",
    "front audio header": "2x5, pin 8 absent, the HD Audio order: 1 microphone left, 2 analog ground, 3 microphone right, 4 presence "
                          "(low when an HD Audio front panel is plugged in), 5 headphone right, 6 microphone jack sense return, "
                          "7 sense send, 9 headphone left, 10 headphone jack sense return. From memory; pin 8 is pulled before fitting",
    "fan header": "4-pin PC fan order (1 ground, 2 +12 V, 3 tach, 4 PWM) from memory",
    "EMC2101-R-ACZL-TR": "as on the io sheet: reaching the 25 kHz a 4-pin fan expects is unchecked",
}
FPGA_SIGNALS = []
SOM_SIGNALS = []
SVC_SIGNALS = [("SVC_SDA", "service bus: the PANEL stretch"), ("SVC_SCL", "service bus"),
               ("BTN_POWER", "the case's power switch, low when pressed (10k to +3V3_AON, 100 nF): one expander input"),
               ("PANEL_XINT", "this sheet's expander interrupt, open drain; joins SVC_XINT"),
               ("BTN_RESET", "the case's reset switch, in parallel with SW93"), ("SVC_BEEP", "speaker tone")]
RAILS = {"+12V": 3.2, "+5V": 2.3, "+3V3": 0.25, "+3V3_AON": 0.01}      # four fans at their fuses, four front USB ports at 0.5 A, the hub
POWER_FLAGS = ["USB_FH_A_5V", "USB_FH_B_5V"]
FANS = [("CPU fan", "1.1A"), ("Case fan 1", "0.5A"), ("Case fan 2", "0.5A"), ("Case fan 3", "0.5A")]

def build(g):
    part, box = g.part, g.box_symbol
    K, AON = KEY, "+3V3_AON"
    n = {"R": 12001, "C": 12001, "U": 12001, "Q": 12001, "D": 12001, "F": 12001, "J": 12001, "Y": 12001}
    R1206, C1206, SOT235, SOT236 = "Resistor_SMD:R_1206_3216Metric", "Capacitor_SMD:C_1206_3216Metric", "Package_TO_SOT_SMD:SOT-23-5", "Package_TO_SOT_SMD:SOT-23-6"
    def ref(k):
        n[k] += 1
        return "%s%d" % (k, n[k] - 1)
    def r(value, a, b, fp=None, bom=None): part(K, ref("R"), "Device:R", value, fp or g.R0603, {"1": a, "2": b}, bom or "R " + value)
    def c(value, a, b="GND", count=1, fp=None):
        for _ in range(count):
            part(K, ref("C"), "Device:C", value, fp or (g.C0805 if "u" in value else g.C0603), {"1": a, "2": b}, "C " + value)
    def hdr2x5(name, nets, absent):
        pins = {str(i + 1): net for i, net in enumerate(nets)}
        pins[str(absent)] = None
        part(K, ref("J"), "Connector_Generic:Conn_02x05_Odd_Even", name, "Connector_PinHeader_2.54mm:PinHeader_2x05_P2.54mm_Vertical", pins, "A2541WV-2x5P")

    # ---------------------------------------------------------------- front panel
    # The power switch goes to the service controller; the supply starts by itself when no controller holds it
    # off (Power sheet). The power light shows +5V is present; the drive light is the storage sheet's activity line.
    r("330R", "+3V3", "FP_HDD_A"); r("330R", "+5V", "FP_PLED_A")
    part(K, ref("F"), "Device:Polyfuse", "0.5A", "Fuse:Fuse_1812_4532Metric", {"1": "+5V", "2": "FP_5V"}, "MF-MSMF050-2")
    hdr2x5("FRONT PANEL", ["FP_HDD_A", "FP_PLED_A", "STO_SATA_ACTn", "GND", "GND", "BTN_POWER", "BTN_RESET", "GND", "FP_5V", None], 10)
    r("10k", AON, "BTN_POWER"); c("100nF", "BTN_POWER")
    # ---------------------------------------------------------------- speaker
    part(K, ref("J"), "Connector_Generic:Conn_01x04", "SPEAKER", "Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical",
         {"1": "SPK_P", "2": None, "3": None, "4": "SPK_N"}, "header 1x4")
    r("33R", "+5V", "SPK_P"); r("1k", "SVC_BEEP", "SPK_G"); r("100k", "SPK_G", "GND")
    part(K, ref("Q"), "Transistor_FET:2N7002", "2N7002", g.SOT23, {"G": "SPK_G", "S": "GND", "D": "SPK_N"}, "2N7002")
    part(K, ref("D"), "Device:D_Schottky", "SS34", "Diode_SMD:D_SMA", {"A": "SPK_N", "K": "SPK_P"}, "SS34")
    # ---------------------------------------------------------------- front audio (HD Audio order)
    # Headphone and microphone lines go to analog pairs AN2 and AN3 of every slot (the sound card drives and
    # reads them); nothing on the main board drives them today. The sense lines are only labelled.
    hdr2x5("FRONT AUDIO", ["AUD_FP_MIC_L", "GND", "AUD_FP_MIC_R", "AUD_FP_PRESENCEn", "AUD_FP_HP_R", "AUD_FP_SENSE1", "AUD_FP_SENSE_SEND",
                           None, "AUD_FP_HP_L", "AUD_FP_SENSE2"], 8)
    r("10k", AON, "AUD_FP_PRESENCEn")
    # ---------------------------------------------------------------- front USB: a second hub on the first hub's port 4
    # USB2514B as on the USB sheet (default configuration by straps, each port switched and sensed on its own).
    H = "USB_FH_"
    hub = {"VDDA33": "+3V3", "VDD33": "+3V3", "VSS": "GND", "TEST": "GND", "CRFILT": H + "CRFILT", "PLLFILT": H + "PLLFILT",
           "RBIAS": H + "RBIAS", "XTALIN/CLKIN": H + "XI", "XTALOUT": H + "XO", "RESET_N": H + "RESET_N",
           "VBUS_DET": "+3V3", "USBDP_UP": "USB_P4_DP", "USBDM_UP": "USB_P4_DM",
           "SDA/SMBDATA/NON_REM1": H + "NR1", "SCL/SMBCLK/CFG_SEL0": H + "CS0", "HS_IND/CFG_SEL1": H + "CS1", "SUSP_IND/LOCAL_PWR/NON_REM0": H + "NR0"}
    for i in range(1, 5):
        hub["USBDP_DN%d/PRT_DIS_P%d" % (i, i)] = H + "P%d_DP" % i; hub["USBDM_DN%d/PRT_DIS_M%d" % (i, i)] = H + "P%d_DM" % i
        hub["PRTPWR%d/BC_EN%d" % (i, i)] = H + "P%d_EN" % i; hub["OCS_N%d" % i] = H + "P%d_FAULT" % i
    part(K, ref("U"), "Interface_USB:USB2514B_Bi", "USB2514B", "Package_DFN_QFN:QFN-36-1EP_6x6mm_P0.5mm_EP3.7x3.7mm", hub, "USB2514B-AEZC-TR")
    c("100nF", "+3V3", count=6); c("4.7uF", "+3V3"); c("100nF", H + "CRFILT"); c("100nF", H + "PLLFILT"); r("12k", H + "RBIAS", "GND")
    for net in ("NR1", "CS0", "CS1", "NR0"): r("100k", H + net, "GND")
    r("10k", "+3V3", H + "RESET_N"); c("100nF", H + "RESET_N")
    part(K, ref("Y"), "Device:Crystal_GND24", "24MHz", "Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm", {"1": H + "XI", "3": H + "XO", "G": "GND"}, "X1E0000210129")
    c("18pF", H + "XI"); c("18pF", H + "XO")
    for h in (0, 1):
        feed = H + "%s_5V" % "AB"[h]
        r("20mR", "+5V", feed, R1206)
        for i in (2 * h + 1, 2 * h + 2):
            vb = H + "P%d_VBUS" % i
            part(K, ref("U"), "Power_Management:AP2171W", "AP2171W", SOT235,
                 {"IN": feed, "GND": "GND", "EN": H + "P%d_EN" % i, "~{FLG}": H + "P%d_FAULT" % i, "OUT": vb}, "AP2171WG-7")
            c("1uF", feed); r("100k", H + "P%d_EN" % i, "GND"); r("10k", "+3V3", H + "P%d_FAULT" % i)
            part(K, ref("C"), "Device:C_Polarized", "150uF 10V", "Capacitor_SMD:CP_Elec_5x5.4", {"1": vb, "2": "GND"}, "SVC1A151M0505"); c("100nF", vb)
            part(K, ref("U"), "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6", SOT236,
                 {"1": H + "P%d_DP" % i, "6": H + "P%d_DP" % i, "3": H + "P%d_DM" % i, "4": H + "P%d_DM" % i, "2": "GND", "5": vb}, "USBLC6-2SC6-ES")
        a, b = 2 * h + 1, 2 * h + 2
        hdr2x5("FRONT USB %d" % (h + 1), [H + "P%d_VBUS" % a, H + "P%d_VBUS" % b, H + "P%d_DM" % a, H + "P%d_DM" % b,
                                          H + "P%d_DP" % a, H + "P%d_DP" % b, "GND", "GND", None, None], 9)
    # ---------------------------------------------------------------- fans
    # EMC2101 (Microchip data sheet table 2.1, MSOP-8): 1 VDD, 2 DP, 3 DN, 4 FAN (open drain), 5 GND, 6 ALERT/TACH,
    # 7 SMDATA, 8 SMCLK. The -R part reads a strap on pin 6 at power-up: 5.6k is "host load, fan at 100 %" (table
    # 5.1), and it is also the tach line's pull-up. The four share one address (0x4C), so they sit behind a
    # 74HC4052 that the expander (TCA9535, 0x21) steers; a fan with no controller attention runs at full speed.
    pins = {"VCC": AON, "GND": "GND", "A0": AON, "A1": "GND", "A2": "GND", "SCL": "SVC_SCL", "SDA": "SVC_SDA", "~{INT}": "PANEL_XINT",
            "P00": "FAN_SEL0", "P01": "FAN_SEL1", "P02": "AUD_FP_PRESENCEn"}
    for i in range(3, 16): pins["P%d%d" % (i // 8, i % 8)] = None
    part(K, ref("U"), "Interface_Expansion:TCA9535DBR", "TCA9535", g.TSSOP24, pins, "TCA9535PWR"); c("100nF", AON)
    r("100k", "FAN_SEL0", "GND"); r("100k", "FAN_SEL1", "GND")
    mux = box("74HC4052", [(1, "2Y0"), (2, "2Y2"), (3, "2Z"), (4, "2Y3"), (5, "2Y1"), (6, "~{E}"), (7, "VEE"), (8, "GND"),
                           (9, "S1"), (10, "S0"), (11, "1Y3"), (12, "1Y0"), (13, "1Z"), (14, "1Y1"), (15, "1Y2"), (16, "VCC")])
    mp = {"1Z": "SVC_SDA", "2Z": "SVC_SCL", "S0": "FAN_SEL0", "S1": "FAN_SEL1", "~{E}": "GND", "VEE": "GND", "GND": "GND", "VCC": AON}
    for i in range(4): mp["1Y%d" % i], mp["2Y%d" % i] = "FAN%d_SDA" % (i + 1), "FAN%d_SCL" % (i + 1)
    part(K, ref("U"), mux, "74HC4052", "Package_SO:TSSOP-16_4.4x5mm_P0.65mm", mp, "74HC4052PW,118"); c("100nF", AON)
    emc = box("EMC2101", [(1, "VDD"), (2, "DP"), (3, "DN"), (4, "FAN"), (5, "GND"), (6, "ALERT/TACH"), (7, "SMDATA"), (8, "SMCLK")])
    fan = box("FAN_4PIN", [(1, "GND"), (2, "+12V"), (3, "TACH"), (4, "PWM")], ref="J")
    feeds = []
    for i, (name, amps) in enumerate(FANS):
        f = "FAN%d" % (i + 1)
        r("4k7", AON, f + "_SDA"); r("4k7", AON, f + "_SCL")
        part(K, ref("U"), emc, "EMC2101-R", "Package_SO:MSOP-8_3x3mm_P0.65mm",
             {"VDD": AON, "DP": f + "_DP", "DN": f + "_DN", "FAN": f + "_PWM", "GND": "GND", "ALERT/TACH": f + "_TACH",
              "SMDATA": f + "_SDA", "SMCLK": f + "_SCL"}, "EMC2101-R-ACZL-TR")
        c("100nF", AON); r("5k6", AON, f + "_TACH"); r("10k", AON, f + "_PWM"); c("2.2nF", f + "_DP", f + "_DN")
        part(K, ref("Q"), "Transistor_BJT:MMBT3904", "MMBT3904", g.SOT23, {"B": f + "_DP", "C": f + "_DP", "E": f + "_DN"}, "MMBT3904")
        r("100mR", "+12V", f + "_12V_S", R1206, "R 100mR 1206 1%"); feeds.append(("+12V", f + "_12V_S"))
        part(K, ref("F"), "Device:Polyfuse", amps, "Fuse:Fuse_1812_4532Metric", {"1": f + "_12V_S", "2": f + "_12V"},
             "SMD1812P110TF/33" if amps == "1.1A" else "MF-MSMF050-2")
        part(K, ref("J"), fan, name, "Connector_Molex:Molex_KK-254_AE-6410-04A_1x04_P2.54mm_Vertical",
             {"GND": "GND", "+12V": f + "_12V", "TACH": f + "_TACH_H", "PWM": f + "_PWM_H"}, "470531000")
        r("1k", f + "_TACH", f + "_TACH_H"); r("100R", f + "_PWM", f + "_PWM_H"); c("10uF", f + "_12V", fp=C1206)
    # supply monitors on the stretch itself: INA3221 at 0x42 (A0 to SDA) and 0x43 (A0 to SCL)
    feeds += [("+5V", H + "A_5V"), ("+5V", H + "B_5V")]
    for a0, chans in (("SVC_SDA", feeds[:3]), ("SVC_SCL", feeds[3:])):
        p = {"GND": "GND", "VS": AON, "A0": a0, "SCL": "SVC_SCL", "SDA": "SVC_SDA", "WARNING": None, "CRITICAL": None, "PV": None,
             "TC": None, "VPU": AON, "EP": "GND"}
        for k, (hi, lo) in enumerate(chans): p["IN+%d" % (k + 1)], p["IN-%d" % (k + 1)] = hi, lo
        part(K, ref("U"), "Power_Management:INA3221", "INA3221", "Package_DFN_QFN:Texas_RGV0016A_VQFN-16-1EP_4x4mm_P0.65mm_EP2.1x2.1mm", p, "INA3221AIRGVR")
        c("100nF", AON)

README = [
    "**Front panel header** (2x5, pin 10 absent). The case's power switch goes to the service controller (`BTN_POWER`, an input of "
    "U93); the supply starts by itself when no controller holds it off, so a board with blank firmware still powers up. The reset "
    "switch is in parallel with SW93. The power light is fed from +5V; the drive light from the storage sheet's activity line.",
    "**Speaker header** (1x4). The service controller's beeper line switches pin 4 to ground through a 2N7002; pin 1 is +5V through 33 ohm.",
    "**Front USB.** Two 2x5 headers (pin 9 absent), four ports, behind a second USB2514B on the first hub's port 4 (the USB sheet's "
    "fourth type-A socket is not fitted on the main board). Each port has its own AP2171 switch and USBLC6; each header's 5 V has a "
    "20 milliohm shunt read by an INA3221.",
    "**Front audio** (2x5, pin 8 absent, HD Audio order). Headphone left and right and microphone left and right are wired to analog "
    "pairs AN2 and AN3 of all seven slots, for the sound card. **Nothing drives or reads them on the main board today**, and the "
    "sense lines (`AUD_FP_SENSE1`, `AUD_FP_SENSE2`, `AUD_FP_SENSE_SEND`) go nowhere yet. The presence line is read by this sheet's expander.",
    "**Fans.** Four 4-pin headers on +12V (CPU fan with a 1.1 A fuse, three case fans with 0.5 A), each with its own EMC2101, shunt "
    "and resettable fuse; the io sheet's circuit. The 5 V two-pin fan is not carried over.",
    "**USB 3 front header: not drawn.** The compute sockets each bring out one USB 3 port to their own type-A socket; a 19-pin front "
    "header would need a switch or a USB 3 hub, and no stocked 19-pin header was found.",
    "**Every pinout here is from memory**, not from the Intel guide or the fan specification; see the unconfirmed list.",
]
