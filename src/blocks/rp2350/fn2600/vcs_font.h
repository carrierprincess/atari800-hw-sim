/* vcs_font.h -- the twelve-column font vcs_render.c draws with. On the cartridge it is compiled
 * into the firmware; here it is the FN12 section of the chip's flash, so this header points
 * vcs_render.c at the font of the chip being run. rp2354a_fn2600.c sets the pointer before each
 * call into vcs_render.c.
 */
#ifndef VCS_FONT_H
#define VCS_FONT_H

#include <stdint.h>

#define VCS_FONT_FIRST 0x20
#define VCS_FONT_LAST  0x7F
#define VCS_FONT_INK_H 5

/* 256 codes x 5 rows, as FN12 holds them */
extern const uint8_t (*fn2600_font12)[5];
#define vcs_font (fn2600_font12 + VCS_FONT_FIRST)

#endif /* VCS_FONT_H */
