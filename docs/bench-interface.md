# The bench interface

This is the specification the bench's interface is built to. It records decisions, not the
current state of the program: where the program differs, the program is behind.

## The model: a flowgraph

The bench is a canvas in the manner of a signal flowgraph editor. Everything on it is a block.
Blocks have ports. Cables join ports. Nothing else exists.

- Every object is a block that can be placed and moved anywhere on the desk: computers, drives,
  network adapters, cartridges, televisions, joysticks, power supplies and instruments alike.
  Nothing is docked, and no object has a fixed home.
- A block's ports are visible on its edges and labeled as the jacks they are.
- A cable is made by dragging from one port to another, and removed the same way a real one is:
  by pulling it. Cables are colored by kind (video, serial bus, power, controller, probe).
- Nothing is cabled automatically. A miswired or unpowered bench shows the real symptom: no
  correction, no block on the action, no warning text.
- The layout of a bench (blocks, positions, sizes, cables) is saved and restored.

## The palette

The palette is a slim strip of colored icons, one per kind of block, and nothing else: no
headings, no text labels, no buttons, no settings. The name of a part appears on hover.

- It stacks vertically on a side edge of the desk and horizontally on the top or bottom edge.
- Pressing an icon and dragging onto the desk creates that block where it is dropped.
- Icons are colored by family so kinds read apart at a glance: computers, storage and network
  devices, displays, controllers, power, instruments.

## The toolbar

One short row holding only actions on the bench as a whole: run/stop, reset, pause, speed,
fit view, help. An action that concerns one block is on that block. Adding a block is the
palette. Crowding is fixed by removing controls, never by wrapping or shrinking them.

## Blocks

- A block is a closed box by default: a compact titled shape with its ports. A closed box runs
  in emulation, at full speed.
- A box can be opened. An opened box shows the live circuit board and runs at pin level, and
  gives access to that machine's schematic, service manual and parts. Faults and repairs belong
  to the opened box.
- Controls that exist on the real device are on the block's face, where the device has them. A
  television's knobs and switches are on its cabinet, and its jacks are its ports. A computer's
  console keys are on the computer.
- Each block has one small menu on its title strip for its own actions (load a file, choose an
  image, remove).

## Instruments

Instruments are blocks, as sinks are in a flowgraph. There is no fixed side column and no
instrument panel attached to the window.

| Instrument | As a block |
| --- | --- |
| Oscilloscope | A probe port; the trace, time base and trigger on its face |
| Logic analyzer | Several probe ports; the timing diagram on its face |
| Chip inspector | Attached to a machine; registers and the instruction stream on its face |
| Bus monitor | Sits on a serial bus cable and lists the traffic |
| Bench power supply | Feeds a machine; volts and current drawn on its face |
| Speaker | A sink for an audio output |

- An instrument is connected by dragging its probe or cable to a port, or to a pin of an opened
  box.
- An instrument draws its display on its own face. Resizing the block resizes the display.
  Nothing opens in a separate window.
- Figures about the program itself (frame rate, percent of real time) are a quiet status line
  along the bottom edge of the desk. The frame rate is shown twice: the computer's video frames a
  second (60 NTSC, 50 PAL) and the display refreshes a second that drew the screens.
- A television's screen is redrawn at every refresh of the display, however fast the display
  runs, showing the picture as the set's beam has painted it by that moment: rows the beam has
  already repainted in this field show the new field, the rest still show the one before. The
  computer is run in step with the display, for exactly the time between two refreshes, so the
  beam moves on evenly. The pixels are the set's own, unchanged: no filter or effect is added.

## Signal processing blocks

A library of basic signal blocks, as a flowgraph editor has, for any sampled line on the bench
(audio, composite video, RF, supply voltage, a probed pin). They have their own color family in the
palette and cable like any other block.

| Group | Blocks |
| --- | --- |
| Sources | Signal generator (sine, square, triangle, saw, pulse), noise (white, pink), constant, file playback |
| Math | Gain, add, subtract, multiply, invert, offset, absolute value, clip, comparator |
| Filters | Low-pass, high-pass, band-pass, band-stop, single pole, moving average |
| Time | Delay, sample and hold, resample |
| RF | Mixer, oscillator, AM and FM modulator and demodulator, attenuator |
| Routing | Splitter, selector, switch |
| Sinks and views | Oscilloscope, spectrum, waterfall, meter, audio out, file record |

- A block's parameters are on its face and can be changed while the bench runs.
- Uses: listen to POKEY through a filter, look at the composite signal's spectrum, add noise or
  attenuation between the RF jack and the set, record the SIO line to a file, play a recorded tape
  signal into the cassette input.

