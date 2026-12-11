"""Jezebel sheet "Video in and out": HDMI out, HDMI in with sound, composite and S-video in, an
antenna input header, analog RGB out and in on two 15-pin connectors with 5 V digital RGBI on spare
pins, a 40-pin panel connector with backlight driver, an SPI display header and the two Raspberry Pi
display connectors.

Sources read on 2026-12-11 (PDFs in the scratch jz-ds folder): TI TPD12S521 (SLVS639F), TI TVP5150AM1
(SLES209E, table 2-1), TI THS7316 (SLOS521A), TI LM1881, TI TPS61169 (SNVSA40B), TI TPS2051B. The
ADV7611's pins are KiCad's Interface_HDMI:ADV7611 symbol; Analog Devices' site did not answer, so the
ADV7611 and ADV7125 data sheets were NOT read: see UNCONFIRMED.

Pin economy: the analog RGB converter and the panel connector share one 24-bit pixel bus with one
pair of sync lines and separate clocks, so both show the same picture timing unless the logic gates
one clock off. HDMI in is asked for on the module (it needs 24 pins and belongs with the ARM side);
everything else is asked for on the board FPGA so it works with the module absent."""

KEY = "video"
TITLE = "Video in and out"

LCSC = {
    "HDMI 19PIN 043":        ("C2858275", 68032),
    "TPD12S521DBTR":         ("C126920", 627),
    "TPS2051BDBVR":          ("C24593", 30878),
    "ADV7611BSWZ-RL":        ("C706706", 180),
    "RClamp0524P.TCT-MS":    ("C3008054", 89201),
    "TVP5150AM1PBSR":        ("C10013", 1155),
    "AV-5":                  ("C18080", 4744),
    "BWSMA-KE-Z001":         ("C496549", 133323),
    "ADV7125KSTZ140":        ("C9668", 232),
    "HYC06-HDR15B-060":      ("C711364", 1338),
    "THS7316DR":             ("C544774", 1609),
    "LM1881":                ("C5122511", 1117),
    "FPC-05FB-40PH20":       ("C2856837", 89442),
    "TPS61169DCKR":          ("C71045", 10238),
    "1N5819WS":              ("C191023", 4776807),
    "AFA07-S15FCC-00":       ("C262349", 20376),
    "AFC11-S22ICC-00":       ("C11074", 18163),
    # already in the main table; repeated so the module stands alone
    "INA3221AIRGVR":         ("C181255", 4031),
    "TCA9535PWR":            ("C130204", 7117),
    "SN74LVC245APWR":        ("C7848", 47133),
    "SN74AHCT245PWR":        ("C10910", 3879),
    "PESD15VS2UT":           ("C3011176", 4800),
    "BLM18PG121SN1D":        ("C14709", 1314760),
}

UNCONFIRMED = {
    "ADV7611BSWZ-RL": "data sheet not read (analog.com timed out): pins are KiCad's symbol; supply voltages (1.8 V on DVDD, CVDD, PVDD; 3.3 V on "
                      "TVDD, DVDDIO), the 28.63636 MHz crystal, the ALSB pull-down, the 16 pixel pins used (P8 to P23) and the HPA_A series resistor are from memory",
    "ADV7125KSTZ140": "data sheet not read (analog.com timed out): the 48-pin pinout, RSET 560R, COMP and VREF capacitors are from memory",
    "RClamp0524P.TCT-MS": "pin order from memory (lines on 1, 2, 4, 5; ground on 3 and 8; 6, 7, 9, 10 are the pass-through pads)",
    "crystal 28.63636MHz": "no 28.63636 MHz crystal found in the search; load capacitors are a guess",
    "crystal 14.31818MHz": "no 14.31818 MHz crystal found in the search; load capacitors are a guess",
    "mini-DIN-4": "no 4-pin mini-DIN socket found in the search; hand-fitted; pin order from memory (1, 2 grounds, 3 luma, 4 chroma)",
    "40-pin panel pinout": "the common 40-pin 0.5 mm RGB panel pinout, from memory; check against the panel bought",
    "DSI network": "unproven: 330R in each high-speed line and 49R9 in each low-power line, as remembered from FPGA vendor notes; the low-power "
                   "lines need 1.2 V levels, which no bank of the board FPGA has, so each has a place for a 1k pull-up to +1V2 for open-drain drive",
    "Pi DSI 22-pin pinout": "from memory",
    "L 10uH": "the backlight inductor value is a guess inside the range remembered for the TPS61169; no part chosen",
    "R 5R1": "sets the backlight to 0.204 V / 5.1 = 40 mA; panels differ, change to suit",
    "header": "plain pin headers, not looked up",
    "R 37R4": "two in series make the 75 ohm termination and halve the input for the TVP5150's 0.75 V range (data sheet: an attenuator may be needed)",
}

# nets whose only source is a ferrite bead, a switch or a connector: each needs a power flag on this sheet
POWER_FLAGS = ["VID_HDI_CVDD", "VID_HDI_PVDD", "VID_HDI_TVDD", "VID_HDI_5V", "VID_TVP_AVDD", "VID_DAC_VAA",
               "VID_5V_EXT", "VID_HDO_5V", "VID_LCD_3V3_IN", "VID_BL_5V_IN"]

PIX = ["VID_PIX_%s%d" % (ch, i) for ch in "RGB" for i in range(8)]
HDI_P = ["VID_HDI_P%d" % i for i in range(16)]
TVP_Y = ["VID_TVP_Y%d" % i for i in range(8)]
DSI_LANES = ["CK", "D0", "D1"]

