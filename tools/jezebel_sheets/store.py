"""Jezebel sheet "Storage": two microSD sockets on the board FPGA (one removable at the box edge,
one fixed inside for the system) and one SATA port on a board-FPGA gigabit transceiver lane, each
behind its own power switch, with the service controller reading each supply's voltage, current and
fault line.

Built by tools/make_jezebel.py through build(g); see the sheet contract the integrator keeps.

Sources: TI TPS2051B (pins, 0.5 A limit, 2.7 to 5.5 V in), TI TPS2552/TPS2553 SLVS841G (figure 5-1
DBV pins; table 6.5 current limit against RILIM), TI INA3221 (address table), TI TCA9535 (inputs at
power-on). The SD and SATA connector pin assignments are the standards' as remembered, not read from
the socket makers' drawings; see UNCONFIRMED."""

KEY = "store"
TITLE = "Storage"

# Supplier numbers and stock as the jlcsearch mirror showed them on 2026-12-11.
LCSC = {
    "TF-01A-ZYD9AH1.85":     "C20613191",   # 11,242 in stock; microSD socket
    "XUTS-2218-0127":        "C19193804",   # 6,174; 22-contact SATA socket, surface mount, vertical
    "TPS2051BDBVR":          "C24593",      # 30,878 (as the video sheet lists it)
    "TPS2553DBVR":           "C55266",      # 19,344
    "INA3221AIRGVR":         "C181255",     # already on the Power sheet
    "TCA9535PWR":            "C130204",     # 7,117 (as the USB sheet lists it)
    "SRV05-4":               "C2836319",    # 543,592
}

UNCONFIRMED = {
    "TF-01A-ZYD9AH1.85":     "contact order is the microSD standard's (KiCad symbol Micro_SD_Card_Det1); the socket's drawing was not "
                             "read, including whether its detect switch closes to the shield when a card is in, as the recovery socket assumes",
    "XUTS-2218-0127":        "contact assignment is the SATA standard's from memory (S1 to S7, P1 to P15); the socket's drawing was not read; "
                             "it is listed as vertical, so the drive stands on the board unless a cable or right-angle part replaces it",
    "SATA pair direction":   "host transmit on S2/S3 (A+/A-) and host receive on S6/S5 (B+/B-): from memory of the standard",
    "C 10nF (SATA)":         "the standard's coupling value (12 nF maximum) from memory; 0402 parts are intended",
    "SATA P11":              "device activity, open collector, low when busy; also the staggered spin-up input: from memory",
    "SATA P1-P3":            "left open: 3.3 V is unused by current drives and P3 is the power-disable input on newer ones (from memory)",
    "SATA reference clock":  "150 MHz for the 7-series GTP at 1.5, 3 and 6 Gbit/s is from memory of Xilinx's material, not checked",
    "R 100mR (shunt)":       "our choice: 20 mV at 0.2 A against the INA3221's 163.8 mV range",
    "R 20mR (shunt)":        "our choice: 26 mV at 1.3 A",
    "R 33R (SD series)":     "our choice",
    "R 47k (SD pull-up)":    "inside the SD standard's 10k to 100k as remembered",
    "SRV05-4":               "pin order is KiCad's symbol; capacitance (0.6 pF) is from the stock listing",
    "INA3221 address":       "0x43 (A0 to SCL) is the data sheet's, but every INA3221 address is already used elsewhere on the board",
    "TCA9535 address":       "0x27 (A2, A1, A0 high) collides with the TM1650's range on the main service bus",
}

FPGA_SIGNALS = (
    [("STO_SD%d_%s" % (n, s), "3V3", d, "microSD %d (%s): %s" % (n, w, t))
     for n, w in ((1, "removable"), (2, "fixed"))
     for s, d, t in (("CLK", "out", "clock"), ("CMD", "io", "command"), ("D0", "io", "data 0"), ("D1", "io", "data 1"),
                     ("D2", "io", "data 2"), ("D3", "io", "data 3"), ("CDn", "in", "card detect, low = card in; pulled up"),
                     ("OFF", "out", "high = card supply off (power-cycle a hung card); pulled low"))]
    + [("STO_SATA_LEDn", "3V3", "out", "drive low (open drain) to light the SATA activity light; shares the drive's own activity line"),
       ("STO_SATA_TXP", "GTP", "out", "transceiver lane, transmit +; 10 nF in series on this sheet"),
       ("STO_SATA_TXN", "GTP", "out", "transceiver lane, transmit -"),
       ("STO_SATA_RXP", "GTP", "in", "transceiver lane, receive +; 10 nF in series on this sheet"),
       ("STO_SATA_RXN", "GTP", "in", "transceiver lane, receive -"),
       ("(reference clock)", "GTP", "in", "the lane's quad needs a 150 MHz reference clock pair for SATA; NOT drawn here: no 150 MHz "
        "differential oscillator was found in stock, and the M.2 drive lane on the cards sheet needs its own 100 MHz")])
