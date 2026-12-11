/* video.h - the two kinds of video cable between a computer and a set.
 *
 * A computer's monitor jack carries composite video; its RF jack carries a TV channel. Each is
 * a signal output port whose source (port.src) is a video_jack_t: the waveform on the jack is
 * made for each reader as it asks, from the reader's own place, so several sets on one jack each
 * see all of it. A set's inputs are signal input ports of the same two families; a cable joins a
 * jack to the input of its own family, and nothing else fits.
 *
 * The samples are those of rf.h: composite video in IRE, RF as complex samples around a stated
 * center frequency. */
#ifndef LINKS_VIDEO_H
#define LINKS_VIDEO_H

#include <stddef.h>
#include <stdint.h>

#include "rf.h"
#include "vidout.h"

#define VIDEO_COMPOSITE_FAMILY "composite-video"
#define VIDEO_RF_FAMILY        "tv-rf"

/* A reader's place on a jack, and the jack's output stage as that reader hears it. Zeroed to
 * start; clearing `ready` drops everything sent so far and starts from now. */
typedef vidlink_t video_reader_t;

/* Takes one run of samples: composite (cv) or RF (iq), the other is NULL. */
typedef void (*video_sink_fn)(void *to, const float *cv, const rf_iq_t *iq, size_t n, double fs, double center_hz);

typedef struct video_jack {
    void *ctx;                          /* the writer's own */
    /* Hands `sink` everything the jack has carried since this reader last asked, in runs.
     * `max_backlog` (in fields, 0 = never) is how far behind the reader may fall before whole
     * fields are dropped. Returns the color clocks sent. */
    uint32_t (*read)(const struct video_jack *j, video_reader_t *rd, video_sink_fn sink, void *to, uint32_t max_backlog);
} video_jack_t;

#endif