FPGA_SIGNALS = (
    [("VID_HDO_%s_%s" % (l, pn), "3V3 TMDS_33", "out", "HDMI out, differential pair %s" % l) for l in ("D2", "D1", "D0", "CK") for pn in "PN"]
    + [("VID_HDO_SCL", "3V3", "io", "HDMI out DDC, open drain"), ("VID_HDO_SDA", "3V3", "io", "HDMI out DDC, open drain"),
       ("VID_HDO_HPD", "3V3", "in", "HDMI out hot-plug detect"), ("VID_HDO_CEC", "3V3", "io", "HDMI out CEC, open drain")]
    + [(n, "3V3", "in", "TVP5150 BT.656 data") for n in TVP_Y] + [("VID_TVP_CLK", "3V3", "in", "TVP5150 27 MHz clock; a clock-capable pin")]
    + [("VID_SCL", "3V3", "io", "video I2C: ADV7611, TVP5150, panel touch, DSI displays"), ("VID_SDA", "3V3", "io", "video I2C"),
       ("VID_RST_N", "3V3", "out", "reset to ADV7611, TVP5150, panel touch, SPI display; pulled low")]
    + [(n, "3V3", "out", "pixel bus shared by the RGB converter and the panel") for n in PIX]
    + [("VID_PIX_HS", "3V3", "out", "horizontal or composite sync"), ("VID_PIX_VS", "3V3", "out", "vertical sync"),
       ("VID_DAC_CLK", "3V3", "out", "RGB converter clock"), ("VID_DAC_BLANK_N", "3V3", "out", "RGB converter blanking"),
       ("VID_RGBO_I", "3V3", "out", "digital RGBI out: intensity (R, G, B are the pixel bus top bits)")]
    + [("VID_RGBI_%s" % s, "3V3", "in", "15-pin input: %s" % what) for s, what in
       (("HS", "TTL horizontal sync"), ("VS", "TTL vertical sync"), ("DR", "digital red"), ("DG", "digital green"), ("DB", "digital blue"),
        ("DI", "digital intensity"), ("CS", "composite sync from the separator"), ("VSEP", "vertical sync from the separator"))]
    + [("VID_LCD_CLK", "3V3", "out", "panel pixel clock"), ("VID_LCD_DE", "3V3", "out", "panel data enable"),
       ("VID_LCD_BL", "3V3", "out", "backlight PWM"), ("VID_LCD_TINT", "3V3", "in", "touch interrupt")]
    + [("VID_SPI_%s" % s, "3V3", "out", "SPI display") for s in ("SCK", "MOSI", "CS", "DC")]
    + [("VID_DSI_%s_HS_%s" % (l, pn), "2V5 LVDS_25", "out", "DSI high-speed pair %s (unproven)" % l) for l in DSI_LANES for pn in "PN"]
    + [("VID_DSI_%s_LP_%s" % (l, pn), "2V5 or 3V3, open drain", "io", "DSI low-power line %s (unproven)" % l) for l in DSI_LANES for pn in "PN"])

SOM_SIGNALS = ([(n, "3V3", "in", "HDMI in pixel data, 16-bit 4:2:2 (PL)") for n in HDI_P]
               + [("VID_HDI_CLK", "3V3", "in", "HDMI in pixel clock; a clock-capable PL pin"), ("VID_HDI_DE", "3V3", "in", "HDMI in data enable (PL)"),
                  ("VID_HDI_HS", "3V3", "in", "HDMI in horizontal sync (PL)"), ("VID_HDI_VS", "3V3", "in", "HDMI in vertical sync (PL)"),
                  ("VID_HDI_I2S_BCK", "3V3", "in", "HDMI in sound, bit clock (PL)"), ("VID_HDI_I2S_LRCK", "3V3", "in", "HDMI in sound, word clock (PL)"),
                  ("VID_HDI_I2S_SD", "3V3", "in", "HDMI in sound, data (PL)"), ("VID_HDI_INT", "3V3", "in", "ADV7611 interrupt (PL or MIO)")])

SVC_SIGNALS = [("VID_XINT", "interrupt from the video port expander (0x21), open drain, pulled up to +3V3_AON; may share SVC_XINT")]

RAILS = {"+5V": 1.15, "+3V3": 0.65, "+1V8": 0.45, "+1V2": 0.01, "+3V3_AON": 0.01}

README = [
    "### Video in and out (`tools/jezebel_sheets/video.py`)",
    "",
    "| Function | Parts | Notes |",
    "| --- | --- | --- |",
    "| HDMI out | J5001, U5001 TPD12S521, U5002 TPS2051B | TMDS pairs straight from the board FPGA (TMDS_33 on a 3.3 V bank) through the protection chip, which also shifts DDC, CEC and hot-plug and limits the 5 V pin to 55 mA |",
    "| HDMI in with sound | J5002, U5003 ADV7611, D5001-D5002 | 16-bit 4:2:2 pixel bus and I2S to the module; EDID is held inside the ADV7611. Data sheet not read |",
    "| Composite and S-video in | J5003 (RCA), J5004 (mini-DIN, hand-fitted), U5004 TVP5150AM1 | BT.656 to the board FPGA. Composite and S-video luma share one input: use one at a time |",
    "| Antenna in | J5005 (SMA), J5006 | A header only. No tuner or demodulator is stocked, so none is drawn |",
    "| Analog RGB out | U5005 ADV7125, J5007 | 8 bits a color, drives 75 ohm loads directly (no separate drivers). Sync is TTL at 5 V on pins 13 and 14; composite sync goes out on pin 13. No sync on green. Data sheet not read |",
    "| Digital RGBI out, 5 V | U5006 74AHCT245, J5007 pins 4, 11, 12, 15 | R, G, B are the top bits of the pixel bus; intensity has its own line. These pins are the monitor ID/DDC pins on a VGA cable, so there is no DDC on this port |",
    "| Analog RGB in | J5008, U5007 THS7316, U5008 LM1881, J5009 | **The converter is not drawn**: no triple video converter is stocked (TVP7002: 1). The connector, 75 ohm terminations, clamping buffers and sync separator are drawn and end at header J5009. JP5001 picks green or pin 13 as the separator's source |",
    "| Digital RGBI in, 5 V | U5009 74LVC245A, J5008 pins 4, 11, 12, 15, 13, 14 | 5 V tolerant buffer at 3.3 V |",
    "| 40-pin panel | J5010, U5010 TPS61169, J5011 (touch), J5012 (resistive touch lines) | Shares the pixel bus with the RGB converter. Backlight set to 40 mA by R; pinout from memory |",
    "| SPI display | J5013 | |",
    "| Raspberry Pi display connectors | J5014 (15-pin, 1 mm), J5015 (22-pin, 0.5 mm) | **Unproven.** Two lanes and a clock through a resistor network; see the open points |",
    "| Monitoring | U5011 INA3221 at 0x42, U5012 TCA9535 at 0x21 | Current and voltage of the 5 V that leaves on HDMI and the 15-pin connector, the panel's 3.3 V and the backlight's 5 V; an enable and a fault line for each of the four switches. Enables are pulled high, so the ports are powered with no service controller |",
    "",
    "Service bus addresses used: 0x21 (TCA9535), 0x42 (INA3221). The INA3221 has only four addresses and two were taken, so other sheets may collide.",
    "",
    "Open points:",
    "- ADV7611 and ADV7125: data sheets not read; everything about them beyond KiCad's ADV7611 pin list is from memory.",
    "- Analog RGB in has no converter. Three MS9280 (C1509021, 35 million samples a second) would cover 15 kHz sources and 640 x 480 but cost about 31 pins.",
    "- Raspberry Pi DSI: the network values and the low-power levels are unproven, and the 22-pin pinout is from memory.",
    "- No 28.63636 MHz or 14.31818 MHz crystal and no 4-pin mini-DIN socket were found in the stock search.",
    "- No series resistors on the pixel buses; the board stage may want them.",
    "- The analog RGB lines carry an 85 pF discharge diode each, which rolls off above about 50 MHz with 37.5 ohms.",
    "- Pin budget: 81 board FPGA pins (12 of them the unproven DSI) and 24 module pins.",
]


