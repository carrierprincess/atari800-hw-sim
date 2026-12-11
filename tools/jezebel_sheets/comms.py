"""Jezebel sheet: serial ports, instrument Ethernet and the universal level bank.

A sheet module for tools/make_jezebel.py (see the sheet contract). It holds:

  RS-232        two PC-style ports on male 9-pin D connectors, a MAX3243 each (three drivers, five
                receivers: every handshake line), always on.
  RS-422/485    two THVD1400 transceivers, one per pair: pair 1 alone is a two-wire RS-485 port, pair 1
                (send) with pair 2 (receive) is a four-wire RS-422 port. A relay switches a 120 ohm
                terminator onto each pair. Mini-DIN-8 (Apple serial pin order) and a screw terminal.
  Current loop  an isolated 20 mA loop: an optocoupler switch for send, an optocoupler detector for
                receive, an isolated 12 V supply with a 20 mA source per loop, and jumpers that put each
                loop on the board's source (active) or on the far end's (passive).
  Ethernet      three 100 Mbit instrument ports, a DP83640 each on MII to the board FPGA, with its clock
                output and two event/trigger pins brought to the FPGA; one 25 MHz oscillator fanned out
                to the three by a clock buffer; HR911105A jacks.
  Level bank    32 lines in four groups of eight on a 50-pin port-plug header. Each line has its own
                direction-controlled translator (SN74LVC1T45) whose line side runs from the group's
                level rail, 100 ohm in series, a discharge diode to ground and a 4k7 resistor to a
                port-expander pin (pull-up, pull-down or nothing). Each group's rail is an LM317L set
                to 1.8, 3.3 or 5.0 V by the service controller; the feed to all four is switched by
                the service controller and every rail's voltage and current are read back.

Not drawn: the gigabit port (see README)."""

KEY = "comms"
TITLE = "Serial, network and level bank"

LCSC = {
    "MAX3243IDBR":       ("C2652867", 408),
    "DE-9 male":         ("C75750",   0),
    "THVD1400DR":        ("C3235232", 60303),
    "G6K-2F-Y-TR DC5":   ("C47190",   70107),
    "PC817C":            ("C3025164", 1187915),
    "MMBT5551":          ("C7420357", 7002377),
    "LM317LZ/NOPB SO-8": ("C27605",   8048),
    "DP83640TVVX/NOPB":  ("C544437",  2970),
    "HR911105A":         ("C12074",   114001),
    "Y322525MNCCZ":      ("C49207939", 6664),
    "CDCLVC1104PWR":     ("C485518",  14548),
    "SN74LVC1T45DBVR":   ("C7843",    182131),
    "TCA6408APWR":       ("C206177",  4933),
    "TCA9535PWR":        ("C130204",  7117),
    "INA3221AIRGVR":     ("C181255",  4031),
    "PESD5V0S1BBN":      ("C314264",  371176),
    "AO3401A":           ("C347476",  1252634),
    "2N7002":            ("C8545",    5125658),
    "1N4148WS":          ("C2128",    4910075),
    "MF-MSMF050-2":      ("C17313",   94144),
    "KF128-2.54-4P":     ("C474922",  7991),
    "321050RG0ABK00A04": ("C601962",  239),
}
UNCONFIRMED = {
    "DE-9 male": "C75750 is the number tools/make_multiserial.py uses for this footprint; stock not looked up today",
    "LM317LZ/NOPB SO-8": "the stocked listing (C27605) is the TO-92 LM317LZ; the SO-8 version drawn here was not searched for. "
                         "Divider values are calculated from the 1.25 V reference, not read from a data sheet",
    "G6K-2F-Y-TR DC5": "pin numbers from memory (1 and 8 coil, 3 and 6 common, 2 and 7 normally closed, 4 and 5 normally open)",
    "PC817C": "pin order from memory (1 anode, 2 cathode, 3 emitter, 4 collector)",
    "HR911105A": "KiCad's symbol names pins 1 to 7 only; 8 chassis, 9/10 green LED anode/cathode and 11/12 yellow LED "
                 "cathode/anode are from memory",
    "Y322525MNCCZ": "pin order assumed to be the usual 1 enable, 2 ground, 3 output, 4 supply; data sheet not read",
    "PESD5V0S1BBN": "package (drawn as SOD-523) and figures are from the stock listing, not a data sheet",
    "B0512S-1WR3": "isolated 5 V to 12 V, 1 W converter: none found in the search (B0512S, B0505S-1W, F0512S); hand-fitted; "
                   "pin order from memory (1 -Vin, 2 +Vin, 3 -Vout, 4 +Vout)",
    "Mini-DIN-8": "none found in the search; hand-fitted. Apple serial pin order from memory",
    "321050RG0ABK00A04": "found as a 2x25 2.54 mm shrouded header; whether it is the straight or right-angle version was not checked",
    "THVD1400DR": "which of A and B is the + wire on each connector follows TI's naming (A non-inverting); not checked against "
                  "an Apple or DMX pin table",
    "R 49R9": "DP83640 line network from the data sheet's figure 6-3; the jack's own centre-tap parts were not checked against it",
    "TRST pull-down": "the DP83640 data sheet gives TRST# an internal pull-up; the 2k2 to ground on it is from memory of TI's guidance",
}

# nets other sheets must carry; the integrator assigns the pins
_E = [("TXCLK", "in"), ("TXEN", "out"), ("TXD0", "out"), ("TXD1", "out"), ("TXD2", "out"), ("TXD3", "out"),
      ("RXCLK", "in"), ("RXDV", "in"), ("RXER", "in"), ("RXD0", "in"), ("RXD1", "in"), ("RXD2", "in"), ("RXD3", "in"),
      ("INT_N", "in"), ("EVT", "out"), ("TRG", "in"), ("PTPCLK", "in")]
