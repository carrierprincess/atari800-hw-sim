"""Jezebel sheet module: the seven card slots of the ATX main board, their managers, and the two M.2 sockets.

The slot is defined here once (the contact tables below) and written out as hardware/jezebel/SLOTS.md by
slots_md(); the schematic is drawn from the same tables. All seven slots are one type (the owner's decision
of 2026-12-11: no riser slots, no 5 V parallel bus on the main board).

Connector: an upright PC-style card-edge socket of 164 contacts, 1.0 mm pitch. Contact numbering is that of
the PCI Express Card Electromechanical specification (side B and side A, the key between 11 and 12), written
from memory of that specification and not re-read. In the first 49 positions every contact the specification
gives to a supply or to ground carries the same supply or ground here.

The per-slot manager, presence logic, supply switches and monitors are the earlier Card slots sheet's
(cards.py), one manager a slot. -5 V, the programming supply and the level shifters are gone from the main
board: a card that hosts old chips carries its own.
"""
KEY = "slots"
TITLE = "Card slots"
BOARD = "main"          # built for the ATX main board only

ALL = (1, 2, 3, 4, 5, 6)             # our own slots; position 7, at the board edge, is the PC card slot (owner, 2026-12-11)
LANE_SLOTS = (1, 2, 3, 4, 5, 6)      # slots 1 to 3 on the first FPGA, 4 to 6 on the third
DIRECT = 14                 # direct pairs a slot (28 lines): with three FPGAs the neighbour pairs and the bused pair became direct pairs

LCSC = {
    "3113-113T": ("C404104", 584),                # 164 contacts, surface mount; second sources C21263088 (264), C5711214 (172, through-hole)
    "PCA9539PW": ("C129516", 24731),
    "TPS259474LRPWR": ("C2864845", 8691),
    "INA226AIDGSR": ("C49851", 33589),
    "74LVC2G66DP,125": ("C282354", 7885),
    "SMD1812P050TF/30": ("C12559", 191656),
}
UNCONFIRMED = {
    "3113-113T": "stock and number from the search on 2026-12-11 (584, seven a board); its drawing was not read: current per contact "
                 "(1.1 A assumed, the PCI Express figure as remembered), rated insertions and the footprint are unchecked",
    "TPS259474LRPWR": "limit resistors: the data sheet's table rows read before are 3.32k for 1.0 A and 1.65k for 2.0 A; 665 ohm (5 A) and "
                      "1k1 (3 A) are scaled from those rows, not read from the table, and 5 A is close to the part's top limit, which was not re-read",
    "time base": "on the main board REF10 and SYNC are driven by two CDCLVD1208 fan-outs on the second FPGA's sheet; the sync pulse itself comes from the module",
    "slot reference clock": "no clock generator or fan-out is drawn: each slot's REFCLK pair and the M.2 drive's are labels only",
    "PCI Express contact names": "the contact table is from memory of the Card Electromechanical specification, not re-read",
    "negative rail switch": "the AO3400A gate drive (a PNP fed from the enable line) is calculated, not simulated",
}

# ------------------------------------------------------------------------------------------------
# The contacts. (contact, signal, what the PCI Express specification has there)
# ------------------------------------------------------------------------------------------------
_B = """+12V:+12V +12V:+12V +12V:+12V GND:GND SCL:SMCLK SDA:SMDAT GND:GND +3V3:+3.3V BL5:TRST# +3V3_AON:3.3Vaux INTn:WAKE#
BL0:reserved GND:GND TX_P:PETp0 TX_N:PETn0 GND:GND PRSNT2:PRSNT2# GND:GND
LNK_M2C_CK_P:PETp1 LNK_M2C_CK_N:PETn1 GND:GND GND:GND LNK_M2C_D_P:PETp2 LNK_M2C_D_N:PETn2 GND:GND GND:GND AN0_P:PETp3 AN0_N:PETn3
GND:GND BL1:reserved PRSNT2:PRSNT2# GND:GND
DL0_P:PETp4 DL0_N:PETn4 GND:GND GND:GND DL1_P:PETp5 DL1_N:PETn5 GND:GND GND:GND DL2_P:PETp6 DL2_N:PETn6 GND:GND GND:GND DL3_P:PETp7 DL3_N:PETn7
GND:GND PRSNT2:PRSNT2# GND:GND""".split()
_A = """PRSNT1:PRSNT1# +12V:+12V +12V:+12V GND:GND BL6:TCK BL7:TDI BL8:TDO BL9:TMS +3V3:+3.3V +3V3:+3.3V RSTn:PERST#
GND:GND REFCLK_P:REFCLK+ REFCLK_N:REFCLK- GND:GND RX_P:PERp0 RX_N:PERn0 GND:GND
BL2:reserved GND:GND LNK_C2M_CK_P:PERp1 LNK_C2M_CK_N:PERn1 GND:GND GND:GND LNK_C2M_D_P:PERp2 LNK_C2M_D_N:PERn2 GND:GND GND:GND
AN1_P:PERp3 AN1_N:PERn3 GND:GND -12V:reserved
-12V:reserved GND:GND +5V:PERp4 +5V:PERn4 GND:GND GND:GND +5V:PERp5 +5V:PERn5 GND:GND GND:GND AN2_P:PERp6 AN2_N:PERn6 GND:GND GND:GND
AN3_P:PERp7 AN3_N:PERn7 GND:GND""".split()
assert len(_A) == len(_B) == 49
# Contacts 50 to 82: PCI Express lanes 8 to 15, pair by pair. Side B (the main board's transmit pairs there):
# the fifth direct pair, the 10 MHz reference, the sync pulse and five more direct pairs. Side A (the card's
# transmit pairs there, which a PCI Express card couples through capacitors): four pairs of +12 V, four pairs to the next slot down.
_B_EXT = ["DL4", "REF10", "SYNC", "DL5", "DL6", "DL7", "DL8", "DL13"]
_A_EXT = ["+12VH", "+12VH", "+12VH", "+12VH", "DL9", "DL10", "DL11", "DL12"]

def contacts(kind=None):
    """[(contact, our signal, the PCI Express name)] in the order B1, A1, B2, A2 and so on."""
    out = []
    for i in range(49):
        for side, tab in (("B", _B), ("A", _A)):
            sig, cem = tab[i].split(":")
            out.append(("%s%d" % (side, i + 1), sig, cem))
    def ext(side, i):
        if side == "B":
            if i == 81: return "PRSNT2", "PRSNT2#"
            if i == 82: return "BL3", "reserved"
            k, lane = (i - 50) % 4, (i - 50) // 4
            if k >= 2: return "GND", "GND"
            sig = _B_EXT[lane]
            return (sig if sig.startswith("+") else sig + "_" + "PN"[k]), "PET%s%d" % ("pn"[k], 8 + lane)
        if i == 50: return "BL4", "reserved"
        if i == 82: return "GND", "GND"
        k, lane = (i - 51) % 4, (i - 51) // 4
        if k in (0, 3): return "GND", "GND"
        sig = _A_EXT[lane]
        return (sig if sig.startswith("+") else sig + "_" + "PN"[k - 1]), "PER%s%d" % ("pn"[k - 1], 8 + lane)
    for i in range(50, 83):
        out.append(("B%d" % i,) + ext("B", i)); out.append(("A%d" % i,) + ext("A", i))
    return out

