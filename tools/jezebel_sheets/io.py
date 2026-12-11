"""Jezebel sheet "io": headers, lights, sensors and the receiver.

One sheet module for tools/make_jezebel.py (see the sheet contract). It is loaded by path or as
jezebel_sheets.io; its folder must never be put on sys.path, because the file name would then hide
Python's own io module.

What is on the sheet, in the order build() draws it:

  service side (all on +3V3_AON, readings only, nothing here gates a rail or a reset)
    a second port expander on the service bus, three I2C branch buffers with an enable each, sixteen
    thermistor spots through two analog selectors into a converter, three board temperature sensors,
    humidity, light and shock sensors, four fan controllers behind a bus selector, three three-channel
    current and voltage monitors, a case-open input, a thermal-array header and a service CAN port
  supplies it hands out, each through a shunt and a resettable fuse
  the Raspberry Pi compatible 40-pin header and four PMOD headers
  the addressable light chain (64 on the board) and the strip header
  fan headers, infrared, servo and switched outputs, analog inputs, Qwiic
  the keyboard cable connector and the front-panel header
  the receiver: an HF switching mixer with its clock generator, amplifiers and converter, and an
  untested VHF input to the same mixer
"""

KEY = "io"
TITLE = "Headers, lights, sensors and receiver"

# Supplier numbers and stock as the jlcsearch mirror of JLCPCB's list showed on 2026-12-11.
LCSC = {
    "WS2812B-V6":           ("C52917433", 91948),
    "SN74AHCT1G125DBVR":    ("C7484",     21616),
    "SN74LVC1G3157DCKR":    ("C2681224",  114764),
    "TCA9535PWR":           ("C130204",   7117),
    "PCA9517ADP":           ("C80799",    0),
    "74HC4052PW,118":       ("C5646",     7777),
    "CD74HC4051M96":        ("C132065",   0),
    "EMC2101-R-ACZL-TR":    ("C626968",   455),
    "INA3221AIRGVR":        ("C181255",   4031),
    "TMP102AIDRLR":         ("C99269",    14918),
    "AHT20":                ("C2757850",  0),
    "BH1750FVI-TR":         ("C78960",    0),
    "LIS3DHTR":             ("C15134",    0),
    "ADS1115IDGSR":         ("C37593",    63519),
    "NCP15XH103F03RC":      ("C77131",    0),
    "SN65HVD230DR":         ("C12084",    0),
    "PCA9685PW,118":        ("C2678753",  662),
    "AO3400A":              ("C20917",    876487),
    "SS34":                 ("C8678",     1535424),
    "TSOP38238":            ("C141632",   70135),
    "IR333/H0-A":           ("C264292",   19332),
    "MMBT3904":             ("C7420353",  6889880),
    "2N7002":               ("C8545",     5125658),
    "BAV99":                ("C68983",    2098869),
    "PESD15VS2UT":          ("C3011176",  4800),
    "BLM18PG121SN1D":       ("C14709",    1314760),
    "SI5351A-B-GTR":        ("C504891",   9867),
    "TC32H4-25.000-33GNDTNL": ("C5119013", 8822),
    "SN74CBTLV3253PWR":     ("C105246",   2149),
    "OPA1678IDR":           ("C192421",   4787),
    "PCM1808PWR":           ("C55513",    41988),
    "FHW0603UCR39JST":      ("C295702",   2757),
    "KH-BNC50-3511":        ("C2837587",  11362),
    "BWSMA-KE-Z001":        ("C496549",   133323),
    "1812L200/16GR":        ("C18198340", 68769),
    "1812L200/33GR":        ("C18198343", 71501),
    "MF-MSMF050-2":         ("C17313",    94144),
    "0603L050/6AR":         ("C7472536",  193423),
    "470531000":            ("C240840",   43660),
    "KF301-5.0-2P":         ("C474881",   155851),
    "SM04B-SRSS-TB(LF)(SN)": ("C160404",  33357),
    "header 2x20 shrouded": ("C9138",     20622),
    "header 2x13 shrouded": ("C48687629", 2416),
    "header 1x3":           ("C49257",    364274),
    "LSM6DS3TR-C":          ("C967633",   20650),
    "MMC5603NJ":            ("C404328",   12541),
    "BMP581":               ("C5362283",  0),
    "L76KB-A58":            ("C2916234",  0),
    "ME6211C33M5G-N":       ("C82942",    156505),
    "LQG15HS47NJ02D":       ("C97998",    35814),
    "U.FL-R-SMT-1(80)":     ("C88374",    365076),
    "MLT-8530":             ("C94599",    79392),
    "8122H-Y10.000NK33DT":  ("C51822847", 2572),
    "1N4148WS":             ("C2128",     4910075),
}

UNCONFIRMED = {
    "PCA9517ADP": "supplier number given by the coordinator, stock not looked up; pins from NXP's data sheet (table 3)",
    "CD74HC4051M96": "supplier number given by the coordinator, stock not looked up; standard 4051 pin order (KiCad's CD4051B symbol), TI data sheet not read",
    "AHT20": "supplier number given by the coordinator; the pin table in Aosong's data sheet is a picture, so the pins (1 NC, 2 VDD, 3 SCL, 4 SDA, 5 GND, 6 NC) are from memory",
    "BH1750FVI-TR": "supplier number given by the coordinator; ROHM's data sheet could not be fetched: pins (1 VCC, 2 ADDR, 3 GND, 4 SDA, 5 DVI, 6 SCL) and the DVI start-up network are from memory",
    "LIS3DHTR": "supplier number given by the coordinator; KiCad's LIS3DH symbol; tying the three unused ADC pins to ground and the I2C strapping (CS high, SDO low for 0x18) are from memory",
    "NCP15XH103F03RC": "supplier number given by the coordinator, stock not looked up",
    "SN65HVD230DR": "supplier number given by the coordinator; KiCad's SN65HVD230 symbol; no protection part on CANH and CANL (a two-way CAN part was not looked up)",
    "WS2812B-V6": "pin order is KiCad's WS2812B symbol (1 VDD, 2 DOUT, 3 VSS, 4 DIN); the V6 part's own data sheet was not read",
    "EMC2101-R-ACZL-TR": "pins and the 5.6k start-up strap are from Microchip's data sheet; reaching the 25 kHz a 4-pin fan expects (the data sheet lists 22 Hz to 5 kHz at 64 steps, higher with fewer) and the pin's level at start-up with the strap are not checked; one remote-sensor transistor per controller is the usual circuit, values from memory",
    "TC32H4-25.000-33GNDTNL": "pin order taken as the usual four-pad oscillator (1 enable, 2 ground, 3 output, 4 supply); driving the clock generator's XA pin from an oscillator through a divider to about 1 V is from memory of Silicon Labs' notes",
    "TSOP38238": "pin order is KiCad's TSOP382xx symbol (1 out, 2 ground, 3 supply); filter values from memory",
    "IR333/H0-A": "through-hole, hand-fitted; the 47 ohm resistor gives about 75 mA, calculated",
    "BAV99": "used as an input clamp by pin number (1 and 2 to ground, 3 to the signal), from memory of the part",
    "SN74CBTLV3253PWR": "drawn with KiCad's SN74CBT3253 symbol; pins 1 to 9 and the function table checked against TI's data sheet",
    "OPA1678IDR": "common-mode range from TI's data sheet ((V-)+0.5 to (V+)-2); gain and filter values are calculated, not simulated; the stage clips before the converter's full scale",
    "L 100nH": "not looked up; the VHF input filter is calculated, not simulated, and the mixer above 30 MHz is untested",
    "FHW0603UCR39JST": "the 30 MHz input filter (68 pF, 390 nH, 200 pF, 390 nH, 68 pF) is a calculated 5-pole Butterworth, not simulated",
    "Raspberry Pi header": "pinout from memory of the published 40-pin header; 1.8k pull-ups on GPIO2 and GPIO3 as a Raspberry Pi has; no pull-ups on the ID pins, which the HAT carries",
    "PMOD header": "Digilent 2x6 pin order and the 200 ohm series resistors from memory of the PMOD specification",
    "fan header": "4-pin PC fan order (1 ground, 2 +12 V, 3 tach, 4 PWM) from memory",
    "PCA9685PW,118": "KiCad's PCA9685PW symbol; outputs used as plain levels for the receiver band line; NXP data sheet fetched but only the address pins were relied on",
    "header 2x13 shrouded": "the stock search result is a 2.54 mm 2x13 shrouded header; not checked further",
    "LSM6DS3TR-C": "KiCad's LSM6DS3 symbol; ST's data sheet for the TR-C part was not read; strapping (CS high, SA0 low for 0x6A, auxiliary pins to ground) from memory",
    "BMP581": "pins from Bosch's data sheet; the mirror shows no stock figure; address 0x46 with SDO low is from memory",
    "MMC5603NJ": "pins from MEMSIC's data sheet; a 0.8 mm four-ball part, which needs checking against the assembler's limits",
    "L76KB-A58": "circuit copied from tools/make_fujimesh.py; the mirror shows no stock figure today (FujiMesh recorded 2,511)",
    "8122H-Y10.000NK33DT": "pin order taken as the usual four-pad oscillator (1 enable, 2 ground, 3 output, 4 supply); the maker's data sheet was not read",
    "MLT-8530": "driven from the always-on 3.3 V through a transistor; current (95 mA by the stock listing) against the always-on converter's load is not added up",
    "shunt values": "chosen for an assumed full load on each feed; none of the loads is measured",
    "1812L200/16GR": "hold current 2 A; the light chain can draw 3.8 A at full white, so firmware must cap it or the fuse opens",
}

