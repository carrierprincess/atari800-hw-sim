/* atarist_monitor.h - port family "atarist-monitor": the Atari ST's 13 pin DIN monitor socket
 * and the cable of a monitor made for it (SM124, SC1224).
 *
 * A wire port with the socket's pins, numbered as Atari numbers them:
 *    1 AUDIO OUT        2 COMPOSITE VIDEO   3 GPO (general purpose output)
 *    4 MONO DETECT      5 AUDIO IN          6 GREEN            7 RED
 *    8 +12 V (through a resistor)            9 HORIZONTAL SYNC  10 BLUE
 *   11 MONOCHROME       12 VERTICAL SYNC    13 GROUND
 * The pins that carry logic levels (GPO, MONO DETECT, the two syncs, ground) carry them as on
 * any wire port: a monochrome monitor ties MONO DETECT to ground in its cable, and the computer
 * reads it there.
 *
 * The analog lines (RED, GREEN, BLUE, MONOCHROME, the audio) are voltages. The socket's side of
 * the cable puts a jack on its port (port.src) that hands each reader everything the lines have
 * carried since that reader last asked, as samples at a stated rate; the far end reads that jack
 * through the link (atarist_monitor_jack). With no cable there is no jack to read. */
#ifndef LINKS_ATARIST_MONITOR_H
#define LINKS_ATARIST_MONITOR_H

#include <stddef.h>
#include <stdint.h>

#include "graph/block.h"

#define ATARIST_MONITOR_FAMILY "atarist-monitor"
#define ATARIST_MONITOR_PINS   13

enum {
    STMON_AUDIO_OUT = 1, STMON_COMPOSITE, STMON_GPO, STMON_MONO_DETECT, STMON_AUDIO_IN, STMON_GREEN,
    STMON_RED, STMON_PLUS12, STMON_HSYNC, STMON_BLUE, STMON_MONO, STMON_VSYNC, STMON_GND
};

/* One sample of the lines: the voltages on RED, GREEN, BLUE and MONOCHROME in millivolts
 * across the monitor's 75 ohm inputs, and the levels of the two syncs (bit 0 HSYNC, bit 1
 * VSYNC, 1 = high). */
typedef struct {
    uint16_t r, g, b, mono;
    uint8_t  sync;
} atarist_video_sample_t;

/* A reader's place on the jack. Zeroed to start; clearing `ready` drops everything sent so far
 * and starts from now. */
typedef struct {
    uint64_t at;
    int      ready;
} atarist_video_reader_t;

typedef void (*atarist_video_sink_fn)(void *to, const atarist_video_sample_t *s, size_t n, double rate_hz);

typedef struct atarist_video_jack {
    void *ctx;                          /* the writer's own */
    /* Hands `sink` everything since this reader last asked, in runs; returns the samples sent. */
    size_t (*read)(const struct atarist_video_jack *j, atarist_video_reader_t *rd, atarist_video_sink_fn sink, void *to);
} atarist_video_jack_t;

/* The jack at the far end of the cable in port p, or NULL when nothing is plugged in. */
static inline const atarist_video_jack_t *atarist_monitor_jack(const port_t *p) {
    if (!p->link) return NULL;
    const port_t *far = p->link->a == p ? p->link->b : p->link->a;
    return far->src;
}

#endif