def build(g):
    n = {"R": 5001, "C": 5001, "D": 5001, "L": 5001, "U": 5001}
    R0603, C0603, C0805 = g.R0603, g.C0603, g.C0805
    part = g.part

    def r(value, a, b, bom=None):
        part(KEY, "R%d" % n["R"], "Device:R", value, R0603, {"1": a, "2": b}, bom=bom or "R " + value); n["R"] += 1

    def c(value, a, b="GND", count=1):
        for _ in range(count):
            part(KEY, "C%d" % n["C"], "Device:C", value, C0805 if "u" in value else C0603, {"1": a, "2": b}, bom="C " + value); n["C"] += 1

    def bead(a, b):
        part(KEY, "L%d" % n["L"], "Device:FerriteBead", "BLM18PG121", "Inductor_SMD:L_0603_1608Metric", {"1": a, "2": b}, bom="BLM18PG121SN1D"); n["L"] += 1

    pesd = g.box_symbol("PESD15VS2UT", [(1, "K1"), (2, "K2"), (3, "A")], ref="D")

    def guard(nets):
        """One discharge diode to ground on each line, nothing in series, as on the core sheet."""
        for i in range(0, len(nets), 2):
            pair = nets[i:i + 2] + [None]
            part(KEY, "D%d" % n["D"], pesd, "PESD15VS2UT", g.SOT23, {"K1": pair[0], "K2": pair[1], "A": "GND"}, bom="PESD15VS2UT"); n["D"] += 1

    def switch(ref, src, out, en, flt, value="TPS2051B"):
        """TPS2051B (TI data sheet): 1 OUT, 2 GND, 3 OC (open drain, low on a fault), 4 EN (active high), 5 IN.
        Limits at 0.5 A minimum. Enable is pulled high from the always-on rail, so the port is on unless
        the service controller's expander pulls it low."""
        part(KEY, ref, "Power_Management:TPS2051CDBV", value, "Package_TO_SOT_SMD:SOT-23-5",
             {"IN": src, "OUT": out, "EN": en, "~{FLT}": flt, "GND": "GND"}, bom="TPS2051BDBVR")
        r("100k", "+3V3_AON", en); r("100k", "+3V3_AON", flt); c("100nF", src); c("10uF", out)

    # ---------------------------------------------------------------- monitoring (service bus)
    # INA3221 at 0x42 (A0 to SDA): channel 1 the 5 V that leaves on HDMI out and the 15-pin output,
    # channel 2 the panel's 3.3 V, channel 3 the backlight's 5 V. 50 milliohm shunts: 163.8 mV full
    # scale is 3.2 A, 40 uV a step is 0.8 mA.
    part(KEY, "U5011", "Power_Management:INA3221", "INA3221", "Package_DFN_QFN:Texas_RGV0016A_VQFN-16-1EP_4x4mm_P0.65mm_EP2.1x2.1mm",
         {"GND": "GND", "VS": "+3V3_AON", "A0": "SVC_SDA", "SCL": "SVC_SCL", "SDA": "SVC_SDA", "WARNING": None, "CRITICAL": None,
          "PV": None, "TC": None, "VPU": "+3V3_AON", "EP": "GND",
          "IN+1": "+5V", "IN-1": "VID_5V_EXT", "IN+2": "+3V3", "IN-2": "VID_LCD_3V3_IN", "IN+3": "+5V", "IN-3": "VID_BL_5V_IN"}, bom="INA3221AIRGVR")
    c("100nF", "+3V3_AON")
    for a, b in (("+5V", "VID_5V_EXT"), ("+3V3", "VID_LCD_3V3_IN"), ("+5V", "VID_BL_5V_IN")):
        part(KEY, "R%d" % n["R"], "Device:R", "50mR", "Resistor_SMD:R_1206_3216Metric", {"1": a, "2": b}, bom="R 50mR"); n["R"] += 1
    # TCA9535 at 0x21 (A0 high): P00-P03 the four enables, P04-P07 the four fault lines. Its pins are
    # inputs at power-on, so the pull-ups decide until the service controller writes to it.
    sw = [("HDO_5V", "HDMI out 5 V"), ("RGBO_5V", "15-pin output 5 V"), ("LCD_3V3", "panel 3.3 V"), ("BL_5V", "backlight 5 V")]
    pins = {"VCC": "+3V3_AON", "GND": "GND", "A0": "+3V3_AON", "A1": "GND", "A2": "GND", "SCL": "SVC_SCL", "SDA": "SVC_SDA", "~{INT}": "VID_XINT"}
    for i, (k, _) in enumerate(sw):
        pins["P0%d" % i], pins["P0%d" % (i + 4)] = "VID_%s_EN" % k, "VID_%s_FLT" % k
    for i in range(8): pins["P1%d" % i] = None
    part(KEY, "U5012", "Interface_Expansion:TCA9535DBR", "TCA9535", g.TSSOP24, pins, bom="TCA9535PWR")
    c("100nF", "+3V3_AON"); r("10k", "+3V3_AON", "VID_XINT")

    # ---------------------------------------------------------------- HDMI out
    # TPD12S521 (TI SLVS639F): the TMDS lines pass straight through (each on two pins that the board
    # joins in line), DDC, CEC and hot-plug are level shifted between LV_SUPPLY and 5 V, and 5V_OUT
    # is a 55 mA current-limited supply for the connector. A TPS2051B ahead of it gives the service
    # controller a switch and a fault line. Pull-ups: 1k8 on the connector side of DDC to the limited
    # 5 V, 10k on the logic side, 27k on CEC (HDMI's values, from memory).
    switch("U5002", "VID_5V_EXT", "VID_HDO_5V_SW", "VID_HDO_5V_EN", "VID_HDO_5V_FLT")
    tp = [(1, "5V_SUPPLY"), (2, "LV_SUPPLY"), (3, "GND"), (4, "D2+"), (5, "GND"), (6, "D2-"), (7, "D1+"), (8, "GND"), (9, "D1-"),
          (10, "D0+"), (11, "GND"), (12, "D0-"), (13, "CK+"), (14, "GND"), (15, "CK-"), (16, "CE_REMOTE_IN"), (17, "DDC_CLK_IN"),
          (18, "DDC_DAT_IN"), (19, "HOTPLUG_DET_IN"), (20, "HOTPLUG_DET_OUT"), (21, "DDC_DAT_OUT"), (22, "DDC_CLK_OUT"),
          (23, "CE_REMOTE_OUT"), (24, "CK-"), (25, "GND"), (26, "CK+"), (27, "D0-"), (28, "GND"), (29, "D0+"), (30, "D1-"), (31, "GND"),
          (32, "D1+"), (33, "D2-"), (34, "GND"), (35, "D2+"), (36, "GND"), (37, "ESD_BYP"), (38, "5V_OUT")]
    tpins = {"5V_SUPPLY": "VID_HDO_5V_SW", "LV_SUPPLY": "+3V3", "GND": "GND", "ESD_BYP": "VID_HDO_BYP", "5V_OUT": "VID_HDO_5V",
             "CE_REMOTE_IN": "VID_HDO_CEC", "DDC_CLK_IN": "VID_HDO_SCL", "DDC_DAT_IN": "VID_HDO_SDA", "HOTPLUG_DET_IN": "VID_HDO_HPD",
             "HOTPLUG_DET_OUT": "VID_HDO_HPD_C", "DDC_DAT_OUT": "VID_HDO_SDA_C", "DDC_CLK_OUT": "VID_HDO_SCL_C", "CE_REMOTE_OUT": "VID_HDO_CEC_C"}
    for l in ("D2", "D1", "D0", "CK"):
        tpins[l + "+"], tpins[l + "-"] = "VID_HDO_%s_P" % l, "VID_HDO_%s_N" % l
    part(KEY, "U5001", g.box_symbol("TPD12S521", tp), "TPD12S521", "Package_SO:TSSOP-38_4.4x9.7mm_P0.5mm", tpins, bom="TPD12S521DBTR")
    c("100nF", "VID_HDO_BYP"); c("100nF", "VID_HDO_HPD_C"); c("100nF", "+3V3"); c("100nF", "VID_HDO_5V")
    r("1k8", "VID_HDO_5V", "VID_HDO_SCL_C"); r("1k8", "VID_HDO_5V", "VID_HDO_SDA_C")
    r("10k", "+3V3", "VID_HDO_SCL"); r("10k", "+3V3", "VID_HDO_SDA"); r("27k", "+3V3", "VID_HDO_CEC_C"); r("100k", "VID_HDO_HPD", "GND")
    hd = {"D2S": "GND", "D1S": "GND", "D0S": "GND", "CKS": "GND", "GND": "GND", "SH": "GND", "UTILITY": None}
    out = dict(hd); out.update({"CEC": "VID_HDO_CEC_C", "SCL": "VID_HDO_SCL_C", "SDA": "VID_HDO_SDA_C", "+5V": "VID_HDO_5V", "HPD": "VID_HDO_HPD_C"})
    for l in ("D2", "D1", "D0", "CK"):
        out[l + "+"], out[l + "-"] = "VID_HDO_%s_P" % l, "VID_HDO_%s_N" % l
    part(KEY, "J5001", "Connector:HDMI_A", "HDMI out", g.OWN + "HDMI_A_19PIN_043", out, bom="HDMI 19PIN 043")

    # ---------------------------------------------------------------- HDMI in (ADV7611; data sheet not read)
    inn = dict(hd); inn.update({"CEC": "VID_HDI_CEC", "SCL": "VID_HDI_DDC_SCL", "SDA": "VID_HDI_DDC_SDA", "+5V": "VID_HDI_5V", "HPD": "VID_HDI_HPD"})
    for l in ("D2", "D1", "D0", "CK"):
        inn[l + "+"], inn[l + "-"] = "VID_HDI_%s_P" % l, "VID_HDI_%s_N" % l
    part(KEY, "J5002", "Connector:HDMI_A", "HDMI in", g.OWN + "HDMI_A_19PIN_043", inn, bom="HDMI 19PIN 043")
    rc = g.box_symbol("RCLAMP0524P", [(1, "IO1"), (2, "IO2"), (3, "GND"), (4, "IO3"), (5, "IO4"), (6, "NC"), (7, "NC"), (8, "GND"), (9, "NC"), (10, "NC")], ref="D")
    for pair in (("D2", "D1"), ("D0", "CK")):
        part(KEY, "D%d" % n["D"], rc, "RClamp0524P", g.OWN + "DFN2510-10", {"IO1": "VID_HDI_%s_P" % pair[0], "IO2": "VID_HDI_%s_N" % pair[0],
             "IO3": "VID_HDI_%s_P" % pair[1], "IO4": "VID_HDI_%s_N" % pair[1], "GND": "GND", "NC": None}, bom="RClamp0524P.TCT-MS"); n["D"] += 1
    guard(["VID_HDI_DDC_SCL", "VID_HDI_DDC_SDA", "VID_HDI_CEC", "VID_HDI_HPD"])
    a = {"GND": "GND", "DVDD": "+1V8", "DVDDIO": "+3V3", "CVDD": "VID_HDI_CVDD", "PVDD": "VID_HDI_PVDD", "TVDD": "VID_HDI_TVDD",
         "RXA_C-": "VID_HDI_CK_N", "RXA_C+": "VID_HDI_CK_P", "RXA_0-": "VID_HDI_D0_N", "RXA_0+": "VID_HDI_D0_P",
         "RXA_1-": "VID_HDI_D1_N", "RXA_1+": "VID_HDI_D1_P", "RXA_2-": "VID_HDI_D2_N", "RXA_2+": "VID_HDI_D2_P",
         "HPA_A/INT2": "VID_HDI_HPA", "RXA_5V": "VID_HDI_5V", "DDCA_SCL": "VID_HDI_DDC_SCL", "DDCA_SDA": "VID_HDI_DDC_SDA", "CEC": "VID_HDI_CEC",
         "LLC": "VID_HDI_CLK", "DE": "VID_HDI_DE", "HS": "VID_HDI_HS", "VS/FIELD/ALSB": "VID_HDI_VS",
         "AP": "VID_HDI_I2S_SD", "SCLK/INT2": "VID_HDI_I2S_BCK", "LRCLK": "VID_HDI_I2S_LRCK", "MCLK/INT2": None,
         "SCL": "VID_SCL", "SDA": "VID_SDA", "INT1": "VID_HDI_INT", "~{RESET}": "VID_RST_N", "XTALP": "VID_HDI_XP", "XTALN": "VID_HDI_XN"}
    for i in range(24): a["P%d" % i] = HDI_P[i - 8] if i >= 8 else None
    part(KEY, "U5003", "Interface_HDMI:ADV7611", "ADV7611", "Package_QFP:LQFP-64-1EP_10x10mm_P0.5mm_EP6.5x6.5mm", a, bom="ADV7611BSWZ-RL")
    bead("+1V8", "VID_HDI_CVDD"); bead("+1V8", "VID_HDI_PVDD"); bead("+3V3", "VID_HDI_TVDD")
    c("100nF", "+1V8", count=4); c("100nF", "+3V3", count=3); c("100nF", "VID_HDI_CVDD", count=2); c("100nF", "VID_HDI_PVDD")
    c("100nF", "VID_HDI_TVDD", count=3); c("10uF", "VID_HDI_CVDD"); c("10uF", "VID_HDI_PVDD"); c("10uF", "VID_HDI_TVDD")
    part(KEY, "Y5001", "Device:Crystal", "28.63636MHz", "Crystal:Crystal_SMD_HC49-SD", {"1": "VID_HDI_XP", "2": "VID_HDI_XN"}, bom="crystal 28.63636MHz")
    c("22pF", "VID_HDI_XP"); c("22pF", "VID_HDI_XN")
    r("1k", "VID_HDI_HPA", "VID_HDI_HPD"); r("47k", "VID_HDI_5V", "VID_HDI_DDC_SCL"); r("47k", "VID_HDI_5V", "VID_HDI_DDC_SDA")
    r("27k", "+3V3", "VID_HDI_CEC"); r("10k", "VID_HDI_VS", "GND"); r("10k", "+3V3", "VID_HDI_INT"); c("100nF", "VID_HDI_5V")
    # the shared video I2C bus and reset
    r("2k2", "+3V3", "VID_SCL"); r("2k2", "+3V3", "VID_SDA"); r("10k", "VID_RST_N", "GND")

    # ---------------------------------------------------------------- composite and S-video in
    # TVP5150AM1 in the 32-pin TQFP (TI SLES209E, table 2-1). Composite and S-video luma share AIP1A,
    # chroma is AIP1B. Each input: 75 ohms as two 37R4, the midpoint through 100 nF to the pin, which
    # halves a 1 V signal to fit the 0.75 V range. I2CSEL (YOUT7) pulled low: address B8h. PDN high.
    tv = ["AIP1A", "AIP1B", "PLL_AGND", "PLL_AVDD", "XTAL1", "XTAL2", "AGND", "RESETB", "SCLK", "IO_DVDD", "YOUT7", "YOUT6", "YOUT5",
          "YOUT4", "YOUT3", "YOUT2", "YOUT1", "YOUT0", "DGND", "DVDD", "SCL", "SDA", "FID", "VSYNC", "HSYNC", "AVID", "INTREQ", "PDN",
          "REFP", "REFM", "CH_AGND", "CH_AVDD"]
    t = {"AIP1A": "VID_TVP_A", "AIP1B": "VID_TVP_B", "PLL_AGND": "GND", "PLL_AVDD": "VID_TVP_AVDD", "XTAL1": "VID_TVP_X1", "XTAL2": "VID_TVP_X2",
         "AGND": "GND", "RESETB": "VID_RST_N", "SCLK": "VID_TVP_CLK", "IO_DVDD": "+3V3", "DGND": "GND", "DVDD": "+1V8", "SCL": "VID_SCL",
         "SDA": "VID_SDA", "FID": None, "VSYNC": None, "HSYNC": None, "AVID": None, "INTREQ": "VID_TVP_INT", "PDN": "VID_TVP_PDN",
         "REFP": "VID_TVP_REFP", "REFM": "VID_TVP_REFM", "CH_AGND": "GND", "CH_AVDD": "VID_TVP_AVDD"}
    for i in range(8): t["YOUT%d" % i] = TVP_Y[i]
    part(KEY, "U5004", g.box_symbol("TVP5150AM1", [(i + 1, nm) for i, nm in enumerate(tv)]), "TVP5150AM1", "Package_QFP:TQFP-32_5x5mm_P0.5mm", t, bom="TVP5150AM1PBSR")
    bead("+1V8", "VID_TVP_AVDD"); c("100nF", "VID_TVP_AVDD", count=2); c("10uF", "VID_TVP_AVDD"); c("100nF", "+1V8"); c("100nF", "+3V3")
    c("1uF", "VID_TVP_REFP"); c("1uF", "VID_TVP_REFM"); c("1uF", "VID_TVP_REFP", "VID_TVP_REFM")
    part(KEY, "Y5002", "Device:Crystal", "14.31818MHz", "Crystal:Crystal_SMD_HC49-SD", {"1": "VID_TVP_X1", "2": "VID_TVP_X2"}, bom="crystal 14.31818MHz")
    c("27pF", "VID_TVP_X1"); c("27pF", "VID_TVP_X2")
    r("10k", TVP_Y[7], "GND"); r("10k", "VID_TVP_INT", "GND"); r("10k", "+3V3", "VID_TVP_PDN")
    for src, mid, pin in (("VID_CVBS_IN", "VID_CVBS_MID", "VID_TVP_A"), ("VID_SVID_C", "VID_SVID_C_MID", "VID_TVP_B")):
        r("37R4", src, mid); r("37R4", mid, "GND"); c("100nF", mid, pin)
    part(KEY, "J5003", "Connector:Conn_Coaxial", "Composite in", g.OWN + "RCA_AV-5", {"In": "VID_CVBS_IN", "Ext": "GND"}, bom="AV-5")
    part(KEY, "J5004", g.box_symbol("SVIDEO", [(1, "GND_Y"), (2, "GND_C"), (3, "Y"), (4, "C"), (5, "SH")], ref="J"), "S-video in", g.OWN + "MiniDIN-4",
         {"GND_Y": "GND", "GND_C": "GND", "Y": "VID_CVBS_IN", "C": "VID_SVID_C", "SH": "GND"}, bom="mini-DIN-4")
    guard(["VID_CVBS_IN", "VID_SVID_C"])

    # ---------------------------------------------------------------- antenna in: a header only
    part(KEY, "J5005", "Connector:Conn_Coaxial", "RF in", "Connector_Coaxial:SMA_Amphenol_132134_Vertical", {"In": "VID_RF_IN", "Ext": "GND"}, bom="BWSMA-KE-Z001")
    part(KEY, "J5006", "Connector_Generic:Conn_01x02", "RF in header", "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical",
         {"1": "VID_RF_IN", "2": "GND"}, bom="header")

    # ---------------------------------------------------------------- analog RGB out and 5 V RGBI out
    # ADV7125 (data sheet not read; pins from memory): current outputs into 75 ohms here and 75 ohms
    # in the monitor, so no driver follows. SYNC is tied low (no sync on green), PSAVE high (running).
    dp = (["GND", "GND"] + ["G%d" % i for i in range(8)] + ["~{BLANK}", "~{SYNC}", "VAA", "GND", "GND"] + ["B%d" % i for i in range(8)]
          + ["CLOCK", "GND", "GND", "~{IOB}", "IOB", "VAA", "VAA", "~{IOG}", "IOG", "~{IOR}", "IOR", "COMP", "VREF", "RSET", "~{PSAVE}", "GND", "GND"]
          + ["R%d" % i for i in range(8)])
    d = {"GND": "GND", "VAA": "VID_DAC_VAA", "~{BLANK}": "VID_DAC_BLANK_N", "~{SYNC}": "GND", "CLOCK": "VID_DAC_CLK", "~{IOB}": "GND",
         "~{IOG}": "GND", "~{IOR}": "GND", "IOR": "VID_RGBO_R", "IOG": "VID_RGBO_G", "IOB": "VID_RGBO_B", "COMP": "VID_DAC_COMP",
         "VREF": "VID_DAC_VREF", "RSET": "VID_DAC_RSET", "~{PSAVE}": "VID_DAC_PSAVE"}
    for ch in "RGB":
        for i in range(8): d["%s%d" % (ch, i)] = "VID_PIX_%s%d" % (ch, i)
    part(KEY, "U5005", g.box_symbol("ADV7125", [(i + 1, nm) for i, nm in enumerate(dp)]), "ADV7125", "Package_QFP:LQFP-48_7x7mm_P0.5mm", d, bom="ADV7125KSTZ140")
    bead("+3V3", "VID_DAC_VAA"); c("100nF", "VID_DAC_VAA", count=3); c("10uF", "VID_DAC_VAA")
    c("100nF", "VID_DAC_COMP", "VID_DAC_VAA"); c("100nF", "VID_DAC_VREF", "VID_DAC_VAA"); r("560R", "VID_DAC_RSET", "GND"); r("10k", "VID_DAC_VAA", "VID_DAC_PSAVE")
    for ch in "RGB": r("75R", "VID_RGBO_%s" % ch, "GND")
    # 74AHCT245 at 5 V, A to B, always on: sync and RGBI at 5 V TTL levels, 47 ohms in each line
    ttl = [("VID_PIX_HS", "HS"), ("VID_PIX_VS", "VS"), ("VID_PIX_R7", "DR"), ("VID_PIX_G7", "DG"), ("VID_PIX_B7", "DB"), ("VID_RGBO_I", "DI")]
    p = {"A->B": "+5V", "CE": "GND", "VCC": "+5V", "GND": "GND"}
    for i in range(8):
        if i < len(ttl):
            p["A%d" % i], p["B%d" % i] = ttl[i][0], "VID_RGBO_%s_B" % ttl[i][1]
            r("47R", "VID_RGBO_%s_B" % ttl[i][1], "VID_RGBO_%s" % ttl[i][1])
        else:
            p["A%d" % i], p["B%d" % i] = "GND", None
    part(KEY, "U5006", "74xx:74HC245", "74AHCT245", g.TSSOP20, p, bom="SN74AHCT245PWR"); c("100nF", "+5V")
    switch("U5013", "VID_5V_EXT", "VID_RGBO_5V", "VID_RGBO_5V_EN", "VID_RGBO_5V_FLT")
    HD15 = "Connector_Dsub:DSUB-15-HD_Socket_Horizontal_P2.29x1.90mm_EdgePinOffset3.03mm_Housed_MountingHolesOffset4.94mm"
    part(KEY, "J5007", "Connector:DE15_Socket_HighDensity_MountingHoles", "RGB out", HD15,
         {"1": "VID_RGBO_R", "2": "VID_RGBO_G", "3": "VID_RGBO_B", "4": "VID_RGBO_DR", "5": "GND", "6": "GND", "7": "GND", "8": "GND",
          "9": "VID_RGBO_5V", "10": "GND", "11": "VID_RGBO_DG", "12": "VID_RGBO_DB", "13": "VID_RGBO_HS", "14": "VID_RGBO_VS", "15": "VID_RGBO_DI",
          "SH": "GND"}, bom="HYC06-HDR15B-060")
    guard(["VID_RGBO_R", "VID_RGBO_G", "VID_RGBO_B", "VID_RGBO_HS", "VID_RGBO_VS", "VID_RGBO_DR", "VID_RGBO_DG", "VID_RGBO_DB", "VID_RGBO_DI"])

    # ---------------------------------------------------------------- analog RGB in and 5 V RGBI in
    # No converter is drawn (none stocked). Each color: 75 ohms to ground, 100 nF, a THS7316 channel
    # (TI SLOS521A: sync-tip clamp on an AC-coupled input, gain of two, 36 MHz filter), 75 ohms, then
    # header J5009. LM1881 (TI): composite sync, vertical sync and the back-porch pulse from green or
    # from pin 13, picked on JP5001; 680k on RSET as its data sheet's test circuit.
    part(KEY, "J5008", "Connector:DE15_Socket_HighDensity_MountingHoles", "RGB in", HD15,
         {"1": "VID_RGBI_R", "2": "VID_RGBI_G", "3": "VID_RGBI_B", "4": "VID_RGBI_DR_C", "5": "GND", "6": "GND", "7": "GND", "8": "GND",
          "9": None, "10": "GND", "11": "VID_RGBI_DG_C", "12": "VID_RGBI_DB_C", "13": "VID_RGBI_HS_C", "14": "VID_RGBI_VS_C", "15": "VID_RGBI_DI_C",
          "SH": "GND"}, bom="HYC06-HDR15B-060")
    guard(["VID_RGBI_R", "VID_RGBI_G", "VID_RGBI_B", "VID_RGBI_HS_C", "VID_RGBI_VS_C", "VID_RGBI_DR_C", "VID_RGBI_DG_C", "VID_RGBI_DB_C", "VID_RGBI_DI_C"])
    th = {"VS+": "+5V", "GND": "GND"}
    for i, ch in enumerate("RGB"):
        r("75R", "VID_RGBI_%s" % ch, "GND"); c("100nF", "VID_RGBI_%s" % ch, "VID_RGBI_%s_AC" % ch)
        th["IN%d" % (i + 1)], th["OUT%d" % (i + 1)] = "VID_RGBI_%s_AC" % ch, "VID_RGBI_%s_O" % ch
        r("75R", "VID_RGBI_%s_O" % ch, "VID_RGBI_%s_BUF" % ch)
    part(KEY, "U5007", g.box_symbol("THS7316", [(1, "IN1"), (2, "IN2"), (3, "IN3"), (4, "VS+"), (5, "GND"), (6, "OUT3"), (7, "OUT2"), (8, "OUT1")]),
         "THS7316", g.SOIC8, th, bom="THS7316DR")
    c("100nF", "+5V"); c("10uF", "+5V")
    part(KEY, "JP5001", "Connector_Generic:Conn_01x03", "Sync source", "Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical",
         {"1": "VID_RGBI_G", "2": "VID_SEP_SRC", "3": "VID_RGBI_HS_C"}, bom="header")
    c("100nF", "VID_SEP_SRC", "VID_SEP_IN")
    part(KEY, "U5008", "Video:LM1881", "LM1881", g.SOIC8, {"CSOUT": "VID_SEP_CS", "CVIN": "VID_SEP_IN", "VSOUT": "VID_SEP_VS", "GND": "GND",
         "BPOUT": "VID_SEP_BP", "RSET": "VID_SEP_RSET", "OEOUT": None, "VCC": "+5V"}, bom="LM1881")
    r("680k", "VID_SEP_RSET", "GND"); c("100nF", "VID_SEP_RSET"); c("100nF", "+5V")
    # 74LVC245A at 3.3 V (its inputs stand 5 V), A to B, always on; 1k in each line from the connector
    ins = [("VID_RGBI_HS_C", "VID_RGBI_HS"), ("VID_RGBI_VS_C", "VID_RGBI_VS"), ("VID_RGBI_DR_C", "VID_RGBI_DR"), ("VID_RGBI_DG_C", "VID_RGBI_DG"),
           ("VID_RGBI_DB_C", "VID_RGBI_DB"), ("VID_RGBI_DI_C", "VID_RGBI_DI"), ("VID_SEP_CS", "VID_RGBI_CS"), ("VID_SEP_VS", "VID_RGBI_VSEP")]
    p = {"A->B": "+3V3", "CE": "GND", "VCC": "+3V3", "GND": "GND"}
    for i, (src, dst) in enumerate(ins):
        if src.endswith("_C"):
            r("1k", src, src[:-2] + "_S"); r("100k", src[:-2] + "_S", "GND"); src = src[:-2] + "_S"
        p["A%d" % i], p["B%d" % i] = src, dst
    part(KEY, "U5009", "74xx:74HC245", "74LVC245A", g.TSSOP20, p, bom="SN74LVC245APWR"); c("100nF", "+3V3")
    part(KEY, "J5009", "Connector_Generic:Conn_02x05_Odd_Even", "RGB in, to a converter", "Connector_PinHeader_2.54mm:PinHeader_2x05_P2.54mm_Vertical",
         {"1": "VID_RGBI_R_BUF", "2": "GND", "3": "VID_RGBI_G_BUF", "4": "GND", "5": "VID_RGBI_B_BUF", "6": "GND",
          "7": "VID_SEP_BP", "8": "VID_SEP_CS", "9": "+3V3", "10": "+5V"}, bom="header")

    # ---------------------------------------------------------------- 40-pin panel, backlight, touch
    switch("U5014", "VID_LCD_3V3_IN", "VID_LCD_3V3", "VID_LCD_3V3_EN", "VID_LCD_3V3_FLT")
    switch("U5015", "VID_BL_5V_IN", "VID_BL_5V", "VID_BL_5V_EN", "VID_BL_5V_FLT")
    lp = {"1": "VID_BL_K", "2": "VID_BL_A", "3": "GND", "4": "VID_LCD_3V3", "29": "GND", "30": "VID_LCD_CLK", "31": "VID_LCD_DISP",
          "32": "VID_PIX_HS", "33": "VID_PIX_VS", "34": "VID_LCD_DE", "35": None, "36": "GND",
          "37": "VID_LCD_XR", "38": "VID_LCD_YD", "39": "VID_LCD_XL", "40": "VID_LCD_YU"}
    for i in range(8):
        lp[str(5 + i)], lp[str(13 + i)], lp[str(21 + i)] = "VID_PIX_R%d" % i, "VID_PIX_G%d" % i, "VID_PIX_B%d" % i
    part(KEY, "J5010", "Connector_Generic:Conn_01x40", "RGB panel", "Connector_FFC-FPC:Hirose_FH12-40S-0.5SH_1x40-1MP_P0.50mm_Horizontal", lp, bom="FPC-05FB-40PH20")
    r("10k", "VID_LCD_3V3", "VID_LCD_DISP"); c("100nF", "VID_LCD_3V3")
    # TPS61169 (TI SNVSA40B): 1 SW, 2 GND, 3 FB (204 mV), 4 CTRL (PWM), 5 VIN. LED current = 0.204 / R.
    part(KEY, "U5010", g.box_symbol("TPS61169", [(1, "SW"), (2, "GND"), (3, "FB"), (4, "CTRL"), (5, "VIN")]), "TPS61169", "Package_TO_SOT_SMD:SOT-353_SC-70-5",
         {"SW": "VID_BL_SW", "GND": "GND", "FB": "VID_BL_K", "CTRL": "VID_LCD_BL", "VIN": "VID_BL_5V"}, bom="TPS61169DCKR")
    part(KEY, "L%d" % n["L"], "Device:L", "10uH", g.L1210, {"1": "VID_BL_5V", "2": "VID_BL_SW"}, bom="L 10uH"); n["L"] += 1
    part(KEY, "D%d" % n["D"], "Device:D_Schottky", "1N5819WS", g.SOD323, {"A": "VID_BL_SW", "K": "VID_BL_A"}, bom="1N5819WS"); n["D"] += 1
    c("1uF 50V", "VID_BL_A"); r("5R1", "VID_BL_K", "GND"); r("100k", "VID_LCD_BL", "GND")
    part(KEY, "J5011", "Connector_Generic:Conn_01x06", "Touch (I2C)", "Connector_PinHeader_2.54mm:PinHeader_1x06_P2.54mm_Vertical",
         {"1": "VID_LCD_3V3", "2": "GND", "3": "VID_SCL", "4": "VID_SDA", "5": "VID_LCD_TINT", "6": "VID_RST_N"}, bom="header")
    r("10k", "+3V3", "VID_LCD_TINT")
    part(KEY, "J5012", "Connector_Generic:Conn_01x04", "Touch (resistive)", "Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical",
         {"1": "VID_LCD_XR", "2": "VID_LCD_YD", "3": "VID_LCD_XL", "4": "VID_LCD_YU"}, bom="header")
    # ---------------------------------------------------------------- SPI display header
    part(KEY, "J5013", "Connector_Generic:Conn_01x08", "SPI display", "Connector_PinHeader_2.54mm:PinHeader_1x08_P2.54mm_Vertical",
         {"1": "VID_LCD_3V3", "2": "GND", "3": "VID_SPI_SCK", "4": "VID_SPI_MOSI", "5": "VID_SPI_CS", "6": "VID_SPI_DC", "7": "VID_RST_N", "8": "VID_LCD_BL"},
         bom="header")

    # ---------------------------------------------------------------- Raspberry Pi display connectors (unproven)
    for l in DSI_LANES:
        for pn in "PN":
            line = "VID_DSI_%s_%s" % (l, pn)
            r("330R", "VID_DSI_%s_HS_%s" % (l, pn), line); r("49R9", "VID_DSI_%s_LP_%s" % (l, pn), line); r("1k", "+1V2", "VID_DSI_%s_LP_%s" % (l, pn))
    part(KEY, "J5014", "Connector_Generic:Conn_01x15", "Pi display, 15-pin", "Connector_FFC-FPC:JUSHUO_AFA07-S15FCA-00_1x15-1MP_P1.0mm_Horizontal",
         {"1": "GND", "2": "VID_DSI_D1_N", "3": "VID_DSI_D1_P", "4": "GND", "5": "VID_DSI_CK_N", "6": "VID_DSI_CK_P", "7": "GND",
          "8": "VID_DSI_D0_N", "9": "VID_DSI_D0_P", "10": "GND", "11": "VID_SCL", "12": "VID_SDA", "13": "GND", "14": "VID_LCD_3V3", "15": "VID_LCD_3V3"},
         bom="AFA07-S15FCC-00")
    part(KEY, "J5015", "Connector_Generic:Conn_01x22", "Pi display, 22-pin", "Connector_FFC-FPC:Hirose_FH12-22S-0.5SH_1x22-1MP_P0.50mm_Horizontal",
         {"1": "GND", "2": "VID_DSI_D0_N", "3": "VID_DSI_D0_P", "4": "GND", "5": "VID_DSI_D1_N", "6": "VID_DSI_D1_P", "7": "GND",
          "8": "VID_DSI_CK_N", "9": "VID_DSI_CK_P", "10": "GND", "11": None, "12": None, "13": "GND", "14": None, "15": None, "16": "GND",
          "17": "VID_RST_N", "18": "VID_LCD_BL", "19": "GND", "20": "VID_SCL", "21": "VID_SDA", "22": "VID_LCD_3V3"}, bom="AFC11-S22ICC-00")