CONTACT_AMPS = 1.1          # per contact; the PCI Express figure as remembered, not this connector's drawing
# (rail, switch limit in amps, what limits it)
SLOT_LIMITS = [("+12V", 5.0, "TPS259474L, 665 ohm on ILM; one switch for +12V and +12VH together"), ("+12VH", 5.0, "the same switch"), ("+5V", 3.0, "TPS259474L, 1k1"), ("+3V3", 3.0, "TPS259474L, 1k1"),
               ("-12V", 0.5, "0.5 A resettable fuse; a PC supply gives about 0.3 A of -12 V in all"),
               ("+3V3_AON", 0.03, "an expander pin through 100 ohm: the ID chip only")]

# ------------------------------------------------------------------------------------------------
# What the sheet asks of the board FPGA, the module and the service controller
# ------------------------------------------------------------------------------------------------
def _fpga_signals():
    s = []
    for n in ALL:
        p = "SL%d_" % n
        for pair, d, what in (("LNK_M2C_CK", "out", "packet link clock to the card"), ("LNK_M2C_D", "out", "packet link data to the card"),
                              ("LNK_C2M_CK", "clock in", "packet link clock from the card"), ("LNK_C2M_D", "in", "packet link data from the card")):
            s += [(p + pair + "_" + q, "2V5 LVDS_25", d, "slot %d %s" % (n, what)) for q in "PN"]
        for i in range(DIRECT):
            s += [(p + "DL%d_%s" % (i, q), "2V5 LVDS_25 pair or two LVCMOS25 lines", "io", "slot %d direct pair %d" % (n, i)) for q in "PN"]
        s.append((p + "INTn", "3V3", "in", "slot %d interrupt, open drain, pulled up" % n))
        if n in LANE_SLOTS:
            s += [(p + "TX_" + q, "transceiver", "out", "slot %d lane, through 100 nF" % n) for q in "PN"]
            s += [(p + "RX_" + q, "transceiver", "in", "slot %d lane" % n) for q in "PN"]
    s += [("CARD_M2M_TX_P", "transceiver", "out", "M.2 drive, lane 0 transmit (through 220 nF)"), ("CARD_M2M_TX_N", "transceiver", "out", "as above"),
          ("CARD_M2M_RX_P", "transceiver", "in", "M.2 drive, lane 0 receive"), ("CARD_M2M_RX_N", "transceiver", "in", "as above"),
          ("CARD_M2M_PERSTn", "3V3", "out", "drive reset"), ("CARD_M2M_CLKREQn", "3V3", "in", "drive clock request, pulled up")]
    return s
FPGA_SIGNALS = _fpga_signals()

SOM_SIGNALS = [("CARD_M2E_SDIO_%s" % x, "1V8", "io", "M.2 key E radio card, SDIO") for x in ("CLK", "CMD", "D0", "D1", "D2", "D3")] + \
              [("CARD_M2E_SDIO_RSTn", "1V8", "out", "radio card SDIO reset")] + \
              [("CARD_M2E_UART_%s" % x, "1V8", "io", "radio card UART") for x in ("TXD", "RXD", "RTS", "CTS")]
SVC_SIGNALS = [("SVC_SDA", "service bus: two stretches, SLOTS (slots 1 to 5 and the M.2 sockets) and SLOTB (slots 6 and 7)"),
               ("SVC_SCL", "service bus"), ("SLOT_INTn", "open drain, low when any slot manager has a changed input")]
# At the limits set here, all seven slots at once (not a measurement); the PC supply's own rails carry it.
RAILS = {"+12V_SL": 30.0 + 5.5, "+5V": 18.0, "+3V3_PC": 18.0 + 3.0 + 3.0, "-12V": 3.0, "+3V3_AON": 0.1, "+3V3": 0.1}
POWER_FLAGS = ["CARD_M2M_3V3", "CARD_M2E_3V3", "PCS_12V", "PCS_3V3"] + ["SL%d_%s" % (n, r) for n in ALL for r in ("12V", "5V", "3V3")]

# manager address by slot: (stretch, part, address, address pins)
MANAGER = {1: ("SLOTS", "TCA9535", 0x21), 2: ("SLOTS", "TCA9535", 0x22), 3: ("SLOTS", "TCA9535", 0x23),
           4: ("SLOTS", "PCA9539", 0x75), 5: ("SLOTS", "PCA9539", 0x76), 6: ("SLOTB", "TCA9535", 0x21), 7: ("SLOTB", "TCA9535", 0x22)}
RESERVED_ADDRESSES = "0x20-0x27, 0x34-0x37, 0x40-0x45, 0x50 (the ID chip itself), 0x57, 0x60, 0x68, 0x74-0x77"

ID_FORMAT = [
    ("0", "4", "magic", "the ASCII letters FJBC"),
    ("4", "1", "format", "1"),
    ("5", "1", "slot use", "bit 0 packet link used, bit 1 transceiver lane used (the card then wants a slot that has one), bit 2 10 MHz reference used, bit 3 sync pulse used"),
    ("6", "16", "code name", "ASCII, padded with zeros (KIKI, BRANDY and so on)"),
    ("22", "2", "revision", "major, minor"),
    ("24", "8", "serial", "unsigned, low byte first"),
    ("32", "2", "+12V wanted", "milliamps, low byte first; 0 = rail not used and left off"),
    ("34", "2", "+5V wanted", "milliamps"),
    ("36", "2", "+3V3 wanted", "milliamps"),
    ("38", "2", "-12V wanted", "milliamps"),
    ("40", "1", "direct pairs used", "one bit a pair, DL0 in bit 0; bit 7 set: used as LVDS pairs, clear: as single lines"),
    ("41", "1", "analog pairs used", "one bit a pair, AN0 in bit 0; bit 4 set: the card drives the pair"),
    ("42", "1", "card FPGA", "0 none, 1 XC7A35T-FGG484, 2 LFE5U-25F-BG256, 255 other"),
    ("43", "1", "service bus addresses used", "count, then that many address bytes from offset 48"),
    ("44", "4", "reserved", "zero"),
    ("48", "12", "service bus addresses", "seven-bit addresses the card answers on its own stretch"),
    ("60", "4", "check", "CRC-32 of bytes 0 to 59, low byte first"),
]

