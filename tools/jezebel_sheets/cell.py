"""Jezebel sheet "Cellular": an M.2 key B socket wired for a 4G LTE card, a nano-SIM holder, the
card's own 3.3 V supply sized for transmit peaks, and the monitoring the service controller reads.

The cellular radio is a bought, approved card; nothing on this sheet is a radio design. The card
talks USB 2.0 only: the socket's PCI Express, USB 3 and SATA pairs are left unconnected.

Built by tools/make_jezebel.py through build(g); see the sheet contract the integrator keeps.

Sources:
- Socket pin numbers: KiCad 10's Connector:Bus_M.2_Socket_B, which cites the PCI Express M.2
  Electromechanical Specification rev 1.0, page 154 (socket 2, key B).
- AP62300 (Diodes DS, TSOT26 pin table, Table 1 component selections for 3.3 V).
- SMN-303 nano-SIM holder drawing (XunPu, via LCSC C266888): contact table and detect switch.
- INA3221, TCA9535 and SRV05-4 pin numbers are KiCad 10's symbols."""

KEY = "cell"
TITLE = "Cellular"

# Supplier numbers and stock as the jlcsearch mirror showed them on 2026-12-11.
LCSC = {
    "2199230-3":            ("C590859", 6509),      # TE M.2 socket, key B, 4.2 mm
    "SMN-303":              ("C266888", 72033),     # nano-SIM holder, push-push, with detect switch
    "AP62300WU-7":          ("C1880390", 1573),     # 3 A buck, TSOT26
    "FXL0630-3R3-M":        ("C167219", 79006),     # 3.3 uH, 8.5 A, 22 mR
    "T520B227M006ATE025":   ("C212684", 2006),      # 220 uF 6.3 V polymer tantalum, 25 mR
    "SRV05-4":              ("C2836319", 543592),   # four-line discharge array
    "INA3221AIRGVR":        ("C181255", 4031),
    "TCA9535PWR":           ("C130204", 7117),
    "2N7002":               ("C8545", 5125658),
}

UNCONFIRMED = {
    "M.2 key B pin use":     "pin numbers are the specification's (through KiCad's symbol); which card pins carry "
                             "W_DISABLE2# (26), WoWWAN# (23), DPR (25) and audio (20, 22, 24, 28) is from memory of the "
                             "specification and of Quectel's card manuals, and varies by card",
    "card logic levels":     "RESET# and FULL_CARD_POWER_OFF# taken as 1.8 V inputs and W_DISABLE# as 3.3 V tolerant, from "
                             "memory of the M.2 specification; no card's manual was read",
    "FCPO divider":          "8k2 over 10k from the card supply gives 1.81 V unloaded; the card's own pull-down on this pin "
                             "(value differs by card) lowers it; calculated, not measured",
    "SIM passives":          "22R in series, 33 pF on reset, clock and data, 100 nF on the SIM supply, 15k data pull-up: "
                             "as remembered from modem makers' reference designs, not read today",
    "SIM detect polarity":   "SMN-303's switch shorts CD to ground with no card and opens when one is in (its drawing); "
                             "the line relies on the card's own pull-up and most cards take high as present, but the "
                             "polarity is a card setting",
    "SMN-303 VPP (C6)":      "left unconnected",
    "bulk capacitance":      "2 x 220 uF plus small ceramics at the socket: modem makers ask for a few hundred uF; the "
                             "figure for any one card was not read",
    "R 10mR (shunt)":        "chosen for 25 mV at 2.5 A against the INA3221's 163.8 mV range (range from memory)",
    "AP62300 at 5 V in":     "Table 1's 3.3 V values are for 12 V in; duty cycle at 5 V in is about 68 %, inside the part's "
                             "range as far as its data sheet states, not bench-checked. C6 220 nF is inside Table 1's range",
    "INA3221 alerts":        "CRITICAL and PV are open drain with their limits set by firmware; until it sets them the "
                             "fault line means nothing",
    "service addresses":     "0x43 (INA3221) and 0x21 (TCA9535) are already claimed by other sheets; the integrator "
                             "re-addresses or puts this sheet behind a segment switch",
    "user-bus address":      "0x20 for the working-side TCA9535 assumes nothing else on IO_I2C uses it (the io sheet's map "
                             "shows it free)",
    "2199230-3 footprint":   "jezebel:M2_B_2199230-3 is still to be drawn; card length (3042 or 3052) and the standoff "
                             "are layout choices",
}

