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

#endif
