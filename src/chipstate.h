/* chipstate.h - live register and internal state of the 6502 and custom chips. */
#ifndef CHIPSTATE_H
#define CHIPSTATE_H

#include "sokol_headers.h"
#include "atari800.h"

typedef enum {
    CS_NONE = -1,
    CS_CPU = 0,
    CS_ANTIC,
    CS_GTIA,
    CS_POKEY,
    CS_PIA,
    CS_COUNT
} cs_chip_t;

#define CS_LINE_LEN 72

/* Which chip a board part is, or CS_NONE when it has no live state view. */
cs_chip_t chipstate_kind_of_part(const atari800_t *a, int part);

/* Short title for a chip ("6502B CPU", "ANTIC", ...). */
const char *chipstate_title(cs_chip_t k);

/* A few compact lines for a pinned card on the board. Returns the line count. */
int chipstate_card_lines(const atari800_t *a, cs_chip_t k, char lines[][CS_LINE_LEN], int max);

/* Disassemble one instruction at `pc`; returns its length in bytes (1..3). */
int chipstate_disasm(const atari800_t *a, uint16_t pc, char *out, int outlen);
/* "LDA $D301" from the bytes themselves (as captured on the bus); returns the length. */
int chipstate_disasm_bytes(uint16_t pc, uint8_t op, uint8_t b1, uint8_t b2, char *out, int outlen);

/* The tabbed "Chip State" window. `tab` selects the open tab and is updated on clicks. */
void chipstate_window(struct nk_context *ctx, atari800_t *a, struct nk_rect r, int *tab);

#endif