# (part, package, LCSC number, stock, price in US dollars, I/O, transceivers, tools) from the search on 2026-12-11
FPGA_SURVEY = [
    ("XC7A35T-2FGG484I", "FBGA-484, 1.0 mm", "C1521727", 540, 32.11, "250", "4 GTP", "Vivado; open tools exist"),
    ("XC7A35T-2CSG324I", "CSPBGA-324, 0.8 mm", "C2976031", 189, 63.92, "210", "none", "Vivado"),
    ("XC7A35T-2FTG256I", "FTBGA-256, 1.0 mm", "C1521744", 132, 100.36, "170", "none", "Vivado"),
    ("XC7A15T-1FTG256I", "FTBGA-256, 1.0 mm", "C3278103", 32, 60.98, "170", "none", "Vivado"),
    ("XC7A15T-2CSG324I", "CSPBGA-324, 0.8 mm", "C1551913", 1, 39.17, "210", "none", "Vivado"),
    ("XC7A50T-2FGG484I", "FCBGA-484, 1.0 mm", "C506728", 180, 60.87, "250", "4 GTP", "Vivado"),
    ("XC7A50T-2CSG324I", "CSPBGA-324, 0.8 mm", "C3277434", 169, 72.57, "210", "none", "Vivado"),
    ("XC7A50T-2CSG325I", "CSPBGA-325, 0.8 mm", "C1521759", 204, 219.69, "150", "4 GTP", "Vivado"),
    ("XC7A50T-1FTG256I", "FTBGA-256, 1.0 mm", "C3272410", 126, 69.35, "170", "none", "Vivado"),
    ("LFE5U-25F-7BG256I", "CABGA-256, 0.8 mm", "C1550762", 775, 24.08, "197", "none (the LFE5UM parts have them)", "open tools (Yosys, nextpnr) or Diamond"),
    ("LFE5U-12F-6BG256I", "CABGA-256, 0.8 mm", "C1552766", 1, 28.20, "197", "none", "as above"),
    ("iCE40HX8K", "any", "none found", 0, None, "", "none", "open tools"),
    ("GW1NR-LV9QN88PC6/I5", "QFN-88", "C5799578", 64, 23.30, "about 70", "none", "Gowin's own tools"),
    ("GW2A-LV18PG256C8/I7", "PBGA-256, 1.0 mm", "C5799574", 26, 40.06, "207", "none", "Gowin's own tools; open tools exist"),
    ("GW2AR-LV18QN88C8/I7", "QFN-88", "C380550", 69, 43.73, "about 66", "none", "as above"),
]

