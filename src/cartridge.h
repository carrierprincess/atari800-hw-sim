/* cartridge.h - tells what kind of file a path names: a cartridge image or an Atari DOS binary
 * load (.xex / .com / .obx). The cartridge itself is a block: blocks/cart. */
#ifndef CARTRIDGE_H
#define CARTRIDGE_H

#include <stdint.h>
#include <stdbool.h>

/* Inspect a .rom / .car / .bin / .xex / .com / .obx file:
 * returns "cartridge" or "program", or NULL if unsupported. */
const char *atari_file_inspect(const char *path, char *info, int info_len, bool *bad);

#endif
