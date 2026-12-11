# The TV and the RF cable

fujibench does not copy the video chip's picture to the screen. The computer makes a video signal, a cable carries it, and a television set decodes it. Each of the three is its own object and none of them knows what the others are.

## What the computer sends

The board's video stage turns what GTIA's color and luminance pins did, color clock by color clock, into two outputs:

- **Composite video** at the monitor jack: sync, luminance and the color subcarrier as one waveform.
- **Radio** at the RF jack: that waveform amplitude-modulated onto a TV channel's picture carrier, with a sound carrier beside it (4.5 MHz above on NTSC machines, 5.5 MHz on PAL ones).

An NTSC GTIA makes color from the board's 3.58 MHz clock. A PAL GTIA makes it from a separate 4.43 MHz crystal oscillator through a tapped delay line, using different taps on alternate lines so the V axis swings, as the real chip does.

## What is on the cable

The RF cable carries a band of radio spectrum as complex (I/Q) samples around a stated center frequency, at a stated sample rate. This is the same form software radios use for real signals. Nothing in it is specific to an Atari: anything that writes such samples is a transmitter the sets can receive.

On the way the signal picks up what a real installation adds: cable loss, a reflection from a badly matched far end (a ghost), tuner noise and impulse interference.

## What the set does

1. **Tuner**: mixes the channel it is set to down to zero frequency. Fine tuning moves that.
2. **IF strip**: a vestigial-sideband filter with the picture carrier halfway down its slope, and a trap at the sound carrier.
3. **Detector and AGC**: envelope detection, with gain set from the sync tips.
4. **Sync separator**, a horizontal flywheel oscillator and a vertical oscillator with a hold control.
5. **Color**: a crystal oscillator locked to the burst, a color killer, and the chroma demodulators.
6. **The beam**: the picture is drawn wherever the set's own deflection has put the beam.

There are two sets:

| | NTSC-M set | PAL-B/G set |
| --- | --- | --- |
| Lines, field rate | 525, 60 Hz | 625, 50 Hz |
| Color subcarrier | 3.579545 MHz | 4.43361875 MHz |
| Color decoding | burst-locked, with a tint control | burst-locked, PAL switch and one-line delay line |
| Sound carrier | 4.5 MHz | 5.5 MHz |

Because the sets decode whatever arrives, the wrong pairing fails the way it does in life. A PAL computer on an NTSC set rolls and loses color; an NTSC computer on a PAL set rolls, and the color killer shuts the color off.

## PAL machines

PAL is a parts swap, as it was at the factory: the PAL ANTIC (CO14887, 312 lines), the PAL GTIA (CO14889) and the PAL master crystal. Color also needs the board's 4.43 MHz oscillator. The 130XE board carries it; the 800 and 800XL boards here are the NTSC ones and have no such oscillator, so a PAL GTIA on them gives a black-and-white picture.

On the page, choose a PAL recipe or the PAL standard for the computer; from the command line, `./fujibench --xe --pal --headless 300 --tv-shot pal.png` writes what a PAL set shows.

## Limits

- The sound carrier is sent unmodulated; the sets do not yet demodulate sound from RF.
- Fields are not interlaced on screen.
- Color saturation comes from the chip's palette rather than from the measured level of GTIA's color pin.
