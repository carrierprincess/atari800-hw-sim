"""Jezebel sheet: card slots and carrier manager.

Two general card slots on DDR4 SO-DIMM sockets (a mechanical part only; the pinout is ours), the
manager's circuits that switch and watch every supply of a slot and keep its bus disconnected
until the card is known, the board's auxiliary rails (+12V, -12V, -5V, +9V and the EPROM
programming supply), two M.2 slots, and the monitors that give the service controller the voltage
and current of every one of those supplies.

Built by tools/make_jezebel.py through build(g); see the sheet contract of 2026-12-11."""

KEY = "cards"
TITLE = "Card slots and carrier manager"

# Supplier numbers from the jlcsearch mirror of JLCPCB's list, 2026-12-11: (number, stock that day)
LCSC = {
    "ASAA821-H4SB5-7H":     ("C2759888", 4965),      # DDR4 SO-DIMM socket, 260 contacts, 0.5 mm
    "HYCW25M-05NGFF-230B":  ("C41430851", 1367),     # M.2 socket, key M
    "HYCW21E-05NGFF-320B":  ("C41430841", 1025),     # M.2 socket, key E
    "TPS259474LRPWR":       ("C2864845", 8691),
    "SN74LVC8T245PWR":      ("C27643", 50660),
    "SN74LVC08APWR":        ("C465737", 10293),
    "74LVC2G66DP,125":      ("C282354", 7885),
    "TCA9535PWR":           ("C130204", 7117),
    "INA3221AIRGVR":        ("C181255", 4031),
    "INA226AIDGSR":         ("C49851", 33589),
    "ADS1115IDGSR":         ("C37593", 63519),
    "LM358":                ("C5296727", 255625),
    "AO3400A":              ("C20917", 876487),
    "AO3401A":              ("C347476", 1252634),
    "MMBT3906":             ("C7420354", 449317),
    "MMBT3904":             ("C7420353", 6889880),
    "2N7002":               ("C8545", 5125658),
    "MF-MSMF050-2":         ("C17313", 94144),
    "TPS54560BDDAR":        ("C1850354", 20675),
    "B560C-13-F":           ("C85100", 47800),
    "CYH125-33UH":          ("C2879698", 6617),
    "MC34063ACD-TR":        ("C7304", 15748),
    "SS34":                 ("C7420365", 2535703),
    "TPS61040QDBVRQ1":      ("C2653403", 230),
    "MCP4725A0T-E/CH":      ("C144198", 23906),
    "SWPA5040S100MT":       ("C84608", 29411),
    "HLM337IMP/NOPB":       ("C22449577", 152),
}
UNCONFIRMED = {
    "LM317 TO-252": "no supplier number looked up for a TO-252 LM317 (the search showed LM317LZ and LM317T only)",
    "L 150uH 1.5A": "no 150 uH inductor rated for the 1.3 A peak was looked up",
    "C 470uF 25V": "electrolytic, not looked up",
    "C 100uF 25V": "electrolytic, not looked up",
    "C 47uF 25V": "not looked up; the 5 V converter uses 47 uF at a lower voltage",
    "HLM337IMP/NOPB": "thin stock (152); the package and pin order of this listing were not checked against the "
                      "TO-252 symbol and footprint drawn",
    "TPS61040QDBVRQ1": "thin stock (230). About 30 mA at 25 V from its 400 mA switch is a calculation "
                       "(0.8 x 5 V x 0.2 A / 25 V), not a data sheet figure; marginal for 2716 and 2732 parts",
    "MC34063ACD-TR": "the inverting circuit's pin connections come from the text of Figure 13 of the onsemi data sheet "
                     "and the usual form of that circuit; the drawing itself did not extract. Values are from the "
                     "data sheet's design table for 12 V in, -12 V at 0.3 A, 40 kHz, Vsat taken as 0.8 V",
    "TPS54560BDDAR": "+12V converter: the feedback divider, 400 kHz timing resistor and the enable equations are the data "
                     "sheet's; the compensation parts are those of its 5 V example and are not recalculated for 12 V",
    "TPS259474LRPWR": "OVLO tied to ground to disable it, and 3.3 nF on DVDT at 3.3 and 5 V, are not re-read from the data "
                      "sheet; the limit resistors are rows of its limit table",
    "SN74LVC8T245PWR": "relied on: both ports go high impedance when either supply is at ground (from memory of the data "
                       "sheet's feature list)",
    "ASAA821-H4SB5-7H": "current per contact (0.5 A assumed), rated insertions and use with power on are not read from "
                        "the socket's data sheet; all contacts are the same length, so ground-first mating must come "
                        "from the card's fingers",
    "R 0R5 1W": "0.5 ohm sense resistor, not looked up",
    "R 1R": "not looked up",
    "R 0R24": "not looked up",
    "negative rail monitor": "the level shift (resistors to +3V3_AON) and the LM358 difference amplifiers are calculated, "
                             "not simulated; they need 0.1 % resistors to hold a few percent",
    "negative rail switch": "the AO3400A gate drive (a PNP fed from the enable line) is calculated, not simulated",
}

SLOTS = (1, 2)
BUS = (["A%d" % i for i in range(24)], ["D%d" % i for i in range(16)], ["STB%d" % i for i in range(8)])
SIDE_IN = ["IRQ%d" % i for i in range(8)] + ["DRQ%d" % i for i in range(4)] + ["RDY", "AUXIN0", "AUXIN1", "AUXIN2"]
SIDE_OUT = ["DACK%d" % i for i in range(4)] + ["CLK0", "CLK1", "RESET", "AUXOUT"]

def slot_rows():
    """The slot's 260 contacts as (front, back) rows of 130; contact 2k+1 is front[k], 2k+2 is back[k]."""
    front, back = [], []
    def row(f, b, count=1):
        for _ in range(count): front.append(f); back.append(b)
    row("PRSNT1", "GND"); row("ID_VCC", "GND"); row("ID_SDA", "ID_SCL"); row("GND", "GND")
    row("+5V", "+5V", 4); row("GND", "GND", 2)
    row("+3V3", "+3V3", 3); row("GND", "GND", 2)
    row("+12V", "+12V", 2); row("GND", "GND")
    row("-12V", "-12V"); row("-5V", "-5V"); row("GND", "GND")
    row("VPP", "VPP"); row("GND", "GND")
    for name in ("AOUT_L", "AOUT_R", "AIN_L", "AIN_R", "VID_A", "VID_B"): row(name, "AGND")
    row("GND", "GND")
    row("LNK_CK_P", "GND"); row("LNK_CK_N", "GND"); row("GND", "LNK_TX_P"); row("GND", "LNK_TX_N")
    row("LNK_RX_P", "GND"); row("LNK_RX_N", "GND"); row("GND", "GND")
    f_sig = BUS[0] + BUS[2] + ["CLK0", "CLK1", "RESET", "AUXOUT"]
    b_sig = BUS[1] + ["IRQ%d" % i for i in range(8)] + ["DRQ%d" % i for i in range(4)] + ["DACK%d" % i for i in range(4)] + \
            ["RDY", "AUXIN0", "AUXIN1", "AUXIN2"]
    for k in range(0, 36, 2):                    # two signals, then a ground, on each side
        row(f_sig[k], b_sig[k]); row(f_sig[k + 1], b_sig[k + 1]); row("GND", "GND")
    n = 0
    while len(front) < 128:
        row("RSV%d" % n, "GND"); n += 1
    row("GND", "GND"); row("PRSNT2", "GND")
    assert len(front) == len(back) == 130
    return front, back

