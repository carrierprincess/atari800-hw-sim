/* diskview.h - the 810's diskette as the drive sees it: a map of every recorded sector at its
 * true place around each track, the head over it, the FM pulse train under the head, and the
 * bytes of the sector being read. Works on the chip-level drive's media. */
#ifndef DISKVIEW_H
#define DISKVIEW_H

#include "ui_common.h"

void diskview_open(void);
bool diskview_is_open(void);
void diskview_window(struct nk_context *ctx, atari800_t *a, struct nk_rect area);

#endif
