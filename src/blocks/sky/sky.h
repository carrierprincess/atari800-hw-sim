/* sky.h - the sky over one place: the GNSS satellites in view there, as antennas under it get
 * them.
 *
 * Ports: "SKY1" .. "SKY4", family "gnss-sky" (links/rf_coax.h). Each gives the same signal
 * (sky_tx) to the antenna joined to it: the place, the number of satellites in view, their
 * C/N0 at an antenna in the open, and the UTC the satellites' clocks give at bench time 0.
 *
 * Parameters (block_set):
 *   "lat", "lon"  degrees, north and east positive (default 0, 0)
 *   "alt"         meters above mean sea level (default 0)
 *   "sats"        satellites in view (default 10)
 *   "cn0"         their carrier to noise density in dB-Hz (default 45, an open sky)
 *   "utc"         UTC at bench time 0, as YYYY-MM-DDTHH:MM:SSZ (default 2026-01-01T00:00:00Z)
 *
 * The place is fixed for now. A moving place would come in as more parameters of the same
 * block, each setting where the place is at each bench time, so that the sky stays the only
 * source of position:
 *   "route"     a GPX track (its trkpt lat, lon, ele and time), loaded from a file the user
 *               chooses, played from bench time 0 and held at its last point;
 *   "position"  a live position the page sets again and again from the browser's location
 *               ("lat,lon,alt"), each new value taking effect from the bench time it arrives.
 * Either one would change lat, lon and alt over time; satellites, C/N0 and UTC stay as above. */
#ifndef BLOCKS_SKY_H
#define BLOCKS_SKY_H

#include "graph/block.h"

#define SKY_NPORTS 4

extern const block_class_t SKY_BLOCK;

block_t *sky_create(void);

#endif
