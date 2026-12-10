# fujibench

**Open up a 1979 Atari 800, a 1983 Atari 800XL or a 1985 Atari 130XE. Pull a chip. Watch it break the way the real one does.**

fujibench is three working Atari computers, the 800, the 800XL and the 130XE, built out of their actual circuit boards, with an 810 disk drive and a FujiNet on the serial bus that any of them can use. Every chip, resistor, connector and copper trace from the original schematics is in there, wired exactly as Atari wired it. You can boot them, play with them, and then take them apart: lift a pin, pull a memory chip, kill a power rail, and see what happens on the screen.

**Try it in your browser at [fujibench.com](https://fujibench.com).** The start card sets up a scene in one click: boot from the internet through a FujiNet, call a live bulletin board, load a floppy, type BASIC, break the hardware or watch the video signal.

Nothing is faked. There is no table of "if this chip is missing, show that symptom". The machine runs because the signals travel through the same wires the real one has, so when you break something, the failure comes out of the circuit by itself.

![The simulated Atari running the bundled demo](docs/media/demo.gif)

## Features

- Three computers: Atari 800, 800XL, 130XE
- Every chip, passive, connector and copper trace from the schematics
- Faults: lifted pins, shorts, pulled chips, dead rails, unplugged cards
- NTSC and PAL machines, PAL by swapping the real parts
- TV sets for NTSC and PAL that decode a real video signal
- RF cable carrying simulated radio (I/Q), usable by any source
- 810 disk drive running firmware on its own processor
- FujiNet: TNFS disk servers, network devices, bulletin boards
- SIO cables with length, capacitance, noise and crosstalk
- VBXE video board on the 130XE, running its Verilog core
- Oscilloscope on any pin
- Logic analyzer with SIO decoding and VCD export
- Live chip state: CPU, ANTIC, GTIA, POKEY, PIA
- Hex editors on RAM, ROM and drive memory
- Full speed when healthy, pin-level when broken
- Runs in the browser and as a desktop app

## Read more

- [A tour of what you can do](docs/tour.md)
- [The TV and the RF cable](docs/tv-and-rf.md)
- [What's inside](docs/inside.md)
- [For tinkerers](docs/tinkering.md)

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
