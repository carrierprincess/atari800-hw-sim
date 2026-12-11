# Jezebel card slots

The slot every Jezebel card plugs into. Written by `tools/make_jezebel.py` from the tables in
`tools/jezebel_sheets/slots.py`, which also draw the Card slots sheet; do not edit it by hand.

The main board is a standard ATX board with seven slots, **all of one type** (the owner's decision of
2026-12-11). There are no riser slots and no 5 V parallel bus on the main board: a card that hosts old chips
(the chip carrier, a card of Amiga chips) carries its own level shifting and its own small FPGA, and talks to
the main board over the packet link and the direct lines like any other card.

## Connector

The upright PC-style card-edge connector, 164 contacts, 1.0 mm pitch (the owner's decision of 2026-12-11; the
SO-DIMM socket stays for the compute modules only). Stock on 2026-12-11:

| Part | JLCPCB | Stock | Mounting | |
| --- | --- | --- | --- | --- |
| 3113-113T | C404104 | 584 | surface mount | **drawn**: the most in stock (83 boards), and placed by machine with the rest |
| X1613WS-164D-9TV01 | C21263088 | 264 | not read; has a latch | second source; the latch would hold long cards |
| X3183WV-164B1-46V01 | C5711214 | 172 | through-hole | second source; stronger in the board, soldered by hand or wave |
| 10018784-10202TLF (98 contacts) | C4879333 | 1,258 | through-hole | too small, see below |

**Why 164 and not 98.** With PCI Express's grounds kept, the 98-contact size has 14 signal pairs past the lane.
This slot needs 15 (four link pairs, five direct pairs, the 10 MHz reference, the sync pulse, four analog
pairs) plus four pairs' worth of contacts for +5 V and -12 V, and the 164-contact size also gives eight more
+12 V contacts, eight pairs to the neighbouring slots and twelve bused spare lines. The three 164-contact parts are taken to share one footprint pattern
except for mounting; **none of their drawings has been read** (contact rating, footprint, height: 11.25 mm by
one listing).

Contacts are numbered as the PCI Express Card Electromechanical specification numbers them: side B (the
component side of the card) and side A, 1 at the bracket end, the key between 11 and 12. **The numbering and
the PCI Express names in the table are from memory of that specification, not re-read.** The contact mapping
is one table (`contacts()` in `tools/jezebel_sheets/slots.py`), so another connector is a change to that
table and the symbol only.

## Rules of the assignment

- In contacts 1 to 49 every contact that PCI Express gives to +12 V, +3.3 V, the auxiliary 3.3 V or ground
  carries the same here. The service bus is on its two SMBus contacts, reset on PERST#, the interrupt on WAKE#,
  the reference clock and the transceiver lane on lane 0, in PCI Express's directions. In contacts 50 to 82
  PCI Express's grounds are kept too.
- Every differential pair sits where PCI Express has a pair, with its grounds on both sides.
- +5 V and the extra +12 V are on side A pairs, which are a PCI Express card's own transmit pairs; such a card
  couples those through capacitors. -12 V is on two contacts the specification reserves.
- Nothing but the ID chip's supply (the auxiliary 3.3 V contact, through 100 ohm from a port pin) is powered
  until the service controller has read a valid ID record. Every enable is pulled low and is ANDed with the
  presence line in hardware.
- Presence: the main board feeds the four PRSNT2 contacts (B17, B31, B48, B81) from the always-on supply through
  1k and reads PRSNT1 (A1). A card joins A1 to B81 only, so both ends are seated before the slot counts as
  filled. The connector's contacts are all one length; a last-mate pin must come from shorter fingers on the card.

## Contacts

