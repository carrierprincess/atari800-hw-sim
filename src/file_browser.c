/* file_browser.c - Nuklear file dialog for Atari 800 cartridges & binary load executables. */
#include "file_browser.h"
#include "cartridge.h"
#include <dirent.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum { FE_UP, FE_DIR, FE_FILE };

typedef struct {
    char name[256];
    int  kind;
    char ftype[16];
    char info[128];
    bool bad;
} fentry_t;

static struct {
    bool open, reopen;
    char dir[PATH_MAX];
    char start_dir[PATH_MAX], carts_dir[PATH_MAX], home_dir[PATH_MAX];
    fentry_t *entries;
    int nentries, cap;
    int sel;
    char error[256];
    struct nk_rect bounds;
    char result[PATH_MAX + 300];
    char recent[6][PATH_MAX];
    int nrecent;
    int key_move;
    bool key_enter, key_esc, key_up;
} FB;

static int cmp_fe(const void *a, const void *b) {
    const fentry_t *x = a, *y = b;
    if (x->kind != y->kind) return x->kind - y->kind;
    return strcasecmp(x->name, y->name);
}

static void scan_dir(const char *path) {
    char resolved[PATH_MAX];
    if (!realpath(path, resolved)) return;
    DIR *d = opendir(resolved);
    if (!d) return;

    snprintf(FB.dir, sizeof(FB.dir), "%s", resolved);
    FB.nentries = 0;
    FB.error[0] = 0;

    if (strcmp(FB.dir, "/") != 0) {
        if (FB.nentries == FB.cap) {
            FB.cap = FB.cap ? FB.cap * 2 : 128;
            FB.entries = realloc(FB.entries, (size_t)FB.cap * sizeof(fentry_t));
        }
        fentry_t *up = &FB.entries[FB.nentries++];
        memset(up, 0, sizeof(*up));
        snprintf(up->name, sizeof(up->name), "..");
        up->kind = FE_UP;
        snprintf(up->info, sizeof(up->info), "parent folder");
    }

    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char full[PATH_MAX + 300];
        snprintf(full, sizeof(full), "%s/%s", FB.dir, de->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;

        if (S_ISDIR(st.st_mode)) {
            if (FB.nentries == FB.cap) {
                FB.cap = FB.cap ? FB.cap * 2 : 128;
                FB.entries = realloc(FB.entries, (size_t)FB.cap * sizeof(fentry_t));
            }
            fentry_t *e = &FB.entries[FB.nentries++];
            memset(e, 0, sizeof(*e));
            snprintf(e->name, sizeof(e->name), "%s", de->d_name);
            e->kind = FE_DIR;
            snprintf(e->info, sizeof(e->info), "folder");
        } else if (S_ISREG(st.st_mode)) {
            char info[128];
            bool bad = false;
            const char *kind = atari_file_inspect(full, info, sizeof(info), &bad);
            if (!kind) continue;
            if (FB.nentries == FB.cap) {
                FB.cap = FB.cap ? FB.cap * 2 : 128;
                FB.entries = realloc(FB.entries, (size_t)FB.cap * sizeof(fentry_t));
            }
            fentry_t *e = &FB.entries[FB.nentries++];
            memset(e, 0, sizeof(*e));
            snprintf(e->name, sizeof(e->name), "%s", de->d_name);
            e->kind = FE_FILE;
            snprintf(e->ftype, sizeof(e->ftype), "%s", kind);
            snprintf(e->info, sizeof(e->info), "%s", info);
            e->bad = bad;
        }
    }
    closedir(d);
    qsort(FB.entries, (size_t)FB.nentries, sizeof(fentry_t), cmp_fe);
    FB.sel = FB.nentries > 1 && FB.entries[0].kind == FE_UP ? 1 : 0;
}

