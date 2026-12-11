# Jezebel sheet module: sound chip sockets and audio. Wired into tools/make_jezebel.py by its
# SHEETS list; see hardware/jezebel/README.md for the board. References 3000-3999, nets AUD_*.
#
# What is on the sheet
#   - Seven sound chip sockets with the chips' own pinouts, on one 5 V sound bus behind level
#     shifters: two SID (6581 or 8580), two POKEY, one AY-3-8910 / YM2149, one SN76489, one YM2151
#     with its YM3012 converter.
#   - Two PCM3168A codecs (6 inputs and 8 outputs each) in single-ended input mode: every socket
#     has its own converter input; line in, microphone and the Atari core's own sound have theirs.
#   - Line out (3.5 mm and RCA), headphones, a speaker amplifier on a header, the remaining
#     converter outputs on a header, optical and coaxial S/PDIF each way, MIDI in, out and thru.
#   - Two INA3221 monitors on the service bus for the supplies this sheet filters or selects.
#
# Sources (PDFs in the session scratch folder jz-ds/): TI PCM3168A SBAS452A (pins table 7 section,
# single-ended input 9.3.1, layout 12.1.3-12.1.7, I2C address 1000 1 ADR1 ADR0); Yamaha YM3012
# catalog LSI-2130123 (pin diagram, basic circuit, CSH 1500 pF, RCOM 270 ohm); Yamaha YM2151
# catalog LSI-2121512; the bench's own pin lists for the 6581 (src/blocks/mos6581), the YM2149
# (src/blocks/ym2149), the SN76489 (src/blocks/sn76489) and POKEY (tools/make_jezebel.py U22).

KEY = "audio"
TITLE = "Sound sockets and audio"

LCSC = {
    "PCM3168APAPR": "C529289",
    "SN74LVC8T245PWR": "C27643",
    "SN74AHCT245PWR": "C10910",
    "SN74LVC245APWR": "C7848",
    "SN74LVC07APWR": "C7809",
    "NE5532DR": "C7426",
    "PAM8302AASCR": "C113367",
    "H11L1M": "C16587",
    "SN74HCU04APWR": "C2873199",
    "INA3221AIRGVR": "C181255",
    "BLM18PG121SN1D": "C14709",
    "1N4148WS": "C2128",
    "PESD15VS2UT": "C3011176",
    "PJ-320A-4P DIP": "C18185602",
}

UNCONFIRMED = {
    "DIP-28 socket": "not looked up; hand-fitted machined-pin socket",
    "DIP-40 socket": "not looked up; hand-fitted machined-pin socket",
    "DIP-24 socket 600mil": "not looked up; hand-fitted",
    "DIP-16 socket": "not looked up; hand-fitted",
    "RCA jack": "a search for RCA found only resistors; hand-fitted, part not chosen",
    "DIN-5 jack 180deg": "searches for DIN 5 and DS-5 found nothing; hand-fitted, part not chosen",
    "optical transmitter PLT133": "PLT133, DLT1111 not found in stock; hand-fitted. Pin order (1 IN, 2 VCC, 3 GND) is from memory",
    "optical receiver PLR135": "PLR135, DLR1111 not found in stock; hand-fitted. Pin order (1 OUT, 2 GND, 3 VCC) is from memory",
    "PJ-320A-4P DIP": "stocked (42,521) but its pin numbering was not read from a drawing; the footprint is still to be drawn",
    "H11L1M": "stocked (39,198); pins (1 anode, 2 cathode, 4 output, 5 ground, 6 supply) and the 3 V minimum supply are from memory",
    "PAM8302AASCR": "stocked (17,560); pins (1 SD, 3 IN+, 4 IN-, 5 VO+, 6 VDD, 7 GND, 8 VO-) and the package are from memory",
    "SN74HCU04APWR": "only 140 in stock on 2026-12-11; the biased-inverter receiver values are the usual ones, not calculated",
    "NE5532DR": "stocked (184,957); the standard dual op-amp pinout is from memory; all stage values on this sheet are estimates",
    "R divider": "every level divider ahead of a converter input is an estimate of the chip's output level, not a measurement",
    "DAC output stage": "the data sheet's figure 62 values could not be read from the PDF text; 4k7/4k7 with 1 nF is an estimate",
    "SID filter capacitors": "470 pF (6581) and 22 nF (8580) are the values Commodore's boards used, from memory",
    "header": "pin headers are not looked up",
    "shunt 100mR": "not looked up; values are estimates for about 0.5 A full scale",
}

# Nets that must reach the board FPGA (3.3 V).
_OUT24 = (["AUD_A%d" % i for i in range(5)] + ["AUD_RW", "AUD_RD_N", "AUD_WR_N", "AUD_RST_N",
          "AUD_CS_SID1_N", "AUD_CS_SID2_N", "AUD_CS_PK3_N", "AUD_CS_PK4_N", "AUD_CS_SN_N", "AUD_CS_YM_N",
          "AUD_AY_BDIR", "AUD_AY_BC1",
          "AUD_CLK_SID1", "AUD_CLK_SID2", "AUD_CLK_PK3", "AUD_CLK_PK4", "AUD_CLK_AY", "AUD_CLK_SN", "AUD_CLK_YM"])
