/* wire.h - what one driver puts on one wire: a level and how hard it is held.
 *
 * This is the only thing that crosses a connector pin, so it is shared by the net simulator
 * inside a block and by the links between blocks. */
#ifndef CORE_WIRE_H
#define CORE_WIRE_H

#include <stdint.h>

enum { S_Z = 0, S_PULL = 1, S_RES = 2, S_STRONG = 3, S_SUPPLY = 4 };

typedef uint8_t drive_t;
#define DRIVE(strength, level) ((drive_t)(((strength) << 1) | ((level) & 1)))
#define DRV_Z       DRIVE(S_Z, 0)
#define DRV_LO      DRIVE(S_STRONG, 0)
#define DRV_HI      DRIVE(S_STRONG, 1)
#define DRV_PULLUP  DRIVE(S_PULL, 1)
#define DRV_PULLDN  DRIVE(S_PULL, 0)
#define DRV_BIT(v)  ((v) ? DRV_HI : DRV_LO)
#define DRV_STRENGTH(d) ((d) >> 1)
#define DRV_LEVEL(d)    ((d) & 1)

/* Two drivers on one wire: the stronger wins; equal strengths that disagree read low, as
 * open-collector and wired-AND lines do. */
static inline drive_t drive_join(drive_t a, drive_t b) {
    if (DRV_STRENGTH(a) != DRV_STRENGTH(b)) return DRV_STRENGTH(a) > DRV_STRENGTH(b) ? a : b;
    return DRIVE(DRV_STRENGTH(a), DRV_LEVEL(a) & DRV_LEVEL(b));
}

/* An analog signal on a wire, beside its level: a short run of voltages a driver puts out, the
 * samples `rate` apart from time `at` (picoseconds on the bench's clock). A chip whose pin is an
 * analog output (a video level, a chroma waveform, an audio DAC) writes one run per step; `seq`
 * counts the runs written. A run with n == 0 is no signal. Inside a board the net carries the run
 * of the one pin that drives it (net_sim_net_run); a fault or a fight on the net drops it. A run
 * marked `sum` is a current output (an open-drain DAC, as the TIA's audio pins): such runs on one
 * net add, sample by sample, as the currents do in the load. */
#define PIN_RUN_MAX 32
typedef struct {
    float    v[PIN_RUN_MAX];
    uint16_t n;
    double   rate;
    uint64_t at;
    uint32_t seq;
    uint8_t  sum;
} pin_run_t;

#endif