| Contact | Signal | PCI Express has | Contact | Signal | PCI Express has |
| --- | --- | --- | --- | --- | --- |
| B1 | +12V | +12V | A1 | PRSNT1 | PRSNT1# |
| B2 | +12V | +12V | A2 | +12V | +12V |
| B3 | +12V | +12V | A3 | +12V | +12V |
| B4 | GND | GND | A4 | GND | GND |
| B5 | SCL | SMCLK | A5 | BL6 | TCK |
| B6 | SDA | SMDAT | A6 | BL7 | TDI |
| B7 | GND | GND | A7 | BL8 | TDO |
| B8 | +3V3 | +3.3V | A8 | BL9 | TMS |
| B9 | BL5 | TRST# | A9 | +3V3 | +3.3V |
| B10 | +3V3_AON | 3.3Vaux | A10 | +3V3 | +3.3V |
| B11 | INTn | WAKE# | A11 | RSTn | PERST# |
| B12 | BL0 | reserved | A12 | GND | GND |
| B13 | GND | GND | A13 | REFCLK_P | REFCLK+ |
| B14 | TX_P | PETp0 | A14 | REFCLK_N | REFCLK- |
| B15 | TX_N | PETn0 | A15 | GND | GND |
| B16 | GND | GND | A16 | RX_P | PERp0 |
| B17 | PRSNT2 | PRSNT2# | A17 | RX_N | PERn0 |
| B18 | GND | GND | A18 | GND | GND |
| B19 | LNK_M2C_CK_P | PETp1 | A19 | BL2 | reserved |
| B20 | LNK_M2C_CK_N | PETn1 | A20 | GND | GND |
| B21 | GND | GND | A21 | LNK_C2M_CK_P | PERp1 |
| B22 | GND | GND | A22 | LNK_C2M_CK_N | PERn1 |
| B23 | LNK_M2C_D_P | PETp2 | A23 | GND | GND |
| B24 | LNK_M2C_D_N | PETn2 | A24 | GND | GND |
| B25 | GND | GND | A25 | LNK_C2M_D_P | PERp2 |
| B26 | GND | GND | A26 | LNK_C2M_D_N | PERn2 |
| B27 | AN0_P | PETp3 | A27 | GND | GND |
| B28 | AN0_N | PETn3 | A28 | GND | GND |
| B29 | GND | GND | A29 | AN1_P | PERp3 |
| B30 | BL1 | reserved | A30 | AN1_N | PERn3 |
| B31 | PRSNT2 | PRSNT2# | A31 | GND | GND |
| B32 | GND | GND | A32 | -12V | reserved |
| B33 | DL0_P | PETp4 | A33 | -12V | reserved |
| B34 | DL0_N | PETn4 | A34 | GND | GND |
| B35 | GND | GND | A35 | +5V | PERp4 |
| B36 | GND | GND | A36 | +5V | PERn4 |
| B37 | DL1_P | PETp5 | A37 | GND | GND |
| B38 | DL1_N | PETn5 | A38 | GND | GND |
| B39 | GND | GND | A39 | +5V | PERp5 |
| B40 | GND | GND | A40 | +5V | PERn5 |
| B41 | DL2_P | PETp6 | A41 | GND | GND |
| B42 | DL2_N | PETn6 | A42 | GND | GND |
| B43 | GND | GND | A43 | AN2_P | PERp6 |
| B44 | GND | GND | A44 | AN2_N | PERn6 |
| B45 | DL3_P | PETp7 | A45 | GND | GND |
| B46 | DL3_N | PETn7 | A46 | GND | GND |
| B47 | GND | GND | A47 | AN3_P | PERp7 |
| B48 | PRSNT2 | PRSNT2# | A48 | AN3_N | PERn7 |
| B49 | GND | GND | A49 | GND | GND |
| B50 | DL4_P | PETp8 | A50 | BL4 | reserved |
| B51 | DL4_N | PETn8 | A51 | GND | GND |
| B52 | GND | GND | A52 | +12VH | PERp8 |
| B53 | GND | GND | A53 | +12VH | PERn8 |
| B54 | REF10_P | PETp9 | A54 | GND | GND |
| B55 | REF10_N | PETn9 | A55 | GND | GND |
| B56 | GND | GND | A56 | +12VH | PERp9 |
| B57 | GND | GND | A57 | +12VH | PERn9 |
| B58 | SYNC_P | PETp10 | A58 | GND | GND |
| B59 | SYNC_N | PETn10 | A59 | GND | GND |
| B60 | GND | GND | A60 | +12VH | PERp10 |
| B61 | GND | GND | A61 | +12VH | PERn10 |
| B62 | NU0_P | PETp11 | A62 | GND | GND |
| B63 | NU0_N | PETn11 | A63 | GND | GND |
| B64 | GND | GND | A64 | +12VH | PERp11 |
| B65 | GND | GND | A65 | +12VH | PERn11 |
| B66 | NU1_P | PETp12 | A66 | GND | GND |
| B67 | NU1_N | PETn12 | A67 | GND | GND |
| B68 | GND | GND | A68 | ND0_P | PERp12 |
| B69 | GND | GND | A69 | ND0_N | PERn12 |
| B70 | NU2_P | PETp13 | A70 | GND | GND |
| B71 | NU2_N | PETn13 | A71 | GND | GND |
| B72 | GND | GND | A72 | ND1_P | PERp13 |
| B73 | GND | GND | A73 | ND1_N | PERn13 |
| B74 | NU3_P | PETp14 | A74 | GND | GND |
| B75 | NU3_N | PETn14 | A75 | GND | GND |
| B76 | GND | GND | A76 | ND2_P | PERp14 |
| B77 | GND | GND | A77 | ND2_N | PERn14 |
| B78 | BLP_P | PETp15 | A78 | GND | GND |
| B79 | BLP_N | PETn15 | A79 | GND | GND |
| B80 | GND | GND | A80 | ND3_P | PERp15 |
| B81 | PRSNT2 | PRSNT2# | A81 | ND3_N | PERn15 |
| B82 | BL3 | reserved | A82 | GND | GND |