def slot_pins():
    front, back = slot_rows()
    out = []
    for k in range(130): out += [(2 * k + 1, front[k]), (2 * k + 2, back[k])]
    return out

def _fpga_signals():
    s = []
    for group, what in zip(BUS, ("address", "data", "strobes")):
        s += [("CARD_%s" % n, "3V3", "io", "shared card bus, %s; both slots' level shifters hang on it" % what) for n in group]
    for n in SLOTS:
        s += [("CARD_F%d_DIR_%s" % (n, g), "3V3", "out", "slot %d: high drives the %s lines to the card" % (n, w))
              for g, w in (("A", "address"), ("D", "data"), ("S", "strobe"))]
        s += [("CARD_F%d_%s" % (n, x), "3V3", "in", "slot %d sideband from the card" % n) for x in SIDE_IN]
        s += [("CARD_F%d_%s" % (n, x), "3V3", "out", "slot %d sideband to the card" % n) for x in SIDE_OUT]
        s += [("CARD_F%d_BUSEN" % n, "3V3", "out", "slot %d: high lets the manager connect the bus; low or unconfigured opens it" % n)]
        s += [("CARD_S%d_LNK_%s_%s" % (n, p, q), "2V5 LVDS", d, "slot %d packet link pair" % n)
              for p, d in (("CK", "out"), ("TX", "out"), ("RX", "in")) for q in ("P", "N")]
    s += [("CARD_M2M_TX_P", "transceiver", "out", "M.2 drive, lane 0 transmit (through 220 nF)"), ("CARD_M2M_TX_N", "transceiver", "out", "as above"),
          ("CARD_M2M_RX_P", "transceiver", "in", "M.2 drive, lane 0 receive"), ("CARD_M2M_RX_N", "transceiver", "in", "as above"),
          ("CARD_M2M_REFCLK_P", "transceiver clock", "out", "100 MHz reference to the drive; no clock generator is drawn"),
          ("CARD_M2M_REFCLK_N", "transceiver clock", "out", "as above"),
          ("CARD_M2M_PERSTn", "3V3", "out", "drive reset"), ("CARD_M2M_CLKREQn", "3V3", "in", "drive clock request, pulled up")]
    return s

FPGA_SIGNALS = _fpga_signals()
SOM_SIGNALS = [("CARD_M2E_SDIO_%s" % x, "1V8", "io", "M.2 key E radio card, SDIO (the M.2 standard puts SDIO at 1.8 V); PS SDIO or PL")
               for x in ("CLK", "CMD", "D0", "D1", "D2", "D3")] + \
              [("CARD_M2E_SDIO_RSTn", "1V8", "out", "radio card SDIO reset"),
               ("CARD_M2E_UART_TXD", "1V8", "io", "radio card UART; which end drives TXD is to be checked against the card"),
               ("CARD_M2E_UART_RXD", "1V8", "io", "radio card UART"), ("CARD_M2E_UART_RTS", "1V8", "io", "radio card UART"),
               ("CARD_M2E_UART_CTS", "1V8", "io", "radio card UART")]
SVC_SIGNALS = [("SVC_SDA", "service bus; this sheet's parts and addresses are listed in README"), ("SVC_SCL", "service bus"),
               ("CARD_INTn", "open drain, low when any of the three expanders here has a changed input")]
# Estimated amps, at the limits set here (not measured): two slots at 2 A of +5V and 1 A of +3V3, the M.2
# slots at 2 A and 1 A, the programming supply, the level shifters; VIN is the +12V converter at 2 A out.
RAILS = {"+5V": 4.6, "+3V3": 5.2, "+3V3_AON": 0.05, "VIN": 1.3}
# Nets a regulator here makes; the integrator gives each a power flag.
POWER_FLAGS = ["+12V", "-12V", "-5V", "+9V", "CARD_VPP", "CARD_M2M_3V3", "CARD_M2E_3V3", "CARD_MON_VS", "CARD_N12_RAW"] + \
              ["CARD_S%d_%s" % (n, r) for n in SLOTS for r in ("5V", "3V3", "12V", "N12", "N5", "VPP")]

# Service-bus addresses on this sheet. The monitors sit on their own segment behind a switch.
ADDRESSES = [
    ("0x21", "TCA9535, slot 1 manager", "service bus"), ("0x22", "TCA9535, slot 2 manager", "service bus"),
    ("0x23", "TCA9535, rails, M.2 and the segment switch", "service bus"), ("0x61", "MCP4725, programming voltage (A0 high)", "service bus"),
    ("0x42", "INA3221, slot 1 +5V, +3V3, +12V", "monitor segment"), ("0x43", "INA3221, slot 2 +5V, +3V3, +12V", "monitor segment"),
    ("0x44", "INA226, +12V rail", "monitor segment"), ("0x45", "INA226, +9V rail", "monitor segment"),
    ("0x46", "INA226, programming supply", "monitor segment"), ("0x47", "INA226, slot 1 VPP", "monitor segment"),
    ("0x4C", "INA226, slot 2 VPP", "monitor segment"), ("0x4D", "INA226, M.2 key M 3.3 V", "monitor segment"),
    ("0x4E", "INA226, M.2 key E 3.3 V", "monitor segment"),
    ("0x48", "ADS1115, negative rail voltages (-12V, -5V, slot 1 -12 V, slot 1 -5 V)", "monitor segment"),
    ("0x49", "ADS1115, slot 2 -12 V and -5 V voltages; -12V and -5V rail currents", "monitor segment"),
    ("0x4B", "ADS1115, slot 1 and slot 2 -12 V and -5 V currents", "monitor segment"),
    ("0x50-0x57", "the fitted card's ID chip, one slot at a time", "slot ID segment"),
]