# Zero board-FPGA pins and zero new module pins: control is two I2C expanders, data is USB.
FPGA_SIGNALS = []
SOM_SIGNALS = []
SVC_SIGNALS = [("SVC_SDA", "service I2C bus: INA3221 and TCA9535 of this sheet"),
               ("SVC_SCL", "service I2C bus clock"),
               ("SVC_XINT", "shared open-drain interrupt line: this sheet's service expander joins it")]

# Nets this sheet leaves for another sheet to join (not drawn here):
#   CELL_USB_DP / CELL_USB_DM  the card's USB 2.0 pair; it needs a host port, and the usb sheet's
#                              four-port hub is full, so a larger or second hub is needed there.
#   IO_I2C_SDA / IO_I2C_SCL    the io sheet's user I2C bus (already requested from the board FPGA).
NEEDS = [("CELL_USB_DP", "USB 2.0 host port, D+ (none is free: the usb sheet's hub has four ports, all used)"),
         ("CELL_USB_DM", "USB 2.0 host port, D-")]

# Estimated amps: the card's supply is sized for 2.5 A peaks at 3.3 V, about 1.9 A from +5V at
# 88 % efficiency; average while connected is far lower. Not measured.
RAILS = {"+5V": 1.9, "+3V3": 0.001, "+3V3_AON": 0.002}

POWER_FLAGS = ["CELL_5V_IN", "CELL_3V3"]

ADDRESSES = {"0x43": "U10010 INA3221 (service bus): +5V into the card supply, the card's 3.3 V, the SIM supply's voltage",
             "0x21": "U10011 TCA9535 (service bus): supply enable, fault and power-valid lines, CONFIG_0 to CONFIG_3",
             "0x20 (user bus IO_I2C)": "U10012 TCA9535: card power-off, reset, radio disable lines, status and wake inputs"}

README = [
    "### Cellular (sheet `cell`)\n",
    "A socket for a bought 4G LTE card, its SIM holder and its supply. The card is the radio and carries its own "
    "approvals; the owner fits the card that suits their country and carrier.\n",
    "| Block | Parts | Notes |",
    "| --- | --- | --- |",
    "| Card socket | J10001, M.2 key B (C590859) | USB 2.0, SIM lines, power-off, reset, radio disable, status light, CONFIG pins. "
    "The PCI Express, USB 3 and SATA pairs are not connected. |",
    "| SIM | J10002 SMN-303 nano-SIM holder (C266888), U10003 SRV05-4 | 22R in series, 33 pF and 100 nF, discharge array on the "
    "holder side; the holder's detect switch goes to the card's SIM-detect pin. |",
    "| Supply | U10001 AP62300 (C1880390), L10001 3.3 uH, 2 x 220 uF polymer at the socket | 3.3 V for 2.5 A peaks from +5V. "
    "Off until the service controller turns it on (enable pulled low). |",
    "| Service side, on +3V3_AON | U10010 INA3221 at 0x43, U10011 TCA9535 at 0x21 | Reads +5V in (current and voltage), the card's "
    "3.3 V (current and voltage) and the SIM supply's voltage. The monitor's CRITICAL and power-valid outputs are the fault "
    "lines. CONFIG_0 to CONFIG_3 are read here, so the controller can tell which kind of card is fitted before powering it. |",
    "| Working side, on +3V3 | U10012 TCA9535 at 0x20 on the io sheet's user bus (IO_I2C_SDA, IO_I2C_SCL) | Card power-off, reset, "
    "radio disable 1 and 2 (each through a 2N7002, so the card pins are only ever pulled low), and the status-light and wake "
    "lines as inputs. With the bus idle every line rests released: a powered card runs. |",
    "| Card audio | J10003, 1x6 header | The card's four audio pins (1.8 V) and ground, unbuffered. |",
    "",
    "- **USB is not joined.** The card's pair is on `CELL_USB_DP` and `CELL_USB_DM`. It needs a USB 2.0 host port, and the "
    "usb sheet's four-port hub has none free: that sheet needs a larger hub or a second one.",
    "- **Board-FPGA pins used: 0. Module pins used: 0** (the user I2C bus already exists on the io sheet).",
    "- **With the service controller absent the card stays off.** A radio that transmits should not start by itself.",
    "- **Antennas** plug into the card (u.FL). The layout needs two panel SMA positions near the socket for u.FL-to-SMA "
    "pigtails (main and diversity; a third if the card's GNSS is used), and room for a 30 x 42 or 30 x 52 mm card with its "
    "standoff. Nothing for them is on the schematic.",
    "- **Not drawn:** a USB host port for the card; a level shifter to read SIM-detect or the card's 1.8 V audio pins; "
    "the card's USB 3 or PCI Express lanes; a second SIM.",
    "- **Not verified:** see this sheet's entries in the unconfirmed list (card logic levels, SIM passives, detect polarity, "
    "the supply at 5 V in).",
]


