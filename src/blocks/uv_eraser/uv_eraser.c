/* uv_eraser.c - a UV EPROM eraser as a block: see uv_eraser.h. */
#include "uv_eraser.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/uv_window.h"
#include "links/chip_pins.h"

#define SECOND 1000000000000ull         /* picoseconds */

typedef struct {
    block_t  blk;
    port_t   tray[UV_ERASER_PLACES];
    int      minutes;
    float    mw_cm2;
    bool     lamp;
    uint64_t off_at;
    char     json[160];
} uv_t;

static uv_t *self(const block_t *b) { return b->self; }

/* Puts the lamp's light (or none) on every tray place and lets each chip there take it. */
static void shine(uv_t *u) {
    for (int i = 0; i < UV_ERASER_PLACES; i++) {
        port_t *t = &u->tray[i];
        if (u->lamp) pin_drive_samples(t, 1, &u->mw_cm2, 1, 1.0, u->blk.now);
        else pin_drive_no_samples(t, 1);
        port_exchange(t);
    }
}

static ps_t uv_step(block_t *b) {
    uv_t *u = self(b);
    if (u->lamp && b->now >= u->off_at) u->lamp = false;
    shine(u);
    return b->now + SECOND;
}

void uv_eraser_start(block_t *b) {
    uv_t *u = self(b);
    u->lamp = true;
    u->off_at = b->now + (uint64_t)u->minutes * 60ull * SECOND;
    shine(u);
}

void uv_eraser_stop(block_t *b) {
    uv_t *u = self(b);
    u->lamp = false;
    shine(u);
}

const char *uv_eraser_json(block_t *b) {
    uv_t *u = self(b);
    uint64_t left = u->lamp && u->off_at > b->now ? (u->off_at - b->now) / SECOND : 0;
    snprintf(u->json, sizeof u->json, "{\"lamp\":%s,\"remaining_s\":%llu,\"minutes\":%d,\"mw_cm2\":%.1f}",
             u->lamp ? "true" : "false", (unsigned long long)left, u->minutes, (double)u->mw_cm2);
    return u->json;
}

static const char *uv_set(block_t *b, const char *key, const char *value) {
    uv_t *u = self(b);
    if (!strcmp(key, "minutes")) {
        int m = atoi(value);
        if (m < 1 || m > 60) return "the timer runs 1 to 60 minutes";
        u->minutes = m;
        return NULL;
    }
    if (!strcmp(key, "lamp")) {
        float v = (float)atof(value);
        if (v <= 0.0f || v > 50.0f) return "the lamp gives 0 to 50 mW/cm^2";
        u->mw_cm2 = v;
        return NULL;
    }
    return "no such parameter";
}

block_t *uv_eraser_create(void) {
    uv_t *u = calloc(1, sizeof *u);
    if (!u) return NULL;
    u->blk.cls = &UV_ERASER_BLOCK;
    u->blk.self = u;
    snprintf(u->blk.name, sizeof u->blk.name, "UV eraser");
    static const char *names[UV_ERASER_PLACES] = { "TRAY1", "TRAY2", "TRAY3", "TRAY4" };
    for (int i = 0; i < UV_ERASER_PLACES; i++) {
        if (!port_init_wires(&u->tray[i], &u->blk, names[i], UV_WINDOW_FAMILY, 1) || !port_init_runs(&u->tray[i])) {
            for (int k = 0; k <= i; k++) port_free(&u->tray[k]);
            free(u);
            return NULL;
        }
        u->tray[i].tight = true;
    }
    u->blk.ports = u->tray;
    u->blk.nports = UV_ERASER_PLACES;
    u->minutes = 20;
    u->mw_cm2 = 12.0f;
    return &u->blk;
}

static void uv_destroy(block_t *b) {
    uv_t *u = self(b);
    for (int i = 0; i < UV_ERASER_PLACES; i++) port_free(&u->tray[i]);
    free(u);
}

const block_class_t UV_ERASER_BLOCK = {
    .type = "uv-eraser", .title = "UV EPROM eraser",
    .create = uv_eraser_create, .destroy = uv_destroy, .step = uv_step, .set = uv_set,
};