def _readme():
    front, back = slot_rows()
    w = ["## Card slots and carrier manager\n",
         "Two card slots (J2001, J2002) on DDR4 SO-DIMM sockets, used as a mechanical part: the pinout below is ours and a "
         "memory module must never be fitted. Contact numbers are the socket's own, 1 to 260, odd on the front row.\n",
         "| Contacts | Front (odd) | Back (even) |", "| --- | --- | --- |"]
    k = 0
    while k < 130:
        j = k
        while j + 1 < 130 and (front[j + 1], back[j + 1]) == (front[k], back[k]): j += 1
        span = "%d, %d" % (2 * k + 1, 2 * k + 2) if j == k else "%d to %d" % (2 * k + 1, 2 * j + 2)
        w.append("| %s | %s | %s |" % (span, front[k], back[k])); k = j + 1
    w += ["",
          "- Bus lines (A0-A23, D0-D15, STB0-STB7, IRQ0-7, DRQ0-3, DACK0-3, CLK0-1, RESET, RDY, AUXIN, AUXOUT) are 5 V "
          "logic through SN74LVC8T245 level shifters powered on the card side from that slot's switched +5V. The board "
          "FPGA gives each line its meaning for the riser fitted. Address, data and strobes are one shared 3.3 V bus for "
          "both slots, each slot with its own direction lines, so a processor card in one slot can drive cards in the "
          "other; the interrupt, request, grant, clock and reset lines are separate for each slot.",
          "- Supply contacts: 8 for +5V, 6 for +3V3, 4 for +12V, 2 each for -12V, -5V and VPP, at an assumed 0.5 A a "
          "contact (not read from the socket's data sheet). Limits set: +5V 2.0 A, +3V3 1.0 A, +12V 1.0 A, -12V and -5V "
          "0.5 A (resettable fuse).",
          "- PRSNT1 and PRSNT2 are at the two ends of the socket. The card joins them; the board feeds PRSNT2 and reads "
          "PRSNT1, so a card counts as present only when both ends are seated.",
          "- ID_VCC, ID_SDA, ID_SCL: the card's ID chip, powered from a manager pin and reached through a switch, so it is "
          "read before any supply is on and a dead card cannot hold the service bus.",
          "- AOUT, AIN, VID: analog lines to and from the card (a chip carrier's sound and video). They are named "
          "CARD_S<n>_AOUT_L and so on and are not yet joined to the sound and video sheets.",
          "- LNK pairs: the packet link for cards with their own FPGA, three pairs a slot, to 2.5 V LVDS pins.",
          "- RSV contacts are not connected.\n",
          "### Manager\n",
          "The service controller runs the slots over its I2C bus through one TCA9535 a slot. With no controller the "
          "expander pins are inputs, every enable is pulled low, and both slots stay off and disconnected.\n",
          "- Each supply to a slot has its own switch: TPS259474L (current limit, slow turn-on, power-good line) for +5V, "
          "+3V3 and +12V; an AO3400A with a resettable fuse for -12V and -5V; an AO3401A for VPP.",
          "- Every enable passes an AND gate with the slot's presence line, and the bus enable also needs the board "
          "FPGA's consent. Pulling a card opens the level shifters and cuts the supplies without waiting for firmware.",
          "- The level shifters open when their enable goes high and again when the slot's +5V is gone.",
          "- Fault lines: the three power-good lines of each slot, and of each M.2 slot, are read by the expanders. The "
          "negative rails and VPP have no fault line: a fault shows in their voltage and current readings.\n",
          "### Auxiliary rails\n",
          "| Rail | From | Part | Notes |", "| --- | --- | --- | --- |",
          "| +12V | VIN | TPS54560B, 2 A | A step-down converter: it runs only when VIN is above 14 V (off again below 13 V). "
          "On a 12 V supply or a three- or four-cell pack there is no +12V, and so no -12V, -5V or +9V. A converter that "
          "also steps up (TPS552882 class) would remove that limit; not drawn. |",
          "| -12V | +12V | MC34063, 0.3 A | Inverting converter. |",
          "| -5V | -12V | LM337 | Linear. |",
          "| +9V | +12V | LM317 | Linear. |",
          "| VPP | +5V | TPS61040 with MCP4725 | 11.7 to 25.3 V set by the DAC (25.3 V at code 0, 11.7 V at full scale): "
          "Vout = 20.23 V + (1.233 V - Vdac) x 4.115. Sits near 4.6 V when off. The DAC's stored power-on code must be "
          "set to full scale before first use. |",
          "",
          "CARD_HOLD_12V high stops +12V and the three rails made from it; low or released, it runs. The raised chip "
          "supply (6 or 6.25 V) that EPROM programming needs is not on this sheet: it belongs on the carrier card.\n",
          "### Voltage and current readback\n",
          "Every rail made here and every switched supply reads back to the service controller, from parts on +3V3_AON, "
          "so they read with the main rails off. They sit on a segment of the service bus (CARD_MON_SDA, CARD_MON_SCL) "
          "behind a 74LVC2G66 that expander 0x23 closes, because the INA and ADS address ranges are nearly full on the "
          "main bus. The board would be better served by one real I2C multiplexer; none was found in stock.\n",
          "- Positive supplies: INA3221 and INA226, voltage and current.",
          "- Negative supplies: voltage through a divider to +3V3_AON into an ADS1115 (0.62 V means -12 V, 2.72 V means "
          "0 V; 0.71 V means -5 V, 2.27 V means 0 V); current through a 0.5 ohm resistor and an LM358 difference "
          "amplifier (5 V per amp, full scale about 0.36 A). Calculated, not simulated; a few percent at best.\n",
          "| Address | Part | Where |", "| --- | --- | --- |"]
    w += ["| %s | %s | %s |" % a for a in ADDRESSES]
    w += ["",
          "### M.2 slots\n",
          "- J2003, key M (socket C41430851): a drive on one board-FPGA transceiver lane, 3.3 V through its own switch "
          "(2.0 A). Needs a 100 MHz reference clock and a host core; neither exists yet.",
          "- J2004, key E (socket C41430841): a radio card on USB (CARD_M2E_USB_DP, CARD_M2E_USB_DM, to be joined on the USB "
          "sheet), SDIO and a UART, 3.3 V through its own switch (1.0 A). The M.2 standard puts SDIO and the UART at "
          "1.8 V, so they need a 1.8 V bank or level shifters; not drawn.\n",
          "### Open points on this sheet\n",
          "- The +3V3 this sheet can draw (about 5 A at the limits set) is more than the board's 2 A +3V3 converter gives.",
          "- 118 board-FPGA pins are asked for (106 at 3.3 V, 12 LVDS), plus one transceiver lane with its reference clock.",
          "- No pull resistors on the card side of the bus; a riser sets its own idle levels.",
          "- Nothing here was simulated or built."]
    return w