## Signals

| Signal | Contacts | What |
| --- | --- | --- |
| +12V | 5 | switched +12 V on PCI Express's own five contacts |
| +12VH | 8 | the same switched +12 V on eight more contacts, for radio amplifiers and other heavy cards. **A card must not join its +12VH fingers to its +12V fingers**: in a PC that would put the PC's 12 V on the PC's own receiver inputs. A card takes 12 V from one group or the other, or joins them through diodes |
| +5V | 4 | switched +5 V |
| +3V3 | 3 | switched +3.3 V (the PC supply's) |
| -12V | 2 | switched -12 V |
| +3V3_AON | 1 | the ID chip's supply, on before anything else |
| GND | 68 | ground |
| SCL, SDA | 2 | the slot's own piece of the service bus: the ID chip at 0x50 and the card's own parts |
| PRSNT1, PRSNT2 | 5 | presence |
| RSTn | 1 | reset, low at power-on, from the slot manager |
| INTn | 1 | interrupt to the board FPGA, open drain |
| TX, RX | 4 | one transceiver lane (TX is the main board's transmitter, coupled through 100 nF on the main board). **Wired on slots 1, 2, 3, 4, 5, 6, 7 only**: the board FPGA has eight lanes, and the M.2 drive, SATA and the two compute sockets take four |
| REFCLK | 2 | the lane's reference clock from the main board; **no clock generator is drawn yet** |
| LNK_M2C_CK, LNK_M2C_D, LNK_C2M_CK, LNK_C2M_D | 8 | the Wishbone packet link: a clock and a data pair each way, LVDS, in 2.5 V banks of the board FPGA; the card's clock comes in on a clock-capable pair |
| DL0 to DL4 | 10 | 5 direct pairs straight to the board FPGA, with no packet framing in the way: each is one LVDS pair or two single lines |
| REF10 | 2 | the 10 MHz reference, LVDS, to every slot; **not driven yet: no oscillator or fan-out is drawn** |
| SYNC | 2 | the time-base sync pulse, LVDS, to every slot; **not driven yet** |
| AN0, AN1 | 4 | two analog pairs bused across all seven slots, for one card to hand a signal to another |
| AN2 | 2 | the case's front headphone jack, left on P and right on N (the front audio header), on all slots |
| AN3 | 2 | the case's front microphone jack, left on P and right on N, on all slots |
| NU0 to NU3 | 8 | four pairs to the next slot up (slot n's NU pairs are slot n+1's ND pairs), for two neighbouring cards to talk with nothing in between. Not connected on slot 7, which has no slot above it |
| ND0 to ND3 | 8 | four pairs to the next slot down. Not connected on slot 1 |
| BL0 to BL9, BLP | 12 | twelve spare lines bused across all seven slots (ten single lines and one pair), for triggers and whatever cards agree between themselves. Nothing on the main board drives, terminates or protects them. BL0 to BL4 are on contacts PCI Express reserves and BL5 to BL9 on its JTAG contacts |

## Contacts of each kind, per slot

| Kind | Contacts | |
| --- | --- | --- |
| Supplies | 22 | +12 V 5, +12VH 8, +5 V 4, +3.3 V 3, -12 V 2 |
| Ground | 68 |  |
| Packet link | 8 | four pairs |
| Transceiver lane and its reference clock | 6 | three pairs; the lane is wired on every slot (1 to 3 to the first FPGA, 4 to 7 to the second); **no lane reference clock source is drawn, so each REFCLK pair is a label only** |
| 10 MHz reference and sync pulse | 4 | two pairs |
| Service: bus, presence, reset, interrupt, ID supply | 10 |  |
| Analog pairs | 8 | four pairs |
| Direct lines to the board FPGA | 10 | 5 pairs |
| Lines to the neighbouring slots | 16 | four pairs up, four pairs down; the outer eight are not connected on slots 1 and 7 |
| Bused spare lines | 12 | ten single lines and one pair |
| all | 164 | none reserved |

Every contact has a use. The contacts left after supplies, grounds, the link, the lane, the clocks, service
and the analog pairs number 38. The board FPGA has pins for 10 of them a slot (see below), so the other 28 are
16 lines to the neighbouring slots and 12 bused spare lines.


**The direct lines run at 2.5 V.** A supply chosen by each card is not practical: the board FPGA's banks are
shared (three 2.5 V banks carry all seven slots' links and direct lines), so one card's choice would be every
card's. A card uses them as LVDS_25 pairs or as LVCMOS25 lines from a 2.5 V bank of its own FPGA; a 3.3 V
part may listen to them but must not drive them.

**Why 5 pairs.** The board FPGA has 300 I/O pins. The bus bridge, configuration, the service lines and the
link to the module take 87; storage, HDMI out, USB, the compute sockets and the M.2 drive take 71. Each slot
takes 8 for the packet link, 1 for the interrupt and 10 for the direct pairs: 19 a slot, 133 for seven. That
leaves 9 pins: eight in 2.5 V banks and one in a 3.3 V bank. Six pairs a slot would need 14 more than there are. Five of the eight are held for the main-board audio codec, which is not drawn yet; without that, one more single line a slot would fit. The pins that the two 5 V parallel buses would have
used were the Zynq module's, not the board FPGA's, so dropping them frees 68 module pins, which are still free.

## Current per slot

Contact rating taken as 1.1 A (the PCI Express figure as remembered; **not read from the connector's
drawing**). The limit is what the main board's switch is set to.

| Rail | Contacts | Contacts x rating | Limit set per slot | By |
| --- | --- | --- | --- | --- |
| +12V | 5 | 5.5 A | 5.00 A | TPS259474L, 665 ohm on ILM; one switch for +12V and +12VH together |
| +12VH | 8 | 8.8 A | 5.00 A | the same switch |
| +5V | 4 | 4.4 A | 3.00 A | TPS259474L, 1k1 |
| +3V3 | 3 | 3.3 A | 3.00 A | TPS259474L, 1k1 |
| -12V | 2 | 2.2 A | 0.50 A | 0.5 A resettable fuse; a PC supply gives about 0.3 A of -12 V in all |
| +3V3_AON | 1 | 1.1 A | 0.03 A | an expander pin through 100 ohm: the ID chip only |
| GND | 68 | | | |

The slots' +12 V comes from the PC supply's 8-pin 12 V connector through one 15 A fuse, so the seven slots
share 15 A: three slots can run at the full 5 A at once, not seven. +5 V and +3.3 V come from the 24-pin
connector through 15 A fuses that the rest of the board shares. The service controller adds up what the ID
records ask for and must refuse a set of cards that asks for more.


## A PC card in our slot, or our card in a PC

The connector is the PC's own, so a PCI Express card seats in a slot and a Jezebel card seats in a PC.
No offset or blocked key is drawn yet: the protection below is electrical only.

| Case | What happens | Protected? |
| --- | --- | --- |
| PC card in a slot, slot off (the state until an ID record is read) | It gets the ID supply (under 30 mA, on its auxiliary 3.3 V contact), the service bus on its SMBus contacts and a low on PERST#. Nothing else is powered or driven. It has no ID record, so the slot stays off. | Yes, as long as the firmware never turns on a slot without a valid record. That rule is firmware, not hardware. |
| PC card in a slot that firmware turned on anyway | +12 V and +3.3 V arrive on the right contacts. +5 V arrives on its lane 4 and 5 transmit pairs and +12VH on its lane 8 to 11 transmit pairs, which a PCI Express card couples through capacitors; those capacitors are often rated under 12 V. -12 V arrives on two contacts the specification reserves. | No. An x16 card can be damaged; a shorter card has no fingers at lanes 8 to 11 and sees only the +5 V and -12 V contacts. |
| Our card in a PC slot | It gets +12 V (on the five standard contacts only), +3.3 V and the auxiliary 3.3 V where it expects them, and no +5 V, +12VH or -12 V: those contacts are the PC's receive pairs and reserved pins, which supply nothing. The PC's transmitters (small, capacitor coupled) meet the card's LVDS receivers and direct lines; the card's LVDS drivers meet PC receivers terminated to ground. | No supply reaches a signal pin, **provided the card keeps +12VH apart from +12V** as the signal table requires; a card that joins them puts 12 V on the PC's lane 8 to 11 receiver inputs. The LVDS drivers work into the wrong load (a few milliamps). Not tested. |
| The direct lines and the link | They sit on lane 1, 2, 4 to 8 contacts. | The main board leaves them undriven until the card's record says they are used. |

## Card ID record

A 24C02-class I2C EEPROM (256 bytes or more) at address 0x50 on the slot's service bus contacts, powered
from the +3V3_AON contact only. All numbers are low byte first. The record is 64 bytes at offset 0; the
rest of the chip is the card's own.

| Offset | Bytes | Field | Content |
| --- | --- | --- | --- |
| 0 | 4 | magic | the ASCII letters FJBC |
| 4 | 1 | format | 1 |
| 5 | 1 | slot use | bit 0 packet link used, bit 1 transceiver lane used (the card then wants a slot that has one), bit 2 10 MHz reference used, bit 3 sync pulse used |
| 6 | 16 | code name | ASCII, padded with zeros (KIKI, BRANDY and so on) |
| 22 | 2 | revision | major, minor |
| 24 | 8 | serial | unsigned, low byte first |
| 32 | 2 | +12V wanted | milliamps, low byte first; 0 = rail not used and left off |
| 34 | 2 | +5V wanted | milliamps |
| 36 | 2 | +3V3 wanted | milliamps |
| 38 | 2 | -12V wanted | milliamps |
| 40 | 1 | direct pairs used | one bit a pair, DL0 in bit 0; bit 7 set: used as LVDS pairs, clear: as single lines |
| 41 | 1 | analog pairs used | one bit a pair, AN0 in bit 0; bit 4 set: the card drives the pair |
| 42 | 1 | card FPGA | 0 none, 1 XC7A35T-FGG484, 2 LFE5U-25F-BG256, 255 other |
| 43 | 1 | service bus addresses used | count, then that many address bytes from offset 48 |
| 44 | 4 | reserved | zero |
| 48 | 12 | service bus addresses | seven-bit addresses the card answers on its own stretch |
| 60 | 4 | check | CRC-32 of bytes 0 to 59, low byte first |

The service controller turns on only the rails the record asks for, and sets no limit lower than the
switch's fixed one: the wanted milliamps are for its budget and its alarms. Addresses a card may not use
on its service bus contacts, because the main board's own parts answer there: 0x20-0x27, 0x34-0x37, 0x40-0x45, 0x50 (the ID chip itself), 0x57, 0x60, 0x68, 0x74-0x77.

## Mechanical

**All figures in this section are from memory of the ATX and PCI Express specifications and must be checked
against them before any card outline is drawn.**

| Item | Value |
| --- | --- |
| Main board | ATX, 305 x 244 mm |
| Slot pitch | 20.32 mm (0.8 inch), seven positions |
| Bracket | the standard PC full-height bracket, 120 mm long, 18.4 mm wide; the card's component side faces the next lower slot number |
| Card height | at most 111 mm from the bottom of the edge fingers (full height); 68.9 mm for a low-profile card |
| Card length | at most 312 mm (full length); cards should stay under 167 mm (half length) unless they need more |
| Card thickness | 1.57 mm, edge chamfered, hard gold fingers |
| Component height | about 14.5 mm on the component side and 2.7 mm on the back, the single-slot limits |
| Slot positions on the board | not placed yet: the board has no outline drawing |

## Card FPGA

A card that needs more pins than the slot gives carries its own small FPGA and talks to the main board over
the packet link. Parts looked up on 2026-12-11 (a third-party mirror of JLCPCB's list; recheck before ordering):

| Part | Package | JLCPCB | Stock | Price | I/O | Transceivers | Tools |
| --- | --- | --- | --- | --- | --- | --- | --- |
| XC7A35T-2FGG484I | FBGA-484, 1.0 mm | C1521727 | 540 | $32.11 | 250 | 4 GTP | Vivado; open tools exist |
| XC7A35T-2CSG324I | CSPBGA-324, 0.8 mm | C2976031 | 189 | $63.92 | 210 | none | Vivado |
| XC7A35T-2FTG256I | FTBGA-256, 1.0 mm | C1521744 | 132 | $100.36 | 170 | none | Vivado |
| XC7A15T-1FTG256I | FTBGA-256, 1.0 mm | C3278103 | 32 | $60.98 | 170 | none | Vivado |
| XC7A15T-2CSG324I | CSPBGA-324, 0.8 mm | C1551913 | 1 | $39.17 | 210 | none | Vivado |
| XC7A50T-2FGG484I | FCBGA-484, 1.0 mm | C506728 | 180 | $60.87 | 250 | 4 GTP | Vivado |
| XC7A50T-2CSG324I | CSPBGA-324, 0.8 mm | C3277434 | 169 | $72.57 | 210 | none | Vivado |
| XC7A50T-2CSG325I | CSPBGA-325, 0.8 mm | C1521759 | 204 | $219.69 | 150 | 4 GTP | Vivado |
| XC7A50T-1FTG256I | FTBGA-256, 1.0 mm | C3272410 | 126 | $69.35 | 170 | none | Vivado |
| LFE5U-25F-7BG256I | CABGA-256, 0.8 mm | C1550762 | 775 | $24.08 | 197 | none (the LFE5UM parts have them) | open tools (Yosys, nextpnr) or Diamond |
| LFE5U-12F-6BG256I | CABGA-256, 0.8 mm | C1552766 | 1 | $28.20 | 197 | none | as above |
| iCE40HX8K | any | none found | 0 |  |  | none | open tools |
| GW1NR-LV9QN88PC6/I5 | QFN-88 | C5799578 | 64 | $23.30 | about 70 | none | Gowin's own tools |
| GW2A-LV18PG256C8/I7 | PBGA-256, 1.0 mm | C5799574 | 26 | $40.06 | 207 | none | Gowin's own tools; open tools exist |
| GW2AR-LV18QN88C8/I7 | QFN-88 | C380550 | 69 | $43.73 | about 66 | none | as above |

I/O counts and transceiver counts are from memory of the makers' product tables.

**Recommended: XC7A35T-2FGG484I** (C1521727, $32.11, 540 in stock).

- It is the same family as the board FPGA, so the packet link is one design with the same LVDS pins, the same
  serializer primitives and the same bank rules at both ends, built by the same tools.
- It is the cheapest Artix-7 in the list by a wide margin, cheaper than the smaller packages of the same chip.
- It has four transceivers, so a card can use the slot's lane (the network and radio cards will).
- 1.0 mm ball pitch and about 250 I/O: it routes on the same board class as the main board.

Second choice, for a card that needs no lane and wants open tools: LFE5U-25F-7BG256I (C1550762, $24.08, 775
in stock, 0.8 mm pitch). It would be a second link implementation to keep. No iCE40HX8K was found in stock,
and the Gowin parts cost as much as the Artix-7 with less in stock.

