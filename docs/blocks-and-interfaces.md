# Blocks and interfaces

A design note: how the chips become blocks, how a board becomes a hierarchical block, how
different interfaces are joined (adapters), and which interfaces (port families) the Atari and Apple benches
need. It is a proposal to be approved before the code changes. The rules it follows are in
`AGENTS.md`.

## Where things stand

- `src/graph/` (to be renamed `src/graph/`) has blocks, ports, links and the graph. A port is a
  set of pins (`PORT_WIRES`, each pin a `drive_t`: a level and a strength), a sampled signal
  (`PORT_SIGNAL`) or a slot for media (`PORT_MEDIA`). A link joins two ports.
- Inside a computer, `net_sim` solves one board: every chip is a part with a pin spec and an
  `eval` function (`ic_models*.c`), the board table (`*_board_data.c`, generated from the board
  file) says which pin is on which net, and the solver resolves each net from the drives on it,
  with strengths, contention, open pins and floating inputs. Faults are on pins, parts and nets.
- The fast path runs the same chip models (`antic.c`, `gtia.c`, `pokey.c`, `pia6520.c`, the
  6502) against a memory map while nothing is faulted, and drops to the net solver the moment
  something is.
- The chips' state lives inside `atari800_t`, which also holds the 810, the VBXE board, the
  instruments and more. That is what has to come apart.

## A chip is a block

A chip block is the existing chip model behind one port: its package.

- Port: `PINS`, a wire port with one pin per package pin, family `dip-40`, `dip-28`, `plcc-44`
  and so on, with the pin names from the chip's pin spec (`ic_type.pins`).
- State: the model's own state (`antic_t`, `pokey_t`, a 4164's cells, a ROM's image) is owned
  by the block, not by any machine. Parameters are the block's: a ROM's image file, a PAL or
  NTSC part number, a DRAM's size.
- Behavior: `settle` is today's `eval` (outputs from inputs, no time passing), `step` is today's
  clocked `commit`. The block never sees a net, only its pins.
- The chip models move to `src/chips/`; a chip block under `src/blocks/chips/` wraps each one.
  Discrete parts (resistors, capacitors, the 555, the LM358, crystals) are blocks the same way,
  with two or more pins.

## A board is a hierarchical block

A board block is what GNU Radio calls a hierarchical block: a container of chip blocks, and the
nets between them, and its own connectors as its ports.

- A net is a link with more than two ends: a list of (port, pin) pairs. Today's links are the
  two-ended case of it. The graph gets one new link kind, `LINK_NET`, and a pin-to-pin jumper
  is a net with two ends.
- The board table (`*_board_data.c`) is the board's netlist, unchanged: each pad is (part, pin,
  net). Loading a board makes one chip block per part and one net link per net. A connector
  (J1, the cartridge slot, the SIO jack) is not a chip: its pins are the board block's own
  outer port, joined to the inner nets.
- A computer is a board block with its connectors as ports: the 800XL is the 800XL board
  block. The 800 is the motherboard block with its card slots as ports, and the CPU, ROM and RAM
  cards are board blocks plugged into them.
- Faults become graph operations: a lifted pin takes that (port, pin) out of its net; a pulled
  chip is its block taken off the board; a cut trace splits a net; a short joins two nets.
  Nothing else exists for a fault to hide in.

### Keeping the speed

Stepping every chip as its own scheduled block, with a graph carry between each, would be far
too slow for a machine that must run 1.79 million cycles a second. The block structure is the
model; it is compiled for running:

- When a board block is built or changed (a fault, a chip pulled, a cable moved inside it), it
  compiles its children and nets into one `net_sim`: the same solver as today, with each part's
  `eval` pointing at the child block's model and its state. The solver's net union-find and
  dirty-pin propagation stay as they are. The board block is then stepped by the graph as one
  block, at the speed it has now.
- The fast path stays a property of the board block: while none of its nets or children is
  faulted, the board block runs its chip blocks' models directly against the memory map the
  netlist describes, exactly as now, and its connectors' ports are served the same way the
  cartridge slot and SIO jack are now (pins learned through the port, not assumed).
- Graph scheduling between boards stays as it is: each top-level block steps on its own clock,
  links carry between steps, tight links settle both ends in the same cycle.

So the hierarchy costs nothing at run time: it changes who owns the state and what a fault is,
not the inner loop.

One graph step runs every block on the bench, each at its own clock. The web build does not
do that yet: `wc_run` and `wc_run_cycles` in `src/web/web.c` call `atari800_run` or
`apple2_run` for whichever computer is on the bench. That machine-specific stepping is a stopgap.
The target is a single graph step that runs every block, computers included, with no code in the
web build that knows which machine is on the bench.

### Opening the box

