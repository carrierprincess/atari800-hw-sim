/* memchip.c - a byte-wide memory chip as a block: see memchip.h. */
#include "memchip.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chips/chip_record.h"
#include "chips/memchip.h"
#include "links/chip_pins.h"
#include "links/chip_socket.h"
#include <stddef.h>
#include "graph/state.h"

typedef struct {
    block_t   blk;
    port_t    port[2];          /* PINS, WINDOW */
    memchip_t chip;
    float     volts[MEMCHIP_MAX_PINS + 1];
    float     uv;               /* the irradiance on the window since the last settle */
    char      json[640];
} mc_t;

static mc_t *self(const block_t *b) { return b->self; }

/* What the chip sees on pin k: the voltage the other side puts out, or 5 V / 0 V from a driven
 * level, or nothing (NaN) where nothing drives the pin. */
static float pin_volts(const port_t *p, int k) {
    const pin_run_t *r = port_in_run(p, k);
    if (r && r->n) return r->v[r->n - 1];
    drive_t d = p->in[k];
    if (DRV_STRENGTH(d) == S_Z) return NAN;
    return DRV_LEVEL(d) ? 5.0f : 0.0f;
}

static void mc_settle(block_t *b) {
    mc_t *m = self(b);
    port_t *p = &m->port[0];
    if (m->chip.part->kind == MP_EPROM) {
        const pin_run_t *r = port_in_run(&m->port[1], 1);
        memchip_uv(&m->chip, b->now, m->uv);            /* the light that fell since last time */
        m->uv = r && r->n ? r->v[r->n - 1] : 0.0f;
    }
    /* a socket that puts out no analog runs gives only levels: 5 V or 0 V, or nothing */
    const port_t *far = p->link ? (p->link->a == p ? p->link->b : p->link->a) : NULL;
    if (far && far->run)
        for (int k = 1; k <= p->npins; k++) m->volts[k] = pin_volts(p, k);
    else
        for (int k = 1; k <= p->npins; k++) {
            drive_t d = p->in[k];
            m->volts[k] = DRV_STRENGTH(d) == S_Z ? NAN : DRV_LEVEL(d) ? 5.0f : 0.0f;
        }
    memchip_eval(&m->chip, b->now, p->in, m->volts, p->out);
}

/* Pulled from a socket: the chip loses its supply. */
static void mc_plugged(block_t *b, port_t *p) {
    mc_t *m = self(b);
    if (p == &m->port[0] && !p->link) memchip_power_lost(&m->chip);
    if (p == &m->port[1]) { m->uv = 0.0f; m->chip.uv_t = 0; }     /* under a lamp, or out from under it */
}

static uint32_t next_serial = 0x5EED1u;

block_t *memchip_create(const char *part, char *msg, size_t msglen) {
    const mempart_t *mp = mempart_find(part);
    if (!mp) { snprintf(msg, msglen, "no part %s", part ? part : "(none)"); return NULL; }
    mc_t *m = calloc(1, sizeof *m);
    if (!m) { snprintf(msg, msglen, "out of memory"); return NULL; }
    next_serial = next_serial * 1103515245u + 12345u;
    if (!memchip_init(&m->chip, mp, next_serial)) { free(m); snprintf(msg, msglen, "%s: bad pin table", part); return NULL; }
    m->blk.cls = &MEMCHIP_BLOCK;
    m->blk.self = m;
    snprintf(m->blk.name, sizeof m->blk.name, "%s", mp->part);
    /* the family names the package: it must outlive this call */
    const char *fam = mp->pins == 24 ? SOCKET_DIP24_FAMILY : mp->pins == 28 ? SOCKET_DIP28_FAMILY : SOCKET_DIP32_FAMILY;
    bool ok = port_init_wires(&m->port[0], &m->blk, "PINS", fam, mp->pins);
    m->blk.nports = 1;
    if (ok && mp->kind == MP_EPROM) {
        ok = port_init_wires(&m->port[1], &m->blk, "WINDOW", UV_WINDOW_FAMILY, 1);
        m->port[1].tight = true;
        m->blk.nports = 2;
    }
    if (!ok) { memchip_free(&m->chip); free(m); snprintf(msg, msglen, "out of memory"); return NULL; }
    m->blk.ports = m->port;
    for (int k = 0; k <= MEMCHIP_MAX_PINS; k++) m->volts[k] = NAN;
    return &m->blk;
}