FPGA_SIGNALS = (
    [("AUD_D%d" % i, "3V3", "io", "sound bus data") for i in range(8)]
    + [("AUD_DIR", "3V3", "out", "data shifter direction, high = FPGA to sockets"),
       ("AUD_OE_N", "3V3", "out", "data shifter enable; pulled high (off)"),
       ("AUD_OUT_OE_N", "3V3", "out", "enable for the 24 driven lines; pulled high (off), sockets then sit in reset")]
    + [(n, "3V3", "out", "sound bus, driven to 5 V by a 74AHCT245") for n in _OUT24]
    + [("AUD_IRQ_N", "3V3", "in", "wired-OR interrupt of both POKEYs and the YM2151"),
       ("AUD_SN_READY", "3V3", "in", "SN76489 READY"),
       ("AUD_SCKI", "3V3", "out", "codec system clock, 24.576 MHz for 48 kHz at 512 fs (clock-capable pin not needed)"),
       ("AUD_BCK", "3V3", "out", "bit clock, both codecs, both directions"),
       ("AUD_LRCK", "3V3", "out", "word clock, both codecs, both directions"),
       ("AUD_ADC_A", "3V3", "in", "codec A's six inputs, TDM on DOUT1"),
       ("AUD_ADC_B", "3V3", "in", "codec B's six inputs, TDM on DOUT1"),
       ("AUD_DAC_A", "3V3", "out", "codec A's eight outputs, TDM on DIN1"),
       ("AUD_DAC_B", "3V3", "out", "codec B's eight outputs, TDM on DIN1"),
       ("AUD_CODEC_RST_N", "3V3", "out", "both codecs' reset; pulled low"),
       ("AUD_SDA", "3V3", "io", "codec control bus (I2C), codec A 0x44, codec B 0x45"),
       ("AUD_SCL", "3V3", "out", "codec control bus"),
       ("AUD_SPK_ON", "3V3", "out", "speaker amplifier on; pulled low (off)"),
       ("AUD_SPDIF_OUT", "3V3", "out", "S/PDIF out, optical and coaxial together"),
       ("AUD_SPDIF_IN_OPT", "3V3", "in", "S/PDIF in, optical"),
       ("AUD_SPDIF_IN_COAX", "3V3", "in", "S/PDIF in, coaxial"),
       ("AUD_MIDI_TX", "3V3", "out", "MIDI out, idle high"),
       ("AUD_MIDI_RX", "3V3", "in", "MIDI in, after the opto-isolator")])
SOM_SIGNALS = []
SVC_SIGNALS = [("SVC_SDA", "two INA3221 monitors at 0x42 and 0x43"), ("SVC_SCL", "the same")]
RAILS = {"+5V": 1.2, "+3V3": 0.15, "+12V": 0.15, "-12V": 0.08, "+9V": 0.05, "+3V3_AON": 0.002}

README = [
    "### Sound sockets and audio (`tools/jezebel_sheets/audio.py`)",
    "",
    "- **Sockets, true pinouts:** two SID (U3010, U3011), two POKEY (U3012, U3013), AY-3-8910 or YM2149 (U3014), "
    "SN76489 (U3015), YM2151 (U3016) with its YM3012 (U3017). An original chip or an FPGA module fits each.",
    "- **Sound bus:** 8 data lines through an SN74LVC8T245, 24 driven lines through three 74AHCT245 at 5 V, two lines "
    "read back through a 74LVC245. With the FPGA unloaded the driven lines are released: selects are pulled high, the "
    "AY's BDIR and BC1 low, and reset low, so the sockets sit quiet in reset.",
    "- **SID supply:** a three-pin jumper per socket picks +12V (6581) or +9V (8580). 470 pF filter capacitors are "
    "always fitted; a jumper per capacitor adds 22 nF in parallel for an 8580. The wrong jumper for the chip gives the "
    "wrong supply or filter, as on a real board. EXT IN and the two paddle pins are on a header.",
    "- **POKEY and AY ports:** the paddle, keyboard and serial pins of each extra POKEY, and the AY's two 8-bit ports, "
    "are on headers with nothing attached.",
    "- **Codecs:** two PCM3168A, chosen over the AK4619VN because the sockets alone need nine inputs and one AK4619 has "
    "four. Single-ended input mode (1 Vrms full scale), TDM on one data line each way, I2C control. Inputs: codec A = "
    "SID 1, SID 2, POKEY 3, POKEY 4, AY left (A + B/2), AY right (C + B/2); codec B = SN76489, YM2151 left, YM2151 "
    "right, line in left, line in right or microphone (jumper J3050), the Atari core's own sound (tapped from "
    "MONITOR_AUDIO). Outputs: codec A 1-2 line out, 3-4 headphones, 5 speaker; codec A 6-8 and all of codec B on "
    "header J3060 as differential pairs.",
    "- **S/PDIF:** optical and coaxial out from one FPGA line; optical in and coaxial in on a line each. **MIDI:** in "
    "through an H11L1 opto-isolator, out and thru through 74LVC07 open-drain buffers and 220 ohm, 5-pin DIN each.",
    "- **Supplies and ground:** one ground net. The codecs' data sheet asks for all their ground pins joined under the "
    "part on the analog ground, so the audio section is to be laid out as its own area of the plane, joined to the "
    "rest under the codecs, with the sockets' digital bus kept out of it. Analog 5 V (AUD_5VA) is +5V through a ferrite "
    "and 100 uF; whether that is clean enough is not measured, and a linear regulator from +12V is the fallback. "
    "Op-amps run from +12V and -12V through 10 ohm and 10 uF each.",
    "- **Logic supply:** the level shifters run from +5V directly; the monitored socket supply AUD_5VS feeds the sockets and their pull-ups only.",
    "- **Monitoring (service bus):** INA3221 U3090 at 0x42: analog 5 V, SID 1 supply, SID 2 supply. INA3221 U3091 at "
    "0x43: socket 5 V, speaker amplifier feed, op-amp +12 V. Not monitored: the op-amp -12 V feed (the monitor cannot "
    "read a negative rail) and +3V3 to the codecs' logic. Nothing on this sheet is switched electronically, so there "
    "are no fault lines.",
    "- **Protection:** MIDI out and thru pins have the board's discharge diodes. Audio jacks are left bare, as the "
    "monitor jack's audio pin is: a diode to ground would clip a signal that swings below it. MIDI in is isolated.",
    "- **Not drawn:** a proper headphone driver (the headphone outputs are op-amp stages through 33 ohm, enough for "
    "modest level only; MAX97220 shows 209 in stock); a microphone bias switch; muting of the outputs at power-up, "
    "which the codec data sheet recommends; balanced outputs; volume controls (all levels are set in the codecs).",
    "- **Unverified:** every divider and gain value is an estimate; the YM3012 output stage follows Yamaha's basic "
    "circuit with NE5532s on +-12 V in place of the NJM4560; the TDM clocking of two codecs from one bit clock; "
    "jack, optical module and DIN pin numbers; the SN76489's data pins follow TI's naming, where D0 is the high bit.",
]