void file_browser_init(void) {
    if (!getcwd(FB.start_dir, sizeof(FB.start_dir)))
        snprintf(FB.start_dir, sizeof(FB.start_dir), ".");
    const char *home = getenv("HOME");
    snprintf(FB.home_dir, sizeof(FB.home_dir), "%s", home ? home : FB.start_dir);
    char carts[PATH_MAX + 32];
    snprintf(carts, sizeof(carts), "%s/carts", FB.start_dir);
    struct stat st;
    if (stat(carts, &st) == 0 && S_ISDIR(st.st_mode))
        snprintf(FB.carts_dir, sizeof(FB.carts_dir), "%s", carts);
    snprintf(FB.dir, sizeof(FB.dir), "%s", FB.carts_dir[0] ? FB.carts_dir : FB.start_dir);
}

void file_browser_open(void) {
    FB.open = FB.reopen = true;
    scan_dir(FB.dir[0] ? FB.dir : ".");
}

void file_browser_close(void) { FB.open = false; }
bool file_browser_is_open(void) { return FB.open; }
void file_browser_error(const char *msg) { snprintf(FB.error, sizeof(FB.error), "%s", msg); }

bool file_browser_bounds(struct nk_rect *r) {
    if (!FB.open) return false;
    *r = FB.bounds;
    return true;
}

void file_browser_key(const sapp_event *ev) {
    if (ev->type != SAPP_EVENTTYPE_KEY_DOWN) return;
    switch (ev->key_code) {
    case SAPP_KEYCODE_UP:        FB.key_move = -1; break;
    case SAPP_KEYCODE_DOWN:      FB.key_move = +1; break;
    case SAPP_KEYCODE_ENTER:     FB.key_enter = true; break;
    case SAPP_KEYCODE_BACKSPACE: FB.key_up = true; break;
    case SAPP_KEYCODE_ESCAPE:    FB.key_esc = true; break;
    default: break;
    }
}

