"""Jezebel sheet "Glue and prototype area": uncommitted DIP positions for 1980s glue chips and other
old parts, a direct tap of the 5 V Atari bus, sixteen 5 V patch lines to the board FPGA so it can stand
in for a missing chip, and fused power headers whose positive rails the service controller reads.

Built by tools/make_jezebel.py through build(g); see the sheet contract the integrator keeps."""

KEY = "proto"
TITLE = "Glue and prototype area"

# Supplier numbers as the jlcsearch mirror showed them on 2026-12-11.
LCSC = {
    "SN74LVC1T45DBVR":       "C7843",       # 182,131 in stock
    "74HC595PW":             "C52140499",   # 12,767
    "SMD1206P050TF/24":      "C492011",     # 4,366; 0.5 A hold, 24 V
    "INA3221AIRGVR":         "C181255",     # already on the Power sheet
    "DIP-40 socket":         "C2874018",    # 2,705; round-hole (machined) socket, hand-fitted
    "pin header 1x40 2.54":  "C429959",     # 11,680; cut to length, hand-fitted
}

UNCONFIRMED = {
    "R 100R (bus tap)":      "series value is our choice, not from a reference design",
    "R 100mR (shunt)":       "chosen for 50 mV at 0.5 A against the INA3221's 163.8 mV range (from memory of the data sheet)",
    "SMD1206P050TF/24":      "hold and trip currents are from the stock listing, not a data sheet",
    "SN74LVC1T45DBVR":       "DIR referenced to VCCA and high = A to B: from memory of TI's data sheet and KiCad's symbol, not re-read",
    "74HC595PW":             "run at 3.3 V; its outputs are undefined until first latched, which is why ~OE has a pull-up",
    "DIP sockets 16/20/28":  "no supplier number looked up; only the 40-pin socket was searched",
    "INA3221 address":       "0x43 with A0 tied to SCL: from memory of the data sheet's address table",
}

# (socket, pins, footprint, pins that get a supply jumper)
SOCKETS = [
    (1, 16, "Package_DIP:DIP-16_W7.62mm_Socket", [16, 8, 7]),
    (2, 16, "Package_DIP:DIP-16_W7.62mm_Socket", [16, 8, 7]),
    (3, 20, "Package_DIP:DIP-20_W7.62mm_Socket", [20, 10]),
    (4, 20, "Package_DIP:DIP-20_W7.62mm_Socket", [20, 10]),
    (5, 28, "jezebel:DIP-28_W7.62mm_W15.24mm_Socket", [28, 14, 12]),
    (6, 40, "Package_DIP:DIP-40_W15.24mm_Socket", [40, 20]),
]

# The 5 V Atari bus as the core sheet names it (make_jezebel.py READ and DRIVEN).
BUS = (["A%d" % i for i in range(16)] + ["D%d" % i for i in range(8)]
       + ["PHI2", "R//W", "HALT", "/REF", "/RST", "/IRQ", "/NMI", "RDY"]
       + ["GTIAsel", "/POKEYCS", "/PIACS", "/CCTL", "D1xx", "S4", "S5", "/MPD", "/EXTSEL"])

PATCH = 16
FAST_DIR = 8          # lines 0 to 7 have their direction straight from the FPGA

FPGA_SIGNALS = (
    [("PRO_PATCH_A%d" % i, "3V3", "io", "patch line %d, 3.3 V side" % i) for i in range(PATCH)]
    + [("PRO_PATCH_DIR%d" % i, "3V3", "out", "patch line %d direction, high = FPGA drives; pulled low" % i) for i in range(FAST_DIR)]
    + [("PRO_DIR_SER", "3V3", "out", "direction shift register for patch lines 8 to 15: data"),
       ("PRO_DIR_SCK", "3V3", "out", "direction shift register: shift clock"),
       ("PRO_DIR_LATCH", "3V3", "out", "direction shift register: latch"),
       ("PRO_DIR_OEn", "3V3", "out", "direction shift register: output enable, low = on; pulled high")])
