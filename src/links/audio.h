/* audio.h - port families "audio-line" and "cassette-audio": a sampled audio signal on a cable.
 *
 * A signal port (block.h, PORT_SIGNAL) whose samples are the voltage on the line in volts, at
 * the rate the writer states. A speaker lead, a cassette recorder's input and output, a sound
 * chip's output all carry this. An input reads the writer's buffer from its own place. */
#ifndef LINKS_AUDIO_H
#define LINKS_AUDIO_H

#define AUDIO_FAMILY "audio-line"
/* A cassette recorder's lead: the same samples, on the plugs a recorder and a computer's
 * cassette jacks take. */
#define CASSETTE_FAMILY "cassette-audio"

#endif