# Light chain: D7001 is index 0. Sixteen along the front, then one beside each socket, slot and port.
LEDS = (["front %d" % i for i in range(1, 17)]
        + ["CPU socket", "ANTIC socket", "GTIA socket", "POKEY 1 socket", "POKEY 2 socket", "PIA socket",
           "SID 1 socket", "SID 2 socket", "YM2151 socket", "AY/YM2149 socket"]
        + ["card slot 1", "card slot 2", "M.2 slot A", "M.2 slot B", "cartridge slot", "ECI"]
        + ["controller port 1", "controller port 2", "SIO", "keyboard", "USB host 1", "USB host 2", "USB host 3", "USB host 4",
           "USB-C to a PC", "HDMI out", "HDMI in", "composite and S-video in", "monitor jack", "RGB out", "RS-232 A", "RS-232 B",
           "RS-422/485", "MIDI", "instrument Ethernet 1", "instrument Ethernet 2", "instrument Ethernet 3", "network Ethernet",
           "Raspberry Pi header", "level-bank port"]
        + ["PMOD A", "PMOD B", "PMOD C", "PMOD D", "Venus module", "FujiNet", "Zigbee/Thread radio", "receiver"])

# Thermistor spots, selector input 0 to 7 on each of the two selectors, for the layout stage.
NTC_SPOTS = ["board FPGA (Artix-7)", "Venus module", "CPU, ANTIC, GTIA sockets", "POKEY and PIA sockets", "sound sockets (SID, YM, AY)",
             "5 V converter", "low-rail converters", "always-on converter",
             "card slot 1", "card slot 2", "input fuse", "light row, front edge", "corner, front left", "corner, front right",
             "corner, rear left", "corner, rear right"]

EXPANDER = [("P00", "IO_FAN_SEL0", "fan branch selector, bit 0"), ("P01", "IO_FAN_SEL1", "fan branch selector, bit 1"),
            ("P02", "IO_SB1_EN", "enable: branch 1 (temperature sensors, thermistor converter)"),
            ("P03", "IO_SB2_EN", "enable: branch 2 (humidity, light, shock, thermal-array header)"),
            ("P04", "IO_FB_EN", "enable: fan and monitor branch"),
            ("P05", "IO_NTC_A", "thermistor selector, bit 0"), ("P06", "IO_NTC_B", "bit 1"), ("P07", "IO_NTC_C", "bit 2"),
            ("P10", "IO_CASE_OPEN", "in: case-open switch"), ("P11", "IO_FP_PWR", "in: front-panel power button"),
            ("P12", "IO_TMP_ALERT", "in: the three temperature sensors' alert lines"), ("P13", "IO_ACC_INT", "in: shock sensor interrupt"),
            ("P14", "IO_NTC_RDY", "in: thermistor converter ready"), ("P15", "IO_CAN_RS", "CAN transceiver standby"),
            ("P16", "IO_LED_TAKE", "light chain source: low the board FPGA, high the service controller"), ("P17", None, "free")]

I2C = [
    "Service bus itself: 0x21 U7000 TCA9535 (this sheet's expander). Already there: 0x20, 0x24-0x27, 0x34-0x37, 0x40, 0x41, 0x50, 0x68.",
    "Branch 1 (buffer U7001, enable IO_SB1_EN): 0x48 U7010 TMP102 at the board FPGA, 0x49 U7011 TMP102 at the module, "
    "0x4A U7012 TMP102 at the power section, 0x4B U7013 ADS1115 (thermistors, always-on rail).",
    "Branch 2 (buffer U7002, enable IO_SB2_EN): 0x38 AHT20, 0x23 BH1750, 0x18 LIS3DH, 0x33 the thermal-array header (MLX90640, not fitted).",
    "Fan and monitor branch (buffer U7003, enable IO_FB_EN, then selector U7004): each of the four selector positions holds one "
    "EMC2101 at 0x4C; positions 0, 1 and 2 also hold an INA3221 at 0x42. Position 0: fan 1, and the monitor of the three 12 V fan feeds. "
    "Position 1: fan 2, and the monitor of the light chain 5 V, HAT 5 V and HAT 3.3 V. Position 2: fan 3, and the monitor of the PMOD 3.3 V, "
    "switched-output 12 V and servo 5 V. Position 3: fan 4 (5 V, two pins).",
    "User bus from the board FPGA (IO_I2C_SDA, IO_I2C_SCL, on +3V3, not the service bus): 0x40 PCA9685 (0x70 all-call), 0x48 ADS1115 "
    "(analog inputs), 0x60 Si5351A, 0x6A LSM6DS3TR-C, 0x30 MMC5603NJ, 0x46 BMP581, and the two Qwiic sockets.",
]

PI = {1: "3V3", 2: "5V", 3: 2, 4: "5V", 5: 3, 6: "GND", 7: 4, 8: 14, 9: "GND", 10: 15, 11: 17, 12: 18, 13: 27, 14: "GND",
      15: 22, 16: 23, 17: "3V3", 18: 24, 19: 10, 20: "GND", 21: 9, 22: 25, 23: 11, 24: 8, 25: "GND", 26: 7, 27: 0, 28: 1,
      29: 5, 30: "GND", 31: 6, 32: 12, 33: 13, 34: "GND", 35: 19, 36: 16, 37: 26, 38: 20, 39: "GND", 40: 21}

FPGA_SIGNALS = ([("IO_PI_GPIO%d" % i, "3V3", "io", "Raspberry Pi header GPIO%d%s" % (i, " (HAT ID)" if i < 2 else "")) for i in range(28)]
                + [("IO_PMOD%s_%d" % (p, i), "3V3", "io", "PMOD %s pin %d" % (p, i if i < 5 else i + 2)) for p in "AB" for i in range(1, 9)]
                + [("IO_LED_FPGA", "3V3", "out", "light chain data, 800 kbit/s"),
                   ("IO_I2C_SDA", "3V3", "io", "user I2C: PWM chip, analog inputs, clock generator, Qwiic"),
                   ("IO_I2C_SCL", "3V3", "io", "user I2C clock"),
                   ("IO_IR_RX", "3V3", "in", "infrared receiver, active low"), ("IO_IR_TX", "3V3", "out", "infrared LED, high is on"),
                   ("IO_FP_ACT", "3V3", "out", "front-panel activity light"),
                   ("IO_SDR_BCK", "3V3", "in", "receiver converter bit clock (the converter is the master)"),
                   ("IO_SDR_LRCK", "3V3", "in", "receiver converter frame clock, 96 kHz"),
                   ("IO_SDR_DOUT", "3V3", "in", "receiver converter data, I2S 24 bit, I left and Q right"),
                   ("IO_REF_10M", "3V3", "in", "10 MHz reference: needs a clock-capable (MRCC) pin"),
                   ("IO_GNSS_PPS", "3V3", "in", "GNSS pulse per second: a clock-capable pin is preferred"),
                   ("IO_GNSS_TX", "3V3", "in", "GNSS serial data from the receiver"), ("IO_GNSS_RX", "3V3", "out", "GNSS serial data to the receiver"),
                   ("IO_GNSS_EN", "3V3", "out", "GNSS supply on, high; pulled low"),
                   ("IO_IMU_INT", "3V3", "in", "motion sensor interrupt")])
SOM_SIGNALS = [("IO_PMOD%s_%d" % (p, i), "3V3", "io", "PMOD %s pin %d, on the module's fabric (PL)" % (p, i if i < 5 else i + 2))
               for p in "CD" for i in range(1, 9)]
SVC_SIGNALS = [("SVC_SDA", "service bus data: this sheet's expander (0x21) and three branch buffers hang on it"),
               ("SVC_SCL", "service bus clock"),
               ("SVC_XINT", "this sheet's expander joins its open-drain interrupt to the existing line"),
               ("SVC_CAN_TX", "service CAN transmit: needs a controller pin; none is free on the RP2040 today"),
               ("SVC_CAN_RX", "service CAN receive: needs a controller pin; none is free"),
               ("IO_LED_SVC", "light chain data from the service controller (800 kbit/s, wants a PIO pin); none is free; "
                              "IO_LED_TAKE on this sheet's expander selects it"),
               ("SVC_BEEP", "beeper for start-up codes: needs a controller pin that can make a tone; none is free"),
               ("SVC_ALIVE", "read only: repeated to the front-panel header through 1k"),
               ("BTN_RESET", "read only: repeated on the front-panel header"), ("BTN_RECOVERY", "repeated on the front-panel header")]
