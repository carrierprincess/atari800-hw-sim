/* ui.h - graphical workbench: modular Atari 800 PCB view, NTSC CRT monitor,
 * oscilloscope, console switches, card slots, and fault injection controls. */
#ifndef UI_H
#define UI_H

#include "sokol_headers.h"
#include "atari800.h"

void ui_init(atari800_t *a, const char *autoload_xex, const char *scope_spec);
void ui_frame(void);
void ui_show_start(bool on);   /* the "What do you want to see?" card */
void ui_event(const sapp_event *ev);
void ui_save_screenshot(const char *path);
int  ui_emulated_frame(void);
void ui_inspect(const char *ref);
void ui_hex(const char *ref);
void ui_disk_view(void);    /* open the 810 disk view */   /* open a hex editor on a chip's memory */
void ui_pin_card(const char *ref);
void ui_browse(void);
bool ui_board_theme(const char *name);   /* board color theme by name; false when there is none of that name */
void ui_live_nets(bool on);              /* color copper by live net state, or by the theme */
void ui_view(float cx, float cy, float zoom);
void ui_apply_fault(const char *spec);
void ui_shutdown(void);
void ui_switch_machine(void);          /* Atari 800 <-> 800XL */

#endif
