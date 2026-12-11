# For tinkerers

The command-line program `./fujibench` runs the simulator headless, for tests and scripts. It types into BASIC through the real keyboard circuit and saves the screen:

```sh
A800HW_TYPE=$'PRINT 6*7\n' ./fujibench --headless 400 --text --shot basic.png
```

`A800HW_JOY=1:UF` holds a joystick during a headless run (port 1-4, then U D L R F).
`A800HW_LA=J204.7,J204.5,J204.3` probes those pins on the logic analyzer during a headless run, triggers on the first one falling, and prints the decoded SIO frames at the end.

Faults can be set from the command line, using the part names printed on each board:

```sh
./fujibench --fault U4:removed --headless 400 --text            # 800XL: pull the BASIC ROM
./fujibench --fault U9:removed --headless 400 --text            # 800XL: pull one of the 4164 RAM chips
./fujibench --fault U17.20:open --headless 400 --text           # 800XL: lift one leg of the GTIA
./fujibench --800 --fault CARD_RAM3:removed --headless 400 --text   # 800: pull the third memory card
./fujibench --800 --fault A402:removed --headless 400 --text        # 800: pull a ROM chip
./fujibench --800 --fault A301.20:open --headless 400 --text        # 800: lift one leg of the GTIA
./fujibench --xe --fault U34:removed --headless 400 --text      # 130XE: pull the extended-memory chip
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

The SIO cables can be set from the command line too: `CABLE0` is the 810's cable and `CABLE1` the FujiNet's plug. `--regs` prints each cable, its length, its DATA IN time constant and how many levels noise flipped. Faults on the 810's own boards take its `D1_` references (`--fault D1_Z101.11:open`), and `DRIVE_CODE:1` sets its rear switches.

```sh
./fujibench --fujinet --fault CABLE1:length=30,noise=150,impulses=200 --headless 700 --text --regs
./fujibench --drive --fujinet --fault DRIVE_CODE:1 --headless 1500 --text   # the 810 as D2, the FujiNet behind it
```

Cable keys are `length` (m), `pf` (per m), `noise` (mV rms), `impulses` (per second), `crosstalk` (%), `dropouts` (per second) and `ground` (ohms).

The two relays the browser build uses are in `tools/`: `tnfs-relay` (a read-only TNFS reader that runs as an AWS Lambda) and `bbs-relay` (a WebSocket-to-TCP relay for the BBS list's boards). Each has a `deploy.sh` that puts it behind the site's CloudFront distribution.