const char *file_browser_window(struct nk_context *ctx, struct nk_rect area, bool *run) {
    if (!FB.open) return NULL;
    *run = true;
    const char *picked = NULL;

    if (FB.key_esc) { FB.key_esc = false; FB.open = false; return NULL; }
    if (FB.key_move && FB.nentries > 0) {
        FB.sel += FB.key_move;
        if (FB.sel < 0) FB.sel = 0;
        if (FB.sel >= FB.nentries) FB.sel = FB.nentries - 1;
        FB.key_move = 0;
    }
    if (FB.key_up) {
        FB.key_up = false;
        char parent[PATH_MAX + 8];
        snprintf(parent, sizeof(parent), "%s/..", FB.dir);
        scan_dir(parent);
    }

    float ww = fminf(680, area.w - 32), wh = fminf(460, area.h - 32);
    struct nk_rect wr = nk_rect(area.x + (area.w - ww) / 2, area.y + (area.h - wh) / 2, ww, wh);
    if (FB.reopen) {
        nk_window_show(ctx, "Open Atari File", NK_SHOWN);
        nk_window_set_bounds(ctx, "Open Atari File", wr);
        nk_window_set_focus(ctx, "Open Atari File");
        FB.reopen = false;
    }

    if (nk_begin(ctx, "Open Atari File", wr,
                 NK_WINDOW_BORDER | NK_WINDOW_MOVABLE | NK_WINDOW_TITLE | NK_WINDOW_CLOSABLE)) {
        FB.bounds = nk_window_get_bounds(ctx);

        nk_layout_row_dynamic(ctx, 24, 4);
        if (FB.carts_dir[0] && nk_button_label(ctx, "carts/")) scan_dir(FB.carts_dir);
        if (nk_button_label(ctx, "project/")) scan_dir(FB.start_dir);
        if (nk_button_label(ctx, "home/"))    scan_dir(FB.home_dir);
        if (nk_button_label(ctx, "Up ..")) {
            char parent[PATH_MAX + 8];
            snprintf(parent, sizeof(parent), "%s/..", FB.dir);
            scan_dir(parent);
        }

        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label_colored(ctx, FB.dir, NK_TEXT_LEFT, COL_DIMTEXT);

        nk_layout_row_dynamic(ctx, wh - 165, 1);
        if (nk_group_begin(ctx, "files_list", NK_WINDOW_BORDER)) {
            nk_layout_row_dynamic(ctx, 22, 2);
            for (int i = 0; i < FB.nentries; i++) {
                const fentry_t *e = &FB.entries[i];
                nk_bool is_sel = (i == FB.sel);
                char label[280];
                snprintf(label, sizeof(label), e->kind == FE_DIR ? "[%s]" : "%s", e->name);
                if (nk_selectable_label(ctx, label, NK_TEXT_LEFT, &is_sel)) {
                    if (FB.sel == i) FB.key_enter = true;
                    FB.sel = i;
                }
                struct nk_color ic = e->bad ? COL_FAULT :
                                     !strcmp(e->ftype, "cartridge") ? role_color[ROLE_ROM] :
                                     !strcmp(e->ftype, "disk")      ? role_color[ROLE_CUSTOM] :
                                     !strcmp(e->ftype, "program")   ? role_color[ROLE_RAM] : COL_DIMTEXT;
                nk_label_colored(ctx, e->info, NK_TEXT_LEFT, ic);
            }
            nk_group_end(ctx);
        }

        if (FB.error[0]) {
            nk_layout_row_dynamic(ctx, 18, 1);
            nk_label_colored(ctx, FB.error, NK_TEXT_LEFT, COL_FAULT);
        }

        nk_layout_row_dynamic(ctx, 26, 3);
        const fentry_t *cur = (FB.sel >= 0 && FB.sel < FB.nentries) ? &FB.entries[FB.sel] : NULL;
        const char *act = (!cur || cur->kind != FE_FILE) ? "Open Folder" :
                          !strcmp(cur->ftype, "cartridge") ? "Insert Cartridge" :
                          !strcmp(cur->ftype, "disk")      ? "Mount & Boot D1:" : "Load & Run .XEX";
        if (nk_button_label(ctx, act)) FB.key_enter = true;
        if (cur && cur->kind == FE_FILE && !strcmp(cur->ftype, "program")) {
            if (nk_button_label(ctx, "Load Only")) { *run = false; FB.key_enter = true; }
        } else if (cur && cur->kind == FE_FILE && !strcmp(cur->ftype, "disk")) {
            if (nk_button_label(ctx, "Mount Only (no reboot)")) { *run = false; FB.key_enter = true; }
        } else {
            nk_spacing(ctx, 1);
        }
        if (nk_button_label(ctx, "Cancel")) FB.open = false;

        if (FB.key_enter && cur) {
            FB.key_enter = false;
            if (cur->kind == FE_UP || cur->kind == FE_DIR) {
                char next[PATH_MAX + 300];
                snprintf(next, sizeof(next), "%s/%s", FB.dir, cur->name);
                scan_dir(next);
            } else if (!cur->bad) {
                snprintf(FB.result, sizeof(FB.result), "%s/%s", FB.dir, cur->name);
                picked = FB.result;
                FB.open = false;
            }
        }
        FB.key_enter = false;
    } else {
        FB.open = false;
    }
    nk_end(ctx);
    return picked;
}

void file_browser_add_recent(const char *path) {
    char resolved[PATH_MAX];
    const char *p = realpath(path, resolved) ? resolved : path;
    for (int i = 0; i < FB.nrecent; i++) {
        if (!strcmp(FB.recent[i], p)) {
            memmove(FB.recent[1], FB.recent[0], (size_t)i * PATH_MAX);
            snprintf(FB.recent[0], PATH_MAX, "%s", p);
            return;
        }
    }
    if (FB.nrecent < 6) FB.nrecent++;
    memmove(FB.recent[1], FB.recent[0], (size_t)(FB.nrecent - 1) * PATH_MAX);
    snprintf(FB.recent[0], PATH_MAX, "%s", p);
}

int file_browser_recent_count(void) { return FB.nrecent; }
const char *file_browser_recent(int i) { return FB.recent[i]; }
