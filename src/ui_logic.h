/* ui_logic.h - the logic analyzer dock under the bench, its state list, and the probe flags
 * drawn on the boards (the recording itself is logic.c). */
#ifndef UI_LOGIC_H
#define UI_LOGIC_H

#include "ui_common.h"

bool  la_dock_open(void);
/* Closing stops the recording and hides the flags; the channels are kept for next time. */
void  la_dock_set_open(atari800_t *a, bool on);
float la_dock_height(float H);
void  la_window(struct nk_context *ctx, atari800_t *a, struct nk_rect r);
/* Probe flags at the probed pins; area/ox/oy/zoom are the board view's transform. */
void  la_draw_probes(struct nk_command_buffer *cv, struct nk_context *ctx, atari800_t *a,
                     struct nk_rect area, float ox, float oy, float zoom);
int   la_channel_of(const atari800_t *a, int pin);      /* -1 when not probed */
void  la_toggle_pin(atari800_t *a, int pin);
enum { LA_PRESET_SIO, LA_PRESET_CPU, LA_PRESET_STICK };
void  la_preset(atari800_t *a, int which);
struct nk_color la_channel_color(int ch);

#endif