def slots_md():
    tab = {c: (sg, cem) for c, sg, cem in contacts()}
    count = {}
    for c, sg, cem in contacts(): count[sg] = count.get(sg, 0) + 1
    def n_of(*prefixes): return sum(v for k, v in count.items() if k.startswith(prefixes))
    w = ["# Jezebel card slots\n",
         "The slot every Jezebel card plugs into. Written by `tools/make_jezebel.py` from the tables in\n"
         "`tools/jezebel_sheets/slots.py`, which also draw the Card slots sheet; do not edit it by hand.\n",
         "The main board is an E-ATX board with seven card positions: six slots of our own, **all of one type**, and in position 7, at the board edge, one standard PC card slot (described in the board README; it is not this slot and takes PC cards only). Of our six, all are one type (the owner's decision of\n"
         "2026-12-11). There are no riser slots and no 5 V parallel bus on the main board: a card that hosts old chips\n"
         "(the chip carrier, a card of Amiga chips) carries its own level shifting and its own small FPGA, and talks to\n"
         "the main board over the packet link and the direct lines like any other card.\n",
         "## Connector\n",
         "The upright PC-style card-edge connector, 164 contacts, 1.0 mm pitch (the owner's decision of 2026-12-11; the\n"
         "SO-DIMM socket stays for the compute modules only). Stock on 2026-12-11:\n",
         "| Part | JLCPCB | Stock | Mounting | |\n| --- | --- | --- | --- | --- |",
         "| 3113-113T | C404104 | 584 | surface mount | **drawn**: the most in stock (83 boards), and placed by machine with the rest |",
         "| X1613WS-164D-9TV01 | C21263088 | 264 | not read; has a latch | second source; the latch would hold long cards |",
         "| X3183WV-164B1-46V01 | C5711214 | 172 | through-hole | second source; stronger in the board, soldered by hand or wave |",
         "| 10018784-10202TLF (98 contacts) | C4879333 | 1,258 | through-hole | too small, see below |",
         "\n**Why 164 and not 98.** With PCI Express's grounds kept, the 98-contact size has 14 signal pairs past the lane.\n"
         "This slot has 24 (four link pairs, fourteen direct pairs, the 10 MHz reference, the sync pulse, four analog\n"
         "pairs) plus four pairs' worth of contacts for +5 V and -12 V, eight more +12 V contacts and ten bused spare\n"
         "lines. The owner's rule is the largest connector, with every contact used. The three 164-contact parts are taken to share one footprint pattern\n"
         "except for mounting; **none of their drawings has been read** (contact rating, footprint, height: 11.25 mm by\n"
         "one listing).\n",
         "Contacts are numbered as the PCI Express Card Electromechanical specification numbers them: side B (the\n"
         "component side of the card) and side A, 1 at the bracket end, the key between 11 and 12. **The numbering and\n"
         "the PCI Express names in the table are from memory of that specification, not re-read.** The contact mapping\n"
         "is one table (`contacts()` in `tools/jezebel_sheets/slots.py`), so another connector is a change to that\n"
         "table and the symbol only.\n",
         "## Rules of the assignment\n",
         "- In contacts 1 to 49 every contact that PCI Express gives to +12 V, +3.3 V, the auxiliary 3.3 V or ground\n"
         "  carries the same here. The service bus is on its two SMBus contacts, reset on PERST#, the interrupt on WAKE#,\n"
         "  the reference clock and the transceiver lane on lane 0, in PCI Express's directions. In contacts 50 to 82\n"
         "  PCI Express's grounds are kept too.\n"
         "- Every differential pair sits where PCI Express has a pair, with its grounds on both sides.\n"
         "- +5 V and the extra +12 V are on side A pairs, which are a PCI Express card's own transmit pairs; such a card\n"
         "  couples those through capacitors. -12 V is on two contacts the specification reserves.\n"
         "- Nothing but the ID chip's supply (the auxiliary 3.3 V contact, through 100 ohm from a port pin) is powered\n"
         "  until the service controller has read a valid ID record. Every enable is pulled low and is ANDed with the\n"
         "  presence line in hardware.\n"
         "- Presence: the main board feeds the four PRSNT2 contacts (B17, B31, B48, B81) from the always-on supply through\n"
         "  1k and reads PRSNT1 (A1). A card joins A1 to B81 only, so both ends are seated before the slot counts as\n"
         "  filled. The connector's contacts are all one length; a last-mate pin must come from shorter fingers on the card.\n",
         "## Contacts\n",
         "| Contact | Signal | PCI Express has | Contact | Signal | PCI Express has |\n| --- | --- | --- | --- | --- | --- |"]
    for i in range(1, 83):
        b, a = tab["B%d" % i], tab["A%d" % i]
        w.append("| B%d | %s | %s | A%d | %s | %s |" % (i, b[0], b[1], i, a[0], a[1]))
    w.append("\n## Signals\n\n| Signal | Contacts | What |\n| --- | --- | --- |")
    for names, k, what in [
        ("+12V", count["+12V"], "switched +12 V on PCI Express's own five contacts"),
        ("+12VH", count["+12VH"], "the same switched +12 V on eight more contacts, for radio amplifiers and other heavy cards. **A card must not join its +12VH fingers to its +12V fingers**: in a PC that would put the PC's 12 V on the PC's own receiver inputs. A card takes 12 V from one group or the other, or joins them through diodes"),
        ("+5V", count["+5V"], "switched +5 V"), ("+3V3", count["+3V3"], "switched +3.3 V (the PC supply's)"),
        ("-12V", count["-12V"], "switched -12 V"), ("+3V3_AON", 1, "the ID chip's supply, on before anything else"),
        ("GND", count["GND"], "ground"),
        ("SCL, SDA", 2, "the slot's own piece of the service bus: the ID chip at 0x50 and the card's own parts"),
        ("PRSNT1, PRSNT2", 1 + count["PRSNT2"], "presence"),
        ("RSTn", 1, "reset, low at power-on, from the slot manager"), ("INTn", 1, "interrupt to the board FPGA, open drain"),
        ("TX, RX", 4, "one transceiver lane (TX is the main board's transmitter, coupled through 100 nF on the main board), on every slot: slots 1 to 3 on the first FPGA, 4 to 6 on the third"),
        ("REFCLK", 2, "the lane's reference clock from the main board; **no clock generator is drawn yet**"),
        ("LNK_M2C_CK, LNK_M2C_D, LNK_C2M_CK, LNK_C2M_D", 8, "the Wishbone packet link: a clock and a data pair each way, LVDS, in 2.5 V banks of the board FPGA; the card's clock comes in on a clock-capable pair"),
        ("DL0 to DL%d" % (DIRECT - 1), 2 * DIRECT, "%d direct pairs straight to the slot's FPGA (the first FPGA for slots 1 to 3, the third for 4 to 6), with no packet framing in the way: each is one LVDS pair or two single lines. DL9 to DL12 are on contacts where a PCI Express card has its own transmitters" % DIRECT),
        ("REF10", 2, "the 10 MHz reference, LVDS, to every slot; **not driven yet: no oscillator or fan-out is drawn**"),
        ("SYNC", 2, "the time-base sync pulse, LVDS, to every slot; **not driven yet**"),
        ("AN0, AN1", 4, "two analog pairs bused across all six slots, for one card to hand a signal to another"),
        ("AN2", 2, "the case's front headphone jack, left on P and right on N (the front audio header), on all slots"),
        ("AN3", 2, "the case's front microphone jack, left on P and right on N, on all slots"),
        ("BL0 to BL9", 10, "ten spare single lines bused across all six slots, for triggers and whatever cards agree between themselves. Nothing on the main board drives, terminates or protects them. BL0 to BL4 are on contacts PCI Express reserves and BL5 to BL9 on its JTAG contacts")]:
        w.append("| %s | %d | %s |" % (names, k, what))
    link, lane, clk, svc_n, an = 8, 6, 4, 2 + 1 + count["PRSNT2"] + 2 + 1, 8
    sup = sum(count[k] for k in ("+12V", "+12VH", "+5V", "+3V3", "-12V"))
    kinds = [("Supplies", sup, "+12 V %d, +12VH %d, +5 V %d, +3.3 V %d, -12 V %d" % tuple(count[k] for k in ("+12V", "+12VH", "+5V", "+3V3", "-12V"))),
             ("Ground", count["GND"], ""), ("Packet link", link, "four pairs"),
             ("Transceiver lane and its reference clock", lane, "three pairs; the lane is wired on every slot (1 to 3 to the first FPGA, 4 to 6 to the third)"),
             ("10 MHz reference and sync pulse", clk, "two pairs"),
             ("Service: bus, presence, reset, interrupt, ID supply", svc_n, ""),
             ("Analog pairs", an, "four pairs"),
             ("Direct lines to the board FPGA", 2 * DIRECT, "%d pairs" % DIRECT),
             ("Bused spare lines", 10, "ten single lines")]
    assert sum(k for _, k, _ in kinds) == 164, sum(k for _, k, _ in kinds)
    w.append("\n## Contacts of each kind, per slot\n\n| Kind | Contacts | |\n| --- | --- | --- |")
    for row in kinds: w.append("| %s | %d | %s |" % row)
    w.append("| all | 164 | none reserved |")
    w.append("\nEvery contact has a use. The contacts left after supplies, grounds, the link, the lane, the clocks, service\n"
             "and the analog pairs number 38: %d are direct lines to an FPGA and 10 are bused spare lines. There are no\n"
             "lines between neighbouring slots any more: with three FPGAs every one of those contacts reaches an FPGA,\n"
             "and two cards that want a private line use a direct pair each and logic in the FPGA.\n" % (2 * DIRECT))
    w.append("\n**The direct lines run at 2.5 V.** A supply chosen by each card is not practical: an FPGA's banks are\n"
             "shared between slots, so one card's choice would be every card's. A card uses them as LVDS_25 pairs or as\n"
             "LVCMOS25 lines from a 2.5 V bank of its own FPGA; a 3.3 V part may listen to them but must not drive them.\n")
    w.append("**Why %d pairs.** Each slot takes 8 pins for the packet link, 1 for the interrupt and %d for the direct pairs:\n"
             "%d a slot. Slots 1 to 3 are on the first FPGA's three 2.5 V banks beside the module link and the two FPGA links;\n"
             "slots 4 to 6 are on the third FPGA's four 2.5 V banks. The ten bused lines are single contacts on PCI Express's\n"
             "reserved and JTAG positions and stay bused. The pin tables are in the board README and `budget.md`.\n"
             % (DIRECT, 2 * DIRECT, 9 + 2 * DIRECT))
    w.append("## Current per slot\n")
    w.append("Contact rating taken as %.1f A (the PCI Express figure as remembered; **not read from the connector's\n"
             "drawing**). The limit is what the main board's switch is set to.\n" % CONTACT_AMPS)
    w.append("| Rail | Contacts | Contacts x rating | Limit set per slot | By |\n| --- | --- | --- | --- | --- |")
    for rail, limit, by in SLOT_LIMITS:
        k = count[rail]
        w.append("| %s | %d | %.1f A | %.2f A | %s |" % (rail, k, k * CONTACT_AMPS, limit, by))
    w.append("| GND | %d | | | |" % count["GND"])
    w.append("\nThe slots' +12 V comes from the PC supply's 8-pin 12 V connector through one 15 A fuse, so the six slots and the PC card slot\n"
             "share 15 A: three slots can run at the full 5 A at once, not all. +5 V and +3.3 V come from the 24-pin\n"
             "connector through 15 A fuses that the rest of the board shares. The service controller adds up what the ID\n"
             "records ask for and must refuse a set of cards that asks for more.\n")
    w.append("\n## A PC card in our slot, or our card in a PC\n")
    w.append("The connector is the PC's own, so a PCI Express card seats in a slot and a Jezebel card seats in a PC.\n"
             "No offset or blocked key is drawn yet: the protection below is electrical only.\n")
    w.append("| Case | What happens | Protected? |\n| --- | --- | --- |")
    for row in [
        ("PC card in a slot, slot off (the state until an ID record is read)", "It gets the ID supply (under 30 mA, on its auxiliary 3.3 V contact), the service bus on its SMBus contacts and a low on PERST#. Nothing else is powered or driven. It has no ID record, so the slot stays off.", "Yes, as long as the firmware never turns on a slot without a valid record. That rule is firmware, not hardware."),
        ("PC card in a slot that firmware turned on anyway", "+12 V and +3.3 V arrive on the right contacts. +5 V arrives on its lane 4 and 5 transmit pairs and +12VH on its lane 8 to 11 transmit pairs, which a PCI Express card couples through capacitors; those capacitors are often rated under 12 V. -12 V arrives on two contacts the specification reserves.", "No. An x16 card can be damaged; a shorter card has no fingers at lanes 8 to 11 and sees only the +5 V and -12 V contacts."),
        ("Our card in a PC slot", "It gets +12 V (on the five standard contacts only), +3.3 V and the auxiliary 3.3 V where it expects them, and no +5 V, +12VH or -12 V: those contacts are the PC's receive pairs and reserved pins, which supply nothing. The PC's transmitters (small, capacitor coupled) meet the card's LVDS receivers and direct lines; the card's LVDS drivers meet PC receivers terminated to ground.", "No supply reaches a signal pin, **provided the card keeps +12VH apart from +12V** as the signal table requires; a card that joins them puts 12 V on the PC's lane 8 to 11 receiver inputs. The LVDS drivers work into the wrong load (a few milliamps). Not tested."),
        ("The direct lines and the link", "They sit on lane 1, 2, 4 to 8 contacts.", "The main board leaves them undriven until the card's record says they are used."),    ]: w.append("| %s | %s | %s |" % row)
    w.append("\n## Card ID record\n")
    w.append("A 24C02-class I2C EEPROM (256 bytes or more) at address 0x50 on the slot's service bus contacts, powered\n"
             "from the +3V3_AON contact only. All numbers are low byte first. The record is 64 bytes at offset 0; the\n"
             "rest of the chip is the card's own.\n")
    w.append("| Offset | Bytes | Field | Content |\n| --- | --- | --- | --- |")
    for row in ID_FORMAT: w.append("| %s | %s | %s | %s |" % row)
    w.append("\nThe service controller turns on only the rails the record asks for, and sets no limit lower than the\n"
             "switch's fixed one: the wanted milliamps are for its budget and its alarms. Addresses a card may not use\n"
             "on its service bus contacts, because the main board's own parts answer there: %s.\n" % RESERVED_ADDRESSES)
    w.append("## Mechanical\n")
    w.append("**All figures in this section are from memory of the ATX and PCI Express specifications and must be checked\n"
             "against them before any card outline is drawn.**\n")
    w.append("| Item | Value |\n| --- | --- |")
    for row in [("Main board", "ATX, 305 x 244 mm"), ("Slot pitch", "20.32 mm (0.8 inch), seven positions: six of ours and the PC card slot in position 7"),
                ("Bracket", "the standard PC full-height bracket, 120 mm long, 18.4 mm wide; the card's component side faces the next lower slot number"),
                ("Card height", "at most 111 mm from the bottom of the edge fingers (full height); 68.9 mm for a low-profile card"),
                ("Card length", "at most 312 mm (full length); cards should stay under 167 mm (half length) unless they need more"),
                ("Card thickness", "1.57 mm, edge chamfered, hard gold fingers"),
                ("Component height", "about 14.5 mm on the component side and 2.7 mm on the back, the single-slot limits"),
                ("Slot positions on the board", "not placed yet: the board has no outline drawing")]:
        w.append("| %s | %s |" % row)
    w.append("\n## Card FPGA\n")
    w.append("A card that needs more pins than the slot gives carries its own small FPGA and talks to the main board over\n"
             "the packet link. Parts looked up on 2026-12-11 (a third-party mirror of JLCPCB's list; recheck before ordering):\n")
    w.append("| Part | Package | JLCPCB | Stock | Price | I/O | Transceivers | Tools |\n| --- | --- | --- | --- | --- | --- | --- | --- |")
    for p, pkg, num, stock, price, io, gt, tools in FPGA_SURVEY:
        w.append("| %s | %s | %s | %s | %s | %s | %s | %s |" % (p, pkg, num, "{:,}".format(stock), "$%.2f" % price if price else "", io, gt, tools))
    w.append("\nI/O counts and transceiver counts are from memory of the makers' product tables.\n")
    w.append("**Recommended: XC7A35T-2FGG484I** (C1521727, $32.11, 540 in stock).\n")
    w.append("- It is the same family as the board FPGA, so the packet link is one design with the same LVDS pins, the same\n"
             "  serializer primitives and the same bank rules at both ends, built by the same tools.\n"
             "- It is the cheapest Artix-7 in the list by a wide margin, cheaper than the smaller packages of the same chip.\n"
             "- It has four transceivers, so a card can use the slot's lane (the network and radio cards will).\n"
             "- 1.0 mm ball pitch and about 250 I/O: it routes on the same board class as the main board.\n")
    w.append("Second choice, for a card that needs no lane and wants open tools: LFE5U-25F-7BG256I (C1550762, $24.08, 775\n"
             "in stock, 0.8 mm pitch). It would be a second link implementation to keep. No iCE40HX8K was found in stock,\n"
             "and the Gowin parts cost as much as the Artix-7 with less in stock.\n")
    return "\n".join(w) + "\n"