def build(g):
    K = KEY
    n = {"R": 3001, "C": 3001, "D": 3001, "L": 3001}
    R0603, C0603, C0805, SOT23, SOD323 = g.R0603, g.C0603, g.C0805, g.SOT23, g.SOD323
    SOIC8, TSSOP14, TSSOP20, TSSOP24 = g.SOIC8, g.TSSOP14, g.TSSOP20, g.TSSOP24
    C1206 = "Capacitor_SMD:C_1206_3216Metric"
    HDR = "Connector_PinHeader_2.54mm:PinHeader_%dx%02d_P2.54mm_Vertical"

    def r(value, a, b, bom=None):
        g.part(K, "R%d" % n["R"], "Device:R", value, R0603, {"1": a, "2": b}, bom=bom or ("R " + value)); n["R"] += 1

    def c(value, a, b="GND", count=1, fp=None):
        for _ in range(count):
            big = "uF" in value and float(value.split("uF")[0]) >= 10
            g.part(K, "C%d" % n["C"], "Device:C", value, fp or (C1206 if big else C0805 if "uF" in value else C0603),
                   {"1": a, "2": b}, bom="C " + value); n["C"] += 1

    def ferrite(a, b):
        g.part(K, "L%d" % n["L"], "Device:L", "120R@100MHz", "Inductor_SMD:L_0603_1608Metric", {"1": a, "2": b}, bom="BLM18PG121SN1D"); n["L"] += 1

    def header(ref, name, nets, rows=1):
        cols = len(nets) // rows
        sym = "Connector_Generic:Conn_01x%02d" % cols if rows == 1 else "Connector_Generic:Conn_02x%02d_Odd_Even" % cols
        g.part(K, ref, sym, name, HDR % (rows, cols), {str(i + 1): net for i, net in enumerate(nets)}, bom="header")

    def socket(ref, name, names, nets, fp, bom):
        sym = g.box_symbol(name, [(i + 1, nm) for i, nm in enumerate(names)])
        pins = {str(i + 1): nets[nm] for i, nm in enumerate(names)}
        g.part(K, ref, sym, name, fp, pins, bom=bom)

    # ---------------------------------------------------------------------------------------
    # Supplies this sheet filters, each through a shunt read by a monitor on the service bus
    # ---------------------------------------------------------------------------------------
    AON = "+3V3_AON"
    ferrite("+5V", "AUD_5VA_F"); c("100uF", "AUD_5VA_F"); r("100mR", "AUD_5VA_F", "AUD_5VA", bom="shunt 100mR"); c("10uF", "AUD_5VA")
    r("100mR", "+5V", "AUD_5VS", bom="shunt 100mR"); c("10uF", "AUD_5VS")                       # the sockets' 5 V
    r("100mR", "+5V", "AUD_SPK_V", bom="shunt 100mR"); c("10uF", "AUD_SPK_V")                   # speaker amplifier
    r("10R", "+12V", "AUD_12VA_F"); c("10uF", "AUD_12VA_F"); r("100mR", "AUD_12VA_F", "AUD_12VA", bom="shunt 100mR"); c("100nF", "AUD_12VA")
    r("10R", "-12V", "AUD_N12VA"); c("10uF", "AUD_N12VA"); c("100nF", "AUD_N12VA")
    for s in ("1", "2"):
        # 6581: +12V; 8580: +9V. Three-pin jumper, then the shunt.
        header("J302%s" % s, "SID %s supply: 1-2 12V (6581), 2-3 9V (8580)" % s,
               ["+12V", "AUD_SID%s_VSEL" % s, "+9V"])
        r("100mR", "AUD_SID%s_VSEL" % s, "AUD_SID%s_VDD" % s, bom="shunt 100mR"); c("10uF", "AUD_SID%s_VDD" % s); c("100nF", "AUD_SID%s_VDD" % s)
    mon = "Package_DFN_QFN:Texas_RGV0016A_VQFN-16-1EP_4x4mm_P0.65mm_EP2.1x2.1mm"
    for ref, a0, chans in (("U3090", "SVC_SDA", [("AUD_5VA_F", "AUD_5VA"), ("AUD_SID1_VSEL", "AUD_SID1_VDD"), ("AUD_SID2_VSEL", "AUD_SID2_VDD")]),
                           ("U3091", "SVC_SCL", [("+5V", "AUD_5VS"), ("+5V", "AUD_SPK_V"), ("AUD_12VA_F", "AUD_12VA")])):
        pins = {"GND": "GND", "VS": AON, "A0": a0, "SCL": "SVC_SCL", "SDA": "SVC_SDA", "WARNING": None, "CRITICAL": None,
                "PV": None, "TC": None, "VPU": AON, "EP": "GND"}
        for i, (hi, lo) in enumerate(chans): pins["IN+%d" % (i + 1)], pins["IN-%d" % (i + 1)] = hi, lo
        g.part(K, ref, "Power_Management:INA3221", "INA3221", mon, pins, bom="INA3221AIRGVR"); c("100nF", AON)

    # ---------------------------------------------------------------------------------------
    # The 5 V sound bus and its level shifters
    # ---------------------------------------------------------------------------------------
    def b5(net): return net.replace("AUD_", "AUD5_", 1)
    pins = {"V_{CCA}": "+3V3", "V_{CCB}": "+5V", "GND": "GND", "DIR": "AUD_DIR", "~{OE}": "AUD_OE_N"}
    for i in range(8): pins["A%d" % (i + 1)], pins["B%d" % (i + 1)] = "AUD_D%d" % i, "AUD5_D%d" % i
    g.part(K, "U3001", "Logic_LevelTranslator:SN74LVC8T245", "SN74LVC8T245", TSSOP24, pins, bom="SN74LVC8T245PWR")
    c("100nF", "+3V3"); c("100nF", "+5V"); r("10k", "+3V3", "AUD_OE_N"); r("10k", "+3V3", "AUD_DIR")
    for k in range(3):
        pins = {"A->B": "+5V", "CE": "AUD_OUT_OE_N", "VCC": "+5V", "GND": "GND"}
        for i in range(8): pins["A%d" % i], pins["B%d" % i] = _OUT24[k * 8 + i], b5(_OUT24[k * 8 + i])
        g.part(K, "U%d" % (3002 + k), "74xx:74HC245", "74AHCT245", TSSOP20, pins, bom="SN74AHCT245PWR"); c("100nF", "+5V")
    r("10k", "+3V3", "AUD_OUT_OE_N")
    for net in _OUT24[5:15]:                                            # R/W, RD, WR and the selects idle high
        if net != "AUD_RST_N": r("10k", "AUD_5VS", b5(net))
    for net in ("AUD_RST_N", "AUD_AY_BDIR", "AUD_AY_BC1"): r("10k", b5(net), "GND")
    # read back: 74LVC245 at 3.3 V, whose inputs stand 5 V
    pins = {"A->B": "+3V3", "CE": "GND", "VCC": "+3V3", "GND": "GND"}
    back = ["AUD_IRQ_N", "AUD_SN_READY"]
    for i in range(8):
        if i < len(back): pins["A%d" % i], pins["B%d" % i] = b5(back[i]), back[i]
        else: pins["A%d" % i], pins["B%d" % i] = "GND", None
    g.part(K, "U3005", "74xx:74HC245", "74LVC245A", TSSOP20, pins, bom="SN74LVC245APWR"); c("100nF", "+3V3")
    r("3k3", "AUD_5VS", "AUD5_IRQ_N"); r("3k3", "AUD_5VS", "AUD5_SN_READY")

    D5 = {"D%d" % i: "AUD5_D%d" % i for i in range(8)}
    A5 = {"A%d" % i: "AUD5_A%d" % i for i in range(5)}
    DIP28, DIP24, DIP16 = "Package_DIP:DIP-28_W15.24mm_Socket", "Package_DIP:DIP-24_W15.24mm_Socket", "Package_DIP:DIP-16_W7.62mm_Socket"

    # --- SID sockets (6581 / 8580), pins as the bench's MOS6581_PIN_LIST ---
    sid_names = ["CAP1A", "CAP1B", "CAP2A", "CAP2B", "~{RES}", "PHI2", "R/~{W}", "~{CS}", "A0", "A1", "A2", "A3", "A4", "GND",
                 "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "POTY", "POTX", "VCC", "EXT_IN", "AUDIO_OUT", "VDD"]
    for k, s in enumerate(("1", "2")):
        p = "AUD_SID%s_" % s
        nets = dict(D5); nets.update(A5)
        nets.update({"CAP1A": p + "C1A", "CAP1B": p + "C1B", "CAP2A": p + "C2A", "CAP2B": p + "C2B", "~{RES}": "AUD5_RST_N",
                     "PHI2": "AUD5_CLK_SID" + s, "R/~{W}": "AUD5_RW", "~{CS}": "AUD5_CS_SID%s_N" % s, "GND": "GND",
                     "POTY": p + "POTY", "POTX": p + "POTX", "VCC": "AUD_5VS", "EXT_IN": p + "EXT", "AUDIO_OUT": p + "OUT",
                     "VDD": p + "VDD"})
        socket("U301%d" % k, "SID", sid_names, nets, DIP28, "DIP-28 socket"); c("100nF", "AUD_5VS")
        for cap in ("1", "2"):
            c("470pF", p + "C%sA" % cap, p + "C%sB" % cap)
            c("22nF", p + "C%sA" % cap, p + "C%sJ" % cap)
            header("J30%s%s" % (3 if s == "1" else 4, cap), "SID %s 8580 filter %s" % (s, cap), [p + "C%sJ" % cap, p + "C%sB" % cap])
        header("J303%d" % (5 + k), "SID %s EXT IN / POTX / POTY" % s, [p + "EXT", p + "POTX", p + "POTY", "GND"])
        r("1k", p + "OUT", "GND"); c("10uF", p + "OUT", p + "AC"); r("10k", p + "AC", "AUD_IN_SID" + s); r("10k", "AUD_IN_SID" + s, "GND")

    # --- extra POKEYs, pins as the core sheet's U22 ---
    pk_names = ["VSS", "D3", "D4", "D5", "D6", "D7", "PHI2", "P6", "P7", "P4", "P5", "P2", "P3", "P0", "P1",
                "~{KR2}", "VCC", "~{K5}", "~{K4}", "~{K3}", "~{K2}", "~{K1}", "~{K0}", "SID", "~{KR1}", "BCLK", "OCLK",
                "SOD", "~{IRQ}", "~{CS0}", "CS1", "R/~{W}", "A3", "A2", "A1", "A0", "AUD", "D0", "D1", "D2"]
    port = ["P0", "P1", "P2", "P3", "P4", "P5", "P6", "P7", "~{K0}", "~{K1}", "~{K2}", "~{K3}", "~{K4}", "~{K5}", "~{KR1}", "~{KR2}",
            "SID", "SOD", "BCLK", "OCLK"]
    for k, s in enumerate(("3", "4")):
        p = "AUD_PK%s_" % s
        nets = dict(D5); nets.update({a: A5[a] for a in ("A0", "A1", "A2", "A3")})
        nets.update({"VSS": "GND", "VCC": "AUD_5VS", "PHI2": "AUD5_CLK_PK" + s, "~{IRQ}": "AUD5_IRQ_N", "~{CS0}": "AUD5_CS_PK%s_N" % s,
                     "CS1": "AUD_5VS", "R/~{W}": "AUD5_RW", "AUD": p + "OUT"})
        clean = lambda x: x.replace("~{", "").replace("}", "")
        nets.update({x: p + clean(x) for x in port})
        socket("U301%d" % (2 + k), "POKEY", pk_names, nets, g.DIP40, "DIP-40 socket"); c("100nF", "AUD_5VS")
        header("J304%d" % (5 + k), "POKEY %s ports" % s, [p + clean(x) for x in port], rows=2)
        r("1k", "AUD_5VS", p + "OUT"); c("1uF", p + "OUT", p + "AC"); r("10k", p + "AC", "AUD_IN_PK" + s); r("10k", "AUD_IN_PK" + s, "GND")

    # --- AY-3-8910 / YM2149, pins as the bench's YM2149_PIN_LIST ---
    ay_names = (["VSS", "NC2", "ANALOG_B", "ANALOG_A", "NC5"] + ["IOB%d" % i for i in range(7, -1, -1)] + ["IOA%d" % i for i in range(7, -1, -1)]
                + ["CLOCK", "~{RESET}", "~{A9}", "A8", "~{SEL}", "BDIR", "BC2", "BC1"] + ["DA%d" % i for i in range(7, -1, -1)]
                + ["ANALOG_C", "TEST1", "VCC"])
    nets = {"VSS": "GND", "NC2": None, "NC5": None, "ANALOG_A": "AUD_AY_A", "ANALOG_B": "AUD_AY_B", "ANALOG_C": "AUD_AY_C",
            "CLOCK": "AUD5_CLK_AY", "~{RESET}": "AUD5_RST_N", "~{A9}": "GND", "A8": "AUD_5VS", "~{SEL}": "AUD_AY_SEL",
            "BDIR": "AUD5_AY_BDIR", "BC2": "AUD_5VS", "BC1": "AUD5_AY_BC1", "TEST1": None, "VCC": "AUD_5VS"}
    nets.update({"DA%d" % i: "AUD5_D%d" % i for i in range(8)})
    nets.update({"IO%s%d" % (ab, i): "AUD_AY_IO%s%d" % (ab, i) for ab in "AB" for i in range(8)})
    socket("U3014", "AY-3-8910", ay_names, nets, g.DIP40, "DIP-40 socket"); c("100nF", "AUD_5VS")
    header("J3047", "AY ports A and B", ["AUD_AY_IO%s%d" % (ab, i) for ab in "AB" for i in range(8)], rows=2)
    # pin 26 is /SEL on a YM2149 (low halves the clock) and a test pin on an AY-3-8910: left open unless jumpered
    header("J3048", "YM2149 /SEL to ground", ["AUD_AY_SEL", "GND"])
    for ch in "ABC": r("1k", "AUD_AY_" + ch, "GND")
    r("10k", "AUD_AY_A", "AUD_AY_L"); r("22k", "AUD_AY_B", "AUD_AY_L"); r("10k", "AUD_AY_C", "AUD_AY_R"); r("22k", "AUD_AY_B", "AUD_AY_R")
    for side in "LR":
        c("1uF", "AUD_AY_" + side, "AUD_IN_AY_" + side); r("22k", "AUD_IN_AY_" + side, "GND")

    # --- SN76489, pins as the bench's SN76489_PIN_LIST; TI calls the high bit D0 ---
    sn_names = ["D2", "D1", "D0", "READY", "~{WE}", "~{CE}", "AUDIO_OUT", "GND", "NC", "D7", "D6", "D5", "D4", "CLOCK", "D3", "VCC"]
    nets = {"D%d" % i: "AUD5_D%d" % (7 - i) for i in range(8)}
    nets.update({"READY": "AUD5_SN_READY", "~{WE}": "AUD5_WR_N", "~{CE}": "AUD5_CS_SN_N", "AUDIO_OUT": "AUD_SN_OUT", "GND": "GND",
                 "NC": None, "CLOCK": "AUD5_CLK_SN", "VCC": "AUD_5VS"})
    socket("U3015", "SN76489", sn_names, nets, DIP16, "DIP-16 socket"); c("100nF", "AUD_5VS")
    c("1uF", "AUD_SN_OUT", "AUD_SN_AC"); r("10k", "AUD_SN_AC", "AUD_IN_SN"); r("10k", "AUD_IN_SN", "GND")

    # --- YM2151 and YM3012, pins from Yamaha's catalogs ---
    ym_names = ["VSS1", "~{IRQ}", "~{IC}", "A0", "~{WR}", "~{RD}", "~{CS}", "CT1", "CT2", "D0", "VSS11", "D1", "D2", "D3", "D4", "D5",
                "D6", "D7", "SH2", "SH1", "SO", "VDD", "PHI1", "PHIM"]
    nets = dict(D5)
    nets.update({"VSS1": "GND", "VSS11": "GND", "~{IRQ}": "AUD5_IRQ_N", "~{IC}": "AUD5_RST_N", "A0": "AUD5_A0", "~{WR}": "AUD5_WR_N",
                 "~{RD}": "AUD5_RD_N", "~{CS}": "AUD5_CS_YM_N", "CT1": "AUD_YM_CT1", "CT2": "AUD_YM_CT2", "SH2": "AUD_YM_SH2",
                 "SH1": "AUD_YM_SH1", "SO": "AUD_YM_SO", "VDD": "AUD_5VS", "PHI1": "AUD_YM_PHI1", "PHIM": "AUD5_CLK_YM"})
    socket("U3016", "YM2151", ym_names, nets, DIP24, "DIP-24 socket 600mil"); c("100nF", "AUD_5VS")
    header("J3049", "YM2151 CT1 / CT2", ["AUD_YM_CT1", "AUD_YM_CT2", "GND"])
    dac_names = ["VDD", "CLOCK", "DGND", "SD", "SAM2", "SAM1", "~{ICL}", "AGND8", "CH1", "CH2", "COM", "TOBUFF", "MP", "BC", "RB", "AGND16"]
    nets = {"VDD": "AUD_5VA", "CLOCK": "AUD_YM_PHI1", "DGND": "GND", "SD": "AUD_YM_SO", "SAM2": "AUD_YM_SH2", "SAM1": "AUD_YM_SH1",
            "~{ICL}": "AUD5_RST_N", "AGND8": "GND", "CH1": "AUD_YM_CH1", "CH2": "AUD_YM_CH2", "COM": "AUD_YM_COM", "TOBUFF": "AUD_YM_TOBUFF",
            "MP": "AUD_YM_MP", "BC": "AUD_YM_BC", "RB": "AUD_YM_RB", "AGND16": "GND"}
    socket("U3017", "YM3012", dac_names, nets, DIP16, "DIP-16 socket"); c("100nF", "AUD_5VA")

    # dual op-amp, the standard 8-pin arrangement
    opamp = g.box_symbol("OPAMP_DUAL", [(1, "OUTA"), (2, "INA-"), (3, "INA+"), (4, "V-"), (5, "INB+"), (6, "INB-"), (7, "OUTB"), (8, "V+")])
    amp_n = [3030]
    def amp(a, b):
        """One NE5532; a and b are (in+, in-, out) for the two halves."""
        ref = "U%d" % amp_n[0]; amp_n[0] += 1
        g.part(K, ref, opamp, "NE5532", SOIC8, {"INA+": a[0], "INA-": a[1], "OUTA": a[2], "INB+": b[0], "INB-": b[1], "OUTB": b[2],
                                               "V+": "AUD_12VA", "V-": "AUD_N12VA"}, bom="NE5532DR")
        c("100nF", "AUD_12VA"); c("100nF", "AUD_N12VA")
    # Yamaha's basic circuit: RB (half the supply) to an amplifier whose output is MP and whose inverting input
    # is BC, with Cc across; TO BUFF to a follower and on to COM through RCOM; CH1 and CH2 each hold on CSH and
    # are buffered by a follower.
    c("10uF", "AUD_YM_RB"); c("100pF", "AUD_YM_MP", "AUD_YM_BC"); r("270R", "AUD_YM_BUF", "AUD_YM_COM")
    c("1.5nF", "AUD_YM_CH1"); c("1.5nF", "AUD_YM_CH2")
    amp(("AUD_YM_RB", "AUD_YM_BC", "AUD_YM_MP"), ("AUD_YM_TOBUFF", "AUD_YM_BUF", "AUD_YM_BUF"))
    amp(("AUD_YM_CH1", "AUD_YM_LB", "AUD_YM_LB"), ("AUD_YM_CH2", "AUD_YM_RB2", "AUD_YM_RB2"))
    for side, buf in (("L", "AUD_YM_LB"), ("R", "AUD_YM_RB2")):
        c("10uF", buf, "AUD_YM_%s_AC" % side); r("10k", "AUD_YM_%s_AC" % side, "AUD_IN_YM_" + side); r("10k", "AUD_IN_YM_" + side, "GND")

    # ---------------------------------------------------------------------------------------
    # Outside inputs: line in, microphone, the Atari core's own sound
    # ---------------------------------------------------------------------------------------
    jack = g.box_symbol("JACK_3_5MM", [(1, "SLEEVE"), (2, "TIP"), (3, "RING"), (4, "RING2")], ref="J")
    rca = g.box_symbol("RCA", [(1, "CENTER"), (2, "SHELL")], ref="J")
    JFP, RFP = g.OWN + "Jack_3.5mm_PJ-320A", g.OWN + "RCA_Jack"
    def jack35(ref, name, tip, ring):
        g.part(K, ref, jack, name, JFP, {"SLEEVE": "GND", "TIP": tip, "RING": ring, "RING2": None}, bom="PJ-320A-4P DIP")
    def rcaj(ref, name, net):
        g.part(K, ref, rca, name, RFP, {"CENTER": net, "SHELL": "GND"}, bom="RCA jack")
    jack35("J3001", "LINE IN", "AUD_LINEIN_L", "AUD_LINEIN_R"); rcaj("J3002", "LINE IN L", "AUD_LINEIN_L"); rcaj("J3003", "LINE IN R", "AUD_LINEIN_R")
    for side in "LR":                                     # 2 Vrms line level to the codec's 1 Vrms: halve it
        c("1uF", "AUD_LINEIN_" + side, "AUD_LINE_%s_AC" % side); r("10k", "AUD_LINE_%s_AC" % side, "AUD_LINE_" + side); r("10k", "AUD_LINE_" + side, "GND")
    r("100k", "AUD_LINEIN_L", "GND"); r("100k", "AUD_LINEIN_R", "GND")
    jack35("J3004", "MIC", "AUD_MIC", "AUD_MIC_BIAS")
    r("2k2", "AUD_5VA", "AUD_MIC_BIAS_F"); c("10uF", "AUD_MIC_BIAS_F"); r("2k2", "AUD_MIC_BIAS_F", "AUD_MIC_BIAS")
    header("J3051", "MIC bias to tip (electret)", ["AUD_MIC_BIAS", "AUD_MIC"])
    c("1uF", "AUD_MIC", "AUD_MIC_P"); r("100k", "AUD_MIC_P", "GND"); r("1k", "AUD_MIC_N", "AUD_MIC_G"); c("10uF", "AUD_MIC_G")
    r("100k", "AUD_MIC_OUT", "AUD_MIC_N"); c("100pF", "AUD_MIC_OUT", "AUD_MIC_N")
    c("1uF", "AUD_MIC_OUT", "AUD_MIC_AC"); r("100k", "AUD_MIC_AC", "GND")
    header("J3050", "Input B5: 1-2 line in R, 2-3 microphone", ["AUD_LINE_R", "AUD_IN_B5", "AUD_MIC_AC"])
    c("1uF", "MONITOR_AUDIO", "AUD_CORE_AC"); r("47k", "AUD_CORE_AC", "AUD_IN_CORE"); r("47k", "AUD_IN_CORE", "GND")

    # ---------------------------------------------------------------------------------------
    # Codecs: two PCM3168A (TI SBAS452A), I2C control (MODE to ground), single-ended inputs set by register
    # ---------------------------------------------------------------------------------------
    pcm_names = (["VCOMAD", "AGNDAD2", "VCCAD2", "~{RST}", "OVF", "LRCKAD", "BCKAD", "DOUT1", "DOUT2", "DOUT3", "DGND2", "VDD2", "ZERO",
                  "VCCDA1", "VCOMDA", "AGNDDA1"]
                 + [x for i in range(8, 0, -1) for x in ("VOUT%d+" % i, "VOUT%d-" % i)]
                 + ["AGNDDA2", "VCCDA2", "LRCKDA", "BCKDA", "DIN1", "DIN2", "DIN3", "DIN4", "SCKI", "MC/SCL", "MDI/SDA", "MDO/ADR1",
                    "MS/ADR0", "VDD1", "DGND1", "MODE", "VCCAD1", "AGNDAD1", "VIN1-", "VIN1+", "VIN2-", "VIN2+", "VIN3-", "VIN3+",
                    "VIN4-", "VIN4+", "VREFAD1", "VREFAD2", "VIN5-", "VIN5+", "VIN6-", "VIN6+", "PAD"])
    pcm = g.box_symbol("PCM3168A", [(i + 1, nm) for i, nm in enumerate(pcm_names)], rows="dip")
    PCMFP = "Package_QFP:HTQFP-64-1EP_10x10mm_P0.5mm_EP8x8mm"
    inputs = {"A": ["AUD_IN_SID1", "AUD_IN_SID2", "AUD_IN_PK3", "AUD_IN_PK4", "AUD_IN_AY_L", "AUD_IN_AY_R"],
              "B": ["AUD_IN_SN", "AUD_IN_YM_L", "AUD_IN_YM_R", "AUD_LINE_L", "AUD_IN_B5", "AUD_IN_CORE"]}
    for k, s in enumerate("AB"):
        p = "AUD_C%s_" % s
        pins = {"VCOMAD": p + "VCOMAD", "AGNDAD2": "GND", "VCCAD2": "AUD_5VA", "~{RST}": "AUD_CODEC_RST_N", "OVF": None,
                "LRCKAD": "AUD_LRCK", "BCKAD": "AUD_BCK", "DOUT1": "AUD_ADC_%s_R" % s, "DOUT2": None, "DOUT3": None, "DGND2": "GND",
                "VDD2": "+3V3", "ZERO": None, "VCCDA1": "AUD_5VA", "VCOMDA": p + "VCOMDA", "AGNDDA1": "GND", "AGNDDA2": "GND",
                "VCCDA2": "AUD_5VA", "LRCKDA": "AUD_LRCK", "BCKDA": "AUD_BCK", "DIN1": "AUD_DAC_" + s, "DIN2": "GND", "DIN3": "GND",
                "DIN4": "GND", "SCKI": "AUD_SCKI", "MC/SCL": "AUD_SCL", "MDI/SDA": "AUD_SDA", "MDO/ADR1": "GND",
                "MS/ADR0": "GND" if s == "A" else "+3V3", "VDD1": "+3V3", "DGND1": "GND", "MODE": "GND", "VCCAD1": "AUD_5VA",
                "AGNDAD1": "GND", "VREFAD1": p + "VREF1", "VREFAD2": p + "VREF2", "PAD": "GND"}
        for i in range(6):
            pins["VIN%d+" % (i + 1)] = p + "VIN%d" % (i + 1); pins["VIN%d-" % (i + 1)] = p + "VIN%dN" % (i + 1)
            # section 12.1.3: 1 uF coupling, then 470 ohm and 1 nF; the unused negative pin to ground through 1 uF
            c("1uF", inputs[s][i], p + "VIN%dC" % (i + 1)); r("470R", p + "VIN%dC" % (i + 1), p + "VIN%d" % (i + 1))
            c("1nF", p + "VIN%d" % (i + 1)); c("1uF", p + "VIN%dN" % (i + 1))
        for i in range(8):
            pins["VOUT%d+" % (i + 1)] = p + "O%dP" % (i + 1); pins["VOUT%d-" % (i + 1)] = p + "O%dN" % (i + 1)
        g.part(K, "U302%d" % k, pcm, "PCM3168A", PCMFP, pins, bom="PCM3168APAPR")
        for net in (p + "VCOMAD", p + "VCOMDA", p + "VREF1", p + "VREF2"): c("10uF", net)          # sections 12.1.4, 12.1.5
        c("10uF", "AUD_5VA", count=2); c("1uF", "AUD_5VA", count=4); c("10uF", "+3V3"); c("1uF", "+3V3", count=2)
        r("33R", "AUD_ADC_%s_R" % s, "AUD_ADC_" + s)
    r("10k", "AUD_CODEC_RST_N", "GND"); r("4k7", "+3V3", "AUD_SDA"); r("4k7", "+3V3", "AUD_SCL")

    # ---------------------------------------------------------------------------------------
    # Outputs: differential to single-ended stages for codec A's first five outputs
    # ---------------------------------------------------------------------------------------
    def diff(i, out):
        """Returns (in+, in-, out) of a unity difference amplifier on codec A's output i."""
        pp, pn = "AUD_CA_O%dP" % i, "AUD_CA_O%dN" % i
        ip, im = "AUD_O%d_IP" % i, "AUD_O%d_IM" % i
        r("4k7", pp, ip); r("4k7", ip, "GND"); c("1nF", ip)
        r("4k7", pn, im); r("4k7", im, out); c("1nF", im, out)
        return (ip, im, out)
    amp(diff(1, "AUD_LINEOUT_LA"), diff(2, "AUD_LINEOUT_RA"))
    amp(diff(3, "AUD_HP_LA"), diff(4, "AUD_HP_RA"))
    amp(diff(5, "AUD_SPK_A"), ("AUD_MIC_P", "AUD_MIC_N", "AUD_MIC_OUT"))      # the spare half is the microphone preamplifier
    for side in "LR":
        c("10uF", "AUD_LINEOUT_%sA" % side, "AUD_LINEOUT_%sC" % side); r("100k", "AUD_LINEOUT_%sC" % side, "GND")
        r("100R", "AUD_LINEOUT_%sC" % side, "AUD_LINEOUT_" + side); r("100R", "AUD_LINEOUT_%sC" % side, "AUD_RCAOUT_" + side)
        c("100uF", "AUD_HP_%sA" % side, "AUD_HP_%sC" % side); r("33R", "AUD_HP_%sC" % side, "AUD_HP_" + side); r("10k", "AUD_HP_" + side, "GND")
    jack35("J3005", "LINE OUT", "AUD_LINEOUT_L", "AUD_LINEOUT_R"); rcaj("J3006", "LINE OUT L", "AUD_RCAOUT_L"); rcaj("J3007", "LINE OUT R", "AUD_RCAOUT_R")
    jack35("J3008", "HEADPHONES", "AUD_HP_L", "AUD_HP_R")
    # speaker amplifier: PAM8302A, 2.5 W into 4 ohm from 5 V, on a two-pin header; off until AUD_SPK_ON is high
    spk = g.box_symbol("PAM8302A", [(1, "~{SD}"), (2, "NC"), (3, "IN+"), (4, "IN-"), (5, "VO+"), (6, "VDD"), (7, "GND"), (8, "VO-")])
    g.part(K, "U3040", spk, "PAM8302A", "Package_SO:MSOP-8_3x3mm_P0.65mm",
           {"~{SD}": "AUD_SPK_ON", "NC": None, "IN+": "AUD_SPK_INP", "IN-": "AUD_SPK_INN", "VO+": "AUD_SPK_P", "VDD": "AUD_SPK_V",
            "GND": "GND", "VO-": "AUD_SPK_N"}, bom="PAM8302AASCR")
    c("1uF", "AUD_SPK_V"); r("100k", "AUD_SPK_ON", "GND")
    c("1uF", "AUD_SPK_A", "AUD_SPK_AC"); r("10k", "AUD_SPK_AC", "AUD_SPK_INN"); c("1uF", "AUD_SPK_INP")
    header("J3009", "SPEAKER 4-8 ohm", ["AUD_SPK_P", "AUD_SPK_N"])
    # the other eleven converter outputs, as they leave the codecs
    spare = [("AUD_CA_O%d%s" % (i, x)) for i in (6, 7, 8) for x in "PN"] + [("AUD_CB_O%d%s" % (i, x)) for i in range(1, 9) for x in "PN"]
    header("J3060", "Converter outputs A6-A8, B1-B8 (pairs)", spare + ["GND"] * 4, rows=2)

    # ---------------------------------------------------------------------------------------
    # S/PDIF
    # ---------------------------------------------------------------------------------------
    tx = g.box_symbol("OPTICAL_TX", [(1, "IN"), (2, "VCC"), (3, "GND")], ref="J")
    rx = g.box_symbol("OPTICAL_RX", [(1, "OUT"), (2, "GND"), (3, "VCC")], ref="J")
    g.part(K, "J3010", tx, "S/PDIF OPTICAL OUT", g.OWN + "Optical_PLT133", {"IN": "AUD_SPDIF_OUT", "VCC": "+3V3", "GND": "GND"}, bom="optical transmitter PLT133")
    g.part(K, "J3011", rx, "S/PDIF OPTICAL IN", g.OWN + "Optical_PLR135", {"OUT": "AUD_SPDIF_IN_OPT", "GND": "GND", "VCC": "AUD_3V3_RX"}, bom="optical receiver PLR135")
    c("100nF", "+3V3"); ferrite("+3V3", "AUD_3V3_RX"); c("100nF", "AUD_3V3_RX")
    # coaxial out: 0.5 V into 75 ohm from a 3.3 V pin
    c("100nF", "AUD_SPDIF_OUT", "AUD_SPDIF_OC"); r("240R", "AUD_SPDIF_OC", "AUD_SPDIF_COAX_OUT"); r("110R", "AUD_SPDIF_COAX_OUT", "GND")
    rcaj("J3012", "S/PDIF COAX OUT", "AUD_SPDIF_COAX_OUT")
    # coaxial in: 75 ohm, then two unbuffered inverters, the first biased as an amplifier
    rcaj("J3013", "S/PDIF COAX IN", "AUD_SPDIF_COAX_IN"); r("75R", "AUD_SPDIF_COAX_IN", "GND"); c("100nF", "AUD_SPDIF_COAX_IN", "AUD_SPDIF_RXA")
    hcu = g.box_symbol("74HCU04", [(1, "1A"), (2, "1Y"), (3, "2A"), (4, "2Y"), (5, "3A"), (6, "3Y"), (7, "GND"), (8, "4Y"), (9, "4A"),
                                   (10, "5Y"), (11, "5A"), (12, "6Y"), (13, "6A"), (14, "VCC")])
    g.part(K, "U3041", hcu, "74HCU04", TSSOP14,
           {"1A": "AUD_SPDIF_RXA", "1Y": "AUD_SPDIF_RXB", "2A": "AUD_SPDIF_RXB", "2Y": "AUD_SPDIF_IN_COAX", "3A": "GND", "3Y": None,
            "4A": "GND", "4Y": None, "5A": "GND", "5Y": None, "6A": "GND", "6Y": None, "GND": "GND", "VCC": "+3V3"}, bom="SN74HCU04APWR")
    r("100k", "AUD_SPDIF_RXA", "AUD_SPDIF_RXB"); c("100nF", "+3V3")

    # ---------------------------------------------------------------------------------------
    # MIDI: in through an opto-isolator, out and thru through open-drain buffers
    # ---------------------------------------------------------------------------------------
    din = g.box_symbol("DIN5_MIDI", [(1, "1"), (2, "2"), (3, "3"), (4, "4"), (5, "5"), (6, "SHELL")], ref="J")
    DFP = g.OWN + "DIN-5_180deg"
    opto = g.box_symbol("H11L1", [(1, "A"), (2, "K"), (3, "NC"), (4, "VO"), (5, "GND"), (6, "VCC")])
    g.part(K, "J3014", din, "MIDI IN", DFP, {"1": None, "2": None, "3": None, "4": "AUD_MIDI_IN4", "5": "AUD_MIDI_IN5", "SHELL": None}, bom="DIN-5 jack 180deg")
    r("220R", "AUD_MIDI_IN4", "AUD_MIDI_INA")
    g.part(K, "D%d" % n["D"], "Device:D", "1N4148WS", SOD323, {"K": "AUD_MIDI_INA", "A": "AUD_MIDI_IN5"}, bom="1N4148WS"); n["D"] += 1
    g.part(K, "U3042", opto, "H11L1", "Package_DIP:SMDIP-6_W9.53mm",
           {"A": "AUD_MIDI_INA", "K": "AUD_MIDI_IN5", "NC": None, "VO": "AUD_MIDI_RX", "GND": "GND", "VCC": "+3V3"}, bom="H11L1M")
    r("1k", "+3V3", "AUD_MIDI_RX"); c("100nF", "+3V3")
    gates = [("1", "2"), ("3", "4"), ("5", "6"), ("9", "8"), ("11", "10"), ("13", "12")]
    pins = {"14": "+3V3", "7": "GND"}
    for i, (a, y) in enumerate(gates):
        pins[a], pins[y] = [("AUD_MIDI_TX", "AUD_MIDI_OUT_K"), ("AUD_MIDI_RX", "AUD_MIDI_THRU_K")][i] if i < 2 else ("+3V3", None)
    g.part(K, "U3043", "74xx:74LS07", "74LVC07A", TSSOP14, pins, bom="SN74LVC07APWR"); c("100nF", "+3V3")
    r("10k", "+3V3", "AUD_MIDI_TX")
    guard = g.box_symbol("PESD15VS2UT", [(1, "K1"), (2, "K2"), (3, "A")], ref="D")
    for ref, name, tag in (("J3015", "MIDI OUT", "OUT"), ("J3016", "MIDI THRU", "THRU")):
        r("220R", "+5V", "AUD_MIDI_%s4" % tag); r("220R", "AUD_MIDI_%s_K" % tag, "AUD_MIDI_%s5" % tag)
        g.part(K, ref, din, name, DFP, {"1": None, "2": "GND", "3": None, "4": "AUD_MIDI_%s4" % tag, "5": "AUD_MIDI_%s5" % tag, "SHELL": "GND"},
               bom="DIN-5 jack 180deg")
        g.part(K, "D%d" % n["D"], guard, "PESD15VS2UT", SOT23, {"K1": "AUD_MIDI_%s4" % tag, "K2": "AUD_MIDI_%s5" % tag, "A": "GND"},
               bom="PESD15VS2UT"); n["D"] += 1
