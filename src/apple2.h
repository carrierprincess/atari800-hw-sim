/* apple2.h - Apple II Plus. */
#ifndef APPLE2_H
#define APPLE2_H

#include "machine.h"
#include "m6502.h"
#include "disk2.h"

#define APPLE2_CRYSTAL_HZ       14318180.0
#define APPLE2_CYCLES_PER_LINE  65
#define APPLE2_LINES            262
#define APPLE2_FRAME_CYCLES     (APPLE2_CYCLES_PER_LINE * APPLE2_LINES)
/* 64 cycles of 14 crystal periods and one stretched to 16, every line. */
#define APPLE2_CPU_HZ           (APPLE2_CRYSTAL_HZ * 65.0 / 912.0)
#define APPLE2_SCREEN_W         280
#define APPLE2_SCREEN_H         192

typedef struct {
    machine_t   m;
    m6502_t     cpu;
    uint64_t    pins;
    uint64_t    cycles;
    uint8_t     ram[0xC000];            /* 48K */
    uint8_t     slot_rom[8][0x100];     /* $Cn00-$CnFF of the card in slot n */
    bool        slot_used[8];

    /* soft switches */
    bool        text, mixed, page2, hires;
    uint8_t     an;                     /* annunciators 0-3 */
    uint8_t     key_latch;              /* bit 7 = strobe */
    bool        speaker;
    uint32_t    speaker_toggles;
    uint64_t    paddle_at;              /* cycle the paddle timers were last triggered */
    uint8_t     paddle[4];
    bool        button[3];

    disk2_t    *disk2;                  /* Disk II interface card and drive 1 in slot 6 */

    int         line, line_cycle;       /* video position, for the floating bus and the picture */
    uint32_t    screen[APPLE2_SCREEN_W * APPLE2_SCREEN_H];
    uint32_t    frames;
} apple2_t;

extern const machine_ops_t MACHINE_APPLE2PLUS;

/* Fits a Disk II interface card in slot 6 if none is there, and returns it. */
disk2_t *apple2_fit_disk2(apple2_t *a);

#endif
