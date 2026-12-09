/* inspector.h - datasheet-style IC inspector & zoomed internal gate diagrams. */
#ifndef INSPECTOR_H
#define INSPECTOR_H

#include "ui_common.h"

typedef struct { float x, y; int side; bool valid; } pinpos_t;

bool chip_has_diagram(const atari800_t *a, int part);
bool chip_diagram(struct nk_command_buffer *cv, struct nk_context *ctx, const atari800_t *a,
                  const uint8_t *net_state, int part, struct nk_rect body,
                  const pinpos_t *pos, float pitch);

void inspector_open(atari800_t *a, int part);
int  inspector_current(void);
int  inspector_window(struct nk_context *ctx, atari800_t *a, const uint8_t *net_state, struct nk_rect area);
bool inspector_bounds(struct nk_rect *r);

#endif