RAILS = {"+3V3_AON": 0.2, "+3V3": 0.8, "+5V": 5.0, "+12V": 3.5}
# Nets that feed supply pins through a fuse, a shunt or a bead and so need a flag for the rule check.
POWER_FLAGS = ["IO_LED_5V", "IO_SDR_3V3A", "IO_SDR_5VA", "IO_IR_VS"]
# Drawn with its footprint but left off the board.
NOT_FITTED = ["U7016"]

README = [
    "## Headers, lights, sensors and receiver (sheet `io`, `tools/jezebel_sheets/io.py`)",
    "",
    "Everything the service controller reads on this sheet is a reading only: nothing here holds a rail or a reset.",
    "",
    "**Service side (+3V3_AON).** U7000, a second TCA9535 on the service bus at 0x21, gives the lines this sheet needs "
    "(the RP2040 has no free pin). The service bus goes on through three PCA9517A buffers, each with an enable on that "
    "expander and a pull-up so a branch is on when the expander is idle; a part that holds its branch low is cut off by "
    "dropping the enable. I2C addresses:",
    ""] + ["- " + x for x in I2C] + [
    "",
    "Expander U7000: " + "; ".join("%s %s (%s)" % (p, n or "free", why) for p, n, why in EXPANDER) + ".",
    "",
    "**Thermistors.** Sixteen 10k NTC spots (TH7001 to TH7016), each with its own 10k resistor from +3V3_AON, through two "
    "74HC4051 selectors (U7014 spots 1 to 8, U7015 spots 9 to 16) into ADS1115 U7013 (AIN0, AIN1). AIN2 reads +3V3_AON through "
    "a divider by two. A shorted or open thermistor changes its own reading only. Where each goes, for the layout stage: "
    + "; ".join("TH%d %s" % (7001 + i, s) for i, s in enumerate(NTC_SPOTS)) + ".",
    "",
    "**Fans.** J7020 to J7022 are 4-pin PC fan headers on +12V, each with its own EMC2101 (speed control and tach, plus the "
    "chip's own temperature and a remote transistor sensor), its own shunt and its own 0.5 A fuse. J7023 is a two-pin 5 V fan "
    "switched by a fourth EMC2101 through a transistor. The four controllers share one fixed address, so they sit behind "
    "selector U7004. An empty header changes nothing. With the strap fitted (5.6k) a controller waits for the host and starts "
    "its fan at full speed.",
    "",
    "**Supply readback.** INA3221 monitors behind the same selector read the voltage and current of: each 12 V fan feed; the "
    "light chain's 5 V (with the strip header); the HAT header's 5 V and 3.3 V; the four PMODs' 3.3 V together; the "
    "switched outputs' 12 V; the servo 5 V. Each feed also has a resettable fuse. Not read: the 5 V fan, the keyboard "
    "cable's 5 V, and the -12 V, -5 V and +9 V rails (they belong to the cards sheet).",
    "",
    "**Lights.** 64 WS2812B in one chain (D7001 is index 0), data from the board FPGA (IO_LED_FPGA) or the service "
    "controller (IO_LED_SVC) through switch U7030, raised to 5 V by U7031. The chain's last output goes on to strip header "
    "J7030, which has its own 2 A fuse. The chain runs from +5V, so the service controller can light it only while +5V is up. "
    "Index list: " + "; ".join("%d %s" % (i, s) for i, s in enumerate(LEDS)) + ".",
    "",
    "**Headers.** J7040 Raspberry Pi compatible 40-pin header, 28 lines to the board FPGA through 33 ohm, 5 V and 3.3 V pins "
    "fused and measured. J7041 to J7044 PMOD A to D (A and B on the board FPGA, C and D on the module), 200 ohm in each line, "
    "a 0.5 A fuse each. J7050 and J7051 Qwiic. J7052 four analog inputs (ADS1115 U7050, 0 to 3.3 V, clamped). "
    "J7060 to J7063 servos and J7064 to J7067 switched open-drain outputs with flyback diodes, all from PCA9685 U7051 on the "
    "user bus (outputs 0 to 3 servos, 4 to 7 switched outputs, 8 the receiver band line, 9 to 15 on header J7068). "
    "Infrared receiver U7052 and LED D7100. J7070 keyboard cable (the 24 lines of the keyboard connector J8, in the same "
    "order, on a 26-pin ribbon header with a discharge diode on each signal). J7071 front panel: reset, recovery and power "
    "buttons, the Atari RESET, START, SELECT and OPTION keys, power, activity and controller lights. J7072 case-open switch. "
    "J7073 thermal-array header. J7074 service CAN (SN65HVD230 U7016, not fitted; 120 ohm termination by jumper JP7000). "
    "BZ7000 beeper for start-up codes, from the service controller (SVC_BEEP).",
    "",
    "**Sensors for programs (working side, +3V3, on the user bus).** LSM6DS3TR-C motion sensor U7090, MMC5603NJ compass "
    "U7091, BMP581 pressure sensor U7092. GNSS receiver U7093 (L76KB-A58) wired as on FujiMesh, with its own switched "
    "regulator U7094 (off until the FPGA turns it on), a u.FL antenna connector J7082, and serial data and the "
    "pulse-per-second line to the board FPGA. X7001 is a 10 MHz temperature-compensated reference to a clock-capable FPGA "
    "pin. It does not feed the Si5351A: the data sheet gives that part a 25 or 27 MHz crystal input only, so the receiver "
    "keeps its own 25 MHz oscillator X7000.",
    "",
    "**Receiver.** HF: BNC J7080, a clamp, a 30 MHz low-pass, then a switching mixer (SN74CBTLV3253 U7081) clocked in "
    "quadrature by Si5351A U7080 from a 25 MHz TCXO; four 10 nF sampling capacitors; two OPA1678 stages (gain about 47); "
    "PCM1808 U7084 at 96 kHz, master, clocked at 24.576 MHz by the Si5351A's third output; I on the left channel, Q on the "
    "right. VHF: SMA J7081 through a 40 MHz high-pass into the mixer's second half, chosen by PCA9685 output 8 (low is HF). "
    "The VHF path has no preamplifier and no band filters and is untested. Not drawn: the AT86RF215 for 389-510 and "
    "779-1020 MHz, and the Si4732 broadcast receiver.",
    "",
    "**Open on this sheet.** No free RP2040 pin for SVC_CAN_TX, SVC_CAN_RX, IO_LED_SVC and SVC_BEEP. No protection part on the CAN "
    "lines. Fan PWM frequency and the start-up level of the 5 V fan's switch are unchecked. Parts marked unconfirmed in the "
    "module carry pins or values from memory.",
]