def build(g):
    part = g.part
    S = KEY
    AON = "+3V3_AON"
    V = "CELL_3V3"
    n = {"R": 10001, "C": 10001, "Q": 10001, "D": 10001}
    SOT23 = "Package_TO_SOT_SMD:SOT-23"
    SOT236 = "Package_TO_SOT_SMD:SOT-23-6"
    R0402 = "Resistor_SMD:R_0402_1005Metric"
    R1206 = "Resistor_SMD:R_1206_3216Metric"
    QFN16 = "Package_DFN_QFN:Texas_RGV0016A_VQFN-16-1EP_4x4mm_P0.65mm_EP2.1x2.1mm"

    def r(value, a, b, fp=None, bom=None):
        part(S, "R%d" % n["R"], "Device:R", value, fp or g.R0603, {"1": a, "2": b}, bom=bom or "R " + value); n["R"] += 1
    def c(value, a, b="GND", count=1):
        for _ in range(count):
            part(S, "C%d" % n["C"], "Device:C", value, g.C0805 if "u" in value else g.C0603, {"1": a, "2": b}, bom="C " + value)
            n["C"] += 1
    def pull_low(gate, drain):
        """An expander pin (high = asserted) pulls a card pin low through a 2N7002; the gate rests low."""
        part(S, "Q%d" % n["Q"], "Transistor_FET:2N7002", "2N7002", SOT23, {"G": gate, "S": "GND", "D": drain}, bom="2N7002")
        n["Q"] += 1
        r("100k", gate, "GND")

    # ------------------------------------------------------------------------------------------
    # The card's supply: +5V -> 10 mR shunt -> AP62300 -> 10 mR shunt -> CELL_3V3 at the socket.
    # AP62300 TSOT26 (data sheet pin table): 1 GND, 2 SW, 3 VIN, 4 FB, 5 EN, 6 BST.
    # Table 1, 3.3 V: R1 31.6k, R2 10k, L 3.3 uH, C1 10 uF, C2 2 x 22 uF, C6 100 to 330 nF.
    # EN has a 1.2 V threshold; CELL_EN comes from the service expander and rests low (off).
    # Feedback is taken ahead of the output shunt, so the socket sees 3.3 V less 25 mV at 2.5 A.
    # ------------------------------------------------------------------------------------------
    r("10mR", "+5V", "CELL_5V_IN", R1206, bom="R 10mR 1206")
    part(S, "U10001", "Regulator_Switching:AP62300WU", "AP62300", "Package_TO_SOT_SMD:TSOT-23-6",
         {"GND": "GND", "SW": "CELL_SW", "IN": "CELL_5V_IN", "FB": "CELL_FB", "EN": "CELL_EN", "BST": "CELL_BST"}, bom="AP62300WU-7")
    c("10uF", "CELL_5V_IN"); c("100nF", "CELL_5V_IN")
    c("220nF", "CELL_BST", "CELL_SW")
    part(S, "L10001", "Device:L", "3.3uH", g.OWN + "L_FXL0630", {"1": "CELL_SW", "2": "CELL_3V3_REG"}, bom="FXL0630-3R3-M")
    r("31k6", "CELL_3V3_REG", "CELL_FB"); r("10k", "CELL_FB", "GND")
    c("22uF", "CELL_3V3_REG", count=2)
    r("100k", "CELL_EN", "GND")
    r("10mR", "CELL_3V3_REG", V, R1206, bom="R 10mR 1206")
    # at the socket: the reservoir for transmit bursts, then small ceramics
    for _ in range(2):
        part(S, "C%d" % n["C"], "Device:C_Polarized", "220uF", "Capacitor_Tantalum_SMD:CP_EIA-3528-21_Kemet-B",
             {"1": V, "2": "GND"}, bom="T520B227M006ATE025"); n["C"] += 1
    c("1uF", V); c("100nF", V); c("33pF", V); c("10pF", V)

    # ------------------------------------------------------------------------------------------
    # The socket. Names are KiCad's Bus_M.2_Socket_B (PCI Express M.2 specification, socket 2 key B).
    #   6 FULL_CARD_POWER_OFF#   7 USB_D+   8 W_DISABLE1#   9 USB_D-   10 LED1#
    #   20, 22, 24, 28 audio on most cards   23 WoWWAN#   25 DPR   26 W_DISABLE2#
    #   30 UIM-RESET  32 UIM-CLK  34 UIM-DATA  36 UIM-PWR  66 SIM detect  67 RESET#
    #   21, 69, 75, 1 CONFIG_0 to CONFIG_3   2, 4, 70, 72, 74 3.3 V
    # ------------------------------------------------------------------------------------------
    m = {"3.3V": V, "GND": "GND", "NC": None,
         "CONFIG_0": "CELL_CFG0", "CONFIG_1": "CELL_CFG1", "CONFIG_2": "CELL_CFG2", "CONFIG_3": "CELL_CFG3",
         "~{FULL_CARD_POWER_OFF}": "CELL_FCPOn", "~{RESET}": "CELL_RESETn", "~{W_DISABLE1}": "CELL_WDIS1n",
         "USB_D+": "CELL_USB_DP", "USB_D-": "CELL_USB_DM",
         "GPIO_9/DAS/~{DSS}/~{LED1}": "CELL_LEDn",
         "GPIO_5": "CELL_AUD_20", "GPIO_6": "CELL_AUD_22", "GPIO_7": "CELL_AUD_24", "GPIO_8": "CELL_AUD_28",
         "GPIO_10": "CELL_WDIS2n", "GPIO_11": "CELL_WAKEn", "DPR": None,
         "UIM-RESET": "CELL_UIM_RST", "UIM-CLK": "CELL_UIM_CLK", "UIM-DATA": "CELL_UIM_IO", "UIM-PWR": "CELL_UIM_PWR",
         "SIM_DETECT": "CELL_SIM_DET",
         # not used by a USB 2.0 cellular card: left unconnected
         "PERn1/USB3.0-Rx-/SSIC-RxN": None, "PERp1/USB3.0-Rx+/SSIC-RxP": None,
         "PETn1/USB3.0-Tx-/SSIC-TxN": None, "PETp1/USB3.0-Tx+/SSIC-TxP": None,
         "PERn0/SATA-B+": None, "PERp0/SATA-B-": None, "PETn0/SATA-A-": None, "PETp0/SATA-A+": None,
         "~{PERST}": None, "~{CLKREQ}": None, "~{PEWAKE}": None, "REFCLKn": None, "REFCLKp": None,
         "DEVSLP": None, "SUSCLK": None,
         "GPIO_0": None, "GPIO_1": None, "GPIO_2": None, "GPIO_3": None, "GPIO_4": None,
         "ANTCTL0": None, "ANTCTL1": None, "ANTCTL2": None, "ANTCTL3": None, "COEX1": None, "COEX2": None, "COEX3": None}
    part(S, "J10001", "Connector:Bus_M.2_Socket_B", "M.2 key B, cellular", g.OWN + "M2_B_2199230-3", m, bom="2199230-3")

    # CONFIG pins are grounded or open on the card; read by the service side with the card unpowered
    for i in range(4): r("100k", AON, "CELL_CFG%d" % i)
    # FULL_CARD_POWER_OFF#: high (1.8 V, from the card's own supply) = on; the FET pulls it low = off
    r("8k2", V, "CELL_FCPOn"); r("10k", "CELL_FCPOn", "GND")
    pull_low("CELL_OFF", "CELL_FCPOn")
    pull_low("CELL_RST", "CELL_RESETn")          # the card pulls RESET# up itself
    pull_low("CELL_RFOFF1", "CELL_WDIS1n"); r("100k", V, "CELL_WDIS1n")
    pull_low("CELL_RFOFF2", "CELL_WDIS2n"); r("100k", V, "CELL_WDIS2n")
    r("100k", "+3V3", "CELL_WAKEn")              # open drain from the card
    # status light: the card sinks LED1#
    r("1k", V, "CELL_LED_A")
    part(S, "D%d" % n["D"], "Device:LED", "Cellular", "LED_SMD:LED_0603_1608Metric", {"A": "CELL_LED_A", "K": "CELL_LEDn"}, bom="LED 0603")
    n["D"] += 1
    part(S, "J10003", "Connector_Generic:Conn_01x06", "Card audio 1V8", "Connector_PinHeader_2.54mm:PinHeader_1x06_P2.54mm_Vertical",
         {"1": "CELL_AUD_20", "2": "CELL_AUD_22", "3": "CELL_AUD_24", "4": "CELL_AUD_28", "5": "GND", "6": "GND"}, bom="header 1x6")

    # ------------------------------------------------------------------------------------------
    # SIM holder SMN-303 (its drawing): C1 VCC, C2 RST, C3 CLK, CD detect switch, C5 GND, C6 VPP,
    # C7 I/O. The switch shorts CD to ground with no card and opens when a card is in.
    # ------------------------------------------------------------------------------------------
    sim = g.box_symbol("SMN-303", [("C1", "VCC"), ("C2", "RST"), ("C3", "CLK"), ("CD", "DETECT"),
                                   ("C5", "GND"), ("C6", "VPP"), ("C7", "I/O"), ("SH", "SHELL")], ref="J")
    part(S, "J10002", sim, "nano-SIM", g.OWN + "SIM_SMN-303",
         {"VCC": "CELL_UIM_PWR", "RST": "CELL_SIM_RST", "CLK": "CELL_SIM_CLK", "DETECT": "CELL_SIM_DET",
          "GND": "GND", "VPP": None, "I/O": "CELL_SIM_IO", "SHELL": "GND"}, bom="SMN-303")
    r("22R", "CELL_UIM_RST", "CELL_SIM_RST", R0402); r("22R", "CELL_UIM_CLK", "CELL_SIM_CLK", R0402)
    r("22R", "CELL_UIM_IO", "CELL_SIM_IO", R0402)
    r("15k", "CELL_UIM_PWR", "CELL_SIM_IO")
    c("100nF", "CELL_UIM_PWR"); c("33pF", "CELL_SIM_RST"); c("33pF", "CELL_SIM_CLK"); c("33pF", "CELL_SIM_IO")
    part(S, "U10003", "Power_Protection:SRV05-4", "SRV05-4", SOT236,
         {"IO1": "CELL_SIM_RST", "IO2": "CELL_SIM_CLK", "IO3": "CELL_SIM_IO", "IO4": "CELL_SIM_DET",
          "VP": "CELL_UIM_PWR", "VN": "GND"}, bom="SRV05-4")

    # ------------------------------------------------------------------------------------------
    # Service side, on the always-on supply.
    # INA3221, A0 to SCL = 0x43: channel 1 the +5V feed, channel 2 the card's 3.3 V, channel 3 the
    # SIM supply's voltage only (both inputs on the net, no shunt).
    # CRITICAL and PV are open drain. TCA9535, A0 high = 0x21; its interrupt joins SVC_XINT.
    # ------------------------------------------------------------------------------------------
    part(S, "U10010", "Power_Management:INA3221", "INA3221", QFN16,
         {"GND": "GND", "VS": AON, "A0": "SVC_SCL", "SCL": "SVC_SCL", "SDA": "SVC_SDA", "WARNING": None,
          "CRITICAL": "CELL_FAULTn", "PV": "CELL_PV", "TC": None, "VPU": AON, "EP": "GND",
          "IN+1": "+5V", "IN-1": "CELL_5V_IN", "IN+2": "CELL_3V3_REG", "IN-2": V,
          "IN+3": "CELL_UIM_PWR", "IN-3": "CELL_UIM_PWR"}, bom="INA3221AIRGVR")
    c("100nF", AON)
    r("10k", AON, "CELL_FAULTn"); r("10k", AON, "CELL_PV")
    pins = {"VCC": AON, "GND": "GND", "A0": AON, "A1": "GND", "A2": "GND", "SCL": "SVC_SCL", "SDA": "SVC_SDA", "~{INT}": "SVC_XINT",
            "P00": "CELL_EN", "P01": "CELL_FAULTn", "P02": "CELL_PV", "P03": None,
            "P04": "CELL_CFG0", "P05": "CELL_CFG1", "P06": "CELL_CFG2", "P07": "CELL_CFG3"}
    for k in range(8): pins["P1%d" % k] = None
    part(S, "U10011", "Interface_Expansion:TCA9535DBR", "TCA9535", g.TSSOP24, pins, bom="TCA9535PWR"); c("100nF", AON)

    # ------------------------------------------------------------------------------------------
    # Working side: a TCA9535 at 0x20 on the io sheet's user bus (+3V3). Pins power up as inputs,
    # so every control line rests released.
    # ------------------------------------------------------------------------------------------
    pins = {"VCC": "+3V3", "GND": "GND", "A0": "GND", "A1": "GND", "A2": "GND", "SCL": "IO_I2C_SCL", "SDA": "IO_I2C_SDA", "~{INT}": None,
            "P00": "CELL_OFF", "P01": "CELL_RST", "P02": "CELL_RFOFF1", "P03": "CELL_RFOFF2",
            "P04": "CELL_LEDn", "P05": "CELL_WAKEn", "P06": None, "P07": None}
    for k in range(8): pins["P1%d" % k] = None
    part(S, "U10012", "Interface_Expansion:TCA9535DBR", "TCA9535", g.TSSOP24, pins, bom="TCA9535PWR"); c("100nF", "+3V3")
