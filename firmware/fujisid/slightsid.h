/* slightsid.h - what FujiSID's RP2350B does with the Atari's cartridge control page, and what it
 * puts on the socketed SID's bus.
 *
 * This file and slightsid.c are the firmware's register logic. They are built twice from the
 * same source: into the board's firmware and into the simulator (blocks/rp2350/fujisid). They
 * know nothing about pins or timing: the bus side tells them of each access to $D500-$D5FF as
 * it ends, and the SID side asks, once a SID clock cycle, what that cycle does.
 *
 * The map is the Slight SID cartridge's (Seban, 2011; atariki.krap.pl "Slight SID", saved in
 * research/references/atari8bit/sid-board/slightsid), so its players run:
 *   $D500-$D51F  SID1, the socketed chip: write only, a read gives $33
 *   $D520-$D53F  SID2: write only, a read gives $33
 *   $D540        write: the index of a SID register to read; read: that register's value
 *   $D541        configuration: bit 0 clock (0 PAL 985248 Hz, 1 NTSC 1022727 Hz), bit 1 writes
 *                (0 each SID its own, 1 every write to both), bit 2 reset (0 held in reset,
 *                1 running), bit 7 parity (a write counts only if the value has an even number
 *                of bits set). Power-on: $04.
 * Not given by the Slight SID page, so FujiSID's choices: the index's bit 5 picks the SID ($00-$1F
 * SID1, $20-$3F SID2); a read of $D541 and of $D542-$D5FF is not answered (the bus floats); a
 * write with odd parity is dropped. SID2 is the RP2350B's own emulation, which is not written
 * yet: its registers are kept and read back, and it makes no sound.
 *
 * SID1's bus: one access per SID clock cycle. A write waits in a queue until its cycle; when no
 * write waits, the cycle reads the register the index names (SID1's), so $D540 gives the value
 * the chip had at most a few cycles before. */
#ifndef FUJISID_SLIGHTSID_H
#define FUJISID_SLIGHTSID_H

#include <stdbool.h>
#include <stdint.h>

#define SLIGHTSID_PAL_HZ  985248u       /* 17734475 / 18 */
#define SLIGHTSID_NTSC_HZ 1022727u      /* 14318182 / 14 */
#define SLIGHTSID_QUEUE   64            /* SID1 writes waiting for their cycle */

typedef struct { bool write; uint8_t addr, data; } slightsid_cycle_t;

typedef struct {
    uint8_t  sid[2][32];                /* each SID's registers as last written */
    uint8_t  index;                     /* $D540 */
    uint8_t  config;                    /* $D541, bits 0-2 */
    uint8_t  fetched;                   /* SID1's register at the index, as last read from the chip */
    uint8_t  q_addr[SLIGHTSID_QUEUE], q_data[SLIGHTSID_QUEUE];
    uint32_t q_head, q_tail;
    uint32_t writes, dropped, bad_parity;
} slightsid_t;

void slightsid_init(slightsid_t *s);
/* An access to $D500-$D5FF, as it ends. addr is the low 8 address bits. For a read, *data is
 * filled in and the function returns true only if FujiSID answers at that address. */
bool slightsid_cctl(slightsid_t *s, uint8_t addr, uint8_t *data, bool write);
/* SID1's next cycle: a waiting write, or a read of the register the index names. */
slightsid_cycle_t slightsid_next(slightsid_t *s);
/* That cycle has ended; for a read, what the chip answered. */
void slightsid_done(slightsid_t *s, slightsid_cycle_t c, uint8_t value);
bool slightsid_reset(const slightsid_t *s);              /* true: hold the SID's /RES low */
uint32_t slightsid_clock_hz(const slightsid_t *s);

#endif
