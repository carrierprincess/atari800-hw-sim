/* apple2_bench.h - an Apple II Plus bench for the command-line program: blocks and links only.
 *
 * The main board block; with a disk image, a Disk II interface card in slot 6 and a Disk II drive
 * cabled to the card's DRIVE 1 header, the disk in the drive; with a picture to save, an NTSC
 * set on the board's video output. The ROMs go in from files only. The bench is checked with
 * graph_audit before it runs. */
#ifndef APPLE2_BENCH_H
#define APPLE2_BENCH_H

#include <stdbool.h>

typedef struct {
    const char *file;       /* a disk image for drive 1, or NULL for no card and no drive */
    int  frames;            /* how long to run, in frames (0 = 300) */
    bool text;              /* print the text screen at the end */
    bool regs;              /* print the 6502's registers, the speed and the bench */
    const char *shot;       /* save the set's picture here at the end */
    /* ROM image files; NULL takes the path from A800HW_A2_ROM, A800HW_A2_CHARGEN, A800HW_A2_P5
     * and A800HW_A2_P6. With neither, that socket is empty. */
    const char *rom, *chargen, *p5, *p6;
} apple2_bench_opts_t;

/* Runs the bench without a window (A800HW_TYPE and A800HW_TYPE_AT type on its keyboard as on
 * the Atari bench). Returns the process exit code. */
int apple2_bench_headless(const apple2_bench_opts_t *o);

#endif
