# FujiNet for the Commodore serial bus, rev 0.1

Every file here is generated. Do not edit them by hand.

    python3 tools/make_fujinet_c64.py sch hardware/fujinet-c64/fujinet-c64.kicad_sch
    python3 tools/make_fujinet_c64.py pcb hardware/fujinet-c64/fujinet-c64.kicad_pcb

The board is the FujiApple DevKit IDC-20 v1.0 with the Apple connector replaced by two DIN-6
serial bus sockets. See the generator's header for what was kept and what changed.

## Routing

The new connections were routed by Freerouting 2.6.0, and `fujinet-c64.ses` is its session file:

    python3 tools/route_fujinet_c64.py --jar freerouting-2.6.0.jar

The router started from the placed board with the base board's copper fixed. Track widths come
from the net classes:

| Class | Nets | Width |
| --- | --- | --- |
| Power | +5V, +3V3, CASS_5V | 0.5 mm |
| Bus | IEC_ATN, IEC_CLK, IEC_DATA, IEC_SRQ, IEC_RESET | 0.3 mm, 0.25 mm clearance |
| Default | everything else | 0.25 mm |

`make_fujinet_c64.py pcb` reads the session back, so rebuilding the board does not need Java.
It also adds the rest of the board:

- ground pours on both sides;
- ground stitching vias on a 4 mm grid, wherever one fits;
- the fab files in `fab/`.

## Accepted DRC errors: parts under the plug-in module

The ESP32-DevKitC-VE (U4) plugs into two 8.5 mm female header strips. Its courtyard covers the
whole module, so DRC reports 16 errors for parts on our board underneath it:

- 14 courtyard overlaps between U4 and R3-R8, R13-R16, C1, U1, U2 and P1;
- 2 cases of P1's locating pegs (NPTH) inside U4's courtyard.

The owner accepted these errors on 2026-12-11. The rules are not suppressed or excluded, and the
module's footprint is not edited.

The module's board sits 8.5 mm above ours on the headers. With the module's male header spacer
(about 2.5 mm) it sits about 11 mm above ours, so the 8.5 mm figure is the floor. Parts underneath:

| Part | Max height | Clearance to 8.5 mm |
| --- | --- | --- |
| C1, tantalum 3528-21 (TAJB476K010RNJ) | 2.1 mm | 6.4 mm |
| P1, push-push micro SD socket | about 1.9 mm (typical; the ST-TF-003A drawing was not found) | about 6.6 mm |
| U1, U2, TSSOP-14 | 1.2 mm | 7.3 mm |
| R3-R8, R13-R16, 0805 | about 0.6 mm | 7.9 mm |

The base board has the same overlaps. KiCad's DRC on the base board's own files reports U4
against C1, R3-R8, R13-R16, U1, U2, U3, P1 and the Apple connector J1. It does not report P1's
pegs because the base project sets `npth_inside_courtyard` to ignore. This project keeps that
rule at its default.

## Parts and assembly

`fab/` holds the files for JLCPCB:

- Gerbers and drill file, with their dates removed so a rebuild gives the same bytes;
- `fujinet-c64-bom.csv` and `fujinet-c64-cpl.csv` in JLCPCB's format, for the parts JLCPCB fits;
- `fujinet-c64-hand-assembled.csv`, for the parts fitted by hand.

LCSC numbers and stock were read from JLCPCB's public parts search on 2026-12-11. Each part
carries them in its LCSC, MPN and "LCSC status" fields.

- D3 is an SS14 (JLCPCB basic part) in place of the B140-E3.
- Fitted by hand:
  - the LEDs, whose height is set against the case lid;
  - the module's header strips;
  - the DIN sockets: the only stocked one has a different hole pattern from this footprint;
  - the micro SD socket: the ST-TF-003A is not stocked, and no stocked socket is confirmed to fit.
- The placement rotations are KiCad's. Check them in JLCPCB's placement preview before ordering.