# Lines 0 to 14 have the FPGA side of their translator on +2V5 (the SN74LVC1T45 takes 1.65 to 5.5 V on either side),
# so they can sit in the second FPGA's 2.5 V bank and leave its 3.3 V pins to the parts that need them.
LINES_2V5 = 15
FPGA_SIGNALS = (
    [("COM_S%d_%s" % (p, s), "3V3", d, "RS-232 port %d" % p) for p in (1, 2)
     for s, d in (("TX", "out"), ("RX", "in"), ("RTS", "out"), ("CTS", "in"))]
    + [("COM_485_TX", "3V3", "out", "RS-422/485 send data"), ("COM_485_DE", "3V3", "out", "RS-422/485 driver enable"),
       ("COM_485_RX_A", "3V3", "in", "receive from pair 1 (two-wire)"), ("COM_485_RX_B", "3V3", "in", "receive from pair 2 (four-wire)"),
       ("COM_LOOP_TX", "3V3", "out", "current loop send: high closes the loop"), ("COM_LOOP_RX", "3V3", "in", "current loop receive: low while current flows")]
    + [("COM_E%d_%s" % (k, s), "3V3", d, "instrument Ethernet %d, MII%s" % (k, " clock pin wanted" if "CLK" in s else ""))
       for k in (1, 2, 3) for s, d in _E]
    + [("COM_ETH_MDC", "3V3", "out", "management clock, all three"), ("COM_ETH_MDIO", "3V3", "io", "management data, all three"),
       ("COM_ETH_RST_N", "3V3", "out", "reset, all three"), ("COM_CLK25_FPGA", "3V3", "in", "the 25 MHz the three run from; clock pin wanted")]
    + [("COM_SDA0", "3V3", "io", "expanders: slow serial lines, bank groups 0 and 1"), ("COM_SCL0", "3V3", "out", ""),
       ("COM_SDA1", "3V3", "io", "expanders: bank groups 2 and 3"), ("COM_SCL1", "3V3", "out", ""),
       ("COM_PLUG_SDA", "3V3", "io", "port plug ID chip"), ("COM_PLUG_SCL", "3V3", "out", "")]
    + [("COM_BK_D%d" % i, "2V5" if i < LINES_2V5 else "3V3", "io", "level bank line %d data" % i) for i in range(32)]
    + [("COM_BK_DIR%d" % i, "2V5" if i < LINES_2V5 else "3V3", "out", "level bank line %d direction (high drives the line)" % i) for i in range(32)])
SOM_SIGNALS = [("COM_GE_" + s, "bank 501 level", d, "gigabit port, NOT DRAWN: processor GEM0 RGMII on MIO16-27, MDIO on MIO52-53")
               for s, d in (("TXC", "out"), ("TXD0", "out"), ("TXD1", "out"), ("TXD2", "out"), ("TXD3", "out"), ("TXCTL", "out"),
                            ("RXC", "in"), ("RXD0", "in"), ("RXD1", "in"), ("RXD2", "in"), ("RXD3", "in"), ("RXCTL", "in"),
                            ("MDC", "out"), ("MDIO", "io"))]
SVC_SIGNALS = [("SVC_SDA", "service bus: U6090 TCA9535 at 0x21, U6091 INA3221 at 0x42, U6092 INA3221 at 0x43"),
               ("SVC_SCL", "service bus"), ("SVC_XINT", "U6090's interrupt joins the existing open-drain line")]
RAILS = {"+3V3": 0.50, "+5V": 0.85, "+12V": 0.45, "+3V3_AON": 0.01}
POWER_FLAGS = ["COM_LOOP_ISO12", "COM_BK_12S", "COM_BK_V0", "COM_BK_V1", "COM_BK_V2", "COM_BK_V3"]   # nets that feed power pins; the integrator adds the flags

SVC_I2C = [("0x21", "U6090 TCA9535", "level select, bank feed, loop supply, fault and presence lines"),
           ("0x42", "U6091 INA3221", "bank feed, group 0 rail, group 1 rail"),
           ("0x43", "U6092 INA3221", "group 2 rail, group 3 rail, port-plug 5 V")]