SOM_SIGNALS = []
SVC_SIGNALS = [("SVC_SDA", "service I2C bus: INA3221 U9010 and TCA9535 U9011"),
               ("SVC_SCL", "service I2C bus: INA3221 U9010 and TCA9535 U9011"),
               ("STO_XINTn", "open drain, low when a fault or presence line changes; may join SVC_XINT")]
RAILS = {"+3V3": 0.45, "+5V": 1.3, "+3V3_AON": 0.002}      # two cards at 0.2 A each (estimate), one 2.5 inch drive at the switch's limit
POWER_FLAGS = ["STO_SD1_VDD", "STO_SD2_VDD"]
ADDRESSES = {"0x43": "U9010 INA3221 (card 1, card 2 and SATA +5 V supplies)",
             "0x27": "U9011 TCA9535 (three supply holds, three fault lines, two card-detect copies)"}

R0603 = "Resistor_SMD:R_0603_1608Metric"
R0402 = "Resistor_SMD:R_0402_1005Metric"
R1206 = "Resistor_SMD:R_1206_3216Metric"
C0402 = "Capacitor_SMD:C_0402_1005Metric"
C0603 = "Capacitor_SMD:C_0603_1608Metric"
C0805 = "Capacitor_SMD:C_0805_2012Metric"
SOT23 = "Package_TO_SOT_SMD:SOT-23"
SOT235 = "Package_TO_SOT_SMD:SOT-23-5"
SOT236 = "Package_TO_SOT_SMD:SOT-23-6"
AON = "+3V3_AON"

SD_LINES = ["CLK", "CMD", "D0", "D1", "D2", "D3"]


