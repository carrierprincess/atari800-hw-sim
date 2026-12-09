/* file_browser.h - Nuklear in-window file browser for Atari .rom/.car cartridges & .xex programs. */
#ifndef FILE_BROWSER_H
#define FILE_BROWSER_H

#include "ui_common.h"

void        file_browser_init(void);
void        file_browser_open(void);
void        file_browser_close(void);
bool        file_browser_is_open(void);
const char *file_browser_window(struct nk_context *ctx, struct nk_rect area, bool *run);
void        file_browser_error(const char *msg);
void        file_browser_key(const sapp_event *ev);
bool        file_browser_bounds(struct nk_rect *r);

void        file_browser_add_recent(const char *path);
int         file_browser_recent_count(void);
const char *file_browser_recent(int i);

#endif
