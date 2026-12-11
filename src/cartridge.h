/* cartridge.h - Atari 800 Left (J109) and Right (J108) ROM cartridges, plus
 * Atari DOS binary load (.xex / .com / .obx) freezer-style DRAM loader. */
#ifndef CARTRIDGE_H
#define CARTRIDGE_H

#include <stdint.h>
#include <stdbool.h>

enum {
    CART_NONE = 0,
    CART_LEFT_8K,       /* $A000-$BFFF (/S5 low, drives RD5 high on J109) */
    CART_LEFT_16K,      /* $8000-$BFFF (/S4 or /S5 low, drives RD4 & RD5 high on J109) */
    CART_RIGHT_8K,      /* $8000-$9FFF (/S4 low, drives RD4 high on J108) */
};

typedef struct {
    int     kind;
    char    name[128];
    uint8_t rom[16384];
} atari_cart_t;

/* Inspect a .rom / .car / .bin / .xex / .com / .obx file:
 * returns "cartridge" or "program", or NULL if unsupported. */
const char *atari_file_inspect(const char *path, char *info, int info_len, bool *bad);

/* Load a raw 8K/16K ROM or Atari800 CART-header (.car) image. */
bool atari_cart_load(atari_cart_t *c, const char *path, bool right_slot, char *msg, int msglen);
void atari_cart_load_builtin_basic(atari_cart_t *c);
void atari_cart_load_fuji_basic(atari_cart_t *c);     /* our own BASIC, a 16K left cartridge */
void atari_cart_clear(atari_cart_t *c);

#endif