def build(g):
    n = {"R": 9001, "C": 9001, "D": 9001, "Q": 9001}
    def nxt(k):
        v = n[k]; n[k] += 1
        return "%s%d" % (k, v)
    def r(value, a, b, fp=R0603, bom=None):
        g.part(KEY, nxt("R"), "Device:R", value, fp, {"1": a, "2": b}, bom or "R " + value)
    def c(value, a, b="GND", fp=None, bom=None):
        g.part(KEY, nxt("C"), "Device:C", value, fp or (C0805 if "u" in value else C0603), {"1": a, "2": b}, bom or "C " + value)
    def hold(en, off_net, exp_net):
        """The switch's enable is pulled up from the always-on rail, so the supply is on with no
        service controller and no FPGA. A 2N7002 pulls it low when its gate is high; the gate is
        pulled low. off_net is the FPGA's line (cards only), exp_net the expander's."""
        r("100k", AON, en)
        for gate in (off_net, exp_net):
            if not gate: continue
            g.part(KEY, nxt("Q"), "Transistor_FET:2N7002", "2N7002", SOT23, {"G": gate, "S": "GND", "D": en}, "2N7002")
            r("100k", gate, "GND")

    # ------------------------------------------------------------------ two microSD sockets
    for i, what in ((1, "CARD (removable)"), (2, "SYSTEM CARD (fixed)")):
        p = "STO_SD%d_" % i
        sw, vdd, en, flt = p + "SW", p + "VDD", p + "EN", p + "FLTn"
        # +3V3 -> TPS2051B -> shunt -> card. The monitor's bus reading is the card's own supply pin.
        g.part(KEY, "U%d" % (9000 + i), "Power_Management:TPS2051CDBV", "TPS2051B", SOT235,
               {"IN": "+3V3", "OUT": sw, "EN": en, "~{FLT}": flt, "GND": "GND"}, "TPS2051BDBVR")
        c("100nF", "+3V3"); c("10uF", sw)
        r("100k", AON, flt)
        hold(en, p + "OFF", p + "HOLD")
        r("100mR", sw, vdd, fp=R1206, bom="R 100mR (shunt)")
        c("10uF", vdd); c("100nF", vdd)
        pins = {"VDD": vdd, "VSS": "GND", "SHIELD": "GND", "DET": p + "CDn",
                "CLK": p + "CLK_C", "CMD": p + "CMD_C", "DAT0": p + "D0_C", "DAT1": p + "D1_C", "DAT2": p + "D2_C", "DAT3/CD": p + "D3_C"}
        g.part(KEY, "J%d" % (9000 + i), "Connector:Micro_SD_Card_Det1", what, g.OWN + "microSD_TF-01A", pins, "TF-01A-ZYD9AH1.85")
        for s in SD_LINES:
            r("33R", p + s, p + s + "_C", fp=R0402, bom="R 33R (SD series)")       # at the FPGA end of the trace
            if s != "CLK": r("47k", vdd, p + s + "_C", bom="R 47k (SD pull-up)")   # to the card's own supply: off with the card
        r("100k", "+3V3", p + "CDn")
        if i == 1:
            # The removable socket is reachable from outside the box: discharge parts on its six lines.
            # VP goes to +3V3 (the FPGA bank's rail), not to the switched card supply, so a line driven
            # high cannot feed a card whose supply is off through these parts.
            for k, grp in enumerate((["CLK", "CMD", "D0", "D1"], ["D2", "D3"])):
                io = {"IO%d" % (j + 1): p + s + "_C" for j, s in enumerate(grp)}
                for j in range(len(grp), 4): io["IO%d" % (j + 1)] = None
                io.update({"VP": "+3V3", "VN": "GND"})
                g.part(KEY, nxt("D"), "Power_Protection:SRV05-4", "SRV05-4", SOT236, io, "SRV05-4")
            c("100nF", "+3V3")

    # ------------------------------------------------------------------ SATA
    sata_pins = [(i, "S%d" % i) for i in range(1, 8)] + [(7 + i, "P%d" % i) for i in range(1, 16)]
    sata = g.box_symbol("SATA_22P", sata_pins, ref="J")
    sw5, v5, en5, flt5 = "STO_SATA_SW", "STO_SATA_5V", "STO_SATA_EN", "STO_SATA_FLTn"
    # TPS2553 (active-high enable, retries by itself): 1 IN, 2 GND, 3 EN, 4 FAULT, 5 ILIM, 6 OUT.
    # 20k on ILIM limits between 1.2 and 1.375 A (data sheet table 6.5).
    tps2553 = g.box_symbol("TPS2553DBV", [(1, "IN"), (2, "GND"), (3, "EN"), (4, "FAULT"), (5, "ILIM"), (6, "OUT")], ref="U")
    g.part(KEY, "U9003", tps2553, "TPS2553", SOT236,
           {"IN": "+5V", "GND": "GND", "EN": en5, "FAULT": flt5, "ILIM": "STO_SATA_ILIM", "OUT": sw5}, "TPS2553DBVR")
    r("20k", "STO_SATA_ILIM", "GND", bom="R 20k 1%")
    c("10uF", "+5V"); c("100nF", "+5V"); c("22uF", sw5)
    r("100k", AON, flt5)
    hold(en5, None, "STO_SATA_HOLD")
    r("20mR", sw5, v5, fp=R1206, bom="R 20mR (shunt)")
    c("22uF", v5); c("100nF", v5)
    pins = {"S1": "GND", "S4": "GND", "S7": "GND",
            "S2": "STO_SATA_TXP_C", "S3": "STO_SATA_TXN_C",          # A pair: host transmits
            "S6": "STO_SATA_RXP_C", "S5": "STO_SATA_RXN_C",          # B pair: host receives
            "P1": None, "P2": None, "P3": None,                      # 3.3 V contacts: not supplied
            "P4": "GND", "P5": "GND", "P6": "GND",
            "P7": v5, "P8": v5, "P9": v5,
            "P10": "GND", "P11": "STO_SATA_ACTn", "P12": "GND",
            "P13": None, "P14": None, "P15": None}                   # 12 V contacts: not supplied
    g.part(KEY, "J9003", sata, "SATA", g.OWN + "SATA_22P_XUTS-2218-0127", pins, "XUTS-2218-0127")
    for s in ("TXP", "TXN", "RXP", "RXN"):
        c("10nF", "STO_SATA_" + s, "STO_SATA_%s_C" % s, fp=C0402, bom="C 10nF (SATA)")
    # Activity light: lit when the drive pulls P11 low or the FPGA pulls its own line low.
    g.part(KEY, nxt("D"), "Device:LED", "SATA", "LED_SMD:LED_0603_1608Metric", {"A": "STO_SATA_LED_A", "K": "STO_SATA_ACTn"}, "LED 0603")
    r("1k", "+3V3", "STO_SATA_LED_A")
    r("100R", "STO_SATA_LEDn", "STO_SATA_ACTn")

    # ------------------------------------------------------------------ what the service controller reads
    pins = {"GND": "GND", "VS": AON, "VPU": AON, "A0": "SVC_SCL", "SCL": "SVC_SCL", "SDA": "SVC_SDA",
            "WARNING": None, "CRITICAL": None, "PV": None, "TC": None, "EP": "GND",
            "IN+1": "STO_SD1_SW", "IN-1": "STO_SD1_VDD", "IN+2": "STO_SD2_SW", "IN-2": "STO_SD2_VDD", "IN+3": sw5, "IN-3": v5}
    g.part(KEY, "U9010", "Power_Management:INA3221", "INA3221",
           "Package_DFN_QFN:Texas_RGV0016A_VQFN-16-1EP_4x4mm_P0.65mm_EP2.1x2.1mm", pins, "INA3221AIRGVR")
    c("100nF", AON)
    pins = {"VCC": AON, "GND": "GND", "SCL": "SVC_SCL", "SDA": "SVC_SDA", "A0": AON, "A1": AON, "A2": AON, "~{INT}": "STO_XINTn",
            "P00": "STO_SD1_HOLD", "P01": "STO_SD2_HOLD", "P02": "STO_SATA_HOLD",
            "P03": "STO_SD1_FLTn", "P04": "STO_SD2_FLTn", "P05": flt5,
            "P06": "STO_SD1_CDn", "P07": "STO_SD2_CDn"}
    for k in range(8): pins["P1%d" % k] = None
    g.part(KEY, "U9011", "Interface_Expansion:TCA9535PWR", "TCA9535", "Package_SO:TSSOP-24_4.4x7.8mm_P0.65mm", pins, "TCA9535PWR")
    c("100nF", AON)
    r("10k", AON, "STO_XINTn")