README = _readme()

def build(g):
    K, AON, part, box = KEY, "+3V3_AON", g.part, g.box_symbol
    n = {"R": 2001, "C": 2001, "U": 2001, "Q": 2001, "D": 2001, "L": 2001, "F": 2001, "J": 2001}
    C1206 = "Capacitor_SMD:C_1206_3216Metric"
    R2512 = "Resistor_SMD:R_2512_6332Metric"
    SOT23, R0603, C0603, C0805, TSSOP14, TSSOP24 = g.SOT23, g.R0603, g.C0603, g.C0805, g.TSSOP14, g.TSSOP24
    MSOP10 = "Package_SO:MSOP-10_3x3mm_P0.5mm"
    def ref(k):
        n[k] += 1
        return "%s%d" % (k, n[k] - 1)
    def r(value, a, b, fp=R0603, bom=None): part(K, ref("R"), "Device:R", value, fp, {"1": a, "2": b}, bom or "R " + value)
    def c(value, a, b="GND", count=1, fp=None, bom=None):
        for _ in range(count):
            part(K, ref("C"), "Device:C", value, fp or (C0805 if "u" in value else C0603), {"1": a, "2": b}, bom or "C " + value)
    def led(name, a, k): part(K, ref("D"), "Device:LED", name, "LED_SMD:LED_0603_1608Metric", {"A": a, "K": k}, "LED 0603")

    # ---------------------------------------------------------------- monitors
    fuse = box("TPS259474", [(1, "EN/UVLO"), (2, "OVLO"), (3, "PG"), (4, "PGTH"), (5, "IN"), (6, "OUT"), (7, "DVDT"),
                             (8, "GND"), (9, "ILM"), (10, "ITIMER")])
    MSDA, MSCL, MVS = "CARD_MON_SDA", "CARD_MON_SCL", "CARD_MON_VS"
    ADDR = {"GND": "GND", "VS": MVS, "SDA": MSDA, "SCL": MSCL}
    r("0R", AON, MVS)                                    # one link to lift the monitors' supply for measurement
    def ina226(a1, a0, hi, lo):
        """INA226 (TI data sheet, table 6-2 for the address pins): shunt between hi and lo, bus voltage read at lo."""
        part(K, ref("U"), "Sensor_Energy:INA226", "INA226", MSOP10,
             {"A1": ADDR[a1], "A0": ADDR[a0], "~{Alert}": None, "SDA": MSDA, "SCL": MSCL, "VS": MVS, "GND": "GND",
              "Vbus": lo, "Vin-": lo, "Vin+": hi}, "INA226AIDGSR")
        c("100nF", MVS)
    def ina3221(a0, chans):
        pins = {"GND": "GND", "VS": MVS, "A0": ADDR[a0], "SCL": MSCL, "SDA": MSDA, "WARNING": None, "CRITICAL": None,
                "PV": None, "TC": None, "VPU": MVS, "EP": "GND"}
        for i, (hi, lo) in enumerate(chans): pins["IN+%d" % (i + 1)], pins["IN-%d" % (i + 1)] = hi, lo
        part(K, ref("U"), "Power_Management:INA3221", "INA3221",
             "Package_DFN_QFN:Texas_RGV0016A_VQFN-16-1EP_4x4mm_P0.65mm_EP2.1x2.1mm", pins, "INA3221AIRGVR")
        c("100nF", MVS)
    adc_in = []                                          # nets for the three ADS1115, in channel order
    amps = []                                            # (supply side, load side, output) for the LM358 sections
    def neg_voltage(tag, net, lower):
        """A negative supply's voltage, lifted by a divider to the always-on 3.3 V: 10k above, `lower` below."""
        mid = "CARD_VS_%s" % tag
        r("10k", MVS, mid, bom="R 10k 0.1%"); r(lower, mid, net, bom="R %s 0.1%%" % lower); c("100nF", mid)
        return mid
    def neg_current(tag, supply, load):
        """0.5 ohm between the supply and its load; an LM358 section (run from +3V3_AON and -12V) makes 5 V per amp."""
        r("0R5", supply, load, R2512, bom="R 0R5 1W")
        out = "CARD_IS_%s" % tag
        amps.append((tag, supply, load, out))
        return out
    def switch(tag, src, dst, limit, pg_top, en, pg):
        """A TPS259474L with its own shunt-free output: IN src, OUT dst. Limit resistors are rows of the data
        sheet's limit table (3.32k: 1.0 A, 1.65k: 2.0 A). Power good at 1.20 V on PGTH."""
        part(K, ref("U"), fuse, "TPS259474L", g.OWN + "Texas_RPW0010A_VQFN-HR-10_2x2mm",
             {"1": en, "2": "GND", "3": pg, "4": "CARD_%s_PGTH" % tag, "5": src, "6": dst, "7": "CARD_%s_DVDT" % tag, "8": "GND",
              "9": "CARD_%s_ILM" % tag, "10": None}, "TPS259474LRPWR")
        r(limit, "CARD_%s_ILM" % tag, "GND"); c("3.3nF", "CARD_%s_DVDT" % tag)
        r(pg_top, dst, "CARD_%s_PGTH" % tag); r("100k", "CARD_%s_PGTH" % tag, "GND"); r("100k", AON, pg)
        c("1uF", src); c("10uF", dst, fp=C1206)

    # ---------------------------------------------------------------- auxiliary rails
    # +12V: TPS54560B from VIN, 2 A (TI data sheet). FB 0.8 V: 143k / 10k2 gives 12.02 V. RT 243k: 400 kHz, as
    # the 5 V converter. Enable, equations 4 and 5 (1.2 V threshold, 1.2 uA pull-up, 3.4 uA hysteresis): 294k
    # above gives 1.0 V of hysteresis, 26k7 below starts it at 14.0 V and stops it at 13.0 V, so it never runs
    # in drop-out. Inductor: (27 - 12) / (2 A x 0.3) x 12 / (27 x 400 kHz) = 28 uH, 33 uH fitted. The
    # compensation parts are the data sheet's 5 V example, not recalculated.
    part(K, ref("U"), "Regulator_Switching:TPS54560BDDA", "TPS54560B", "Package_SO:Texas_R-PDSO-G8_EP2.95x4.9mm_Mask2.4x3.1mm_ThermalVias",
         {"BOOT": "CARD_12V_BOOT", "VIN": "VIN", "EN": "CARD_12V_EN", "RT/CLK": "CARD_12V_RT", "FB": "CARD_12V_FB",
          "COMP": "CARD_12V_COMP", "GND": "GND", "SW": "CARD_12V_SW"}, "TPS54560BDDAR")
    c("2.2uF 50V", "VIN", count=4, fp=C1206); c("100nF", "CARD_12V_BOOT", "CARD_12V_SW")
    r("294k", "VIN", "CARD_12V_EN"); r("26k7", "CARD_12V_EN", "GND"); r("243k", "CARD_12V_RT", "GND")
    r("16k9", "CARD_12V_COMP", "CARD_12V_COMP_C"); c("4.7nF", "CARD_12V_COMP_C"); c("47pF", "CARD_12V_COMP")
    r("143k", "CARD_12V_REG", "CARD_12V_FB"); r("10k2", "CARD_12V_FB", "GND")
    part(K, ref("D"), "Device:D_Schottky", "B560C", "Diode_SMD:D_SMC", {"K": "CARD_12V_SW", "A": "GND"}, "B560C-13-F")
    part(K, ref("L"), "Device:L", "33uH", g.OWN + "L_12.5x12.5mm", {"1": "CARD_12V_SW", "2": "CARD_12V_REG"}, "CYH125-33UH")
    c("47uF 25V", "CARD_12V_REG", count=3, fp="Capacitor_SMD:C_1210_3225Metric", bom="C 47uF 25V")
    r("20mR", "CARD_12V_REG", "+12V", R2512); ina226("VS", "GND", "CARD_12V_REG", "+12V")
    # the hold, as the Power sheet's: gate low or released, the converter runs
    part(K, ref("Q"), "Transistor_FET:2N7002", "2N7002", SOT23, {"G": "CARD_HOLD_12V", "S": "GND", "D": "CARD_12V_EN"}, "2N7002")
    r("100k", "CARD_HOLD_12V", "GND")
    # -12V: MC34063 as a voltage inverter from +12V (onsemi data sheet, Figure 13 and the design table).
    # ton/toff = (12 + 0.4) / (12 - 0.8) = 1.11; 40 kHz: ton 13.1 us; CT = 4.0e-5 x ton = 525 pF (510 pF);
    # Ipk = 2 x 0.3 A x 2.11 = 1.26 A; Rsc = 0.3 / Ipk = 0.24 ohm; L(min) = 11.2 V / 1.26 A x 13.1 us = 116 uH
    # (150 uH); Co = 9 x 0.3 A x 13.1 us / 0.1 V = 354 uF (470 uF). |Vout| = 1.25 (1 + 8k2 / 953) = 12.0 V.
    # The chip's ground pin is the negative output; it has 24 V across it, under its 40 V.
    part(K, ref("U"), "Regulator_Switching:MC34063AD", "MC34063A", g.SOIC8,
         {"SwC": "CARD_N12_IPK", "SwE": "CARD_N12_SW", "TC": "CARD_N12_CT", "GND": "CARD_N12_RAW", "Vfb": "CARD_N12_FB",
          "Vin": "+12V", "Ipk": "CARD_N12_IPK", "DC": "CARD_N12_IPK"}, "MC34063ACD-TR")
    r("0R24", "+12V", "CARD_N12_IPK", R2512, bom="R 0R24"); c("510pF", "CARD_N12_CT", "CARD_N12_RAW")
    part(K, ref("L"), "Device:L", "150uH", g.OWN + "L_12.5x12.5mm", {"1": "CARD_N12_SW", "2": "GND"}, "L 150uH 1.5A")
    part(K, ref("D"), "Device:D_Schottky", "SS34", "Diode_SMD:D_SMA", {"K": "CARD_N12_SW", "A": "CARD_N12_RAW"}, "SS34")
    r("953R", "CARD_N12_FB", "CARD_N12_RAW"); r("8k2", "CARD_N12_FB", "GND")
    c("470uF 25V", "GND", "CARD_N12_RAW", fp=g.CELEC, bom="C 470uF 25V")        # positive end to ground
    c("100uF 25V", "+12V", fp=g.CELEC, bom="C 100uF 25V"); c("100nF", "+12V")
    adc_v = [neg_voltage("N12", "-12V", "47k")]
    i_n12 = neg_current("N12", "CARD_N12_RAW", "-12V")
    # -5V: LM337 from -12V. Vout = -1.25 (1 + 715 / 240) = -4.97 V.
    part(K, ref("U"), "Regulator_Linear:LM337_TO252", "LM337", "Package_TO_SOT_SMD:TO-252-2",
         {"ADJ": "CARD_N5_ADJ", "VI": "-12V", "VO": "CARD_N5_RAW"}, "HLM337IMP/NOPB")
    r("240R", "CARD_N5_RAW", "CARD_N5_ADJ"); r("715R", "CARD_N5_ADJ", "GND"); c("1uF", "-12V"); c("10uF", "CARD_N5_RAW", fp=C1206)
    adc_v.append(neg_voltage("N5", "-5V", "22k"))
    i_n5 = neg_current("N5", "CARD_N5_RAW", "-5V")
    # +9V: LM317 from +12V. Vout = 1.25 (1 + 1k5 / 240) = 9.06 V.
    part(K, ref("U"), "Regulator_Linear:LM317_TO-252", "LM317", "Package_TO_SOT_SMD:TO-252-2",
         {"ADJ": "CARD_9V_ADJ", "VI": "+12V", "VO": "CARD_9V_REG"}, "LM317 TO-252")
    r("240R", "CARD_9V_REG", "CARD_9V_ADJ"); r("1k5", "CARD_9V_ADJ", "GND"); c("100nF", "+12V"); c("10uF", "CARD_9V_REG", fp=C1206)
    r("100mR", "CARD_9V_REG", "+9V", R2512); ina226("VS", "VS", "CARD_9V_REG", "+9V")
    # Programming supply: TPS61040 from +5V (TI data sheet: 1.233 V feedback, 10 uH, a feed-forward capacitor
    # across the upper resistor, 10 pF to start). An MCP4725 on the service bus pulls or pushes the feedback
    # node through 243k: Vout = 1.233 (1 + 1M / 64k9) + (1.233 - Vdac) x 1M / 243k, 25.3 V at 0 V and
    # 11.7 V at 3.3 V. EN is held low by 100k until the manager raises it; off, the output is +5V less a diode.
    part(K, ref("U"), "Regulator_Switching:TPS61040DBV", "TPS61040", "Package_TO_SOT_SMD:SOT-23-5",
         {"SW": "CARD_VPP_SW", "GND": "GND", "FB": "CARD_VPP_FB", "EN": "CARD_VPP_EN", "VIN": "+5V"}, "TPS61040QDBVRQ1")
    part(K, ref("L"), "Device:L", "10uH", g.OWN + "L_5x5mm", {"1": "+5V", "2": "CARD_VPP_SW"}, "SWPA5040S100MT")
    part(K, ref("D"), "Device:D_Schottky", "SS34", "Diode_SMD:D_SMA", {"A": "CARD_VPP_SW", "K": "CARD_VPP_RAW"}, "SS34")
    c("4.7uF", "+5V"); c("4.7uF 50V", "CARD_VPP_RAW", fp=C1206); r("100k", "CARD_VPP_EN", "GND")
    r("1M", "CARD_VPP_RAW", "CARD_VPP_FB"); r("64k9", "CARD_VPP_FB", "GND"); r("243k", "CARD_VPP_DAC", "CARD_VPP_FB")
    c("10pF", "CARD_VPP_RAW", "CARD_VPP_FB")
    part(K, ref("U"), "Analog_DAC:MCP4725xxx-xCH", "MCP4725A0", "Package_TO_SOT_SMD:SOT-23-6",
         {"VOUT": "CARD_VPP_DAC", "VSS": "GND", "VDD": AON, "SDA": "SVC_SDA", "SCL": "SVC_SCL", "A0": AON}, "MCP4725A0T-E/CH")
    c("100nF", AON)
    r("1R", "CARD_VPP_RAW", "CARD_VPP", bom="R 1R"); ina226("VS", "SDA", "CARD_VPP_RAW", "CARD_VPP")

    # ---------------------------------------------------------------- the two slots
    slot = box("CardSlot260", slot_pins(), ref="J", rows="pairs", units=5)
    and4 = [("1", "2", "3"), ("4", "5", "6"), ("9", "10", "8"), ("12", "13", "11")]
    slot_i, slot_shunts = [], {}
    for s in SLOTS:
        S, F = "CARD_S%d_" % s, "CARD_F%d_" % s
        present = S + "PRESENT"
        # connector
        pins = {}
        local = {"+5V": S + "5V", "+3V3": S + "3V3", "+12V": S + "12V", "-12V": S + "N12", "-5V": S + "N5", "VPP": S + "VPP",
                 "GND": "GND", "AGND": "GND", "PRSNT1": present, "PRSNT2": S + "PRSNT2"}
        for number, name in slot_pins():
            pins[str(number)] = None if name.startswith("RSV") else local.get(name, S + name)
        part(K, ref("J"), slot, "Card slot %d" % s, g.OWN + "DDR4_SODIMM_260_ASAA821", pins, "ASAA821-H4SB5-7H")
        # presence: the card joins PRSNT2 (fed from the always-on supply) to PRSNT1 (read here)
        r("1k", AON, S + "PRSNT2"); r("100k", present, "GND"); c("100nF", present)
        # manager: one TCA9535 a slot (A0 or A1 high: 0x21, 0x22). Its pins are inputs at power-on, so every
        # enable has a pull-down and the slot starts off.
        en = {x: S + "EN_" + x for x in ("5V", "3V3", "12V", "N12", "N5", "VPP", "BUS")}
        gated = {x: S + "ON_" + x for x in ("5V", "3V3", "12V", "N12", "N5", "VPP")}
        pg = {x: S + "PG_" + x for x in ("5V", "3V3", "12V")}
        x = {"P00": en["5V"], "P01": en["3V3"], "P02": en["12V"], "P03": en["N12"], "P04": en["N5"], "P05": en["VPP"],
             "P06": en["BUS"], "P07": S + "ID_DRV", "P10": present, "P11": pg["5V"], "P12": pg["3V3"], "P13": pg["12V"],
             "P14": S + "ID_SW", "P15": S + "LED", "P16": S + "OEn", "P17": None,
             "A0": AON if s == 1 else "GND", "A1": AON if s == 2 else "GND", "A2": "GND",
             "SCL": "SVC_SCL", "SDA": "SVC_SDA", "~{INT}": "CARD_INTn", "VCC": AON, "GND": "GND"}
        part(K, ref("U"), "Interface_Expansion:TCA9535DBR", "TCA9535", TSSOP24, x, "TCA9535PWR"); c("100nF", AON)
        for net in list(en.values()) + [S + "ID_DRV", S + "ID_SW", S + "LED"]: r("100k", net, "GND")
        r("1k", S + "LED", S + "LED_A"); led("Slot %d" % s, S + "LED_A", "GND")
        # the card's ID chip: supply from an expander pin through 100 ohm, bus through a 74LVC2G66
        r("100R", S + "ID_DRV", S + "ID_VCC"); c("100nF", S + "ID_VCC")
        r("4k7", S + "ID_VCC", S + "ID_SDA"); r("4k7", S + "ID_VCC", S + "ID_SCL")
        part(K, ref("U"), "74xGxx:74LVC2G66", "74LVC2G66", "Package_SO:TSSOP-8_3x3mm_P0.65mm",
             {"1": "SVC_SDA", "2": S + "ID_SDA", "7": S + "ID_SW", "5": "SVC_SCL", "6": S + "ID_SCL", "3": S + "ID_SW",
              "8": AON, "4": "GND"}, "74LVC2G66DP,125"); c("100nF", AON)
        # every enable is ANDed with presence; the bus enable also with the board FPGA's consent
        a = {"14": AON, "7": "GND"}
        for (i1, i2, o), key in zip(and4, ("5V", "3V3", "12V", "N12")): a[i1], a[i2], a[o] = en[key], present, gated[key]
        part(K, ref("U"), "74xx:74LS08", "74LVC08A", TSSOP14, a, "SN74LVC08APWR"); c("100nF", AON)
        b = {"14": AON, "7": "GND"}
        for (i1, i2, o), (p, q, y) in zip(and4, ((en["N5"], present, gated["N5"]), (en["VPP"], present, gated["VPP"]),
                                                 (en["BUS"], present, S + "BUS_OK"), (S + "BUS_OK", F + "BUSEN", S + "BUS_ON"))):
            b[i1], b[i2], b[o] = p, q, y
        part(K, ref("U"), "74xx:74LS08", "74LVC08A", TSSOP14, b, "SN74LVC08APWR"); c("100nF", AON)
        r("100k", F + "BUSEN", "GND")
        part(K, ref("Q"), "Transistor_FET:2N7002", "2N7002", SOT23, {"G": S + "BUS_ON", "S": "GND", "D": S + "OEn"}, "2N7002")
        r("10k", "+3V3", S + "OEn")
        # positive supplies: switch, then a 20 milliohm shunt for the INA3221
        chans = []
        for key, src, limit, top in (("5V", "+5V", "1k65", "270k"), ("3V3", "+3V3", "3k32", "143k"), ("12V", "+12V", "3k32", "787k")):
            sw = S + key + "_SW"
            switch("S%d_%s" % (s, key), src, sw, limit, top, gated[key], pg[key])
            r("20mR", sw, S + key, R2512); chans.append((sw, S + key)); c("10uF", S + key, fp=C1206)
        ina3221("SDA" if s == 1 else "SCL", chans)
        # negative supplies: an AO3400A in the line, source to the rail. Its gate is lifted by a PNP whose
        # emitter is the enable line itself (base to ground through 10k): -12 V: Vgs = 15.1 V x 100k / 147k =
        # 10.3 V; -5 V: 8.1 V x 100k / 147k = 5.5 V (the part's limit is 12 V). Then a 0.5 A resettable fuse
        # and the 0.5 ohm sense resistor.
        for key, rail, lower in (("N12", "-12V", "47k"), ("N5", "-5V", "22k")):
            t = "S%d_%s" % (s, key)
            gate, drain, fused = "CARD_%s_G" % t, "CARD_%s_D" % t, "CARD_%s_F" % t
            part(K, ref("Q"), "Transistor_FET:AO3400A", "AO3400A", SOT23, {"G": gate, "S": rail, "D": drain}, "AO3400A")
            part(K, ref("Q"), "Transistor_BJT:MMBT3906", "MMBT3906", SOT23, {"E": gated[key], "B": "CARD_%s_B" % t, "C": "CARD_%s_C" % t}, "MMBT3906")
            r("10k", "CARD_%s_B" % t, "GND"); r("47k", "CARD_%s_C" % t, gate); r("100k", gate, rail)
            part(K, ref("F"), "Device:Polyfuse", "0.5A", "Fuse:Fuse_1812_4532Metric", {"1": drain, "2": fused}, "MF-MSMF050-2")
            slot_i.append(neg_current(t, fused, S + key)); adc_v.append(neg_voltage(t, S + key, lower))
            r("10k", S + key, "GND"); c("10uF", "GND", S + key, fp=C1206)
        # VPP: an AO3401A, gate held to its source by 100k and pulled toward ground through 150k by an NPN:
        # Vgs = -25.3 V x 100k / 250k = -10.1 V at the highest setting, -4.7 V at the lowest.
        t = "S%d_VPP" % s
        part(K, ref("Q"), "Transistor_FET:AO3401A", "AO3401A", SOT23, {"G": "CARD_%s_G" % t, "S": "CARD_VPP", "D": "CARD_%s_SW" % t}, "AO3401A")
        part(K, ref("Q"), "Transistor_BJT:MMBT3904", "MMBT3904", SOT23, {"B": "CARD_%s_B" % t, "E": "GND", "C": "CARD_%s_C" % t}, "MMBT3904")
        r("10k", gated["VPP"], "CARD_%s_B" % t); r("150k", "CARD_%s_C" % t, "CARD_%s_G" % t); r("100k", "CARD_%s_G" % t, "CARD_VPP")
        r("1R", "CARD_%s_SW" % t, S + "VPP", bom="R 1R"); r("100k", S + "VPP", "GND"); c("100nF 50V", S + "VPP")
        ina226("VS" if s == 1 else "SCL", "SCL" if s == 1 else "GND", "CARD_%s_SW" % t, S + "VPP")
        # level shifters: SN74LVC8T245, A side +3V3 (FPGA), B side the slot's own +5V. DIR high: A to B.
        def shifter(a_nets, b_nets, direction):
            p = {"V_{CCA}": "+3V3", "V_{CCB}": S + "5V", "GND": "GND", "DIR": direction, "~{OE}": S + "OEn"}
            for i in range(8): p["A%d" % (i + 1)], p["B%d" % (i + 1)] = a_nets[i], b_nets[i]
            part(K, ref("U"), "Logic_LevelTranslator:SN74LVC8T245", "SN74LVC8T245", TSSOP24, p, "SN74LVC8T245PWR")
            c("100nF", "+3V3"); c("100nF", S + "5V")
        for group, d in zip(BUS, ("A", "D", "S")):
            for k in range(0, len(group), 8):
                shifter(["CARD_" + x for x in group[k:k + 8]], [S + x for x in group[k:k + 8]], F + "DIR_" + d)
            r("10k", F + "DIR_" + d, "GND")
        shifter([F + x for x in SIDE_IN[:8]], [S + x for x in SIDE_IN[:8]], "GND")
        shifter([F + x for x in SIDE_IN[8:]], [S + x for x in SIDE_IN[8:]], "GND")
        shifter([F + x for x in SIDE_OUT], [S + x for x in SIDE_OUT], "+3V3")

    # ---------------------------------------------------------------- rails, M.2 and segment expander (0x23)
    x = {"P00": "CARD_HOLD_12V", "P01": "CARD_VPP_EN", "P02": "CARD_MON_SW", "P03": "CARD_M2M_EN", "P04": "CARD_M2E_EN",
         "P05": "CARD_M2E_WDIS1n", "P06": "CARD_M2E_WDIS2n", "P07": None,
         "P10": "CARD_M2M_PG", "P11": "CARD_M2E_PG", "P12": "CARD_M2M_PEDET", "P13": None, "P14": None, "P15": None, "P16": None, "P17": None,
         "A0": AON, "A1": AON, "A2": "GND", "SCL": "SVC_SCL", "SDA": "SVC_SDA", "~{INT}": "CARD_INTn", "VCC": AON, "GND": "GND"}
    part(K, ref("U"), "Interface_Expansion:TCA9535DBR", "TCA9535", TSSOP24, x, "TCA9535PWR"); c("100nF", AON)
    r("10k", AON, "CARD_INTn")
    for net in ("CARD_MON_SW", "CARD_M2M_EN", "CARD_M2E_EN"): r("100k", net, "GND")
    for net in ("CARD_M2E_WDIS1n", "CARD_M2E_WDIS2n"): r("100k", net, "CARD_M2E_3V3")
    # the monitor segment of the service bus
    part(K, ref("U"), "74xGxx:74LVC2G66", "74LVC2G66", "Package_SO:TSSOP-8_3x3mm_P0.65mm",
         {"1": "SVC_SDA", "2": MSDA, "7": "CARD_MON_SW", "5": "SVC_SCL", "6": MSCL, "3": "CARD_MON_SW", "8": AON, "4": "GND"},
         "74LVC2G66DP,125"); c("100nF", AON)
    r("4k7", MVS, MSDA); r("4k7", MVS, MSCL)
    # the three ADS1115 (TI data sheet, table 7-2: ADDR to GND 0x48, VDD 0x49, SCL 0x4B)
    adc = adc_v[:2] + adc_v[2:4] + adc_v[4:6] + [i_n12, i_n5] + slot_i
    for k, addr in enumerate(("GND", "VS", "SCL")):
        ch = adc[4 * k:4 * k + 4]
        part(K, ref("U"), "Analog_ADC:ADS1115IDGS", "ADS1115", MSOP10,
             {"ADDR": ADDR[addr], "ALERT/RDY": None, "GND": "GND", "AIN0": ch[0], "AIN1": ch[1], "AIN2": ch[2], "AIN3": ch[3],
              "VDD": MVS, "SDA": MSDA, "SCL": MSCL}, "ADS1115IDGSR"); c("100nF", MVS)
    # the LM358 difference amplifiers: 10k / 100k, gain 10 on the 0.5 ohm drop; V- is the -12V rail so the
    # inputs may sit at it; 10k and 100 nF into the converter, which also limits the current if an output
    # is driven below ground.
    for k in range(0, len(amps), 2):
        p = {"8": MVS, "4": "-12V"}
        for (tag, supply, load, out), (o, neg, pos) in zip(amps[k:k + 2], (("1", "2", "3"), ("7", "6", "5"))):
            raw = "CARD_IA_%s" % tag
            p[o], p[neg], p[pos] = raw, "CARD_IN_%s" % tag, "CARD_IP_%s" % tag
            r("10k", supply, "CARD_IN_%s" % tag, bom="R 10k 0.1%"); r("100k", "CARD_IN_%s" % tag, raw, bom="R 100k 0.1%")
            r("10k", load, "CARD_IP_%s" % tag, bom="R 10k 0.1%"); r("100k", "CARD_IP_%s" % tag, "GND", bom="R 100k 0.1%")
            r("10k", raw, out); c("100nF", out)
        part(K, ref("U"), "Amplifier_Operational:LM358", "LM358", g.SOIC8, p, "LM358"); c("100nF", MVS); c("100nF", "GND", "-12V")

    # ---------------------------------------------------------------- M.2 slots
    for key, limit, a1, a0 in (("M2M", "1k65", "SCL", "VS"), ("M2E", "3k32", "SCL", "SDA")):
        sw = "CARD_%s_SW" % key
        switch(key, "+3V3", sw, limit, "143k", "CARD_%s_EN" % key, "CARD_%s_PG" % key)
        r("20mR", sw, "CARD_%s_3V3" % key, R2512); ina226(a1, a0, sw, "CARD_%s_3V3" % key); c("10uF", "CARD_%s_3V3" % key, count=2, fp=C1206)
    # key M: a drive on one transceiver lane. The host's transmit pair is AC coupled here (220 nF).
    m = {"3.3V": "CARD_M2M_3V3", "GND": "GND", "NC": None,
         "PETp0/SATA-A+": "CARD_M2M_PET_P", "PETn0/SATA-A-": "CARD_M2M_PET_N", "PERp0/SATA-B-": "CARD_M2M_PER_P", "PERn0/SATA-B+": "CARD_M2M_PER_N",
         "REFCLKp": "CARD_M2M_REFCLK_P", "REFCLKn": "CARD_M2M_REFCLK_N", "~{PERST}": "CARD_M2M_PERSTn", "~{CLKREQ}": "CARD_M2M_CLKREQn",
         "~{PEWAKE}": None, "PEDET": "CARD_M2M_PEDET", "DAS/~{DSS}/~{LED1}": "CARD_M2M_LEDn", "DEVSLP": "CARD_M2M_DEVSLP", "SUSCLK": None}
    for lane in (1, 2, 3):
        for x in ("PETp", "PETn", "PERp", "PERn"): m["%s%d" % (x, lane)] = None
    part(K, ref("J"), "Connector:Bus_M.2_Socket_M", "M.2 key M", g.OWN + "M2_M_HYCW25M", m, "HYCW25M-05NGFF-230B")
    c("220nF", "CARD_M2M_TX_P", "CARD_M2M_PET_P"); c("220nF", "CARD_M2M_TX_N", "CARD_M2M_PET_N")
    r("0R", "CARD_M2M_PER_P", "CARD_M2M_RX_P", "Resistor_SMD:R_0402_1005Metric"); r("0R", "CARD_M2M_PER_N", "CARD_M2M_RX_N", "Resistor_SMD:R_0402_1005Metric")   # links in the receive pair (the drive has the capacitors)
    r("10k", "CARD_M2M_3V3", "CARD_M2M_CLKREQn"); r("10k", "CARD_M2M_PERSTn", "GND"); r("10k", "CARD_M2M_DEVSLP", "GND")
    r("100k", AON, "CARD_M2M_PEDET")
    r("1k", "CARD_M2M_3V3", "CARD_M2M_LED_A"); led("Drive", "CARD_M2M_LED_A", "CARD_M2M_LEDn")
    # key E: a radio card on USB, SDIO and a UART
    e = {"3.3V": "CARD_M2E_3V3", "GND": "GND", "USB_D+": "CARD_M2E_USB_DP", "USB_D-": "CARD_M2E_USB_DM",
         "SDIO_CLK": "CARD_M2E_SDIO_CLK", "SDIO_CMD": "CARD_M2E_SDIO_CMD", "SDIO_DATA0": "CARD_M2E_SDIO_D0", "SDIO_DATA1": "CARD_M2E_SDIO_D1",
         "SDIO_DATA2": "CARD_M2E_SDIO_D2", "SDIO_DATA3": "CARD_M2E_SDIO_D3", "~{SDIO_RESET}": "CARD_M2E_SDIO_RSTn",
         "UART_TXD": "CARD_M2E_J_TXD", "UART_RXD": "CARD_M2E_J_RXD", "UART_RTS": "CARD_M2E_J_RTS", "UART_CTS": "CARD_M2E_J_CTS",
         "~{W_DISABLE1}": "CARD_M2E_WDIS1n", "~{W_DISABLE2}": "CARD_M2E_WDIS2n", "~{LED_1}": "CARD_M2E_LED1n", "~{LED_2}": "CARD_M2E_LED2n"}
    sym = g.symbol_def("Connector:Bus_M.2_Socket_E")
    for unit, number, name, *_ in g.symbol_pins(sym):
        if name not in e: e[name] = None
    part(K, ref("J"), "Connector:Bus_M.2_Socket_E", "M.2 key E", g.OWN + "M2_E_HYCW21E", e, "HYCW21E-05NGFF-320B")
    for x in ("TXD", "RXD", "RTS", "CTS"): r("33R", "CARD_M2E_J_" + x, "CARD_M2E_UART_" + x)
    for i in (1, 2):
        r("1k", "CARD_M2E_3V3", "CARD_M2E_LED%d_A" % i); led("Radio %d" % i, "CARD_M2E_LED%d_A" % i, "CARD_M2E_LED%dn" % i)