README = [
    "### Serial, network and level bank (`tools/jezebel_sheets/comms.py`)",
    "",
    "| Block | Parts | Source |",
    "| --- | --- | --- |",
    "| RS-232, two ports | MAX3243 each; DE-9 male wired as a PC port (1 DCD, 2 RXD, 3 TXD, 4 DTR, 5 GND, 6 DSR, 7 RTS, 8 CTS, 9 RI) | TI SLLS350Q table 4-1; 100 nF pump capacitors |",
    "| RS-422/485 | two THVD1400 (3 to 5.5 V, 500 kbit/s, open/short/idle failsafe), one per pair; G6K-2F relay switches 120 ohm onto both pairs | TI SLLSF78B table 4-1 |",
    "| Current loop | PC817 + MMBT5551 send switch, PC817 receive detector, isolated 12 V converter, LM317L 20 mA sources (62 ohm), six jumpers | calculated |",
    "| Instrument Ethernet, three | DP83640 on MII, 25 MHz oscillator through a CDCLVC1104 buffer, HR911105A jacks | TI SNOSAY8F sections 3.2, 3.10, 6.2.1.1; CDCLVC1104 pin table |",
    "| Level bank | 32 x SN74LVC1T45, 4 x TCA6408A, 4 x LM317L, 2 x INA3221, TCA9535, 50-pin header | TI data sheets for the 1T45 (DIR high drives B), TCA6408A and INA3221 (address table); the rest calculated |",
    "",
    "**Service bus addresses used on this sheet:** " + "; ".join("%s %s (%s)" % a for a in SVC_I2C) + ".",
    "The sheet's own expander buses from the board FPGA: bus 0 has TCA6408A 0x20 (group 0), 0x21 (group 1) and TCA9535 0x22 "
    "(slow serial lines); bus 1 has TCA6408A 0x20 (group 2) and 0x21 (group 3). The port plug's ID chip has a bus of its own.",
    "",
    "**Monitoring.** The service controller reads, with the rest of the board off: the bank feed's voltage and current, each "
    "group rail's voltage and current, the port plug's 5 V current and voltage (INA3221s, 1 ohm shunts, 0.1 ohm on the plug's "
    "5 V); and as lines on U6090: either monitor's alert, plug 5 V present after its fuse, plug 3.3 V present after its fuse, "
    "the isolated loop supply present, and the plug-fitted line. A 1 ohm shunt in a group rail drops 50 mV at 50 mA.",
    "",
    "**Level bank, how it works.** Group level: both select lines high (the state with the expander unprogrammed) gives 1.8 V; "
    "A low and B high gives 3.3 V; both low gives 5.0 V. Each line: DIR low reads the line, DIR high drives it; open-drain is "
    "made by holding data low and switching DIR, which is why every line has its own DIR pin on the FPGA. The 4k7 on each line "
    "goes to an expander pin powered from the group rail: high is a pull-up, low a pull-down, input is nothing.",
    "",
    "**What the level bank cannot do.**",
    "- Sink a line that is pulled up harder than about 1 k: the 100 ohm in series leaves 2 V on a 150 ohm terminator at 5 V. "
    "Shugart drives with 150 ohm terminators, IEEE-488 (48 mA) and SCSI need their own drivers on the port plug.",
    "- Survive more than 5.5 V on a line, or a short to anything above the group rail for long: the series resistor and the "
    "diode take a discharge, not a steady 12 V.",
    "- Give two levels inside one group, or a level other than 1.8, 3.3 or 5.0 V.",
    "- Supply more than about 100 mA per group rail (the LM317L's limit; a short folds it back and heats it).",
    "- Be fast at 5 V open-drain: the rise is the pull-up into the cable's capacitance.",
    "- Run without +12V: the group rails are made from it (shared rail from the cards sheet).",
    "",
    "**Current loop limits.** The board's source has 12 V behind it, enough for optocoupler and electronic interfaces and "
    "short runs, not for bare selector magnets wanting 60 V or more. In passive mode the far end's open-circuit voltage must "
    "stay under 30 V (the optocoupler's limit). Jumpers: JP6021/6022/6023 for send and JP6024/6025/6026 for receive; 1-2 on the "
    "first two and the third open is passive, 2-3 on the first two and the third fitted is active.",
    "",
    "**Ethernet notes.** PHY addresses 1, 2 and 3 by 2k2 straps. GPIO1 is strapped high so CLK_OUT runs from power-up; GPIO3 "
    "(event in) and GPIO4 (trigger out) go to the FPGA. COL and CRS are not taken to the FPGA: full duplex only. The FPGA must "
    "not drive RXD, RX_DV, RX_ER or the GPIO lines while the reset line is low, because they are read as straps.",
    "",
    "**Board FPGA pins asked for: 139** (level bank 70, Ethernet 55, RS-232 8, RS-422/485 4, current loop 2). If that is too "
    "many: RMII in place of MII saves 21 (the data sheet's precision-time figures are for MII and were not compared); one DIR "
    "per group in place of one per line saves 28 and loses per-line open-drain.",
    "",
    "**Not drawn on this sheet.**",
    "- The gigabit port. The module's connectors carry no network pairs (checked in the pin table), so the board needs its own "
    "PHY on the processor's MIO16-27 and MIO52-53. The RTL8211F data sheet could not be fetched and KiCad's symbol is the "
    "64-pin RTL8211E, so the PHY, its jack (HR911130A) and its straps are left for a later pass rather than drawn from memory. "
    "The module's bank 501 level (1.8 V on ALINX's schematic, as remembered) decides the PHY's I/O supply.",
    "- The Mini-DIN-8's handshake pins (1 HSKo, 2 HSKi, 7 GPi): not connected.",
    "- No extra discharge parts on RS-232 and RS-485 pins: the transceivers' own ratings are relied on (a diode to ground "
    "would clip signals that swing below it).",
    "- Isolation distances for the current loop, and all footprints.",
]


