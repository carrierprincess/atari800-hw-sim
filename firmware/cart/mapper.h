/* mapper.h - what the cartridge's bank logic does, for every cartridge type it can be.
 *
 * This file and mapper.c are the cartridge's behavior. They are built twice from the same
 * source: into the firmware of the board's microcontroller, and into the simulator. They know
 * nothing about pins or timing: they are told about each access to the cartridge control
 * page ($D500-$D5FF) and answer with what the two cartridge windows should show.
 *
 * The board's flash holds the image; the microcontroller only chooses which part of it each
 * window sees, by driving the flash's upper address lines, and tells the computer whether a
 * window is occupied (RD4 for $8000-$9FFF, RD5 for $A000-$BFFF).
 */
#ifndef CART_MAPPER_H
#define CART_MAPPER_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    CART_MAP_NONE = 0,          /* nothing inserted */
    CART_MAP_STD_8K,            /* $A000-$BFFF */
    CART_MAP_STD_16K,           /* $8000-$BFFF */
    CART_MAP_MAXFLASH_128K,     /* 8K banks at $A000; $D50x selects bank x, $D51x switches off */
    CART_MAP_MAXFLASH_1M,       /* 8K banks at $A000; $D5xx: low 7 address bits select, bit 7 switches off */
    CART_MAP_XEGS,              /* 8K banks at $8000 by data written, last bank fixed at $A000 */
    CART_MAP_XEGS_SWITCHABLE,   /* the same, and data bit 7 switches the cartridge off */
    CART_MAP_MEGACART,          /* 16K banks at $8000-$BFFF by data written, bit 7 switches off */
    CART_MAP_SIC,               /* 16K banks by data bits 0-4; bit 5 opens $8000, bit 6 closes $A000 */
    CART_MAP_MAXFLASH_1M_BANK0, /* the later 1M board: the same, but it starts in bank 0 */
    CART_MAP_DIAMOND_64K,       /* 8K banks at $A000; a write to $D5D0-7 selects bank 7-x, to $D5D8-F switches off */
    CART_MAP_EXPRESS_64K,       /* the same board answering at $D570-F */
    CART_MAP_COUNT
} cart_map_type_t;

#define CART_WINDOW_OFF 0xFFFFFFFFu

typedef struct {
    cart_map_type_t type;
    uint32_t size;              /* image size in bytes, a power of two */
    uint8_t reg;                /* the bank register as last written */
    bool off;                   /* switched off by the program */
    /* what the windows show: offset into the image of each window's first byte, or CART_WINDOW_OFF */
    uint32_t lo;                /* $8000-$9FFF */
    uint32_t hi;                /* $A000-$BFFF */
} cart_mapper_t;

/* Insert an image of this type and size; the state is what the cartridge has at power-on. */
void cart_mapper_init(cart_mapper_t *m, cart_map_type_t type, uint32_t size);

/* An access to $D500-$D5FF. addr is the low 8 address bits. For a read, *data is filled in and
 * the function returns true only if this cartridge type answers reads at that address. */
bool cart_mapper_cctl(cart_mapper_t *m, uint8_t addr, uint8_t *data, bool write);

const char *cart_mapper_name(cart_map_type_t type);

#endif