# ------------------------------------------------------------------------------------------------
def build(g):
    K, AON, part, box = KEY, "+3V3_AON", g.part, g.box_symbol
    n = {"R": 13001, "C": 13001, "U": 13001, "Q": 13001, "D": 13001, "F": 13001, "J": 13001}
    C1206 = "Capacitor_SMD:C_1206_3216Metric"
    R2512 = "Resistor_SMD:R_2512_6332Metric"
    C0402 = "Capacitor_SMD:C_0402_1005Metric"
    SOT23, R0603, C0603, C0805, TSSOP14, TSSOP24 = g.SOT23, g.R0603, g.C0603, g.C0805, g.TSSOP14, g.TSSOP24
    MSOP10 = "Package_SO:MSOP-10_3x3mm_P0.5mm"
    PC3V3 = "+3V3_PC"
    def ref(k):
        n[k] += 1
        return "%s%d" % (k, n[k] - 1)
    def r(value, a, b, fp=R0603, bom=None): part(K, ref("R"), "Device:R", value, fp, {"1": a, "2": b}, bom or "R " + value)
    def c(value, a, b="GND", count=1, fp=None, bom=None):
        for _ in range(count):
            part(K, ref("C"), "Device:C", value, fp or (C0805 if "u" in value else C0603), {"1": a, "2": b}, bom or "C " + value)
    def led(name, a, k): part(K, ref("D"), "Device:LED", name, "LED_SMD:LED_0603_1608Metric", {"A": a, "K": k}, "LED 0603")
    fuse = box("TPS259474", [(1, "EN/UVLO"), (2, "OVLO"), (3, "PG"), (4, "PGTH"), (5, "IN"), (6, "OUT"), (7, "DVDT"),
                             (8, "GND"), (9, "ILM"), (10, "ITIMER")])
    def switch(tag, src, dst, limit, pg_top, en, pg):
        """TPS259474L: IN src, OUT dst. Limit resistors are rows of the data sheet's limit table (3.32k: 1.0 A,
        1.65k: 2.0 A). Power good at 1.20 V on PGTH."""
        part(K, ref("U"), fuse, "TPS259474L", g.OWN + "Texas_RPW0010A_VQFN-HR-10_2x2mm",
             {"1": en, "2": "GND", "3": pg, "4": "%s_PGTH" % tag, "5": src, "6": dst, "7": "%s_DVDT" % tag, "8": "GND",
              "9": "%s_ILM" % tag, "10": None}, "TPS259474LRPWR")
        r(limit, "%s_ILM" % tag, "GND"); c("3.3nF", "%s_DVDT" % tag)
        r(pg_top, dst, "%s_PGTH" % tag); r("100k", "%s_PGTH" % tag, "GND"); r("100k", AON, pg)
        c("1uF", src); c("10uF", dst, fp=C1206)
    def bus(stretch):
        """The service bus nets a part on this stretch uses. SLOTS is this sheet's own stretch (the generator
        renames SVC_SDA and SVC_SCL to it); SLOTB is a second one, named outright."""
        return ("SVC_SDA", "SVC_SCL") if stretch == "SLOTS" else ("SB_%s_SDA" % stretch, "SB_%s_SCL" % stretch)
    def expander(kind, addr, stretch, nets, intn="SLOT_INTn"):
        """A 16-bit port expander with its pins in order. TCA9535: 0x20 + A2 A1 A0. PCA9539: 0x74 + A1 A0."""
        sda, scl = bus(stretch)
        nets = list(nets) + [None] * (16 - len(nets))
        if kind == "TCA9535":
            a = addr - 0x20
            x = {"A0": AON if a & 1 else "GND", "A1": AON if a & 2 else "GND", "A2": AON if a & 4 else "GND",
                 "SCL": scl, "SDA": sda, "~{INT}": intn, "VCC": AON, "GND": "GND"}
            for i, net in enumerate(nets): x["P%d%d" % (i // 8, i % 8)] = net
            part(K, ref("U"), "Interface_Expansion:TCA9535DBR", "TCA9535", TSSOP24, x, "TCA9535PWR")
        else:
            a = addr - 0x74
            x = {"A0": AON if a & 1 else "GND", "A1": AON if a & 2 else "GND", "~{RESET}": AON,
                 "SCL": scl, "SDA": sda, "~{INT}": intn, "V_{DD}": AON, "V_{SS}": "GND"}
            for i, net in enumerate(nets): x["IO%d_%d" % (i // 8, i % 8)] = net
            part(K, ref("U"), "Interface_Expansion:PCA9539xPW", "PCA9539", TSSOP24, x, "PCA9539PW")
        c("100nF", AON)
    def gate(a, b, y, state):
        """One section of a 74LVC08; four to a package, unused sections' inputs grounded."""
        state.append((a, b, y))
    def flush(state):
        and4 = [("1", "2", "3"), ("4", "5", "6"), ("9", "10", "8"), ("12", "13", "11")]
        while state:
            p = {"14": AON, "7": "GND"}
            for (i1, i2, o), (a, b, y) in zip(and4, state[:4] + [("GND", "GND", None)] * 4): p[i1], p[i2], p[o] = a, b, y
            del state[:4]
            part(K, ref("U"), "74xx:74LS08", "74LVC08A", TSSOP14, p, "SN74LVC08APWR"); c("100nF", AON)
    r("10k", AON, "SLOT_INTn")
    if "SLOTB" not in dict(g.SEGMENTS): g.SEGMENTS.append(("SLOTB", "slots 6 and 7 on the %s sheet" % TITLE))

    sym = box("CardSlot164", [(c_, "%s %s" % (c_, sg)) for c_, sg, _ in contacts()], ref="J", rows="pairs", units=6)
    for s in ALL:
        S = "SL%d_" % s
        stretch, xkind, addr = MANAGER[s]
        sda, scl = bus(stretch)
        present = S + "PRESENT"
        # ------------------------------------------------------------ connector
        local = {"+12V": S + "12V", "+12VH": S + "12V", "+5V": S + "5V", "+3V3": S + "3V3", "-12V": S + "N12", "+3V3_AON": S + "ID_VCC", "GND": "GND",
                 "SCL": S + "ID_SCL", "SDA": S + "ID_SDA", "PRSNT1": present, "PRSNT2": S + "PRSNT2", "RSTn": S + "RSTn_C", "INTn": S + "INTn",
                 "TX_P": S + "PET_P", "TX_N": S + "PET_N",
                 "AN0_P": "ABUS0_P", "AN0_N": "ABUS0_N", "AN1_P": "ABUS1_P", "AN1_N": "ABUS1_N",
                 "AN2_P": "AUD_FP_HP_L", "AN2_N": "AUD_FP_HP_R", "AN3_P": "AUD_FP_MIC_L", "AN3_N": "AUD_FP_MIC_R"}
        pins = {}
        for contact, sig, cem in contacts():
            if sig.startswith("BL"): net = "SLBUS_" + sig                       # bused spare lines, all seven slots
            elif s not in LANE_SLOTS and sig.startswith(("TX_", "RX_", "REFCLK")): net = None    # no lane on slots 5, 6 and 7
            elif sig in local: net = local[sig]
            else: net = S + sig
            pins[contact] = net
        part(K, ref("J"), sym, "Slot %d" % s, g.OWN + "PCIe_164P_3113-113T", pins, "3113-113T")
        if s in LANE_SLOTS:
            c("100nF", S + "TX_P", S + "PET_P", fp=C0402, bom="C 100nF 0402"); c("100nF", S + "TX_N", S + "PET_N", fp=C0402, bom="C 100nF 0402")
        # presence: the card joins PRSNT1 to the PRSNT2 contact at its far end
        r("1k", AON, S + "PRSNT2"); r("100k", present, "GND"); c("100nF", present)
        r("10k", "+3V3", S + "INTn")
        # ------------------------------------------------------------ manager
        en = {x: S + "EN_" + x for x in ("12V", "5V", "3V3", "N12")}
        on = {x: S + "ON_" + x for x in ("12V", "5V", "3V3", "N12")}
        pg = {x: S + "PG_" + x for x in ("12V", "5V", "3V3")}
        expander(xkind, addr, stretch,
                 [en["12V"], en["5V"], en["3V3"], en["N12"], None, S + "ID_DRV", S + "ID_SW", S + "MON_SW",
                  present, pg["12V"], pg["5V"], pg["3V3"], S + "RSTn", S + "LED"])
        for net in list(en.values()) + [S + "ID_DRV", S + "ID_SW", S + "MON_SW", S + "LED", S + "RSTn"]: r("100k", net, "GND")
        r("1k", S + "RSTn", S + "RSTn_C")                # reset is low (asserted) until the manager raises it
        r("1k", S + "LED", S + "LED_A"); led("Slot %d" % s, S + "LED_A", "GND")
        # the card's ID chip and its own service bus parts: supply from a port pin through 100 ohm, bus through a switch
        r("100R", S + "ID_DRV", S + "ID_VCC"); c("100nF", S + "ID_VCC")
        r("4k7", S + "ID_VCC", S + "ID_SDA"); r("4k7", S + "ID_VCC", S + "ID_SCL")
        part(K, ref("U"), "74xGxx:74LVC2G66", "74LVC2G66", "Package_SO:TSSOP-8_3x3mm_P0.65mm",
             {"1": sda, "2": S + "ID_SDA", "7": S + "ID_SW", "5": scl, "6": S + "ID_SCL", "3": S + "ID_SW", "8": AON, "4": "GND"},
             "74LVC2G66DP,125"); c("100nF", AON)
        # every enable is ANDed with presence
        gates = []
        for key in ("12V", "5V", "3V3", "N12"): gate(en[key], present, on[key], gates)
        flush(gates)
        # ------------------------------------------------------------ supplies: switch, 20 milliohm shunt, monitor
        # +12 V from the PC supply's 8-pin connector (5 A a slot), +5 V and +3.3 V from the 24-pin (3 A a slot)
        chans = []
        for key, src, limit, top in (("12V", "+12V_SL", "665R", "787k"), ("5V", "+5V", "1k1", "270k"), ("3V3", PC3V3, "1k1", "143k")):
            sw = S + key + "_SW"
            switch(S + key, src, sw, limit, top, on[key], pg[key])
            r("20mR", sw, S + key, R2512); chans.append((sw, S + key)); c("10uF", S + key, fp=C1206)
        # the slot's monitor, on its own piece of the bus behind a switch (every slot's is at 0x42)
        msda, mscl = S + "MON_SDA", S + "MON_SCL"
        part(K, ref("U"), "74xGxx:74LVC2G66", "74LVC2G66", "Package_SO:TSSOP-8_3x3mm_P0.65mm",
             {"1": sda, "2": msda, "7": S + "MON_SW", "5": scl, "6": mscl, "3": S + "MON_SW", "8": AON, "4": "GND"},
             "74LVC2G66DP,125"); c("100nF", AON)
        r("47k", AON, msda); r("47k", AON, mscl)
        mp = {"GND": "GND", "VS": AON, "A0": msda, "SCL": mscl, "SDA": msda, "WARNING": None, "CRITICAL": None,
              "PV": None, "TC": None, "VPU": AON, "EP": "GND"}
        for i, (hi, lo) in enumerate(chans): mp["IN+%d" % (i + 1)], mp["IN-%d" % (i + 1)] = hi, lo
        part(K, ref("U"), "Power_Management:INA3221", "INA3221",
             "Package_DFN_QFN:Texas_RGV0016A_VQFN-16-1EP_4x4mm_P0.65mm_EP2.1x2.1mm", mp, "INA3221AIRGVR"); c("100nF", AON)
        # -12 V: an AO3400A in the line, source to the rail, its gate lifted by a PNP whose emitter is the enable
        # (15.1 V x 100k / 147k = 10.3 V of gate drive; the part's limit is 12 V), then a 0.5 A resettable fuse.
        # Its current is read for all slots together on the Power sheet, not per slot.
        t = S + "N12"
        part(K, ref("Q"), "Transistor_FET:AO3400A", "AO3400A", SOT23, {"G": t + "_G", "S": "-12V", "D": t + "_D"}, "AO3400A")
        part(K, ref("Q"), "Transistor_BJT:MMBT3906", "MMBT3906", SOT23, {"E": on["N12"], "B": t + "_B", "C": t + "_C"}, "MMBT3906")
        r("10k", t + "_B", "GND"); r("47k", t + "_C", t + "_G"); r("100k", t + "_G", "-12V")
        part(K, ref("F"), "Device:Polyfuse", "0.5A", "Fuse:Fuse_1812_4532Metric", {"1": t + "_D", "2": t}, "SMD1812P050TF/30")
        r("10k", t, "GND"); c("10uF", "GND", t, fp=C1206)

    # ---------------------------------------------------------------- position 7: the PC card slot
    # A standard PCI Express slot, x16 mechanical, four lanes, from compute socket 2's 4-lane port (the Compute
    # sheet's PCS_ nets: its 220 nF capacitors are there). Contact names are the PCI Express names of the contact
    # table above (from memory of the Card Electromechanical specification, B12 as CLKREQ#). Lanes 4 to 15, JTAG
    # and SMBus are not connected. +12 V at 5.5 A and +3.3 V at 3 A are the 75 W slot's figures as remembered;
    # the 604 ohm limit resistor is scaled from the 665 ohm, 5 A setting, not read from the table. 3.3Vaux is
    # on the switched +3.3 V, so a card cannot wake the board from off.
    P7 = "PCS_"
    psym = box("PCSlot164", [(c_, "%s %s" % (c_, cem)) for c_, sg, cem in contacts()], ref="J", rows="pairs", units=6)
    cemnet = {"+12V": P7 + "12V", "+3.3V": P7 + "3V3", "3.3Vaux": P7 + "3V3", "GND": "GND", "PRSNT1#": P7 + "PRESENT", "PRSNT2#": P7 + "PRSNT2",
              "PERST#": P7 + "PERSTn", "WAKE#": "CM2_PCIE_WAKE_N", "REFCLK+": P7 + "CLK_P", "REFCLK-": P7 + "CLK_N"}
    for lane in range(4):
        for q in "pn":
            cemnet["PET%s%d" % (q, lane)] = P7 + "PET%d_%s" % (lane, q.upper()); cemnet["PER%s%d" % (q, lane)] = P7 + "PER%d_%s" % (lane, q.upper())
    pp = {}
    for contact, sig, cem in contacts():
        pp[contact] = P7 + "CLKREQn" if contact == "B12" else cemnet.get(cem)
    part(K, ref("J"), psym, "PC CARD SLOT", g.OWN + "PCIe_164P_3113-113T", pp, "X1613WS-164D-9TV01")
    r("1k", AON, P7 + "PRSNT2"); r("100k", P7 + "PRESENT", "GND"); c("100nF", P7 + "PRESENT")
    expander("TCA9535", 0x22, "SLOTB", [P7 + "EN_12V", P7 + "EN_3V3", None, None, None, None, None, None,
                                        P7 + "PRESENT", P7 + "PG_12V", P7 + "PG_3V3", None, None, P7 + "LED"])
    for net in (P7 + "EN_12V", P7 + "EN_3V3", P7 + "LED"): r("100k", net, "GND")
    r("1k", P7 + "LED", P7 + "LED_A"); led("PC card", P7 + "LED_A", "GND")
    pg7 = []
    for key in ("12V", "3V3"): gate(P7 + "EN_" + key, P7 + "PRESENT", P7 + "ON_" + key, pg7)
    flush(pg7)
    for key, src, limit, top in (("12V", "+12V_SL", "604R", "787k"), ("3V3", PC3V3, "1k1", "143k")):
        switch(P7 + key, src, P7 + key, limit, top, P7 + "ON_" + key, P7 + "PG_" + key); c("10uF", P7 + key, count=2, fp=C1206)

    # ---------------------------------------------------------------- M.2 sockets (as the Card slots sheet drew them)
    expander("PCA9539", 0x77, "SLOTS",
             ["CARD_M2M_EN", "CARD_M2E_EN", "CARD_M2E_WDIS1n", "CARD_M2E_WDIS2n", None, None, None, None,
              "CARD_M2M_PG", "CARD_M2E_PG", "CARD_M2M_PEDET"])
    for net in ("CARD_M2M_EN", "CARD_M2E_EN"): r("100k", net, "GND")
    for net in ("CARD_M2E_WDIS1n", "CARD_M2E_WDIS2n"): r("100k", net, "CARD_M2E_3V3")
    for key, limit, a0 in (("M2M", "1k65", "GND"), ("M2E", "3k32", AON)):
        sw = "CARD_%s_SW" % key
        switch("CARD_" + key, PC3V3, sw, limit, "143k", "CARD_%s_EN" % key, "CARD_%s_PG" % key)
        r("20mR", sw, "CARD_%s_3V3" % key, R2512); c("10uF", "CARD_%s_3V3" % key, count=2, fp=C1206)
        # INA226 (TI data sheet, table 6-2): A1 to VS and A0 to GND is 0x44, A0 to VS is 0x45
        part(K, ref("U"), "Sensor_Energy:INA226", "INA226", MSOP10,
             {"A1": AON, "A0": a0, "~{Alert}": None, "SDA": "SVC_SDA", "SCL": "SVC_SCL", "VS": AON, "GND": "GND",
              "Vbus": "CARD_%s_3V3" % key, "Vin-": "CARD_%s_3V3" % key, "Vin+": sw}, "INA226AIDGSR"); c("100nF", AON)
    m = {"3.3V": "CARD_M2M_3V3", "GND": "GND", "NC": None,
         "PETp0/SATA-A+": "CARD_M2M_PET_P", "PETn0/SATA-A-": "CARD_M2M_PET_N", "PERp0/SATA-B-": "CARD_M2M_PER_P", "PERn0/SATA-B+": "CARD_M2M_PER_N",
         "REFCLKp": "CARD_M2M_REFCLK_P", "REFCLKn": "CARD_M2M_REFCLK_N", "~{PERST}": "CARD_M2M_PERSTn", "~{CLKREQ}": "CARD_M2M_CLKREQn",
         "~{PEWAKE}": None, "PEDET": "CARD_M2M_PEDET", "DAS/~{DSS}/~{LED1}": "CARD_M2M_LEDn", "DEVSLP": "CARD_M2M_DEVSLP", "SUSCLK": None}
    for lane in (1, 2, 3):
        for x in ("PETp", "PETn", "PERp", "PERn"): m["%s%d" % (x, lane)] = None
    part(K, ref("J"), "Connector:Bus_M.2_Socket_M", "M.2 key M", g.OWN + "M2_M_HYCW25M", m, "HYCW25M-05NGFF-230B")
    c("220nF", "CARD_M2M_TX_P", "CARD_M2M_PET_P"); c("220nF", "CARD_M2M_TX_N", "CARD_M2M_PET_N")
    r("0R", "CARD_M2M_PER_P", "CARD_M2M_RX_P", "Resistor_SMD:R_0402_1005Metric"); r("0R", "CARD_M2M_PER_N", "CARD_M2M_RX_N", "Resistor_SMD:R_0402_1005Metric")
    r("10k", "CARD_M2M_3V3", "CARD_M2M_CLKREQn"); r("10k", "CARD_M2M_PERSTn", "GND"); r("10k", "CARD_M2M_DEVSLP", "GND")
    r("100k", AON, "CARD_M2M_PEDET")
    r("1k", "CARD_M2M_3V3", "CARD_M2M_LED_A"); led("Drive", "CARD_M2M_LED_A", "CARD_M2M_LEDn")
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

README = [
    "**Card slots.** Six upright 164-contact card-edge slots of one type (FUJI SLOT 1 to 6) and, in position 7 at the board edge, one standard PC card slot (below), defined in `SLOTS.md` beside this file. Each slot has its own "
    "manager (a 16-bit port expander), a presence line that every enable is ANDed with, switches with limits on +12 V (5 A), +5 V and "
    "+3.3 V (3 A each), a 20 milliohm shunt and an INA3221 on each, a switched and fused -12 V, the card's ID chip on its own switched "
    "piece of the service bus, a reset line and a light. Everything is off until the service controller turns it on.",
    "**Service bus.** Two stretches. SLOTS: managers at 0x21, 0x22, 0x23 (slots 1 to 3, TCA9535), 0x75, 0x76 (slots 4 and 5, PCA9539), "
    "the M.2 expander at 0x77 and the M.2 monitors (INA226) at 0x44 and 0x45. SLOTB: managers at 0x21 and 0x22 (slots 6 and 7). Each "
    "slot's INA3221 answers at 0x42 behind that slot's monitor switch, and each card's own bus sits behind that slot's ID switch; the "
    "firmware closes one such switch at a time.",
    "**PC CARD SLOT (position 7).** A standard PCI Express slot, x16 mechanical with four lanes wired, from compute socket 2's 4-lane port; "
    "that socket has no M.2 drive slot of its own. A different connector from our six (X1613WS-164D-9TV01, C21263088, with a latch; **its drawing is "
    "not read and it is drawn on the 3113-113T footprint**) and the value text PC CARD SLOT. +12 V limited to 5.5 A and +3.3 V to 3 A (a 75 W "
    "slot's figures, from memory); a card that needs more takes it from the supply's own cables. PERST#, CLKREQ#, WAKE# and the reference clock come "
    "from the module; presence is read by an expander at 0x22 on the SLOTB stretch. Contact assignments are from memory of the PCI Express "
    "specification, not re-read. Any PC card works electrically; a graphics card depends on the module's driver support, which is unverified.",
    "**FPGAs.** Per slot: four LVDS pairs (the packet link), fourteen direct pairs and the interrupt, 37 pins, and one "
    "transceiver lane; slots 1 to 3 on the first FPGA, 4 to 6 on the third. Reset comes from the slot manager, not the FPGA.",
    "**M.2.** The key M drive socket (one transceiver lane) and the key E radio socket, as drawn before, now fed from the PC supply's "
    "3.3 V. The key E socket's USB pair and the drive's reference clock are still not joined to anything.",
    "**Not drawn or not checked.** No reference clock generator or fan-out, no 10 MHz reference, no sync pulse driver: each slot's "
    "REFCLK, REF10 and SYNC pairs are labels. No card JTAG. The bused spare lines are plain traces. Analog pairs AN0 and AN1 are plain bused traces with no protection. "
    "-12 V current is not read per slot. The connector's drawing is not read. The 665 ohm and 1k1 limit resistors are scaled from two "
    "table rows, not read from the table.",
]
