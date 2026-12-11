# Rules for anyone changing fujibench

These are the owner's design rules. They are binding for every change, human or automated.

## The simulator is a graph of independent blocks

- There is no core. There are only objects (blocks) and the cables between them. The shared
  code that defines ports and links (now `src/core/`, to be renamed `src/graph/`) holds no device,
  no machine and no state of any device. Each computer lives in its own block folder like every
  other device.

- There is no central machine state. Every device has its own state, the computers included.
- Parts do not belong to a computer. Every chip (CPU, ANTIC, GTIA, POKEY, PIA, RAM, ROM, VIC-II,
  SID, CIA and so on) is a block with its own state and its real pins as ports. A computer is a
  hierarchical block: its board, which is only the wiring (nets) between chip blocks and its
  connectors, as a GNU Radio hierarchical block is a graph of smaller blocks.
- Interfaces between blocks are defined once and shared: a port family names the pins and
  signals of one kind of connection (a 6502 bus, SIO, a cartridge slot, an Apple II slot,
  composite video). A cable joins two ports of the same interface only; a link between
  different interfaces is refused.
- To join two different interfaces, you build a board that does it: an adapter block
  with the proper interface on each side (a level shifter, a null modem, an SIO-to-RS-232
  box, a video converter), built from real parts (logic chips, a microcontroller, an FPGA) and
  simulated like any other board. Nothing converts between interfaces by magic. Adapters are ordinary blocks; users make their own from a circuit,
  a script or a board file, as docs/bench-interface.md describes.
- Every device is its own block, in its own folder under `src/blocks/<name>/`, and sees only
  the port and link code and the chip models it is built from.
- Blocks meet only through ports and links (cables), as in GNU Radio. Only signals cross a link:
  pin levels, video, audio. A block never calls into another block, holds a pointer to another
  block, or reads another block's state.
- Every block has its own parameters (model, standard, memory size, switch settings and so on),
  set on that block, as a GNU Radio block has. Nothing global configures a device.
- No block contains another device. A computer block holds the computer only; drives, FujiNet,
  cartridges, controllers, displays and instruments are separate blocks cabled to its connectors.
- Converting a device means moving it out into its own block. It never means adding ports,
  pointers or state for that device to an existing computer or bench structure.
- Every object on the bench is a block, and every connection between objects is a link. The
  graph audit (`graph_audit`) checks this, and tests fail when it finds a fault.
- Unplugging a cable must cut what it carried, with nothing else keeping the device working.

## Behavior

- Hardware behaves like real hardware on both sides, with no shortcuts.
- Something miswired, unpowered or mismatched shows the real symptom. Nothing is fixed
  automatically, blocked or explained with a warning.
- No workarounds without the owner's approval: no compatibility wrappers kept to avoid fixing
  callers, no shortcut paths around the block system, no relaxed tests, no invented data.
  A faithful translation of output in a test, or a difference the specification documents, is
  not a workaround.

## Interface

- The page in `ui/` over the WebAssembly build of the blocks (`src/webcore/`, to be renamed) is the only interface, on the
  web and in the desktop app (`desktop/`, the same page in a window). The command-line program
  exists for tests and tools only.
- The interface is specified in `docs/bench-interface.md`.

## Looks

- Never invent colors or themes. Board pictures use the bench's board themes in
  `data/board-themes.json` (default "Fujibench Dark"; `tools/render_board.py`), and the interface
  uses `ui/app/theme.css`. A new look needs the owner's pick first.

## Repository

- Work on `master` only: no branches or worktrees.
- ROM and firmware images never go into the repository or the website; they load from a file.