## Script blocks

People can write their own blocks as scripts, the way a flowgraph editor has a block whose
behavior is user code. A script block sits on the desk like any other, declares its own ports,
and is cabled like any other.

- A script declares ports by name, family and direction, and then reads its inputs and drives
  its outputs: digital pins and buses at pin level, and sampled signals (video, audio, supply
  voltage) as streams of values.
- Uses: a custom peripheral on a controller or serial port, a test fixture that types keys and
  checks the screen, a logger of bus traffic, a filter or distortion on a video or audio line
  (a worn cable, a weak RF signal), a fault injected on a chosen net at a chosen moment.
- A script block obeys the same rules as every block: it gets only what its cables carry, and a
  miswired script shows the real symptom.
- Scripts are saved with the bench, so a recipe can include them.
- Open: the language. Proposal: Lua, embedded in the simulator core, so the same script runs in
  the desktop program and in the browser, with a step budget so a runaway script cannot hang the
  bench.

## Circuit blocks

People can draw their own circuit and cable it to a port: a circuit block holds a schematic and is
solved by a circuit simulator, so the bench runs real analog behavior on the far side of a plug
(a paddle's potentiometer and capacitor, a light pen, an audio filter on the sound line, a video
buffer, a homemade interface on the parallel bus).

- The block's ports are the schematic's connector pins. Where a cable meets digital pins on the
  other side, the boundary turns voltages into logic levels with the real input thresholds and
  drives the circuit with the real output levels and strengths.
- The schematic is drawn in the opened block (the same schematic look as the bench's own boards)
  or loaded from a file.
- The circuit is solved in time steps alongside the machine. A circuit that cannot keep up slows
  the bench rather than being simplified; the status line shows the rate.
- Saved with the bench, so recipes can include circuits.
- Open: which solver. Proposal: a SPICE-compatible engine built into the core for both the
  desktop program and the browser, with the existing pin-level simulator's net model at the
  boundary.

## Recipes

A recipe is a ready-made bench: a saved set of blocks, positions and cables that loads in one
step, so a person can start from a working setup instead of an empty desk. Recipes are ordinary
saved benches; anything built from one can be changed and saved as a new one.

- The first screen of an empty bench offers the recipes as cards, each with a picture of the
  bench and one line on what it is for. Choosing one replaces the desk.
- The recipe panel closes with the X in its header, Esc, or a click on the desk outside it; the
  toolbar's Recipes button opens it again. A "Don't open at start" box in the panel, remembered in
  the browser, makes the page start on the empty desk with the panel closed.
- A recipe is complete and wired: every block it needs, every cable plugged in, powered on.
  Opening one shows a running machine within seconds.
- Recipes are named for what a person wants to do, each with one line on what it holds, and
  listed with the most inviting first:
  - Write programs in FujiOS: 130XE, FujiOS cartridge and a TV
  - Type BASIC on an Atari 800: 800, BASIC cartridge and a TV
  - Boot a disk: 800XL, 810 drive and a TV
  - Try the 130XE's extra memory: 130XE (128K) and a TV
  - Get online with FujiNet: 800XL, FujiNet and a TV
  - An Apple II Plus with a Disk II: Apple II Plus, Disk II and a monitor
  - Put an Apple II Plus on FujiNet: Apple II Plus and the Apple FujiNet
  - Fix a broken 800XL: an 800XL with a fault to find, a TV and an oscilloscope
  - Measure signals: 800XL, TV, oscilloscope, chip inspector and bench power supply
- People can save their own benches as recipes and share them as a file or a link.
- The recipe list is a filterable table, not a fixed grid of cards: filter by maker, machine,
  devices on the bench (drive, FujiNet, instruments) and purpose (play, program, learn, repair),
  with a search box. A filter chip is offered only when it picks out at least three recipes and
  not all of them. Each row shows its picture.
- A recipe exists in each video standard the real machine was sold in (NTSC, PAL, and later
  SECAM), since the machines differ inside (chips, clock) as well as in the picture. Each standard
  is its own file, named `<recipe>-ntsc.json`, `<recipe>-pal.json`, but the table shows the recipe
  once, with the standard picked on its row; loading the row loads the file of the picked
  standard. A standard the web bench cannot build yet is shown but cannot be picked, with the
  reason on it.

## Look

One theme, applied everywhere: one typeface family for interface text and one for readouts, a
fixed spacing grid, one corner radius, few colors and each with a meaning. Empty desk is part of
the design. The name on screen is fujibench.