SOM_SIGNALS = []
SVC_SIGNALS = [("SVC_SDA", "service I2C bus: INA3221 at 0x43"), ("SVC_SCL", "service I2C bus: INA3221 at 0x43")]
RAILS = {"+5V": 0.5, "+3V3": 0.5, "+12V": 0.5, "-12V": 0.5, "-5V": 0.5, "+3V3_AON": 0.001}

HDR = "Connector_PinHeader_2.54mm:PinHeader_%s_P2.54mm_Vertical"
R0603 = "Resistor_SMD:R_0603_1608Metric"
R0805 = "Resistor_SMD:R_0805_2012Metric"
C0603 = "Capacitor_SMD:C_0603_1608Metric"


def _tap(net):
    return "PRO_BUS_" + net.replace("//", "").replace("/", "n")


def build(g):
    n = {"R": 8001, "C": 8001, "J": 8001, "JP": 8001, "F": 8001}
    def nxt(k):
        v = n[k]; n[k] += 1
        return "%s%d" % (k, v)
    def r(value, a, b, fp=R0603, bom=None):
        g.part(KEY, nxt("R"), "Device:R", value, fp, {"1": a, "2": b}, bom or "R " + value)
    def c(a, b="GND"):
        g.part(KEY, nxt("C"), "Device:C", "100nF", C0603, {"1": a, "2": b}, "C 100nF")
    def header(sym, value, fp, pins):
        g.part(KEY, nxt("J"), sym, value, fp, pins, "pin header 1x40 2.54")

    # --- Power for the area: each rail through a resettable fuse; the positive rails then through a
    # shunt the service controller reads. The sockets' +5 V jumpers take the same fused, measured +5 V.
    fused = {}
    for rail in ("+5V", "+3V3", "+12V", "-12V", "-5V"):
        t = rail.replace("+", "P").replace("-", "N")
        g.part(KEY, nxt("F"), "Device:Polyfuse", "0.5A 24V", "Fuse:Fuse_1206_3216Metric",
               {"1": rail, "2": "PRO_%s_F" % t}, "SMD1206P050TF/24")
        if rail.startswith("+"):
            r("100mR", "PRO_%s_F" % t, "PRO_%s" % t, fp=R0805, bom="R 100mR (shunt)")
            fused[rail] = "PRO_%s" % t
        else:
            fused[rail] = "PRO_%s_F" % t
    pins = {"GND": "GND", "VS": "+3V3_AON", "A0": "SVC_SCL", "SCL": "SVC_SCL", "SDA": "SVC_SDA",
            "WARNING": None, "CRITICAL": None, "PV": None, "TC": None, "VPU": "+3V3_AON", "EP": "GND"}
    for i, rail in enumerate(("+5V", "+3V3", "+12V")):
        t = rail.replace("+", "P")
        pins["IN+%d" % (i + 1)], pins["IN-%d" % (i + 1)] = "PRO_%s_F" % t, "PRO_%s" % t
    g.part(KEY, "U8130", "Power_Management:INA3221", "INA3221",
           "Package_DFN_QFN:Texas_RGV0016A_VQFN-16-1EP_4x4mm_P0.65mm_EP2.1x2.1mm", pins, "INA3221AIRGVR")
    c("+3V3_AON")
    # power header: rails on the odd pins, ground on the even ones
    order = ["+5V", "+3V3", "+12V", "-12V", "-5V"]
    pins = {}
    for i in range(6):
        pins["Pin_%d" % (2 * i + 1)] = fused[order[i]] if i < len(order) else "GND"
        pins["Pin_%d" % (2 * i + 2)] = "GND"
    header("Connector_Generic:Conn_02x06_Odd_Even", "Prototype power", HDR % "2x06", pins)

    # --- Six uncommitted DIP positions. Every pin goes to its own header pin and nowhere else. A
    # three-pin jumper on each usual supply pin can tie it to the fused +5 V or to ground; open as built.
    for s, npins, fp, supply in SOCKETS:
        sym = g.box_symbol("DIP%d_position" % npins, [(i, str(i)) for i in range(1, npins + 1)], ref="U")
        net = lambda p: "PRO_S%d_P%d" % (s, p)
        g.part(KEY, "U%d" % (8000 + s), sym, "DIP-%d position" % npins, fp,
               {str(p): net(p) for p in range(1, npins + 1)},
               "DIP-40 socket" if npins == 40 else "DIP sockets 16/20/28")
        half = npins // 2
        hsym = "Connector_Generic:Conn_01x%02d" % half
        header(hsym, "S%d pins 1-%d" % (s, half), HDR % ("1x%02d" % half),
               {"Pin_%d" % (i + 1): net(i + 1) for i in range(half)})
        header(hsym, "S%d pins %d-%d" % (s, npins, half + 1), HDR % ("1x%02d" % half),
               {"Pin_%d" % (i + 1): net(npins - i) for i in range(half)})      # runs beside the socket's far row
        for p in supply:
            g.part(KEY, nxt("JP"), "Jumper:Jumper_3_Open", "S%d pin %d" % (s, p), HDR % "1x03",
                   {"A": fused["+5V"], "C": net(p), "B": "GND"}, "pin header 1x40 2.54")
        c(fused["+5V"])                  # rail decoupling placed at the socket, not across its pins

    # --- A direct tap of the 5 V Atari bus: one series resistor per line, no drivers.
    pins = {}
    for i, name in enumerate(BUS):
        r("100R", name, _tap(name), bom="R 100R (bus tap)")
        pins["Pin_%d" % (i + 1)] = _tap(name)
    for i in range(len(BUS), 50): pins["Pin_%d" % (i + 1)] = "GND"
    header("Connector_Generic:Conn_02x25_Odd_Even", "Atari bus tap", HDR % "2x25", pins)

    # --- Sixteen patch lines: one SN74LVC1T45 each, 3.3 V to the FPGA and 5 V to the header. The part
    # has no enable; with DIR low (its pull-down) the line is an input to the FPGA and the 5 V side is
    # not driven. Lines 0 to 7 take DIR from the FPGA, 8 to 15 from a shift register.
    pins = {}
    for i in range(PATCH):
        d = "PRO_PATCH_DIR%d" % i
        g.part(KEY, "U%d" % (8101 + i), "Logic_LevelTranslator:SN74LVC1T45DBV", "SN74LVC1T45",
               "Package_TO_SOT_SMD:SOT-23-6",
               {"VCCA": "+3V3", "GND": "GND", "A": "PRO_PATCH_A%d" % i, "B": "PRO_PATCH%d" % i, "DIR": d, "VCCB": "+5V"},
               "SN74LVC1T45DBVR")
        r("10k", d, "GND"); c("+3V3"); c("+5V")
        pins["Pin_%d" % (2 * i + 1)], pins["Pin_%d" % (2 * i + 2)] = "PRO_PATCH%d" % i, "GND"
    header("Connector_Generic:Conn_02x16_Odd_Even", "FPGA patch lines", HDR % "2x16", pins)
    q = {"Q" + "ABCDEFGH"[i]: "PRO_PATCH_DIR%d" % (FAST_DIR + i) for i in range(8)}
    q.update({"QH'": None, "~{SRCLR}": "+3V3", "SRCLK": "PRO_DIR_SCK", "RCLK": "PRO_DIR_LATCH", "~{OE}": "PRO_DIR_OEn",
              "SER": "PRO_DIR_SER", "VCC": "+3V3", "GND": "GND"})
    g.part(KEY, "U8120", "74xx:74HC595", "74HC595", "Package_SO:TSSOP-16_4.4x5mm_P0.65mm", q, "74HC595PW")
    r("10k", "+3V3", "PRO_DIR_OEn"); c("+3V3")