def build(g):
    S = KEY
    AON = "+3V3_AON"
    n = {"R": 6000, "C": 6000, "D": 6000, "Q": 6000, "F": 6000}
    SOT236 = "Package_TO_SOT_SMD:SOT-23-6"
    TSSOP16 = "Package_SO:TSSOP-16_4.4x5mm_P0.65mm"
    HDR3 = "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical"
    HDR2 = "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical"

    def r(value, a, b):
        g.part(S, "R%d" % n["R"], "Device:R", value, g.R0603, {"1": a, "2": b}, bom="R " + value); n["R"] += 1
    def c(value, a, b="GND", count=1):
        for _ in range(count):
            g.part(S, "C%d" % n["C"], "Device:C", value, g.C0805 if "u" in value else g.C0603, {"1": a, "2": b}, bom="C " + value); n["C"] += 1
    def fet(gate, drain, source="GND"):
        g.part(S, "Q%d" % n["Q"], "Transistor_FET:2N7002", "2N7002", g.SOT23, {"G": gate, "S": source, "D": drain}, bom="2N7002"); n["Q"] += 1
    def led(name, a, k):
        g.part(S, "D%d" % n["D"], "Device:LED", name, "LED_SMD:LED_0603_1608Metric", {"A": a, "K": k}, bom="LED 0603"); n["D"] += 1
    def diode(a, k):
        g.part(S, "D%d" % n["D"], "Device:D", "1N4148WS", g.SOD323, {"A": a, "K": k}, bom="1N4148WS"); n["D"] += 1
    def tvs(net):
        g.part(S, "D%d" % n["D"], "Device:D_TVS", "PESD5V0S1BBN", "Diode_SMD:D_SOD-523", {"A1": net, "A2": "GND"}, bom="PESD5V0S1BBN"); n["D"] += 1
    def fuse(a, b):
        g.part(S, "F%d" % n["F"], "Device:Polyfuse", "0.5A", "Fuse:Fuse_1812_4532Metric", {"1": a, "2": b}, bom="MF-MSMF050-2"); n["F"] += 1
    def jumper(ref, name, nets):
        g.part(S, ref, "Connector_Generic:Conn_01x0%d" % len(nets), name, HDR3 if len(nets) == 3 else HDR2,
               {str(i + 1): net for i, net in enumerate(nets)}, bom="header 1x%d" % len(nets))
    def pc817(ref, a, k, e, col):
        g.part(S, ref, "Isolator:PC817", "PC817", "Package_DIP:SMDIP-4_W9.53mm", {"1": a, "2": k, "3": e, "4": col}, bom="PC817C")

    # ---------------------------------------------------------------- slow lines: an expander on FPGA bus 0
    r("4k7", "+3V3", "COM_SDA0"); r("4k7", "+3V3", "COM_SCL0"); r("4k7", "+3V3", "COM_SDA1"); r("4k7", "+3V3", "COM_SCL1")
    slow = {"VCC": "+3V3", "GND": "GND", "A0": "GND", "A1": "+3V3", "A2": "GND", "SCL": "COM_SCL0", "SDA": "COM_SDA0", "~{INT}": None,
            "P00": "COM_S1_DTR", "P01": "COM_S1_DSR", "P02": "COM_S1_DCD", "P03": "COM_S1_RI", "P04": "COM_S1_INVALID_N", "P05": "COM_S1_OFF_N",
            "P06": "COM_485_TERM", "P07": "COM_485_RXEN_N",
            "P10": "COM_S2_DTR", "P11": "COM_S2_DSR", "P12": "COM_S2_DCD", "P13": "COM_S2_RI", "P14": "COM_S2_INVALID_N", "P15": "COM_S2_OFF_N",
            "P16": None, "P17": None}
    g.part(S, "U6000", "Interface_Expansion:TCA9535DBR", "TCA9535", g.TSSOP24, slow, bom="TCA9535PWR"); c("100nF", "+3V3")

    # ---------------------------------------------------------------- RS-232: MAX3243 (TI SLLS350Q, table 4-1)
    max3243 = g.box_symbol("MAX3243", [(1, "C2+"), (2, "C2-"), (3, "V-"), (4, "RIN1"), (5, "RIN2"), (6, "RIN3"), (7, "RIN4"), (8, "RIN5"),
                                       (9, "DOUT1"), (10, "DOUT2"), (11, "DOUT3"), (12, "DIN3"), (13, "DIN2"), (14, "DIN1"),
                                       (15, "ROUT5"), (16, "ROUT4"), (17, "ROUT3"), (18, "ROUT2"), (19, "ROUT1"), (20, "ROUT2B"),
                                       (21, "~{INVALID}"), (22, "~{FORCEOFF}"), (23, "FORCEON"), (24, "C1-"), (25, "GND"), (26, "VCC"),
                                       (27, "V+"), (28, "C1+")])
    for p in (1, 2):
        P = "COM_S%d_" % p
        g.part(S, "U%d" % (6000 + p), max3243, "MAX3243", "Package_SO:SSOP-28_5.3x10.2mm_P0.65mm",
               {"C1+": P + "C1P", "C1-": P + "C1N", "C2+": P + "C2P", "C2-": P + "C2N", "V+": P + "VP", "V-": P + "VN",
                "DIN1": P + "TX", "DIN2": P + "RTS", "DIN3": P + "DTR", "DOUT1": P + "TXD_L", "DOUT2": P + "RTS_L", "DOUT3": P + "DTR_L",
                "RIN1": P + "RXD_L", "RIN2": P + "CTS_L", "RIN3": P + "DSR_L", "RIN4": P + "DCD_L", "RIN5": P + "RI_L",
                "ROUT1": P + "RX", "ROUT2": P + "CTS", "ROUT3": P + "DSR", "ROUT4": P + "DCD", "ROUT5": P + "RI", "ROUT2B": None,
                "~{INVALID}": P + "INVALID_N", "~{FORCEOFF}": P + "OFF_N", "FORCEON": "+3V3", "GND": "GND", "VCC": "+3V3"},
               bom="MAX3243IDBR")
        c("100nF", P + "C1P", P + "C1N"); c("100nF", P + "C2P", P + "C2N"); c("100nF", P + "VP"); c("100nF", P + "VN"); c("100nF", "+3V3")
        r("10k", "+3V3", P + "OFF_N")                           # on unless the expander pulls it low
        g.part(S, "J%d" % (6000 + p), "Connector:DE9_Pins_MountingHoles", "RS-232 %d" % p, g.DSUB9,
               {"1": P + "DCD_L", "2": P + "RXD_L", "3": P + "TXD_L", "4": P + "DTR_L", "5": "GND", "6": P + "DSR_L", "7": P + "RTS_L",
                "8": P + "CTS_L", "9": P + "RI_L", "SH": "GND"}, bom="DE-9 male")

    # ---------------------------------------------------------------- RS-422/485: THVD1400 (TI SLLSF78B, table 4-1)
    thvd = g.box_symbol("THVD1400", [(1, "R"), (2, "~{RE}"), (3, "DE"), (4, "D"), (5, "GND"), (6, "A"), (7, "B"), (8, "VCC")])
    g.part(S, "U6010", thvd, "THVD1400", g.SOIC8, {"R": "COM_485_RX_A", "~{RE}": "COM_485_RXEN_N", "DE": "COM_485_DE", "D": "COM_485_TX",
                                                   "GND": "GND", "A": "COM_485_A1", "B": "COM_485_B1", "VCC": "+3V3"}, bom="THVD1400DR")
    g.part(S, "U6011", thvd, "THVD1400", g.SOIC8, {"R": "COM_485_RX_B", "~{RE}": "GND", "DE": "GND", "D": "GND",
                                                   "GND": "GND", "A": "COM_485_A2", "B": "COM_485_B2", "VCC": "+3V3"}, bom="THVD1400DR")
    c("100nF", "+3V3", count=2); r("10k", "COM_485_DE", "GND"); r("10k", "COM_485_RXEN_N", "GND")
    relay = g.box_symbol("G6K-2F", [(1, "COIL+"), (2, "NC1"), (3, "COM1"), (4, "NO1"), (5, "NO2"), (6, "COM2"), (7, "NC2"), (8, "COIL-")], ref="K")
    g.part(S, "K6010", relay, "G6K-2F 5V", g.OWN + "Relay_Omron_G6K-2F", {"COIL+": "+5V", "COIL-": "COM_485_TERM_K", "COM1": "COM_485_A1",
           "NO1": "COM_485_T1", "NC1": None, "COM2": "COM_485_A2", "NO2": "COM_485_T2", "NC2": None}, bom="G6K-2F-Y-TR DC5")
    r("120R", "COM_485_T1", "COM_485_B1"); r("120R", "COM_485_T2", "COM_485_B2")
    fet("COM_485_TERM", "COM_485_TERM_K"); r("100k", "COM_485_TERM", "GND"); diode("COM_485_TERM_K", "+5V")
    g.part(S, "J6010", "Connector:Mini-DIN-8", "RS-422", g.OWN + "MiniDIN-8_Horizontal",
           {"1": None, "2": None, "3": "COM_485_B1", "4": "GND", "5": "COM_485_B2", "6": "COM_485_A1", "7": None, "8": "COM_485_A2"},
           bom="Mini-DIN-8")
    g.part(S, "J6011", g.box_symbol("TERMINAL_5", [(1, "1"), (2, "2"), (3, "3"), (4, "4"), (5, "5")], ref="J"), "RS-485",
           "TerminalBlock:TerminalBlock_bornier-5_P5.08mm",
           {"1": "COM_485_A1", "2": "COM_485_B1", "3": "COM_485_A2", "4": "COM_485_B2", "5": "GND"}, bom="terminal 5-way")

    # ---------------------------------------------------------------- 20 mA current loop, isolated
    ISOV, ISOG = "COM_LOOP_ISO12", "COM_LOOP_ISOGND"
    g.part(S, "Q%d" % n["Q"], "Transistor_FET:AO3401A", "AO3401A", g.SOT23, {"G": "COM_LOOP_PG", "S": "+5V", "D": "COM_LOOP_5V"}, bom="AO3401A"); n["Q"] += 1
    r("100k", "+5V", "COM_LOOP_PG"); fet("COM_LOOP_EN", "COM_LOOP_PG"); r("100k", "COM_LOOP_EN", "GND")
    fuse("COM_LOOP_5V", "COM_LOOP_5VF")
    g.part(S, "U6020", g.box_symbol("B0512S", [(1, "-VIN"), (2, "+VIN"), (3, "-VOUT"), (4, "+VOUT")]), "B0512S-1W",
           "Converter_DCDC:Converter_DCDC_Murata_MEE1SxxxxSC_THT", {"-VIN": "GND", "+VIN": "COM_LOOP_5VF", "-VOUT": ISOG, "+VOUT": ISOV},
           bom="B0512S-1WR3")
    c("4.7uF", "COM_LOOP_5VF"); c("4.7uF", ISOV, ISOG)
    # supply-present line back across the barrier
    r("10k", ISOV, "COM_LOOP_PL"); pc817("U6021", "COM_LOOP_PL", ISOG, "GND", "COM_LOOP_PWR_N"); r("100k", AON, "COM_LOOP_PWR_N")
    # two 20 mA sources: 1.25 V across 62 ohm
    for i, name in enumerate(("TX", "RX")):
        g.part(S, "U%d" % (6022 + i), "Regulator_Linear:LM317L_SO8", "LM317L", g.SOIC8,
               {"VI": ISOV, "VO": "COM_LOOP_%s_VO" % name, "ADJ": "COM_LOOP_%s_SRC" % name, "NC": None}, bom="LM317LZ/NOPB SO-8")
        r("62R", "COM_LOOP_%s_VO" % name, "COM_LOOP_%s_SRC" % name)
    c("100nF", ISOV, ISOG)
    # send: the FPGA lights an optocoupler, which turns on a 160 V transistor across the switch nodes
    r("220R", "+3V3", "COM_LOOP_TXA"); fet("COM_LOOP_TX", "COM_LOOP_TXK"); r("100k", "COM_LOOP_TX", "GND")
    pc817("U6024", "COM_LOOP_TXA", "COM_LOOP_TXK", "COM_LOOP_TXB", "COM_LOOP_SWA")
    g.part(S, "Q%d" % n["Q"], "Transistor_BJT:MMBT3904", "MMBT5551", g.SOT23, {"B": "COM_LOOP_TXB", "E": "COM_LOOP_SWB", "C": "COM_LOOP_SWA"},
           bom="MMBT5551"); n["Q"] += 1
    r("10k", "COM_LOOP_TXB", "COM_LOOP_SWB")
    # receive: loop current through an optocoupler's LED, 150 ohm beside it (about 8 mA before it lights), a diode against reversal
    pc817("U6025", "COM_LOOP_RLA", "COM_LOOP_RLB", "GND", "COM_LOOP_RX"); r("150R", "COM_LOOP_RLA", "COM_LOOP_RLB")
    diode("COM_LOOP_RLB", "COM_LOOP_RLA"); r("10k", "+3V3", "COM_LOOP_RX")
    # jumpers: 1-2 passive, 2-3 active (with the third jumper fitted)
    jumper("JP6021", "TX A", ["COM_LOOP_TXP", "COM_LOOP_SWA", "COM_LOOP_TX_SRC"])
    jumper("JP6022", "TX B", ["COM_LOOP_TXN", "COM_LOOP_SWB", "COM_LOOP_TXP"])
    jumper("JP6023", "TX RET", ["COM_LOOP_TXN", ISOG])
    jumper("JP6024", "RX A", ["COM_LOOP_RXP", "COM_LOOP_RLA", "COM_LOOP_RX_SRC"])
    jumper("JP6025", "RX B", ["COM_LOOP_RXN", "COM_LOOP_RLB", "COM_LOOP_RXP"])
    jumper("JP6026", "RX RET", ["COM_LOOP_RXN", ISOG])
    g.part(S, "J6020", "Connector:Screw_Terminal_01x04", "20mA LOOP", "TerminalBlock:TerminalBlock_bornier-4_P5.08mm",
           {"1": "COM_LOOP_TXP", "2": "COM_LOOP_TXN", "3": "COM_LOOP_RXP", "4": "COM_LOOP_RXN"}, bom="KF128-2.54-4P")

    # ---------------------------------------------------------------- instrument Ethernet: DP83640 (TI SNOSAY8F)
    g.part(S, "Y6030", "Oscillator:ASE-xxxMHz", "25MHz", "Oscillator:Oscillator_SMD_Abracon_ASE-4Pin_3.2x2.5mm",
           {"EN": "+3V3", "GND": "GND", "OUT": "COM_CLK25", "Vdd": "+3V3"}, bom="Y322525MNCCZ")
    g.part(S, "U6030", g.box_symbol("CDCLVC1104", [(1, "CLKIN"), (2, "1G"), (3, "Y0"), (4, "GND"), (5, "Y2"), (6, "VDD"), (7, "Y3"), (8, "Y1")]),
           "CDCLVC1104", "Package_SO:TSSOP-8_4.4x3mm_P0.65mm",
           {"CLKIN": "COM_CLK25", "1G": "+3V3", "Y0": "COM_CLK25_Y0", "Y1": "COM_CLK25_Y1", "Y2": "COM_CLK25_Y2", "Y3": "COM_CLK25_Y3",
            "GND": "GND", "VDD": "+3V3"}, bom="CDCLVC1104PWR")
    c("100nF", "+3V3", count=2); r("33R", "COM_CLK25_Y3", "COM_CLK25_FPGA")
    r("1k5", "+3V3", "COM_ETH_MDIO"); r("2k2", "+3V3", "COM_ETH_RST_N")
    phy = g.box_symbol("DP83640", [(1, "TX_CLK"), (2, "TX_EN"), (3, "TXD_0"), (4, "TXD_1"), (5, "TXD_2"), (6, "TXD_3"), (7, "PWRDOWN/INTN"),
                                   (8, "TCK"), (9, "TDO"), (10, "TMS"), (11, "~{TRST}"), (12, "TDI"), (13, "RD-"), (14, "RD+"), (15, "CD_VSS"),
                                   (16, "TD-"), (17, "TD+"), (18, "ANAVSS"), (19, "ANA33VDD"), (20, "VREF"), (21, "GPIO1"), (22, "GPIO2"),
                                   (23, "GPIO3"), (24, "CLK_OUT"), (25, "GPIO4"), (26, "LED_ACT"), (27, "LED_SPEED"), (28, "LED_LINK"),
                                   (29, "~{RESET}"), (30, "MDIO"), (31, "MDC"), (32, "IO_VDD_32"), (33, "X2"), (34, "X1"), (35, "IO_CORE_VSS"),
                                   (36, "GPIO8"), (37, "GPIO9"), (38, "RX_CLK"), (39, "RX_DV"), (40, "CRS"), (41, "RX_ER"), (42, "COL"),
                                   (43, "RXD_3"), (44, "RXD_2"), (45, "RXD_1"), (46, "RXD_0"), (47, "IO_VSS"), (48, "IO_VDD_48")])
    for k in (1, 2, 3):
        E = "COM_E%d_" % k
        g.part(S, "U%d" % (6030 + k), phy, "DP83640", "Package_QFP:LQFP-48_7x7mm_P0.5mm",
               {"TX_CLK": E + "TXCLK", "TX_EN": E + "TXEN", "TXD_0": E + "TXD0", "TXD_1": E + "TXD1", "TXD_2": E + "TXD2", "TXD_3": E + "TXD3",
                "PWRDOWN/INTN": E + "INT_N", "TCK": None, "TDO": None, "TMS": None, "~{TRST}": E + "TRST", "TDI": None,
                "RD-": E + "RDN", "RD+": E + "RDP", "TD-": E + "TDN", "TD+": E + "TDP",
                "CD_VSS": "GND", "ANAVSS": "GND", "IO_CORE_VSS": "GND", "IO_VSS": "GND",
                "ANA33VDD": "+3V3", "IO_VDD_32": "+3V3", "IO_VDD_48": "+3V3", "VREF": E + "VREF",
                "GPIO1": E + "CKEN", "GPIO2": None, "GPIO3": E + "EVT", "GPIO4": E + "TRG", "GPIO8": None, "GPIO9": None,
                "CLK_OUT": E + "CKO", "LED_ACT": E + "LACT", "LED_SPEED": None, "LED_LINK": E + "LLNK",
                "~{RESET}": "COM_ETH_RST_N", "MDIO": "COM_ETH_MDIO", "MDC": "COM_ETH_MDC", "X2": None, "X1": E + "X1",
                "RX_CLK": E + "RXCLK", "RX_DV": E + "RXDV", "CRS": None, "RX_ER": E + "RXER", "COL": (E + "COL") if k == 2 else None,
                "RXD_3": E + "RXD3", "RXD_2": E + "RXD2", "RXD_1": E + "RXD1", "RXD_0": E + "RXD0"}, bom="DP83640TVVX/NOPB")
        c("100nF", "+3V3", count=3); c("10uF", "+3V3")
        r("4k87", E + "VREF", "GND"); r("2k2", E + "TRST", "GND"); r("2k2", "+3V3", E + "CKEN")
        r("33R", "COM_CLK25_Y%d" % (k - 1), E + "X1"); r("33R", E + "CKO", E + "PTPCLK"); r("2k2", "+3V3", E + "INT_N")
        if k == 2: r("2k2", E + "COL", "GND")                   # address bit 0 low
        if k in (2, 3): r("2k2", "+3V3", E + "RXD3")            # address bit 1 high
        for net in ("TDP", "TDN", "RDP", "RDN"): r("49R9", "+3V3", E + net)
        c("100nF", E + "TCT"); c("100nF", E + "RCT"); r("0R", "+3V3", E + "TCT"); r("0R", "+3V3", E + "RCT")
        r("330R", "+3V3", E + "LEDG"); r("330R", "+3V3", E + "LEDY")
        g.part(S, "J%d" % (6030 + k), "Connector:RJ45_Hanrun_HR911105A_Horizontal", "ETH %d" % k, "Connector_RJ:RJ45_Hanrun_HR911105A_Horizontal",
               {"1": E + "TDP", "2": E + "TDN", "3": E + "RDP", "4": E + "TCT", "5": E + "RCT", "6": E + "RDN", "7": None, "8": "GND",
                "9": E + "LEDG", "10": E + "LLNK", "11": E + "LACT", "12": E + "LEDY", "SH": "GND"}, bom="HR911105A")

    # ---------------------------------------------------------------- level bank
    # feed: +12V through a P-FET the service controller turns on, then a 1 ohm shunt
    g.part(S, "Q%d" % n["Q"], "Transistor_FET:AO3401A", "AO3401A", g.SOT23, {"G": "COM_BK_PG", "S": "+12V", "D": "COM_BK_12F"}, bom="AO3401A"); n["Q"] += 1
    r("100k", "+12V", "COM_BK_PG"); r("100k", "COM_BK_PG", "COM_BK_PGK"); fet("COM_BK_EN", "COM_BK_PGK"); r("100k", "COM_BK_EN", "GND")
    r("1R", "COM_BK_12F", "COM_BK_12S"); c("10uF", "COM_BK_12S")
    # service-side control and readback
    sv = {"VCC": AON, "GND": "GND", "A0": AON, "A1": "GND", "A2": "GND", "SCL": "SVC_SCL", "SDA": "SVC_SDA", "~{INT}": "SVC_XINT",
          "P10": "COM_BK_EN", "P11": "COM_BK_ALERT_N", "P12": "COM_PLUG_5V_OK", "P13": "COM_PLUG_3V3_OK", "P14": "COM_LOOP_PWR_N",
          "P15": "COM_PLUG_DET_N", "P16": "COM_LOOP_EN", "P17": None}
    for grp in range(4): sv["P0%d" % (2 * grp)], sv["P0%d" % (2 * grp + 1)] = "COM_BK_S%dA" % grp, "COM_BK_S%dB" % grp
    g.part(S, "U6090", "Interface_Expansion:TCA9535DBR", "TCA9535", g.TSSOP24, sv, bom="TCA9535PWR"); c("100nF", AON)
    r("10k", AON, "COM_BK_ALERT_N"); r("100k", AON, "COM_PLUG_DET_N")
    r("10k", "COM_PLUG_5V", "COM_PLUG_5V_OK"); r("100k", "COM_PLUG_5V_OK", "GND")
    r("10k", "COM_PLUG_3V3", "COM_PLUG_3V3_OK"); r("100k", "COM_PLUG_3V3_OK", "GND")
    mon = [("U6091", "SVC_SDA", [("COM_BK_12F", "COM_BK_12S"), ("COM_BK_VR0", "COM_BK_V0"), ("COM_BK_VR1", "COM_BK_V1")]),
           ("U6092", "SVC_SCL", [("COM_BK_VR2", "COM_BK_V2"), ("COM_BK_VR3", "COM_BK_V3"), ("COM_PLUG_5VF", "COM_PLUG_5V")])]
    for ref, a0, chans in mon:
        pins = {"GND": "GND", "VS": AON, "A0": a0, "SCL": "SVC_SCL", "SDA": "SVC_SDA", "WARNING": None, "CRITICAL": "COM_BK_ALERT_N",
                "PV": None, "TC": None, "VPU": AON, "EP": "GND"}
        for i, (hi, lo) in enumerate(chans): pins["IN+%d" % (i + 1)], pins["IN-%d" % (i + 1)] = hi, lo
        g.part(S, ref, "Power_Management:INA3221", "INA3221", "Package_DFN_QFN:Texas_RGV0016A_VQFN-16-1EP_4x4mm_P0.65mm_EP2.1x2.1mm",
               pins, bom="INA3221AIRGVR"); c("100nF", AON)
    # group rails: LM317L, 240 ohm from VO to ADJ, and 105 + 287 + 324 ohm to ground. A FET to ground after the
    # 105 gives 1.25 x (1 + 105/240) = 1.80 V, one after the 287 gives 1.25 x (1 + 392/240) = 3.29 V, neither
    # gives 1.25 x (1 + 716/240) = 4.98 V. The gates are pulled up, so an unprogrammed expander means 1.8 V.
    for grp in range(4):
        V = "COM_BK_"
        g.part(S, "U%d" % (6093 + grp), "Regulator_Linear:LM317L_SO8", "LM317L", g.SOIC8,
               {"VI": "COM_BK_12S", "VO": V + "VR%d" % grp, "ADJ": V + "ADJ%d" % grp, "NC": None}, bom="LM317LZ/NOPB SO-8")
        c("100nF", "COM_BK_12S"); c("1uF", V + "VR%d" % grp); c("1uF", V + "V%d" % grp)
        r("240R", V + "VR%d" % grp, V + "ADJ%d" % grp); r("105R", V + "ADJ%d" % grp, V + "N%dA" % grp)
        r("287R", V + "N%dA" % grp, V + "N%dB" % grp); r("324R", V + "N%dB" % grp, "GND")
        fet(V + "S%dA" % grp, V + "N%dA" % grp); fet(V + "S%dB" % grp, V + "N%dB" % grp)
        r("100k", AON, V + "S%dA" % grp); r("100k", AON, V + "S%dB" % grp)
        r("1R", V + "VR%d" % grp, V + "V%d" % grp)
        # the pull resistors' expander, its port side on the group rail
        bus = grp // 2
        pins = {"V_{CCI}": "+3V3", "V_{CCP}": V + "V%d" % grp, "GND": "GND", "ADDR": "+3V3" if grp % 2 else "GND",
                "~{RESET}": V + "XRST%d" % grp, "~{INT}": None, "SCL": "COM_SCL%d" % bus, "SDA": "COM_SDA%d" % bus}
        for b in range(8): pins["P%d" % b] = V + "PU%d" % (grp * 8 + b)
        g.part(S, "U%d" % (6097 + grp), "Interface_Expansion:TCA6408APW", "TCA6408A", TSSOP16, pins, bom="TCA6408APWR")
        r("10k", "+3V3", V + "XRST%d" % grp); c("100nF", "+3V3"); c("100nF", V + "V%d" % grp)
    # the 32 lines
    for i in range(32):
        grp = i // 8
        g.part(S, "U%d" % (6110 + i), "Logic_LevelTranslator:SN74LVC1T45DBV", "SN74LVC1T45", SOT236,
               {"VCCA": "+2V5" if i < LINES_2V5 else "+3V3", "GND": "GND", "A": "COM_BK_D%d" % i, "B": "COM_BK_B%d" % i, "DIR": "COM_BK_DIR%d" % i, "VCCB": "COM_BK_V%d" % grp},
               bom="SN74LVC1T45DBVR")
        r("10k", "COM_BK_DIR%d" % i, "GND")                     # reads the line until the FPGA says otherwise
        r("100R", "COM_BK_B%d" % i, "COM_BK_L%d" % i); r("4k7", "COM_BK_PU%d" % i, "COM_BK_L%d" % i); tvs("COM_BK_L%d" % i)
    c("100nF", "+3V3", count=8)
    # port-plug power, ID bus and the header
    fuse("+5V", "COM_PLUG_5VF"); r("100mR", "COM_PLUG_5VF", "COM_PLUG_5V"); fuse("+3V3", "COM_PLUG_3V3")
    r("4k7", "+3V3", "COM_PLUG_SDA"); r("4k7", "+3V3", "COM_PLUG_SCL")
    r("100R", "COM_PLUG_SDA", "COM_PLUG_SDA_L"); r("100R", "COM_PLUG_SCL", "COM_PLUG_SCL_L"); r("100R", "COM_PLUG_DET_N", "COM_PLUG_DET_L")
    tvs("COM_PLUG_SDA_L"); tvs("COM_PLUG_SCL_L"); tvs("COM_PLUG_DET_L")
    hdr = {"1": "COM_PLUG_5V", "2": "COM_PLUG_5V", "3": "COM_PLUG_3V3", "4": "COM_PLUG_SDA_L", "5": "COM_PLUG_SCL_L", "6": "COM_PLUG_DET_L",
           "7": "GND", "8": "GND", "49": "GND", "50": "GND"}
    for grp in range(4):
        base = 9 + 10 * grp
        for b in range(8): hdr[str(base + b)] = "COM_BK_L%d" % (grp * 8 + b)
        hdr[str(base + 8)] = "COM_BK_V%d" % grp; hdr[str(base + 9)] = "GND"
    g.part(S, "J6040", "Connector_Generic:Conn_02x25_Odd_Even", "PORT PLUG", "Connector_IDC:IDC-Header_2x25_P2.54mm_Vertical", hdr,
           bom="321050RG0ABK00A04")