def build(g):
    part, box = g.part, g.box_symbol
    AON = "+3V3_AON"
    n = {}

    def ref(p, start=7000):
        n[p] = n.get(p, start) + 1
        return "%s%d" % (p, n[p] - 1)

    def r(value, a, b):
        part(KEY, ref("R"), "Device:R", value, g.R0603, {"1": a, "2": b}, bom="R " + value)

    def c(value, a, b="GND", count=1, fp=None):
        for _ in range(count):
            part(KEY, ref("C"), "Device:C", value, fp or (g.C0805 if "u" in value else g.C0603), {"1": a, "2": b}, bom="C " + value)

    def shunt(value, a, b):
        part(KEY, ref("R"), "Device:R", value, "Resistor_SMD:R_1206_3216Metric", {"1": a, "2": b}, bom="R %s 1206 1%%" % value)

    def fuse(key, a, b):
        fp = "Fuse:Fuse_0603_1608Metric" if key.startswith("0603") else "Fuse:Fuse_1812_4532Metric"
        part(KEY, ref("F"), "Device:Polyfuse", key, fp, {"1": a, "2": b}, bom=key)

    def bead(a, b):
        part(KEY, ref("L"), "Device:L", "BLM18PG121", g.L0805[:0] + "Inductor_SMD:L_0603_1608Metric", {"1": a, "2": b}, bom="BLM18PG121SN1D")

    def fet(gate, drain, key="AO3400A"):
        sym = "Transistor_FET:AO3400A" if key == "AO3400A" else "Transistor_FET:2N7002"
        part(KEY, ref("Q"), sym, key, g.SOT23, {"G": gate, "S": "GND", "D": drain}, bom=key)

    def header(rf, n_pins, name, nets, key=None):
        part(KEY, rf, "Connector_Generic:Conn_01x%02d" % n_pins, name,
             "Connector_PinHeader_2.54mm:PinHeader_1x%02d_P2.54mm_Vertical" % n_pins,
             {str(i + 1): net for i, net in enumerate(nets)}, bom=key or "header 1x%d" % n_pins)

    esd_sym = box("PESD15VS2UT", [(1, "K1"), (2, "K2"), (3, "A")], ref="D")

    def guard(nets):
        """One half of a PESD15VS2UT to ground on each net, as the core sheet's outside connectors have."""
        nets = list(nets)
        for i in range(0, len(nets), 2):
            pair = nets[i:i + 2]
            if len(pair) == 1:
                table = {"K1": pair[0], "K2": None, "A": "GND"}
            else:
                table = {"K1": pair[0], "K2": pair[1], "A": "GND"}
            part(KEY, ref("D", 7200), esd_sym, "PESD15VS2UT", g.SOT23, table, bom="PESD15VS2UT")

    # ------------------------------------------------------------------ service side
    # U7000: the second port expander, on the service bus itself at 0x21 (A0 high). Pins are inputs at
    # power-on, so each line has a resistor that gives its resting state.
    pins = {"VCC": AON, "GND": "GND", "A0": AON, "A1": "GND", "A2": "GND", "SCL": "SVC_SCL", "SDA": "SVC_SDA", "~{INT}": "SVC_XINT"}
    pins.update({p: net for p, net, why in EXPANDER})
    part(KEY, "U7000", "Interface_Expansion:TCA9535DBR", "TCA9535", g.TSSOP24, pins, bom="TCA9535PWR")
    n["U"] = 7001
    c("100nF", AON)
    for net in ("IO_FAN_SEL0", "IO_FAN_SEL1", "IO_NTC_A", "IO_NTC_B", "IO_NTC_C", "IO_LED_TAKE"): r("100k", net, "GND")
    for net in ("IO_SB1_EN", "IO_SB2_EN", "IO_FB_EN"): r("10k", AON, net)
    r("10k", "IO_CAN_RS", "GND")

    # Three branch buffers (PCA9517A, NXP data sheet table 3, SO8/TSSOP8: 1 VCCA, 2 SCLA, 3 SDAA, 4 GND,
    # 5 EN, 6 SDAB, 7 SCLB, 8 VCCB). Side A is the service bus, side B the branch.
    buf = box("PCA9517A", [(1, "VCCA"), (2, "SCLA"), (3, "SDAA"), (4, "GND"), (5, "EN"), (6, "SDAB"), (7, "SCLB"), (8, "VCCB")])
    for en, br in (("IO_SB1_EN", "IO_SB1"), ("IO_SB2_EN", "IO_SB2"), ("IO_FB_EN", "IO_FB")):
        part(KEY, ref("U"), buf, "PCA9517A", "Package_SO:TSSOP-8_3x3mm_P0.65mm",
             {"VCCA": AON, "SCLA": "SVC_SCL", "SDAA": "SVC_SDA", "GND": "GND", "EN": en, "SDAB": br + "_SDA", "SCLB": br + "_SCL", "VCCB": AON},
             bom="PCA9517ADP")
        c("100nF", AON); r("4k7", AON, br + "_SDA"); r("4k7", AON, br + "_SCL")

    # U7004: the fan and monitor branch goes on through a dual 4-way switch (74HC4052) to four positions.
    mux = box("74HC4052", [(1, "2Y0"), (2, "2Y2"), (3, "2Z"), (4, "2Y3"), (5, "2Y1"), (6, "~{E}"), (7, "VEE"), (8, "GND"),
                           (9, "S1"), (10, "S0"), (11, "1Y3"), (12, "1Y0"), (13, "1Z"), (14, "1Y1"), (15, "1Y2"), (16, "VCC")])
    pins = {"1Z": "IO_FB_SDA", "2Z": "IO_FB_SCL", "S0": "IO_FAN_SEL0", "S1": "IO_FAN_SEL1", "~{E}": "GND", "VEE": "GND", "GND": "GND", "VCC": AON}
    for i in range(4): pins["1Y%d" % i], pins["2Y%d" % i] = "IO_FB%d_SDA" % i, "IO_FB%d_SCL" % i
    part(KEY, ref("U"), mux, "74HC4052", "Package_SO:TSSOP-16_4.4x5mm_P0.65mm", pins, bom="74HC4052PW,118")
    c("100nF", AON)
    for i in range(4): r("10k", AON, "IO_FB%d_SDA" % i); r("10k", AON, "IO_FB%d_SCL" % i)

    # Branch 1: three TMP102 (TI data sheet table 4-1, SOT-563: 1 SCL, 2 GND, 3 ALERT, 4 ADD0, 5 V+, 6 SDA;
    # ADD0 to ground 0x48, to V+ 0x49, to SDA 0x4A) and the thermistor converter.
    n["U"] = 7010
    tmp = box("TMP102", [(1, "SCL"), (2, "GND"), (3, "ALERT"), (4, "ADD0"), (5, "V+"), (6, "SDA")])
    for add0 in ("GND", AON, "IO_SB1_SDA"):
        part(KEY, ref("U"), tmp, "TMP102", "Package_TO_SOT_SMD:SOT-563",
             {"SCL": "IO_SB1_SCL", "GND": "GND", "ALERT": "IO_TMP_ALERT", "ADD0": add0, "V+": AON, "SDA": "IO_SB1_SDA"}, bom="TMP102AIDRLR")
        c("100nF", AON)
    r("10k", AON, "IO_TMP_ALERT")
    # U7013: ADS1115 at 0x4B (ADDR to SCL, TI data sheet). AIN0 and AIN1 are the two selectors, AIN2 half of +3V3_AON.
    part(KEY, ref("U"), "Analog_ADC:ADS1115IDGS", "ADS1115", "Package_SO:TSSOP-10_3x3mm_P0.5mm",
         {"ADDR": "IO_SB1_SCL", "ALERT/RDY": "IO_NTC_RDY", "GND": "GND", "AIN0": "IO_NTC_MUX1", "AIN1": "IO_NTC_MUX2", "AIN2": "IO_AON_HALF",
          "AIN3": "GND", "VDD": AON, "SDA": "IO_SB1_SDA", "SCL": "IO_SB1_SCL"}, bom="ADS1115IDGSR")
    c("100nF", AON); r("10k", AON, "IO_NTC_RDY"); r("100k", AON, "IO_AON_HALF"); r("100k", "IO_AON_HALF", "GND"); c("100nF", "IO_AON_HALF")
    c("100nF", "IO_NTC_MUX1"); c("100nF", "IO_NTC_MUX2")
    sel = {"X0": 0, "X1": 1, "X2": 2, "X3": 3, "X4": 4, "X5": 5, "X6": 6, "X7": 7}
    for m in (1, 2):
        pins = {"X": "IO_NTC_MUX%d" % m, "INH": "GND", "VEE": "GND", "VSS": "GND", "VDD": AON, "A": "IO_NTC_A", "B": "IO_NTC_B", "C": "IO_NTC_C"}
        pins.update({x: "IO_NTC%d" % ((m - 1) * 8 + i + 1) for x, i in sel.items()})
        part(KEY, ref("U"), "Analog_Switch:CD4051B", "74HC4051", g.SOIC16, pins, bom="CD74HC4051M96")
        c("100nF", AON)
    for i in range(16):
        node = "IO_NTC%d" % (i + 1)
        r("10k", AON, node)
        part(KEY, "TH%d" % (7001 + i), "Device:Thermistor_NTC", "10k NTC", g.R0603[:0] + "Resistor_SMD:R_0402_1005Metric",
             {"1": node, "2": "GND"}, bom="NCP15XH103F03RC")

    # U7016: service CAN, an out-of-band link between boxes. Rs low is full speed, high is standby. The
    # header and the footprint stay; the transceiver is not fitted (owner's decision, 2026-12-11).
    part(KEY, ref("U"), "Interface_CAN_LIN:SN65HVD230", "SN65HVD230 (not fitted)", g.SOIC8,
         {"D": "SVC_CAN_TX", "GND": "GND", "VCC": AON, "R": "SVC_CAN_RX", "Vref": None, "CANL": "IO_CAN_L", "CANH": "IO_CAN_H", "Rs": "IO_CAN_RS"},
         bom="SN65HVD230DR")
    c("100nF", AON); r("120R", "IO_CAN_H", "IO_CAN_TERM"); r("10k", AON, "SVC_CAN_TX")
    part(KEY, "JP7000", "Jumper:Jumper_2_Open", "CAN 120R", "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical",
         {"A": "IO_CAN_TERM", "B": "IO_CAN_L"}, bom="header 1x2")

    # Branch 2: humidity, light, shock. Each has its own decoupling; none has a line to anything but the expander.
    aht = box("AHT20", [(1, "NC1"), (2, "VDD"), (3, "SCL"), (4, "SDA"), (5, "GND"), (6, "NC2")])
    part(KEY, ref("U"), aht, "AHT20", g.OWN + "AHT20_DFN-6_3x3mm",
         {"NC1": None, "VDD": AON, "SCL": "IO_SB2_SCL", "SDA": "IO_SB2_SDA", "GND": "GND", "NC2": None}, bom="AHT20")
    c("100nF", AON)
    bh = box("BH1750FVI", [(1, "VCC"), (2, "ADDR"), (3, "GND"), (4, "SDA"), (5, "DVI"), (6, "SCL")])
    part(KEY, ref("U"), bh, "BH1750FVI", g.OWN + "BH1750_WSOF6I",
         {"VCC": AON, "ADDR": "GND", "GND": "GND", "SDA": "IO_SB2_SDA", "DVI": "IO_BH_DVI", "SCL": "IO_SB2_SCL"}, bom="BH1750FVI-TR")
    c("100nF", AON); r("1k", AON, "IO_BH_DVI"); c("1uF", "IO_BH_DVI")
    part(KEY, ref("U"), "Sensor_Motion:LIS3DH", "LIS3DH", "Package_LGA:LGA-16_3x3mm_P0.5mm_LayoutBorder3x5y",
         {"VDD_IO": AON, "NC": None, "SPC": "IO_SB2_SCL", "GND": "GND", "SDI": "IO_SB2_SDA", "SDO": "IO_ACC_SA0", "CS": AON, "INT2": None,
          "INT1": "IO_ACC_INT", "ADC3": "GND", "VDD": AON, "ADC2": "GND", "ADC1": "GND"}, bom="LIS3DHTR")
    c("100nF", AON); c("10uF", AON); r("100k", "IO_ACC_INT", "GND"); r("1k", "IO_ACC_SA0", "GND")

    # Fan and monitor branch. EMC2101 (Microchip data sheet table 2.1, MSOP-8): 1 VDD, 2 DP, 3 DN, 4 FAN (open
    # drain), 5 GND, 6 ALERT/TACH, 7 SMDATA, 8 SMCLK. The -R part reads a strap on pin 6 at power-up: 5.6k is
    # "host load, fan at 100 %" (table 5.1), and it is also the tach line's pull-up.
    n["U"] = 7020
    emc = box("EMC2101", [(1, "VDD"), (2, "DP"), (3, "DN"), (4, "FAN"), (5, "GND"), (6, "ALERT/TACH"), (7, "SMDATA"), (8, "SMCLK")])
    for i in range(4):
        f = "IO_FAN%d" % (i + 1)
        part(KEY, ref("U"), emc, "EMC2101-R", "Package_SO:MSOP-8_3x3mm_P0.65mm",
             {"VDD": AON, "DP": f + "_DP", "DN": f + "_DN", "FAN": f + "_PWM", "GND": "GND", "ALERT/TACH": f + "_TACH",
              "SMDATA": "IO_FB%d_SDA" % i, "SMCLK": "IO_FB%d_SCL" % i}, bom="EMC2101-R-ACZL-TR")
        c("100nF", AON); r("5k6", AON, f + "_TACH"); r("10k", AON, f + "_PWM"); c("2.2nF", f + "_DP", f + "_DN")
        part(KEY, ref("Q"), "Transistor_BJT:MMBT3904", "MMBT3904", g.SOT23, {"B": f + "_DP", "C": f + "_DP", "E": f + "_DN"}, bom="MMBT3904")
    # INA3221 at 0x42 (A0 to SDA, TI data sheet) on positions 0, 1 and 2: IN+ is the supply side of each shunt.
    feeds = [[("+12V", "IO_FAN1_12V_S"), ("+12V", "IO_FAN2_12V_S"), ("+12V", "IO_FAN3_12V_S")],
             [("+5V", "IO_LED_5V_S"), ("+5V", "IO_HAT_5V_S"), ("+3V3", "IO_HAT_3V3_S")],
             [("+3V3", "IO_PMOD_3V3_S"), ("+12V", "IO_SW_12V_S"), ("+5V", "IO_SERVO_5V_S")]]
    for i, chans in enumerate(feeds):
        pins = {"GND": "GND", "VS": AON, "A0": "IO_FB%d_SDA" % i, "SCL": "IO_FB%d_SCL" % i, "SDA": "IO_FB%d_SDA" % i, "WARNING": None,
                "CRITICAL": None, "PV": None, "TC": None, "VPU": AON, "EP": "GND"}
        for k, (hi, lo) in enumerate(chans): pins["IN+%d" % (k + 1)], pins["IN-%d" % (k + 1)] = hi, lo
        part(KEY, ref("U"), "Power_Management:INA3221", "INA3221", "Package_DFN_QFN:Texas_RGV0016A_VQFN-16-1EP_4x4mm_P0.65mm_EP2.1x2.1mm",
             pins, bom="INA3221AIRGVR")
        c("100nF", AON)

    # ------------------------------------------------------------------ the feeds: shunt, then fuse
    for i in (1, 2, 3):
        shunt("100mR", "+12V", "IO_FAN%d_12V_S" % i); fuse("MF-MSMF050-2", "IO_FAN%d_12V_S" % i, "IO_FAN%d_12V" % i)
    shunt("20mR", "+5V", "IO_LED_5V_S"); fuse("1812L200/16GR", "IO_LED_5V_S", "IO_LED_5V"); fuse("1812L200/16GR", "IO_LED_5V_S", "IO_STRIP_5V")
    shunt("50mR", "+5V", "IO_HAT_5V_S"); fuse("1812L200/16GR", "IO_HAT_5V_S", "IO_HAT_5V")
    shunt("100mR", "+3V3", "IO_HAT_3V3_S"); fuse("0603L050/6AR", "IO_HAT_3V3_S", "IO_HAT_3V3")
    shunt("100mR", "+3V3", "IO_PMOD_3V3_S")
    for p in "ABCD": fuse("0603L050/6AR", "IO_PMOD_3V3_S", "IO_PMOD%s_3V3" % p)
    shunt("50mR", "+12V", "IO_SW_12V_S"); fuse("1812L200/33GR", "IO_SW_12V_S", "IO_SW_12V")
    shunt("50mR", "+5V", "IO_SERVO_5V_S"); fuse("1812L200/16GR", "IO_SERVO_5V_S", "IO_SERVO_5V")
    fuse("MF-MSMF050-2", "+5V", "IO_FAN4_5V")

    # ------------------------------------------------------------------ fan headers
    fan = box("FAN_4PIN", [(1, "GND"), (2, "+12V"), (3, "TACH"), (4, "PWM")], ref="J")
    for i in (1, 2, 3):
        f = "IO_FAN%d" % i
        part(KEY, "J%d" % (7019 + i), fan, "Fan %d" % i, "Connector_Molex:Molex_KK-254_AE-6410-04A_1x04_P2.54mm_Vertical",
             {"GND": "GND", "+12V": f + "_12V", "TACH": f + "_TACH_H", "PWM": f + "_PWM_H"}, bom="470531000")
        r("1k", f + "_TACH", f + "_TACH_H"); r("100R", f + "_PWM", f + "_PWM_H"); c("10uF", f + "_12V", fp="Capacitor_SMD:C_1206_3216Metric")
    header("J7023", 2, "Fan 4 (5 V)", ["IO_FAN4_5V", "IO_FAN4_K"])
    r("100R", "IO_FAN4_PWM", "IO_FAN4_G"); fet("IO_FAN4_G", "IO_FAN4_K")
    part(KEY, ref("D", 7100), "Device:D_Schottky", "SS34", "Diode_SMD:D_SMA", {"A": "IO_FAN4_K", "K": "IO_FAN4_5V"}, bom="SS34")

    # ------------------------------------------------------------------ lights
    # D7001..D7064 in one chain. U7030 picks the data source (SN74LVC1G3157, TI table 4-1: 1 B2, 2 GND, 3 B1,
    # 4 A, 5 VCC, 6 S; S low joins A to B1), U7031 raises it to 5 V (SN74AHCT1G125: 1 OE, 2 A, 3 GND, 4 Y, 5 VCC).
    part(KEY, "U7030", "74xGxx:74LVC1G3157", "SN74LVC1G3157", "Package_TO_SOT_SMD:SOT-363_SC-70-6",
         {"1": "IO_LED_SVC", "2": "GND", "3": "IO_LED_FPGA", "4": "IO_LED_SRC", "5": AON, "6": "IO_LED_TAKE"}, bom="SN74LVC1G3157DCKR")
    c("100nF", AON); r("100k", "IO_LED_SRC", "GND")
    part(KEY, "U7031", "74xGxx:74AHCT1G125", "SN74AHCT1G125", "Package_TO_SOT_SMD:SOT-23-5",
         {"1": "GND", "2": "IO_LED_SRC", "3": "GND", "4": "IO_LED_BUF", "5": "IO_LED_5V"}, bom="SN74AHCT1G125DBVR")
    c("100nF", "IO_LED_5V"); r("330R", "IO_LED_BUF", "IO_LED_D0")
    c("470uF", "IO_LED_5V", fp=g.CELEC)
    for i in range(len(LEDS)):
        part(KEY, "D%d" % (7001 + i), "LED:WS2812B", "WS2812B", "LED_SMD:LED_WS2812B_PLCC4_5.0x5.0mm_P3.2mm",
             {"VDD": "IO_LED_5V", "DOUT": "IO_LED_D%d" % (i + 1), "VSS": "GND", "DIN": "IO_LED_D%d" % i}, bom="WS2812B-V6")
        c("100nF", "IO_LED_5V")
    r("330R", "IO_LED_D%d" % len(LEDS), "IO_STRIP_DATA")
    header("J7030", 3, "RGB strip", ["IO_STRIP_5V", "IO_STRIP_DATA", "GND"], key="header 1x3")
    guard(["IO_STRIP_DATA"])

    # ------------------------------------------------------------------ Raspberry Pi header and PMODs
    pins = {}
    for pin, what in PI.items():
        if what == "GND": pins[str(pin)] = "GND"
        elif what == "5V": pins[str(pin)] = "IO_HAT_5V"
        elif what == "3V3": pins[str(pin)] = "IO_HAT_3V3"
        else:
            pins[str(pin)] = "IO_PI_H%d" % what
    part(KEY, "J7040", "Connector_Generic:Conn_02x20_Odd_Even", "Raspberry Pi HAT", "Connector_PinHeader_2.54mm:PinHeader_2x20_P2.54mm_Vertical",
         pins, bom="header 2x20 shrouded")
    for i in range(28): r("33R", "IO_PI_GPIO%d" % i, "IO_PI_H%d" % i)
    r("1k8", "IO_HAT_3V3", "IO_PI_H2"); r("1k8", "IO_HAT_3V3", "IO_PI_H3")
    c("10uF", "IO_HAT_5V"); c("10uF", "IO_HAT_3V3")
    for k, p in enumerate("ABCD"):
        pins = {"5": "GND", "11": "GND", "6": "IO_PMOD%s_3V3" % p, "12": "IO_PMOD%s_3V3" % p}
        for i in range(1, 9):
            pin = i if i < 5 else i + 2
            pins[str(pin)] = "IO_PMOD%s_H%d" % (p, i)
            r("200R", "IO_PMOD%s_%d" % (p, i), "IO_PMOD%s_H%d" % (p, i))
        part(KEY, "J%d" % (7041 + k), "Connector_Generic:Conn_02x06_Top_Bottom", "PMOD %s" % p,
             "Connector_PinSocket_2.54mm:PinSocket_2x06_P2.54mm_Horizontal", pins, bom="socket 2x6 right angle")
        c("100nF", "IO_PMOD%s_3V3" % p)

    # ------------------------------------------------------------------ user bus: Qwiic, analog inputs, PWM chip
    r("2k2", "+3V3", "IO_I2C_SDA"); r("2k2", "+3V3", "IO_I2C_SCL")
    qw = box("QWIIC", [(1, "GND"), (2, "3V3"), (3, "SDA"), (4, "SCL")], ref="J")
    for rf in ("J7050", "J7051"):
        part(KEY, rf, qw, "Qwiic", "Connector_JST:JST_SH_SM04B-SRSS-TB_1x04-1MP_P1.00mm_Horizontal",
             {"GND": "GND", "3V3": "IO_PMODA_3V3", "SDA": "IO_I2C_SDA", "SCL": "IO_I2C_SCL"}, bom="SM04B-SRSS-TB(LF)(SN)")
    n["U"] = 7050
    part(KEY, ref("U"), "Analog_ADC:ADS1115IDGS", "ADS1115", "Package_SO:TSSOP-10_3x3mm_P0.5mm",
         {"ADDR": "GND", "ALERT/RDY": None, "GND": "GND", "AIN0": "IO_AIN0", "AIN1": "IO_AIN1", "AIN2": "IO_AIN2", "AIN3": "IO_AIN3",
          "VDD": "+3V3", "SDA": "IO_I2C_SDA", "SCL": "IO_I2C_SCL"}, bom="ADS1115IDGSR")
    c("100nF", "+3V3")
    for i in range(4):
        r("10k", "IO_AIN%d_H" % i, "IO_AIN%d" % i); c("100nF", "IO_AIN%d" % i)
        part(KEY, ref("D", 7100), "Diode:BAV99", "BAV99", g.SOT23, {"1": "GND", "2": "+3V3", "3": "IO_AIN%d" % i}, bom="BAV99")
    header("J7052", 6, "Analog in", ["IO_PMODB_3V3", "IO_AIN0_H", "IO_AIN1_H", "IO_AIN2_H", "IO_AIN3_H", "GND"])
    pins = {"VDD": "+3V3", "VSS": "GND", "SDA": "IO_I2C_SDA", "SCL": "IO_I2C_SCL", "~{OE}": "GND", "EXTCLK": "GND"}
    pins.update({"A%d" % i: "GND" for i in range(6)})
    pwm = (["IO_SERVO%d" % i for i in range(1, 5)] + ["IO_SW%d" % i for i in range(1, 5)] + ["IO_SDR_VHF"] + ["IO_PWM%d" % i for i in range(9, 16)])
    pins.update({"LED%d" % i: net for i, net in enumerate(pwm)})
    part(KEY, ref("U"), "Driver_LED:PCA9685PW", "PCA9685", "Package_SO:TSSOP-28_4.4x9.7mm_P0.65mm", pins, bom="PCA9685PW,118")
    c("100nF", "+3V3"); c("10uF", "+3V3")
    c("470uF", "IO_SERVO_5V", fp=g.CELEC)
    for i in range(1, 5):
        r("220R", "IO_SERVO%d" % i, "IO_SERVO%d_H" % i)
        header("J%d" % (7059 + i), 3, "Servo %d" % i, ["GND", "IO_SERVO_5V", "IO_SERVO%d_H" % i], key="header 1x3")
    for i in range(1, 5):
        r("100R", "IO_SW%d" % i, "IO_SW%d_G" % i); r("100k", "IO_SW%d_G" % i, "GND"); fet("IO_SW%d_G" % i, "IO_SW%d_OUT" % i)
        part(KEY, ref("D", 7100), "Device:D_Schottky", "SS34", "Diode_SMD:D_SMA", {"A": "IO_SW%d_OUT" % i, "K": "IO_SW_12V"}, bom="SS34")
        part(KEY, "J%d" % (7063 + i), "Connector_Generic:Conn_01x02", "Output %d" % i, "TerminalBlock:TerminalBlock_bornier-2_P5.08mm",
             {"1": "IO_SW_12V", "2": "IO_SW%d_OUT" % i}, bom="KF301-5.0-2P")
    header("J7068", 8, "PWM 9-15", ["IO_PWM%d" % i for i in range(9, 16)] + ["GND"])

    # ------------------------------------------------------------------ infrared
    part(KEY, ref("U"), "Interface_Optical:TSOP382xx", "TSOP38238", "OptoDevice:Vishay_MINICAST-3Pin",
         {"OUT": "IO_IR_RX", "GND": "GND", "Vs": "IO_IR_VS"}, bom="TSOP38238")
    r("100R", "+3V3", "IO_IR_VS"); c("4.7uF", "IO_IR_VS"); r("10k", "+3V3", "IO_IR_RX")
    r("100R", "IO_IR_TX", "IO_IR_G"); r("100k", "IO_IR_G", "GND"); fet("IO_IR_G", "IO_IR_K"); r("47R", "+5V", "IO_IR_A")
    part(KEY, ref("D", 7100), "Device:LED", "IR333", "LED_THT:LED_D5.0mm_IRGrey", {"A": "IO_IR_A", "K": "IO_IR_K"}, bom="IR333/H0-A")

    # ------------------------------------------------------------------ keyboard cable, front panel, small headers
    # J7070 carries the same 24 lines as the keyboard connector J8 on the core sheet, in the same order, for
    # the separate keyboard's ribbon cable. Its 5 V has its own fuse; pins 25 and 26 are ground.
    kb = ["IO_KB_5V", "C95_2", "GND"] + ["J8_%d" % i for i in range(4, 21)] + ["J8_START", "J8_SELECT", "J8_OPTION", "RESET", "GND", "GND"]
    part(KEY, "J7070", "Connector_Generic:Conn_02x13_Odd_Even", "Keyboard cable", "Connector_IDC:IDC-Header_2x13_P2.54mm_Vertical",
         {str(i + 1): net for i, net in enumerate(kb)}, bom="header 2x13 shrouded")
    fuse("0603L050/6AR", "+5A", "IO_KB_5V")
    guard([x for x in kb if x not in ("IO_KB_5V", "GND")])
    fp_nets = ["GND", "GND", "BTN_RESET", "BTN_RECOVERY", "IO_FP_PWR", "RESET", "J8_START", "J8_SELECT", "J8_OPTION",
               "IO_FP_LED_PWR", "IO_FP_LED_ACT", "IO_FP_LED_SVC", "IO_FP_AON", "GND"]
    part(KEY, "J7071", "Connector_Generic:Conn_02x07_Odd_Even", "Front panel", "Connector_PinHeader_2.54mm:PinHeader_2x07_P2.54mm_Vertical",
         {str(i + 1): net for i, net in enumerate(fp_nets)}, bom="header 2x7")
    r("10k", AON, "IO_FP_PWR"); c("100nF", "IO_FP_PWR"); r("1k", "+5V", "IO_FP_LED_PWR"); r("330R", "IO_FP_ACT", "IO_FP_LED_ACT")
    r("1k", "SVC_ALIVE", "IO_FP_LED_SVC"); fuse("0603L050/6AR", AON, "IO_FP_AON")
    header("J7072", 2, "Case open", ["IO_CASE_SW", "GND"])
    r("1k", "IO_CASE_SW", "IO_CASE_OPEN"); r("100k", AON, "IO_CASE_OPEN"); c("100nF", "IO_CASE_OPEN")
    # Beeper for start-up codes: a passive sounder on the always-on supply, switched by the service controller.
    part(KEY, "BZ7000", "Device:Buzzer", "MLT-8530", g.OWN + "Buzzer_MLT-8530", {"+": AON, "-": "IO_BEEP_K"}, bom="MLT-8530")
    part(KEY, ref("Q"), "Transistor_BJT:MMBT3904", "MMBT3904", g.SOT23, {"B": "IO_BEEP_B", "C": "IO_BEEP_K", "E": "GND"}, bom="MMBT3904")
    r("1k", "SVC_BEEP", "IO_BEEP_B"); r("100k", "IO_BEEP_B", "GND")
    part(KEY, ref("D", 7100), "Device:D", "1N4148WS", g.SOD323, {"A": "IO_BEEP_K", "K": AON}, bom="1N4148WS")
    header("J7073", 4, "Thermal array", [AON, "GND", "IO_SB2_SDA", "IO_SB2_SCL"])
    header("J7074", 4, "Service CAN", ["IO_CAN_H", "IO_CAN_L", "GND", "GND"])

    # ------------------------------------------------------------------ receiver
    bead("+3V3", "IO_SDR_3V3A"); c("10uF", "IO_SDR_3V3A"); c("100nF", "IO_SDR_3V3A", count=4)
    bead("+5V", "IO_SDR_5VA"); c("10uF", "IO_SDR_5VA"); c("100nF", "IO_SDR_5VA", count=3)
    r("10k", "IO_SDR_3V3A", "IO_SDR_VMID"); r("10k", "IO_SDR_VMID", "GND"); c("10uF", "IO_SDR_VMID"); c("100nF", "IO_SDR_VMID")
    n["U"] = 7080
    # U7080: Si5351A (10-MSOP: 1 VDD, 2 XA, 3 XB, 4 SCL, 5 SDA, 6 CLK2, 7 VDDO, 8 GND, 9 CLK1, 10 CLK0), 0x60.
    # CLK0 and CLK1 are the mixer's two select lines, 90 degrees apart; CLK2 is the converter's 24.576 MHz.
    part(KEY, ref("U"), "Oscillator:Si5351A-B-GT", "Si5351A", "Package_SO:MSOP-10_3x3mm_P0.5mm",
         {"VDD": "IO_SDR_3V3A", "XA": "IO_SDR_XA", "XB": None, "SCL": "IO_I2C_SCL", "SDA": "IO_I2C_SDA", "CLK2": "IO_SDR_CLK2",
          "VDDO": "IO_SDR_3V3A", "GND": "GND", "CLK1": "IO_SDR_CLK1", "CLK0": "IO_SDR_CLK0"}, bom="SI5351A-B-GTR")
    part(KEY, "X7000", "Oscillator:ASE-xxxMHz", "25MHz TCXO", "Oscillator:Oscillator_SMD_Abracon_ASE-4Pin_3.2x2.5mm",
         {"EN": "IO_SDR_3V3A", "GND": "GND", "OUT": "IO_SDR_TCXO", "Vdd": "IO_SDR_3V3A"}, bom="TC32H4-25.000-33GNDTNL")
    r("1k", "IO_SDR_TCXO", "IO_SDR_XDIV"); r("470R", "IO_SDR_XDIV", "GND"); c("100nF", "IO_SDR_XDIV", "IO_SDR_XA")
    r("33R", "IO_SDR_CLK0", "IO_SDR_LO_I"); r("33R", "IO_SDR_CLK1", "IO_SDR_LO_Q"); r("33R", "IO_SDR_CLK2", "IO_SDR_MCLK")
    # HF input: BNC, bleed, clamp, 5-pole 30 MHz low-pass, coupling capacitor, bias.
    part(KEY, "J7080", "Connector:Conn_Coaxial", "HF antenna", g.OWN + "BNC_KH-BNC50-3511", {"In": "IO_SDR_HF_ANT", "Ext": "GND"}, bom="KH-BNC50-3511")
    r("100k", "IO_SDR_HF_ANT", "GND"); c("100nF", "IO_SDR_HF_ANT", "IO_SDR_HF_A")
    part(KEY, ref("D", 7100), "Diode:BAV99", "BAV99", g.SOT23, {"1": "GND", "2": "GND", "3": "IO_SDR_HF_A"}, bom="BAV99")
    c("68pF", "IO_SDR_HF_A")
    part(KEY, ref("L"), "Device:L", "390nH", "Inductor_SMD:L_0603_1608Metric", {"1": "IO_SDR_HF_A", "2": "IO_SDR_HF_B"}, bom="FHW0603UCR39JST")
    c("200pF", "IO_SDR_HF_B")
    part(KEY, ref("L"), "Device:L", "390nH", "Inductor_SMD:L_0603_1608Metric", {"1": "IO_SDR_HF_B", "2": "IO_SDR_HF_C"}, bom="FHW0603UCR39JST")
    c("68pF", "IO_SDR_HF_C"); c("100nF", "IO_SDR_HF_C", "IO_SDR_HF_IN"); r("10k", "IO_SDR_VMID", "IO_SDR_HF_IN")
    # VHF input: SMA, clamp, 3-pole 40 MHz high-pass, bias. No preamplifier; untested.
    part(KEY, "J7081", "Connector:Conn_Coaxial", "VHF antenna", "Connector_Coaxial:SMA_Amphenol_132134_Vertical",
         {"In": "IO_SDR_VHF_ANT", "Ext": "GND"}, bom="BWSMA-KE-Z001")
    r("100k", "IO_SDR_VHF_ANT", "GND")
    part(KEY, ref("D", 7100), "Diode:BAV99", "BAV99", g.SOT23, {"1": "GND", "2": "GND", "3": "IO_SDR_VHF_ANT"}, bom="BAV99")
    c("82pF", "IO_SDR_VHF_ANT", "IO_SDR_VHF_A")
    part(KEY, ref("L"), "Device:L", "100nH", "Inductor_SMD:L_0603_1608Metric", {"1": "IO_SDR_VHF_A", "2": "GND"}, bom="L 100nH")
    c("82pF", "IO_SDR_VHF_A", "IO_SDR_VHF_IN"); r("10k", "IO_SDR_VMID", "IO_SDR_VHF_IN")
    # U7081: the mixer. TI function table: S1 S0 = LL B1, LH B2, HL B3, HH B4. With S0 leading S1 by 90 degrees
    # the order is B1, B2, B4, B3, so B1 is 0, B2 90, B4 180 and B3 270 degrees. Half 1 is HF, half 2 VHF;
    # the band line (low is HF) enables one half, and a transistor inverts it for the other.
    part(KEY, ref("U"), "Analog_Switch:SN74CBT3253", "SN74CBTLV3253", "Package_SO:TSSOP-16_4.4x5mm_P0.65mm",
         {"1~{OE}": "IO_SDR_VHF", "S1": "IO_SDR_LO_Q", "1B4": "IO_SDR_P180", "1B3": "IO_SDR_P270", "1B2": "IO_SDR_P90", "1B1": "IO_SDR_P0",
          "1A": "IO_SDR_HF_IN", "GND": "GND", "2A": "IO_SDR_VHF_IN", "2B1": "IO_SDR_P0", "2B2": "IO_SDR_P90", "2B3": "IO_SDR_P270",
          "2B4": "IO_SDR_P180", "S0": "IO_SDR_LO_I", "2~{OE}": "IO_SDR_HF", "VCC": "IO_SDR_3V3A"}, bom="SN74CBTLV3253PWR")
    r("10k", "IO_SDR_VHF", "GND"); r("10k", "IO_SDR_3V3A", "IO_SDR_HF"); fet("IO_SDR_VHF", "IO_SDR_HF", key="2N7002")
    for ph in ("P0", "P90", "P180", "P270"): c("10nF", "IO_SDR_" + ph)
    # U7082: OPA1678, one half per channel. I = 0 minus 180, Q = 90 minus 270; gain about 47, 150 kHz corner.
    amp = {"8": "IO_SDR_5VA", "4": "GND", "3": "IO_SDR_P0", "2": "IO_SDR_I_N", "1": "IO_SDR_I", "5": "IO_SDR_P90", "6": "IO_SDR_Q_N", "7": "IO_SDR_Q"}
    part(KEY, ref("U"), "Amplifier_Operational:OPA1678", "OPA1678", g.SOIC8, amp, bom="OPA1678IDR")
    for ch, minus in (("I", "IO_SDR_P180"), ("Q", "IO_SDR_P270")):
        r("100R", minus, "IO_SDR_%s_N" % ch); r("4k7", "IO_SDR_%s_N" % ch, "IO_SDR_" + ch); c("220pF", "IO_SDR_%s_N" % ch, "IO_SDR_" + ch)
        c("1uF", "IO_SDR_" + ch, "IO_SDR_%s_ADC" % ch)
    # U7083: PCM1808 (TI pin table: 1 VREF, 2 AGND, 3 VCC, 4 VDD, 5 DGND, 6 SCKI, 7 LRCK, 8 BCK, 9 DOUT, 10 MD0,
    # 11 MD1, 12 FMT, 13 VINL, 14 VINR). MD1 and MD0 high: master, 256 fS (table 2). FMT low: I2S (table 3).
    pcm = box("PCM1808", [(1, "VREF"), (2, "AGND"), (3, "VCC"), (4, "VDD"), (5, "DGND"), (6, "SCKI"), (7, "LRCK"), (8, "BCK"), (9, "DOUT"),
                          (10, "MD0"), (11, "MD1"), (12, "FMT"), (13, "VINL"), (14, "VINR")])
    part(KEY, ref("U"), pcm, "PCM1808", g.TSSOP14,
         {"VREF": "IO_SDR_VREF", "AGND": "GND", "VCC": "IO_SDR_5VA", "VDD": "+3V3", "DGND": "GND", "SCKI": "IO_SDR_MCLK", "LRCK": "IO_SDR_LRCK_C",
          "BCK": "IO_SDR_BCK_C", "DOUT": "IO_SDR_DOUT_C", "MD0": "IO_SDR_MD", "MD1": "IO_SDR_MD", "FMT": "GND", "VINL": "IO_SDR_I_ADC",
          "VINR": "IO_SDR_Q_ADC"}, bom="PCM1808PWR")
    c("10uF", "IO_SDR_VREF"); c("100nF", "IO_SDR_VREF"); c("100nF", "+3V3"); r("10k", "+3V3", "IO_SDR_MD")
    for s in ("LRCK", "BCK", "DOUT"): r("33R", "IO_SDR_%s_C" % s, "IO_SDR_" + s)

    # ------------------------------------------------------------------ sensors for programs (working side, +3V3)
    # On the user bus, not the service bus. U7090 LSM6DS3TR-C at 0x6A (SA0 low, CS high for I2C, the two
    # auxiliary pins to ground), U7091 MMC5603NJ at 0x30 (MEMSIC data sheet: A1 VSA, A2 SCL, B1 VDD, B2 SDA),
    # U7092 BMP581 at 0x46 (Bosch pin table: 1 VDDIO, 2 SCK, 3 VSS, 4 SDI, 5 SDO, 6 CSB, 7 INT, 8 VSS, 9 VSS,
    # 10 VDD; CSB high for I2C, SDO low).
    n["U"] = 7090
    part(KEY, ref("U"), "Sensor_Motion:LSM6DS3", "LSM6DS3TR-C", "Package_LGA:LGA-14_3x2.5mm_P0.5mm_LayoutBorder3x4y",
         {"SDO/SA0": "IO_IMU_SA0", "SDX": "GND", "SCX": "GND", "INT1": "IO_IMU_INT", "VDDIO": "+3V3", "GND": "GND", "VDD": "+3V3",
          "INT2": None, "NC": None, "CS": "+3V3", "SCL": "IO_I2C_SCL", "SDA": "IO_I2C_SDA"}, bom="LSM6DS3TR-C")
    c("100nF", "+3V3", count=2); r("1k", "IO_IMU_SA0", "GND")
    mmc = box("MMC5603NJ", [("A1", "VSA"), ("A2", "SCL"), ("B2", "SDA"), ("B1", "VDD")])
    part(KEY, ref("U"), mmc, "MMC5603NJ", g.OWN + "MMC5603NJ_WLP-4_0.8x0.8mm",
         {"VSA": "GND", "SCL": "IO_I2C_SCL", "SDA": "IO_I2C_SDA", "VDD": "+3V3"}, bom="MMC5603NJ")
    c("2.2uF", "+3V3")
    bmp = box("BMP581", [(1, "VDDIO"), (2, "SCK"), (3, "VSS"), (4, "SDI"), (5, "SDO"), (6, "CSB"), (7, "INT"), (8, "VSS2"), (9, "VSS3"), (10, "VDD")])
    part(KEY, ref("U"), bmp, "BMP581", g.OWN + "BMP581_LGA-10_2x2mm",
         {"VDDIO": "+3V3", "SCK": "IO_I2C_SCL", "VSS": "GND", "SDI": "IO_I2C_SDA", "SDO": "GND", "CSB": "+3V3", "INT": None,
          "VSS2": "GND", "VSS3": "GND", "VDD": "+3V3"}, bom="BMP581")
    c("100nF", "+3V3", count=2)
    # U7093: GNSS receiver, wired as on FujiMesh (tools/make_fujimesh.py): its own regulator switched by an
    # enable line (off until the FPGA turns it on), backup supply from +3V3, active-antenna feed through
    # 10 ohm and 47 nH, u.FL antenna connector. UART and the pulse-per-second line go to the board FPGA.
    names = ["GND", "TXD", "RXD", "1PPS", "WAKE_UP", "V_BCKP", "RESERVED", "VCC", "RESET_N", "GND", "RF_IN", "GND", "ANTON", "VDD_RF",
             "RESERVED", "RESERVED", "RESERVED", "SET"]
    gn = box("L76KB-A58", [(i + 1, nm) for i, nm in enumerate(names)])
    part(KEY, ref("U"), gn, "L76KB-A58", g.OWN + "Quectel_L76KB-A58_C2916234",
         {"VCC": "IO_GNSS_3V3", "V_BCKP": "+3V3", "GND": "GND", "TXD": "IO_GNSS_TXD", "RXD": "IO_GNSS_RXD", "1PPS": "IO_GNSS_1PPS",
          "RF_IN": "IO_GNSS_ANT", "VDD_RF": "IO_GNSS_VDD_RF", "WAKE_UP": None, "RESERVED": None, "RESET_N": None, "ANTON": None, "SET": None},
         bom="L76KB-A58")
    part(KEY, ref("U"), "Regulator_Linear:ME6211C33M5", "ME6211C33M5G-N", "Package_TO_SOT_SMD:SOT-23-5",
         {"V_{IN}": "+5V", "V_{SS}": "GND", "CE": "IO_GNSS_EN", "NC": None, "V_{OUT}": "IO_GNSS_3V3"}, bom="ME6211C33M5G-N")
    c("1uF", "+5V"); c("1uF", "IO_GNSS_3V3"); r("100k", "IO_GNSS_EN", "GND"); c("10uF", "IO_GNSS_3V3"); c("100nF", "IO_GNSS_3V3"); c("100nF", "+3V3")
    r("10R", "IO_GNSS_VDD_RF", "IO_GNSS_BIAS")
    part(KEY, ref("L"), "Device:L", "47nH", "Inductor_SMD:L_0402_1005Metric", {"1": "IO_GNSS_BIAS", "2": "IO_GNSS_ANT"}, bom="LQG15HS47NJ02D")
    part(KEY, "J7082", "Connector:Conn_Coaxial", "GNSS antenna", "Connector_Coaxial:U.FL_Hirose_U.FL-R-SMT-1_Vertical",
         {"In": "IO_GNSS_ANT", "Ext": "GND"}, bom="U.FL-R-SMT-1(80)")
    r("33R", "IO_GNSS_TXD", "IO_GNSS_TX"); r("33R", "IO_GNSS_RX", "IO_GNSS_RXD"); r("33R", "IO_GNSS_1PPS", "IO_GNSS_PPS")
    # X7001: 10 MHz temperature-compensated reference to a clock-capable pin of the board FPGA. It does not
    # feed the Si5351A: Skyworks' data sheet gives the A part a 25 or 27 MHz crystal input only (a clock
    # input of 10 to 100 MHz exists on the C part alone), so that chip keeps its own 25 MHz oscillator.
    part(KEY, "X7001", "Oscillator:ASE-xxxMHz", "10MHz TCXO", "Oscillator:Oscillator_SMD_Abracon_ASTX-H11-4Pin_2.5x2.0mm",
         {"EN": "+3V3", "GND": "GND", "OUT": "IO_REF_OUT", "Vdd": "+3V3"}, bom="8122H-Y10.000NK33DT")
    c("100nF", "+3V3"); r("33R", "IO_REF_OUT", "IO_REF_10M")