port_t *memchip_pins(block_t *b) { return &self(b)->port[0]; }
port_t *memchip_window(block_t *b) { return self(b)->blk.nports > 1 ? &self(b)->port[1] : NULL; }
const char *memchip_part(const block_t *b) { return self(b)->chip.part->part; }

bool memchip_factory(block_t *b, const uint8_t *data, size_t len, char *msg, size_t msglen) {
    mc_t *m = self(b);
    if (m->chip.part->kind != MP_MASK) { snprintf(msg, msglen, "%s is not a mask ROM", m->chip.part->part); return false; }
    if (!memchip_set_mask(&m->chip, data, len)) {
        snprintf(msg, msglen, "%s holds %u bytes, not %zu", m->chip.part->part, m->chip.part->size, len);
        return false;
    }
    return true;
}

uint8_t memchip_read(block_t *b, uint32_t addr) { return memchip_peek(&self(b)->chip, addr, 5.0f); }

static uint32_t total_wear(const memchip_t *c) {
    uint32_t w = c->erasures;
    for (uint32_t i = 0; i < c->nwear; i++) if (c->wear[i] > w) w = c->wear[i];
    return w;
}

uint8_t *memchip_record(block_t *b, const char *label, const char *origin_json, size_t *len) {
    mc_t *m = self(b);
    memchip_t *c = &m->chip;
    uint32_t size = c->part->size;
    uint8_t *contents = malloc(size);
    size_t sl = memchip_state_size(c);
    uint8_t *state = malloc(sl);
    uint8_t *rec = NULL;
    if (contents && state) {
        memchip_state_save(c, state);
        for (uint32_t a = 0; a < size; a++) contents[a] = memchip_peek(c, a, 5.0f);
        char id[40];
        snprintf(id, sizeof id, "%s-%08x", c->part->part, c->serial);
        rec = chip_record_make(id, c->part->part, label, origin_json, contents, size, state, (uint32_t)sl,
                               total_wear(c), c->damaged, len);
    }
    free(contents);
    free(state);
    return rec;
}

block_t *memchip_from_record(const uint8_t *rec, size_t len, char *msg, size_t msglen) {
    chip_record_t r;
    if (!chip_record_parse(rec, len, &r)) { snprintf(msg, msglen, "not a chip record, or its contents do not match its hash"); return NULL; }
    block_t *b = memchip_create(r.part, msg, msglen);
    if (!b) return NULL;
    mc_t *m = self(b);
    bool ok = r.state ? memchip_state_load(&m->chip, r.state, r.state_len)
                      : m->chip.part->kind == MP_MASK && memchip_set_mask(&m->chip, r.contents, r.size);
    if (!ok) {
        snprintf(msg, msglen, "the record's state does not fit a %s", r.part);
        MEMCHIP_BLOCK.destroy(b);
        return NULL;
    }
    return b;
}

static const char *kind_name(int k) {
    switch (k) {
    case MP_MASK: return "mask ROM";
    case MP_EPROM: return "UV EPROM";
    case MP_OTP: return "OTP EPROM";
    case MP_EEPROM: return "EEPROM";
    default: return "flash";
    }
}

const char *memchip_json(block_t *b) {
    mc_t *m = self(b);
    memchip_t *c = &m->chip;
    uint32_t size = c->part->size;
    uint8_t *contents = malloc(size);
    char sha[65] = "";
    if (contents) {
        for (uint32_t a = 0; a < size; a++) contents[a] = memchip_peek(c, a, 5.0f);
        chip_sha256_hex(contents, size, sha);
        free(contents);
    }
    snprintf(m->json, sizeof m->json,
             "{\"part\":\"%s\",\"maker\":\"%s\",\"what\":\"%s\",\"kind\":\"%s\",\"pins\":%d,\"size\":%u,"
             "\"tacc_ns\":%u,\"sha256\":\"%s\",\"wear\":%u,\"endurance\":%u,\"uv_erasures\":%u,\"damaged\":%s,\"damage\":\"%s\"}",
             c->part->part, c->part->maker, c->part->what, kind_name(c->part->kind), c->part->pins, size, c->part->tacc,
             sha, total_wear(c), c->part->endurance, c->erasures, c->damaged ? "true" : "false", c->damage);
    return m->json;
}