The opened box of a board block shows its children: each chip block at its place from the
board file, with its pins, and each net drawn as the copper the board file has. Clicking a chip
opens that chip block (its registers, its memory as a hex view, its datasheet); clicking a pin
probes it. An instrument's probe is a link from the instrument's port to that (block, pin), so
probing is an ordinary link too. The page reads all of this through the web API: the list of a
block's children, their places and the nets' states.

## Links join one interface only

A cable joins two ports of the same interface (family), as now: `link_refusal` refuses a plug
that does not fit, a joined pair of inputs, and a second plug in a socket that holds one. A
pin-to-pin jumper is a net inside a board block, never a cable between two blocks of different
interfaces.

### Signals on pins

A video or audio signal is a voltage on a pin over time. Inside a board block the video
amplifier's output pin carries samples in volts as well as its `drive_t`, and the connector
(the monitor jack, the RF jack) is a port of a video family whose pins carry those samples: the
same reader interface as today's video jack (`links/video.h`). A video port links only to a
video port of its family; a TV's input never joins a digital pin directly.

## Adapter blocks

The only way to join two different interfaces is an adapter:
a board with the right interface on each side, as a person would build one (a level shifter, a
null modem, a video converter). An adapter is an ordinary block. A person can make one:

- from a board file (a KiCad board with its connectors marked as the block's ports), loaded as a
  hierarchical block like the computers' boards;
- from a circuit (a circuit block, solved by the circuit simulator; see `bench-interface.md`);
- from a script (a script block that reads one side's pins and drives the other's).

### Worked example: SIO to RS-232

The Atari 850 interface puts RS-232 ports on the SIO bus. An adapter that joins the SIO bus to
a modem's RS-232 port, at its simplest:

- Ports: `SIO` (13 pins, family `atari-sio`) and `RS232` (9 pins, family `rs232-db9`).
- Inside: a MAX232 level shifter chip block, a small microcontroller chip block running the 850's
  SIO handler (answering device R1:, as the 850's 6507 does), and the nets between them:
  - SIO pin 5 (DATA OUT, from the computer) to the controller's receive pin;
  - the controller's transmit pin to an open-collector buffer onto SIO pin 3 (DATA IN);
  - SIO pin 7 (COMMAND) to a controller input; SIO pins 4 and 6 to ground;
  - the controller's UART to the MAX232's TTL side; the MAX232's RS-232 side (+-10 V from its
    charge pumps) to `RS232` pins 2 (RXD), 3 (TXD), 5 (GND), and the handshake lines to 7 and 8.
- Powered from SIO pin 10 (+5 V/READY) as a small SIO device can be: with the computer off, the
  adapter is dead, and the modem sees no carrier.

A modem's RS-232 port does not plug into the computer's SIO jack: the bench refuses that cable,
as the connectors would. The adapter is the only way to join them.

## Interfaces

Each family is defined once in `src/links/<family>.h` (pin numbers and names), and a cable
joins two ports of the same family only.

Atari:

| Family | Pins | Where |
| --- | --- | --- |
| `atari-sio` | 13 | computer SIO jack; 810, 1050, FujiNet, 850 jacks |
| `atari-cart` | 30 | cartridge slot and edge (800 left and right, XL, XE) |
| `atari-pbi` | 50 | 800XL parallel bus |
| `atari-eci` | 14 | 130XE expansion beside the cartridge slot |
| `atari-controller` | 9 | controller jacks, joysticks, paddles |
| `atari-monitor-din5` | 5 | monitor jack: luminance, ground, audio, composite, chroma |
| `tv-rf` | 2 | RF out on a coax: center and shield |
| `dc-power-xl` | 4 | 800XL/130XE 5 V DC power DIN |
| `ac-power-800` | 3 | 800/400 9 V AC power jack |
| `atari800-card` | per slot | the 800's CPU, ROM and RAM card slots |
| `d810-internal` | per connector | the 810's side, rear and analog board connectors |
| `vbxe-socket` | 40 | the GTIA socket VBXE 2.1 plugs into, and its flying leads |

Apple II:

| Family | Pins | Where |
| --- | --- | --- |
| `apple-slot` | 50 | the seven peripheral slots |
| `apple-disk-20` | 20 | Disk II card's drive headers, FujiApple J1 |
| `apple-game-io` | 16 | the game I/O socket (paddles, buttons, annunciators) |
| `apple-power` | 6 | the power supply's plug to the main board |
| `composite-video` | 2 | the RCA video out |
| `cassette-audio` | 2 | cassette in and out |

Shared: `dip-N` and other packages for chips; `probe` (1 pin and ground) for instruments;
`audio-line` (2) for audio; `rs232-db9` and `rs232-db25` for serial adapters; `usb-power` (2)
for a USB lead.
