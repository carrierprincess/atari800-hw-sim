"""Jezebel sheet: telephone line and modem (the Princess circuit on the main board).

The circuit is not redrawn here. This module loads tools/make_princess.py by path, runs its three sheet
functions and places the same parts with the same values on one main-board sheet, with new references
(14000 + the Princess number) and the nets prefixed MDM_. Path A (the discrete line interface with the
ES8388 codec for a software modem) is fitted; path B (the Skyworks ISOmodem and its Si3018 line side) keeps
its parts drawn and not fitted, exactly as Princess has them. The module's host header is not placed: its
lines go to the second FPGA, and its I2C pair to the service bus.
"""
import importlib.util, os

KEY = "modem"
TITLE = "Telephone line and modem"
BOARD = "main"

_HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("jezebel_princess", os.path.join(_HERE, "..", "make_princess.py"))
_P = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(_P)
if not _P.PARTS: _P.line(); _P.iso(); _P.board()

_KEEP = {"GND": "GND", "+5V": "+5V", "I2C_SDA": "SVC_SDA", "I2C_SCL": "SVC_SCL", None: None}
def _net(n): return _KEEP[n] if n in _KEEP else "MDM_" + n
def _ref(r):
    i = 0
    while i < len(r) and not r[i].isdigit(): i += 1
    return "%s%d" % (r[:i], 14000 + int(r[i:] or 0))

# the host header: the part whose nets are the header's lines
_HEADER = next(p[1] for p in _P.PARTS if sum(1 for v in p[5].values() if v in _P.HEADER) >= 20)
_HOST = [h for h in _P.HEADER if h not in ("+5V", "+3V3", "GND", "I2C_SDA", "I2C_SCL")]
_OUT = ("UART_TXD", "UART_RTS_N", "UART_DTR_N", "MODEM_RESET_N", "PATH_SEL", "OFFHOOK", "CID_PDWN", "I2S_MCLK", "I2S_BCLK", "I2S_LRCK", "I2S_SDIN")
_seen = []
FPGA_SIGNALS = [("MDM_" + h, "3V3", "out" if h in _OUT else "in", _P.HEADER_NOTE.get(h, "")) for h in _HOST if not (h in _seen or _seen.append(h))]
SOM_SIGNALS = []
SVC_SIGNALS = [("SVC_SDA", "codec control and the circuit's ID memory"), ("SVC_SCL", "codec control and the circuit's ID memory")]
LCSC = {k: v for k, v in _P.LCSC.items()}
UNCONFIRMED = dict(_P.UNCONFIRMED)
NOT_FITTED = [_ref(r) for r in sorted(_P.DNF)]
POWER_FLAGS = []
RAILS = {"+5V": 0.3}
BARRIER = [_ref(r) for r in _P.BARRIER]
LINE_SIDE = sorted(_ref(r) for r, side in _P.SIDE.items() if side == "line")
README = [
    "The Princess circuit (`tools/make_princess.py`, `hardware/princess/`) placed on the main board part for part, references "
    "14000 + the Princess number, nets prefixed `MDM_`. Both paths sit behind the relay as on Princess: path A, the discrete line "
    "interface with the ES8388 codec for a software modem, is fitted; path B, the Skyworks ISOmodem with its Si3018 line side, is "
    "drawn and **not fitted** (%d parts). The RJ11 jack is J14001." % len(NOT_FITTED),
    "**Host side.** Princess's header is not placed. Its %d lines go to the second FPGA (Cleo) as `MDM_...`; the I2C pair (codec "
    "control and the ID memory at 0x50) is on the service bus, on the stretch shared with the Sound sheet." % len(FPGA_SIGNALS),
    "**Isolation barrier.** The telephone side is its own net group: every net touched only by the line-side parts (%d of them) "
    "is telephone-line potential, and only %s bridge to the board side (the transformer, the optocouplers, the relay and the "
    "ISOmodem's isolation capacitors). Nothing else may cross. Creepage and clearance across the barrier are to be held at "
    "layout. **The figure is not stated here**: Princess's README does not record the distance AN93 gives, and AN93 was not "
    "re-read in this pass; take it from Skyworks AN93's layout guidelines before layout, with the safety standard the product "
    "is to meet." % (len(LINE_SIDE), ", ".join(BARRIER)),
    "Everything Princess lists as estimated or unverified (path A values, the relay and caller ID chip pins from memory, the "
    "unread ES8388 data sheet) applies unchanged; see `hardware/princess/README.md`.",
]

def build(g):
    for sheet, ref, sym, value, fp, pins, bom in _P.PARTS:
        if ref == _HEADER: continue
        if sym.startswith(_P.NAME + ":"):
            name = sym.split(":", 1)[1]
            if "MDM_" + name not in g.BOX: g.BOX["MDM_" + name] = _rename(_P.BOX[name], name, "MDM_" + name, g.Q)
            sym = g.NAME + ":MDM_" + name
        g.part(KEY, _ref(ref), sym, value, fp, {k: _net(v) for k, v in pins.items()}, bom)

def _rename(x, old, new, Q):
    """Princess's symbol with the new name, its quoted strings turned into this generator's own quoted type."""
    if isinstance(x, list): return [_rename(y, old, new, Q) for y in x]
    quoted = type(x).__name__ == "Q"
    if isinstance(x, str) and (x == old or x.startswith(old + "_")): x = new + x[len(old):]
    return Q(x) if quoted else str(x)