static void mc_destroy(block_t *b) {
    mc_t *m = self(b);
    for (int i = 0; i < m->blk.nports; i++) port_free(&m->port[i]);
    memchip_free(&m->chip);
    free(m);
}

static block_t *create_default(void) {
    char msg[64];
    return memchip_create("27C128", msg, sizeof msg);
}

/* ---- save states ----
 *
 * The chip's own record: which part it is (a chip of another part is refused: the part sets the
 * package and the pins, made with the block), then everything it holds and is doing: its
 * contents, each EPROM bit's charge, wear, damage, the read timing, a program pulse or self-timed
 * write under way, the voltages on its pins and the light on its window. */
static const state_keep_t save_keep[] = { STATE_KEEP(mc_t, chip.part), STATE_KEEP(mc_t, chip.bytes),
                                          STATE_KEEP(mc_t, chip.u), STATE_KEEP(mc_t, chip.wear) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void mc_save(block_t *b, state_out_t *o) {
    const mc_t *m = self(b);
    const memchip_t *c = &m->chip;
    state_str(o, c->part->part);
    state_put_struct(o, "memory chip", m, offsetof(mc_t, chip), offsetof(mc_t, json), save_keep, SAVE_NKEEP);
    state_blob(o, c->bytes, c->part->size);
    state_blob(o, c->u, c->u ? (size_t)c->part->size * 8 * sizeof *c->u : 0);
    state_blob(o, c->wear, (size_t)c->nwear * sizeof *c->wear);
}

static const char *mc_load(block_t *b, state_in_t *in) {
    mc_t *m = self(b);
    memchip_t *c = &m->chip;
    char part[32];
    if (!state_get_str(in, part, sizeof part)) return NULL;
    if (strcmp(part, c->part->part)) {
        snprintf(in->why, sizeof in->why, "it is a %s in the state file and a %s on the bench", part, c->part->part);
        return in->why;
    }
    uint32_t nwear = c->nwear;
    state_get_struct(in, "memory chip", m, offsetof(mc_t, chip), offsetof(mc_t, json), save_keep, SAVE_NKEEP);
    if (state_ok(in) && c->nwear != nwear) return "its wear table does not fit its part";
    state_get_blob(in, c->bytes, c->part->size);
    state_get_blob(in, c->u, c->u ? (size_t)c->part->size * 8 * sizeof *c->u : 0);
    state_get_blob(in, c->wear, (size_t)c->nwear * sizeof *c->wear);
    return NULL;
}

/* The part is the chip's one parameter, and it makes the package: a chip is made over as another
 * part only while nothing is plugged into it (as a saved bench is rebuilt). */
static const char *mc_set(block_t *b, const char *key, const char *value) {
    mc_t *m = self(b);
    if (strcmp(key, "part")) return "a memory chip has no such parameter: there is part";
    if (!strcmp(value, m->chip.part->part)) return NULL;
    for (int i = 0; i < m->blk.nports; i++)
        if (m->port[i].link) return "the chip must be out of its socket to be made another part";
    char msg[80];
    block_t *nb = memchip_create(value, msg, sizeof msg);
    if (!nb) return "no such part";
    mc_t *n = self(nb);
    char name[sizeof m->blk.name];
    memcpy(name, m->blk.name, sizeof name);
    for (int i = 0; i < m->blk.nports; i++) port_free(&m->port[i]);
    memchip_free(&m->chip);
    *m = *n;
    free(n);
    m->blk.self = m;
    m->blk.ports = m->port;
    for (int i = 0; i < m->blk.nports; i++) m->port[i].owner = &m->blk;
    memcpy(m->blk.name, name, sizeof name);
    return NULL;
}

static void mc_params(block_t *b, void (*put)(void *ctx, const char *key, const char *value), void *ctx) {
    put(ctx, "part", self(b)->chip.part->part);
}

const block_class_t MEMCHIP_BLOCK = {
    .type = "memchip", .title = "Memory chip",
    .create = create_default, .destroy = mc_destroy, .settle = mc_settle, .plugged = mc_plugged,
    .state_version = 1, .save = mc_save, .load = mc_load, .set = mc_set, .params = mc_params,
};