README = [
    "### Glue and prototype area",
    "",
    "A place to add 1980s glue chips and other old parts that have no modern equivalent, or to let the board FPGA "
    "stand in for one. Nothing here is connected to the machine until a jumper wire is fitted.",
    "",
    "- **Six uncommitted DIP positions** (U8001 to U8006): two 16-pin (a 14-pin chip sits at the pin 1 end), two "
    "20-pin, one 28-pin with holes for both narrow and wide bodies (a 24-pin chip sits at the pin 1 end), one 40-pin. "
    "Every pin goes to its own pin of a header beside that row and to nothing else. The second header of each "
    "position is numbered down from the highest pin, so each header pin faces its socket pin.",
    "- **Supply is not pre-wired.** A three-pin jumper on each usual supply pin ties it to the area's +5 V, to ground, "
    "or (as built) to neither: pins 16, 8 and 7 on the 16-pin positions, 20 and 10 on the 20-pin, 28, 14 and 12 on the "
    "28-pin, 40 and 20 on the 40-pin. Chips with supplies elsewhere (a 6502 has +5 V on pin 8) take jumper wires from "
    "the power header. One 100 nF sits on the area's +5 V at each position; it is rail decoupling beside the socket, "
    "not a capacitor across the socket's pins, so it never loads a pin used as a signal.",
    "- **Atari bus tap** (2x25 header): A0-A15, D0-D7, PHI2, R/W, HALT, /REF, /RST, /IRQ, /NMI, RDY, the GTIA, POKEY "
    "and PIA selects, /CCTL, D1xx, S4, S5, /MPD and /EXTSEL, each through 100 ohm, the last nine pins ground. It is a "
    "direct tap with no drivers. With nothing plugged in it adds a short stub, the resistor and a header pin to each "
    "line (a few picofarads; not measured). Whatever is wired to it loads the bus directly behind 100 ohm, and a "
    "wiring mistake shows on the machine as it would on a real one.",
    "- **Sixteen patch lines** (2x16 header, signal on odd pins, ground on even): one SN74LVC1T45 per line between the "
    "board FPGA at 3.3 V and the header at 5 V, so the FPGA can act as a PAL or a custom gate array wired by jumpers "
    "into a position or the bus. Each line is either driven by the FPGA or read by it; the part has no off state "
    "of its own, so a line whose DIR is low is an input and its 5 V side is not driven. DIR is pulled low. Lines 0 to "
    "7 have DIR straight from the FPGA and can turn round every cycle; lines 8 to 15 take DIR from a 74HC595, which "
    "is slow to change, so they suit fixed inputs and outputs. The 5 V side has no series resistor and no clamp "
    "beyond the part's own.",
    "- **Power header** (2x06): +5 V, +3.3 V, +12 V, -12 V and -5 V, each through a 0.5 A resettable fuse, with ground "
    "on every even pin. Ground is not fused. The fuses are the only protection.",
    "- **Current readback**: the three positive rails each pass a 100 milliohm shunt after the fuse into an INA3221 "
    "(U8130) on the service I2C bus at address 0x43, powered from +3V3_AON, so the service controller reads the "
    "voltage and current the area takes on +5 V, +3.3 V and +12 V. The positions' +5 V jumpers are fed from the "
    "measured side. **-12 V and -5 V are fused but not read**: the INA3221 cannot measure a rail below ground, and no "
    "negative-rail monitor is drawn.",
    "- **Prototype grid** (layout stage, not schematic parts): a plain 0.1 inch grid of plated holes, about 20 by 30 "
    "holes (51 by 76 mm) beside the positions, each hole isolated, with a +5 V strip along one long edge, a +3.3 V "
    "strip along the other and a ground strip at each end, the strips fed from this sheet's fused rails. Size is a "
    "proposal until the board outline exists.",
    "",
    "Board FPGA signals: 28 (16 patch lines, 8 direction lines, 4 for the direction shift register). "
    "Service bus address used: 0x43.",
    "",
    "Open: the dual-width 28-pin footprint (`jezebel:DIP-28_W7.62mm_W15.24mm_Socket`) is still to be drawn; supplier "
    "numbers for the 16, 20 and 28-pin sockets were not looked up; the 100 ohm, the shunt value and the fuse figures "
    "are not from data sheets; the SN74LVC1T45's DIR sense was not re-read.",
]
