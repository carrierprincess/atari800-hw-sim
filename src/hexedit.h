/* hexedit.h - live hex editor windows for the memory inside chips (DRAM banks, ROMs, the 810's
 * firmware and RAM). Values refresh every frame while the machine runs; bytes that just changed
 * are highlighted, and typed hex digits are written straight into the chip. */
#ifndef HEXEDIT_H
#define HEXEDIT_H

#include "ui_common.h"

/* Open an editor on `m`, or bring an existing one for the same memory to the front. */
void hexedit_open(const atari800_mem_t *m);
/* Draw every open editor. */
void hexedit_windows(struct nk_context *ctx, atari800_t *a, struct nk_rect area);
/* True while an editor has a byte selected: keys belong to it, not to the Atari keyboard. */
bool hexedit_wants_keys(void);
/* A key or character event for the focused editor. */
void hexedit_key(atari800_t *a, const sapp_event *ev);
/* Close every editor (the machine they look into is going away). */
void hexedit_close_all(void);

#endif