README = [
    "### Storage",
    "",
    "Local storage that works with the Zynq module absent: everything here hangs off the board FPGA.",
    "",
    "| Part | What | Goes to |",
    "| --- | --- | --- |",
    "| J9001 microSD, removable, at the box edge | 4-bit SD mode at 3.3 V, card detect, two SRV05-4 discharge parts on its six lines | board FPGA, 8 pins |",
    "| J9002 microSD, fixed inside, for the system | the same without the discharge parts | board FPGA, 8 pins |",
    "| J9003 SATA, 22 contacts (data and power) | 10 nF in series with all four data lines; +5 V through a TPS2553 limited to 1.2 to 1.375 A; activity light | one board-FPGA transceiver lane, plus 1 pin for the light |",
    "| U9010 INA3221, U9011 TCA9535, on +3V3_AON | voltage and current of each card's 3.3 V and the drive's +5 V; three fault lines; three supply holds; a copy of each card-detect line | service bus |",
    "",
    "- **Each card has its own supply switch** (TPS2051B, 0.5 A limit, fault line). A shorted card trips its own switch and "
    "cannot hold +3V3 down; the fault line and the current reading show it. Nothing retries, hides or reports it otherwise.",
    "- **Supplies are on with no controller and no FPGA.** Each enable is pulled up from +3V3_AON. The service controller "
    "can hold any of the three off through the expander, and the FPGA can switch each card's supply off with its own line "
    "(`STO_SDn_OFF`, pulled low) to power-cycle a hung card. The FPGA has no line for the drive's supply.",
    "- **The card lines are pulled up to the card's own switched supply**, 33 ohm in series at the FPGA end. With a card's "
    "supply off the FPGA must stop driving that card's lines high, or it feeds the card through the card's own input "
    "diodes; nothing on the board prevents that.",
    "- **Signalling is 3.3 V only**, so cards run at up to 50 MHz (25 MB/s); the 1.8 V modes above that are not possible on "
    "this circuit.",
    "- **SATA power:** only +5 V is supplied, enough for 2.5 inch drives and solid-state drives. **+12 V is not provided, so "
    "3.5 inch drives do not run from this socket.** The 3.3 V contacts are left open.",
    "- **SATA reference clock is not drawn.** The lane's transceiver quad needs a 150 MHz differential clock; no such "
    "oscillator was found in stock (a 125 MHz LVDS one is, C5173622, which does not reach the SATA rates by my arithmetic). "
    "A clock generator that makes both this and the M.2 lane's 100 MHz (CDCI6214, C469901, is stocked) is the likely answer; "
    "the integrator decides.",
    "- **Activity light:** lit by the drive's own activity contact (P11) or by the FPGA pulling `STO_SATA_LEDn` low.",
    "- **Card detect** is pulled up to +3V3, so the expander's copy is meaningful only while +3V3 is up.",
    "",
    "Board FPGA: 17 ordinary pins at 3.3 V (8 per card, 1 for the light) and one transceiver lane (4 pins) with its "
    "reference clock. Module: none. Service bus addresses asked for: 0x43 (INA3221) and 0x27 (TCA9535); both collide with "
    "parts on other sheets, so this sheet belongs on a switched segment of the service bus or must be re-addressed.",
    "",
    "Open: both socket drawings unread (contact order from the standards); the SATA socket is a vertical part; footprints "
    "`jezebel:SATA_22P_XUTS-2218-0127` to be drawn (`jezebel:microSD_TF-01A` is shared with the recovery socket, which uses "
    "a different TF-01A listing); shunt, series and pull-up values are our choices; no eMMC and no CompactFlash here "
    "(CompactFlash is a port plug in the specification).",
]
