# fujibench

**Open up a 1979 Atari 800, a 1983 Atari 800XL or a 1985 Atari 130XE. Pull a chip. Watch it break the way the real one does.**

fujibench is three working Atari computers, the 800, the 800XL and the 130XE, built out of their actual circuit boards, with an 810 disk drive and a FujiNet on the serial bus that any of them can use. Every chip, resistor, connector and copper trace from the original schematics is in there, wired exactly as Atari wired it. You can boot them, play with them, and then take them apart: lift a pin, pull a memory chip, kill a power rail, and see what happens on the screen.

**Try it in your browser at [fujibench.com](https://fujibench.com).** The start card sets up a scene in one click: boot from the internet through a FujiNet, call a live bulletin board, load a floppy, type BASIC, break the hardware or watch the video signal.

![The start card: one-click scenes to try](docs/media/start.png)

Nothing is faked. There is no table of "if this chip is missing, show that symptom". The machine runs because the signals travel through the same wires the real one has, so when you break something, the failure comes out of the circuit by itself.

![The simulated Atari running the bundled demo](docs/media/demo.gif)

![The whole bench: toolbar, power supply, CPU card, ROM and RAM cards, motherboard, 810 drive and FujiNet boards, with the TV, chip state, controls and oscilloscope](docs/media/bench.gif)

---

## What you can do with it

**Boot a real machine.** The 800 starts into BASIC from its cartridge, or into the Memo Pad with no cartridge; the 800XL has BASIC built in, switched in by its memory controller. Load a floppy disk image, a cartridge, or an Atari program file. The bundled demo, with raster bars, a smooth scroller and POKEY music, runs on the simulated chips, and disk images boot over the simulated disk drive cable.

**Three computers, one bench.** The 800XL is its own board: its SALLY processor and the MMU, 64K of DRAM timed by a tapped delay line and address multiplexers, the OS and BASIC ROMs the MMU switches in and out, and the analog parts around them. The crystal oscillator, the power-on reset timer, the video amplifier and the LM358 sound mixer are worked out from their real component values.

The 130XE is the later board, C070067. FREDDIE replaces the XL's delay line and multiplexers, and a second row of eight 4164s adds 64K more. The extended-memory chip maps any of four 16K banks into `$4000-$7FFF`, separately for the CPU and for ANTIC, from the PIA's port B, using a latched copy of ANTIC's HALT to tell their cycles apart. A 555 one-shot makes the reset, so the 130XE resets when the RESET key is let go, as the real one does.

One toolbar button steps from the 800 to the 800XL to the 130XE, and the disk drive and FujiNet move across with you, diskette and all.

**Walk around the hardware.** Zoom from an overview of the whole bench down to individual chip pins. Every wire shows live whether it's low, high, switching, floating or fighting another chip. Click a chip to read its datasheet, or open it up to watch its logic gates work.

**A real TV on the bench.** The picture is not copied from the video chip. A model television rebuilds it from the board's actual video output: composite sync, luminance, color carrier and burst. That signal goes through the RF modulator, coax and switch box, with noise, cable loss, reflections and fine tuning along the way, and the set decodes it with its own AGC, sync separator, horizontal and vertical oscillators and burst-locked color. Bad sync makes it roll or tear, a weak signal turns to snow, and a broken chroma path kills the color. The TV knobs (vertical and horizontal hold, fine tuning, brightness, contrast, color, tint, cable length and signal level) behave like the real ones. A checkbox switches back to the direct chip picture.

**Watch the chips think.** A Chip State panel shows every chip live while it runs: the 6502's registers and the code it is executing, ANTIC's beam position and display list, GTIA's colors and players, POKEY's four sound channels and the PIA ports. Pin a live card to any of those chips and it follows it on the board.

**Probe it like a technician.** Click any pin and put it on the oscilloscope. One click shows the video signal, color, sound or the TV output.

**Record it on a logic analyzer.** The Logic button opens an analyzer under the bench that records every machine cycle: the address and data bus, reads, writes, ANTIC's DMA cycles and the CPU's opcode fetches, plus up to 16 probed pins, each marked with a flag on the board. It decodes the serial cable as it goes (command frames such as `D1: READ SECTOR 1` with their checksums, the device's ACK and COMPLETE, and data frames) and lists the bus cycle by cycle with the instructions read from the captured bytes. Under the decoded lanes, as in Altirra's trace view, a timeline marks each frame's vertical blank, the CPU's IRQ and NMI lines and its WSYNC waits, and how much of the bus ANTIC is taking. Trigger on a pin changing or on a bus address, then zoom from a third of a second down to single cycles and measure between two cursors. Save VCD writes the recording (bus bits, CPU lines and probes) for PulseView, sigrok or GTKWave. On the fast path each probe is read from the chip that drives it; a pin no chip model covers shows as unknown rather than a guess.

![The logic analyzer caught on a disk boot: the command frame, the drive's ACK, and the bus listing](docs/media/logic.png)

**Break it on purpose.** Lift a chip leg, short a pin to ground, pull a chip out of its socket, unplug one of the plug-in cards, or open the power switch. Then see what a real Atari owner would have seen: lost colors, a snowy picture, less memory, a dead screen. Repair everything with one click.

![Two faults: the color op-amp pulled leaves a black-and-white picture; a lifted monitor ground gives snow](docs/media/faults.png)

**Full speed while the board is healthy.** With nothing broken, the same chip models run straight against the memory map and the machine keeps up with a real Atari. Part of every frame still runs through the full wiring so the oscilloscope and probes stay live. The moment a fault goes in, everything drops back to the wiring. The two paths give the same CPU state, picture and video signal, cycle for cycle. Untick "Fast" to run every cycle through the wiring.

**A disk drive with its own computer inside.** The 810 runs drive firmware on its own 6507 processor, with its 6532 RIOT, 6810 RAM and the 1771 floppy controller, over a modelled spinning disk and stepper-driven head. The firmware was written for this project from the drive's wiring, and was checked command by command against an original 810 run on the same models. You can load an original 2K drive ROM instead, plug the drive in or take it off the cable, and run an empty drive to watch the computer report BOOT ERROR as the real one does. The disk view shows the diskette as the drive sees it: every sector at its real place on its track, the head moving over them, the FM pulses passing under the head, and the bytes of each sector as it is read or written.

**A FujiNet on the serial bus.** The FN32ROV 1.7.1 board plugs into the 810's second SIO jack, or straight into the computer's when the drive is off, with its ESP32 and the 74LS07 buffers that drive the bus. It boots its CONFIG program, lists real TNFS disk servers on the internet, and mounts and boots their disk images and Atari programs. Its network devices N1 to N8 speak TCP, Telnet and HTTP(S) as the FujiNet firmware does, and N1 signals incoming data on the serial cable's PROCEED line, so terminal programs work: the FujiNet BBS client fetches the live list of Atari bulletin boards and dials them. The computer keeps running while the FujiNet waits on the network, as with the real device. In the browser the disk servers and bulletin boards are reached through two small read-only relays on the site, limited to the known FujiNet servers and to the boards on FujiNet's list.

**Real SIO cables.** The 810 and the FujiNet are separate devices with their own boards, the same on either computer. A cable joins each one to the jack before it, and carries each of the 13 lines the way it really runs: the computer drives COMMAND, DATA OUT and MOTOR toward the devices, and the devices pull DATA IN, PROCEED and INTERRUPT low against the computer's own pull-up resistors. Each line is a resistance into the capacitance of the jacks' filter parts and the cable, read off the boards, so a long cable slows the edges the way a real one does. Click a cable to change its length and capacitance, or to add noise, spikes, crosstalk between neighboring wires, contacts that let go, or a bad ground, and watch the bus start to fail.

![The FujiNet's CONFIG listing disk servers, the BBS client's live list of boards, and a board answering](docs/media/fujinet.png)

**Edit memory live.** Click a RAM chip, a ROM, or one of the drive's memories and open a hex editor on it. The bytes update while the machine runs, recent changes light up, and anything you type goes straight into the chip: change the screen, patch the operating system, or rewrite the drive's firmware while it spins.

**Use it to learn repair.** Classic Atari faults show up as they did on the bench decades ago, so you can practice tracking a symptom back to the part that caused it.

---

## What's inside

All seven circuit boards of the original Atari 800 and a plug-in BASIC cartridge, the Atari 800XL main board, and an Atari 810 floppy drive and a FujiNet on the serial bus:

- the main board with the sound, keyboard and joystick chips, the cartridge slots and the video output;
- the power board with its three supply voltages, power switch and TV output;
- the CPU card with the 6502 processor and the ANTIC and GTIA graphics chips;
- the operating system ROM card;
- three 16K memory cards, for 48K in total;
- a BASIC cartridge;
- the Atari 800XL main board (schematic C061852), on the copper of a published remake of the board;
- the Atari 130XE main board (C070067), its parts placed where the real board has them and its copper routed by fujibench;
- an Atari 810 disk drive, running its own firmware on its own chips;
- a FujiNet FN32ROV 1.7.1 network adapter.

The 800 has 167 components on 504 electrical connections and 5,722 copper traces, the 800XL 319 components on 335 connections and 9,616 traces, the 130XE 338 components on 275 connections and 4,055 traces, the 810 82 components and the FujiNet 15, placed from the original Atari schematics and the published FujiNet board files.

It runs on Linux, macOS and Windows, and in a web browser.

---

## Try it

### Build

Linux:

```sh
sudo apt-get install build-essential cmake ninja-build libx11-dev libxi-dev libxcursor-dev libvulkan-dev libasound2-dev libcurl4-openssl-dev
cmake -G Ninja -B build && ninja -C build
```

macOS:

```sh
xcode-select --install
brew install cmake ninja
cmake -G Ninja -B build -DBACKEND=SOKOL_METAL && ninja -C build
```

In a browser (needs the Emscripten SDK):

```sh
emcmake cmake -G Ninja -B build-web && ninja -C build-web
python3 web/serve.py 8800
```

then open `http://127.0.0.1:8800/`.

libcurl is optional: without it the FujiNet's HTTP(S) network device reports an error, and everything else works.

### Run

```sh
./fujibench                         # Atari 800XL with BASIC built in
./fujibench --800                   # Atari 800 with the BASIC cartridge
./fujibench --xe                    # Atari 130XE, 128K
./fujibench --800 --nobasic         # 800 with no cartridge: the Memo Pad
./fujibench carts/fuji_demo.xex     # run the demo
./fujibench disk.atr                # boot a disk image
./fujibench game.rom                # your own cartridge (.rom or .car)
./fujibench program.xex             # your own Atari program
./fujibench --pin A303 --pin A302    # pin live state cards to the 6502 and ANTIC
./fujibench --no-fast               # run every cycle through the wiring
./fujibench --hex A401 --hex 810ROM  # open hex editors on the OS ROM and the drive firmware
./fujibench --810-rom 810.rom disk.atr   # run the drive on an original 2K ROM instead
./fujibench --simple-drive disk.atr # answer the disk protocol directly, no drive chips
./fujibench --no-drive disk.atr     # leave the drive off the serial cable
./fujibench --disk-view disk.atr    # open the disk view
./fujibench --fujinet               # boot the FujiNet's CONFIG instead of BASIC
./fujibench --fujinet-sd DIR        # give the FujiNet an SD card: a folder of disk images
```

Drag to move around the hardware, scroll to zoom, click a pin to probe or break it, and click a chip to pull it, read about it, or edit its memory. The toolbar along the top powers, resets and pauses the machine, plugs devices in and out, and opens the start card again. The console keys are F2 START, F3 SELECT, F4 OPTION and F5 RESET, and the arrow keys are the Atari's CTRL cursor keys. The numpad is a joystick in port 1 (1-9 to move, 0 or 5 to fire); the Stick button turns the arrow keys into it as well, with Right Ctrl or Alt as fire. Gamepads plug into ports 1-4 in the browser and on Linux.

---

## For tinkerers

The simulator also runs without a window, so you can script it. It types into BASIC through the real keyboard circuit and saves the screen:

```sh
A800HW_TYPE=$'PRINT 6*7\n' ./fujibench --headless 400 --text --shot basic.png
```

`A800HW_JOY=1:UF` holds a joystick during a headless run (port 1-4, then U D L R F).
`A800HW_LA=J204.7,J204.5,J204.3` probes those pins on the logic analyzer during a headless run, triggers on the first one falling, and prints the decoded SIO frames at the end.

Faults can be set from the command line, using the part names printed on each board:

```sh
./fujibench --fault U4:removed            # 800XL: pull the BASIC ROM
./fujibench --fault U9:removed            # 800XL: pull one of the 4164 RAM chips
./fujibench --fault U17.20:open           # 800XL: lift one leg of the GTIA
./fujibench --800 --fault CARD_RAM3:removed   # 800: pull the third memory card
./fujibench --800 --fault A402:removed        # 800: pull a ROM chip
./fujibench --800 --fault A301.20:open        # 800: lift one leg of the GTIA
./fujibench --xe --fault U34:removed      # 130XE: pull the extended-memory chip
```

| Break | How |
| --- | --- |
| a chip or connector pin | `REF.PIN:open`, `REF.PIN:gnd`, `REF.PIN:vcc` |
| a whole chip | `REF:removed` |
| a resistor, switch or crystal | `REF:open`, `REF:short` |
| a plug-in card (800) | `CARD_CPU`, `CARD_ROM`, `CARD_RAM1`, `CARD_RAM2`, `CARD_RAM3` with `:removed` |
| a console key | `RESET`, `START`, `SELECT`, `OPTION` with `:pressed` |

Use `:ok` on any of them to repair it. `tests/faults.sh` runs a set of classic 800 faults and checks each symptom; with `A800HW_DISK` set to a DOS disk image it also boots that disk through the 810 and the FujiNet.

`A800HW_FN_TRACE=1` logs every command frame the FujiNet sees.

The SIO cables can be set from the command line too: `CABLE0` is the 810's cable and `CABLE1` the FujiNet's plug. `--regs` prints each cable's ends, its DATA IN time constant and how many levels noise flipped.

```sh
./fujibench --fujinet --fault CABLE1:length=30,noise=150,impulses=200 --headless 700 --text --regs
./fujibench --drive --fujinet --fault DRIVE_CODE:1        # the 810 as D2, the FujiNet behind it
```

Cable keys are `length` (m), `pf` (per m), `noise` (mV rms), `impulses` (per second), `crosstalk` (%), `dropouts` (per second) and `ground` (ohms).

The two relays the browser build uses are in `tools/`: `tnfs-relay` (a read-only TNFS reader that runs as an AWS Lambda) and `bbs-relay` (a WebSocket-to-TCP relay for the BBS list's boards). Each has a `deploy.sh` that puts it behind the site's CloudFront distribution.

---

## License

fujibench is released under the [MIT License](LICENSE). The bundled parts listed below keep their own licenses. The 800XL board geometry (`data/atari800xl_board.json` and the generated `src/atari800xl_board_data.c`) comes from the 800XL PCB remake and stays under its CC BY-SA 2.0 license.

## Credits

- Inspired by [c64-hw-simulator](https://github.com/antirez/c64-hw-simulator) by Salvatore Sanfilippo.
- The operating systems and BASIC are **AltirraOS** (the 800 and XL kernels) and **Altirra BASIC** by Avery Lee.
- 6502 processor core: [chips](https://github.com/floooh/chips) by Andre Weissflog (zlib license).
- Graphics, sound and windows: [sokol](https://github.com/floooh/sokol) by Andre Weissflog (zlib license) and [Nuklear](https://github.com/Immediate-Mode-UI/Nuklear) (public domain / MIT).
- Font: **JetBrains Mono** (SIL Open Font License 1.1).
- Hardware from the *Atari 400/800 Home Computer Field Service Manual*, the Atari 800XL schematic C061852, the *Atari 130XE Personal Computer Field Service Manual* (board C070067), Atari's FREDDIE specification C061922 and the *Atari 810 Disk Drive Field Service Manual*.
- The 130XE's parts, pads and netlist follow the [KiCad reproduction of C070067](https://github.com/jimbro1000/Atari65_130XE_C070067) by jimbro1000; its extended-memory logic follows Christopher Lang's PAL16L8 replacement for the C025953.
- The 800XL board's copper is from the [Atari 800XL PCB remake v1.1](https://github.com/marekl123/atari800xl) by marekl123 (CC BY-SA 2.0), with Atari's netlist laid over it; `data/atari800xl_fixes.json` lists each correction to the transcribed netlist.
- FujiNet: the CONFIG program and the boot loader for Atari program files are from the [FujiNet](https://fujinet.online) project ([fujinet-config](https://github.com/FujiNetWIFI/fujinet-config) and [fujinet-firmware](https://github.com/FujiNetWIFI/fujinet-firmware), GPL-3.0); the board is from [fujinet-hardware](https://github.com/FujiNetWIFI/fujinet-hardware) (CERN-OHL-S-2.0), and the device behavior follows the firmware.
