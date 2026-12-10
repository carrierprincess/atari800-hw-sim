# A tour of fujibench

![The whole bench: toolbar, power supply, CPU card, ROM and RAM cards, motherboard, 810 drive and FujiNet boards, with the TV, chip state, controls and oscilloscope](media/bench.gif)

**Boot a real machine.** The 800 starts into BASIC from its cartridge, or into the Memo Pad with no cartridge; the 800XL has BASIC built in, switched in by its memory controller. Load a floppy disk image, a cartridge, or an Atari program file. The bundled demo, with raster bars, a smooth scroller and POKEY music, runs on the simulated chips, and disk images boot over the simulated disk drive cable.

**Three computers, one bench.** The 800XL is its own board: its SALLY processor and the MMU, 64K of DRAM timed by a tapped delay line and address multiplexers, the OS and BASIC ROMs the MMU switches in and out, and the analog parts around them. The crystal oscillator, the power-on reset timer, the video amplifier and the LM358 sound mixer are worked out from their real component values.

The 130XE is the later board, C070067. FREDDIE replaces the XL's delay line and multiplexers, and a second row of eight 4164s adds 64K more. The extended-memory chip maps any of four 16K banks into `$4000-$7FFF`, separately for the CPU and for ANTIC, from the PIA's port B, using a latched copy of ANTIC's HALT to tell their cycles apart. A 555 one-shot makes the reset, so the 130XE resets when the RESET key is let go, as the real one does.

One toolbar button steps from the 800 to the 800XL to the 130XE, and the disk drive and FujiNet move across with you, diskette and all.

**Walk around the hardware.** Zoom from an overview of the whole bench down to individual chip pins. Every wire shows live whether it's low, high, switching, floating or fighting another chip. Click a chip to read its datasheet, or open it up to watch its logic gates work.

**A real TV on the bench.** The picture is not copied from the video chip. A model television rebuilds it from the board's actual video output: composite sync, luminance, color carrier and burst. That signal goes through the RF modulator, coax and switch box, with noise, cable loss, reflections and fine tuning along the way, and the set decodes it with its own AGC, sync separator, horizontal and vertical oscillators and burst-locked color. Bad sync makes it roll or tear, a weak signal turns to snow, and a broken chroma path kills the color. The TV knobs (vertical and horizontal hold, fine tuning, brightness, contrast, color, tint, cable length and signal level) behave like the real ones. A checkbox switches back to the direct chip picture.

**Watch the chips think.** A Chip State panel shows every chip live while it runs: the 6502's registers and the code it is executing, ANTIC's beam position and display list, GTIA's colors and players, POKEY's four sound channels and the PIA ports. Pin a live card to any of those chips and it follows it on the board.

**Probe it like a technician.** Click any pin and put it on the oscilloscope. One click shows the video signal, color, sound or the TV output.

**Record it on a logic analyzer.** The Logic button opens an analyzer under the bench that records every machine cycle: the address and data bus, reads, writes, ANTIC's DMA cycles and the CPU's opcode fetches, plus up to 16 probed pins, each marked with a flag on the board. It decodes the serial cable as it goes (command frames such as `D1: READ SECTOR 1` with their checksums, the device's ACK and COMPLETE, and data frames) and lists the bus cycle by cycle with the instructions read from the captured bytes. Under the decoded lanes, as in Altirra's trace view, a timeline marks each frame's vertical blank, the CPU's IRQ and NMI lines and its WSYNC waits, and how much of the bus ANTIC is taking. Trigger on a pin changing or on a bus address, then zoom from a third of a second down to single cycles and measure between two cursors. Save VCD writes the recording (bus bits, CPU lines and probes) for PulseView, sigrok or GTKWave. On the fast path each probe is read from the chip that drives it; a pin no chip model covers shows as unknown rather than a guess.

![The logic analyzer caught on a disk boot: the command frame, the drive's ACK, and the bus listing](media/logic.png)

**Break it on purpose.** Lift a chip leg, short a pin to ground, pull a chip out of its socket, unplug one of the plug-in cards, or open the power switch. Then see what a real Atari owner would have seen: lost colors, a snowy picture, less memory, a dead screen. Repair everything with one click.

![Two faults: the color op-amp pulled leaves a black-and-white picture; a lifted monitor ground gives snow](media/faults.png)

**Full speed while the board is healthy.** With nothing broken, the same chip models run straight against the memory map and the machine keeps up with a real Atari. Part of every frame still runs through the full wiring so the oscilloscope and probes stay live. The moment a fault goes in, everything drops back to the wiring. The two paths give the same CPU state, picture and video signal, cycle for cycle. Untick "Fast" to run every cycle through the wiring.

**A disk drive with its own computer inside.** The 810 runs drive firmware on its own 6507 processor, with its 6532 RIOT, 6810 RAM and the 1771 floppy controller, over a modelled spinning disk and stepper-driven head. The firmware was written for this project from the drive's wiring, and was checked command by command against an original 810 run on the same models. You can load an original 2K drive ROM instead, plug the drive in or take it off the cable, and run an empty drive to watch the computer report BOOT ERROR as the real one does. The disk view shows the diskette as the drive sees it: every sector at its real place on its track, the head moving over them, the FM pulses passing under the head, and the bytes of each sector as it is read or written.

**A FujiNet on the serial bus.** The FN32ROV 1.7.1 board plugs into the 810's second SIO jack, or straight into the computer's when the drive is off, with its ESP32 and the 74LS07 buffers that drive the bus. It boots its CONFIG program, lists real TNFS disk servers on the internet, and mounts and boots their disk images and Atari programs. Its network devices N1 to N8 speak TCP, Telnet and HTTP(S) as the FujiNet firmware does, and N1 signals incoming data on the serial cable's PROCEED line, so terminal programs work: the FujiNet BBS client fetches the live list of Atari bulletin boards and dials them. The computer keeps running while the FujiNet waits on the network, as with the real device. In the browser the disk servers and bulletin boards are reached through two small read-only relays on the site, limited to the known FujiNet servers and to the boards on FujiNet's list.

**Real SIO cables.** The 810 and the FujiNet are separate devices with their own boards, the same on either computer. A cable joins each one to the jack before it, and carries each of the 13 lines the way it really runs: the computer drives COMMAND, DATA OUT and MOTOR toward the devices, and the devices pull DATA IN, PROCEED and INTERRUPT low against the computer's own pull-up resistors. Each line is a resistance into the capacitance of the jacks' filter parts and the cable, read off the boards, so a long cable slows the edges the way a real one does. Click a cable to change its length and capacitance, or to add noise, spikes, crosstalk between neighboring wires, contacts that let go, or a bad ground, and watch the bus start to fail.

![The FujiNet's CONFIG listing disk servers, the BBS client's live list of boards, and a board answering](media/fujinet.png)

**Edit memory live.** Click a RAM chip, a ROM, or one of the drive's memories and open a hex editor on it. The bytes update while the machine runs, recent changes light up, and anything you type goes straight into the chip: change the screen, patch the operating system, or rewrite the drive's firmware while it spins.

**Use it to learn repair.** Classic Atari faults show up as they did on the bench decades ago, so you can practice tracking a symptom back to the part that caused it.
