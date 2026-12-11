/* disk2_drive.c - an Apple Disk II drive as a block: see disk2_drive.h.
 *
 * The disk is a magnetic surface (flux.h). Reading runs the head over it at the spindle's
 * speed; writing puts the level of the card's WR DATA line on the surface, as the drive's write
 * current follows it. */
#include "disk2_drive.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flux.h"
#include <stddef.h>
#include "graph/state.h"

#define DISK2_REV_SAMPLES   800000      /* 200 ms a revolution (300 RPM) in 250 ns samples */
#define DISK2_QTRACKS       160         /* head positions, in quarter tracks */
#define STEP_US             0.489975    /* one clock of the card's sequencer */
#define STEP_PS             ((ps_t)(STEP_US * 1e6))
#define SPINUP_STEPS        100000.0    /* ~50 ms time constant */

typedef struct {
    block_t  blk;
    port_t   cable;
    flux_track_t tracks[DISK2_QTRACKS];
    int8_t   tmap[DISK2_QTRACKS];   /* surface for each head position, -1 = nothing recorded */
    int      ntracks;
    flux_head_t head;
    int      halftrack;             /* 0-69 */
    double   speed;                 /* fraction of 300 RPM */
    bool     media_in, media_wp, wp_switch, dirty, was_writing;
    char     name[128];
} d2drive_t;

static d2drive_t *self(const block_t *b) { return b->self; }
static bool strong(drive_t v, int level) { return DRV_STRENGTH(v) >= S_STRONG && DRV_LEVEL(v) == level; }

/* ------------------------------------------------------------------------ */
/* Disk images                                                               */
/* ------------------------------------------------------------------------ */

typedef struct { uint8_t *bits; int n, cap; } bitbuf_t;

static void put_bits(bitbuf_t *b, unsigned v, int count) {
    for (int i = count - 1; i >= 0; i--) {
        if (b->n >= b->cap) return;
        if ((v >> i) & 1) b->bits[b->n >> 3] |= (uint8_t)(0x80 >> (b->n & 7));
        b->n++;
    }
}
static void put_sync(bitbuf_t *b, int count) { for (int i = 0; i < count; i++) put_bits(b, 0xFF << 2, 10); }
static void put_44(bitbuf_t *b, uint8_t v) { put_bits(b, (v >> 1) | 0xAA, 8); put_bits(b, v | 0xAA, 8); }

static const uint8_t gcr62[64] = {
    0x96,0x97,0x9A,0x9B,0x9D,0x9E,0x9F,0xA6, 0xA7,0xAB,0xAC,0xAD,0xAE,0xAF,0xB2,0xB3,
    0xB4,0xB5,0xB6,0xB7,0xB9,0xBA,0xBB,0xBC, 0xBD,0xBE,0xBF,0xCB,0xCD,0xCE,0xCF,0xD3,
    0xD6,0xD7,0xD9,0xDA,0xDB,0xDC,0xDD,0xDE, 0xDF,0xE5,0xE6,0xE7,0xE9,0xEA,0xEB,0xEC,
    0xED,0xEE,0xEF,0xF2,0xF3,0xF4,0xF5,0xF6, 0xF7,0xF9,0xFA,0xFB,0xFC,0xFD,0xFE,0xFF,
};

/* A 256 byte sector as DOS 3.3 records it: 86 six-bit values made of the low two bits of every
 * byte, then the 256 high six bits, each written exclusive-ORed with the one before, and a
 * checksum. */
static void put_sector_data(bitbuf_t *b, const uint8_t *s) {
    uint8_t v[342];
    for (int k = 0; k < 86; k++) {
        unsigned a = 0;
        int src[3] = { k + 172, k + 86, k };
        for (int j = 0; j < 3; j++) {
            unsigned two = src[j] < 256 ? s[src[j]] & 3u : 0;
            a = a << 2 | (two & 1) << 1 | two >> 1;
        }
        v[k] = (uint8_t)a;
    }
    for (int i = 0; i < 256; i++) v[86 + i] = s[i] >> 2;
    uint8_t prev = 0;
    for (int i = 0; i < 342; i++) { put_bits(b, gcr62[v[i] ^ prev], 8); prev = v[i]; }
    put_bits(b, gcr62[prev], 8);
}

/* Sector that DOS 3.3 keeps in each physical position around the track. */
static const uint8_t dos_order[16] = { 0, 7, 14, 6, 13, 5, 12, 4, 11, 3, 10, 2, 9, 1, 8, 15 };

static bool insert_sectors(d2drive_t *d, const uint8_t *data) {
    uint8_t cells[6400];
    for (int t = 0; t < 35; t++) {
        bitbuf_t b = { cells, 0, (int)sizeof(cells) * 8 };
        memset(cells, 0, sizeof(cells));
        for (int p = 0; p < 16; p++) {
            put_sync(&b, 18);
            put_bits(&b, 0xD5AA96, 24);
            put_44(&b, 254); put_44(&b, (uint8_t)t); put_44(&b, (uint8_t)p); put_44(&b, (uint8_t)(254 ^ t ^ p));
            put_bits(&b, 0xDEAAEB, 24);
            put_sync(&b, 6);
            put_bits(&b, 0xD5AAAD, 24);
            put_sector_data(&b, data + (t * 16 + dos_order[p]) * 256);
            put_bits(&b, 0xDEAAEB, 24);
        }
        if (!flux_track_alloc(&d->tracks[t], DISK2_REV_SAMPLES)) return false;
        d->ntracks = t + 1;
        flux_write_cells(&d->tracks[t], cells, b.n);
        /* The head also picks the track up a quarter track either side of center. */
        for (int q = t * 4 - 1; q <= t * 4 + 1; q++) if (q >= 0 && q < DISK2_QTRACKS) d->tmap[q] = (int8_t)t;
    }
    return true;
}

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }

/* WOZ 1 and 2: a track map of 160 quarter tracks and a bit stream for each recorded track. */
static bool insert_woz(d2drive_t *d, const uint8_t *f, int len, char *msg, int msglen) {
    bool v2 = f[3] == '2';
    const uint8_t *tmap = NULL, *trks = NULL;
    uint32_t trks_len = 0;
    for (int at = 12; at + 8 <= len;) {
        uint32_t sz = le32(f + at + 4);
        if ((uint32_t)(len - at - 8) < sz) break;
        if (!memcmp(f + at, "TMAP", 4) && sz >= 160) tmap = f + at + 8;
        if (!memcmp(f + at, "TRKS", 4)) { trks = f + at + 8; trks_len = sz; }
        if (!memcmp(f + at, "INFO", 4) && sz >= 3) d->media_wp = f[at + 8 + 2] != 0;
        at += 8 + (int)sz;
    }
    if (!tmap || !trks) { snprintf(msg, (size_t)msglen, "WOZ image has no track map or no tracks"); return false; }
    int8_t surf_of[160];
    memset(surf_of, -1, sizeof(surf_of));
    for (int q = 0; q < DISK2_QTRACKS; q++) {
        int ti = tmap[q];
        if (ti == 0xFF || ti >= 160) continue;
        if (surf_of[ti] < 0) {
            const uint8_t *bits;
            uint32_t nbits;
            if (v2) {
                if ((uint32_t)ti * 8 + 8 > trks_len) continue;
                const uint8_t *e = trks + ti * 8;
                uint32_t start = le16(e) * 512u;
                nbits = le32(e + 4);
                if (!nbits || start + (nbits + 7) / 8 > (uint32_t)len) continue;
                bits = f + start;
            } else {
                if ((uint32_t)(ti + 1) * 6656 > trks_len) continue;
                bits = trks + ti * 6656;
                nbits = le16(bits + 6648);
                if (!nbits || nbits > 6646 * 8) continue;
            }
            if (!flux_track_alloc(&d->tracks[d->ntracks], DISK2_REV_SAMPLES)) return false;
            flux_write_cells(&d->tracks[d->ntracks], bits, (int)nbits);
            surf_of[ti] = (int8_t)d->ntracks++;
        }
        d->tmap[q] = surf_of[ti];
    }
    if (!d->ntracks) { snprintf(msg, (size_t)msglen, "WOZ image holds no readable tracks"); return false; }
    return true;
}

void disk2_drive_eject(block_t *b) {
    d2drive_t *d = self(b);
    for (int i = 0; i < d->ntracks; i++) flux_track_free(&d->tracks[i]);
    d->ntracks = 0;
    memset(d->tmap, -1, sizeof(d->tmap));
    d->media_in = d->media_wp = d->dirty = false;
    d->name[0] = 0;
}

bool disk2_drive_insert(block_t *b, const uint8_t *data, int len, const char *name, char *msg, int msglen) {
    d2drive_t *d = self(b);
    disk2_drive_eject(b);
    bool ok;
    const char *kind;
    if (len >= 12 && !memcmp(data, "WOZ", 3) && (data[3] == '1' || data[3] == '2')) {
        ok = insert_woz(d, data, len, msg, msglen);
        kind = "WOZ flux image";
    } else if (len == 143360) {
        ok = insert_sectors(d, data);
        if (!ok) snprintf(msg, (size_t)msglen, "out of memory");
        kind = "35 tracks of 16 sectors, written out as flux";
    } else {
        snprintf(msg, (size_t)msglen, "%s: not a 140K sector image or a WOZ image (%d bytes)", name, len);
        return false;
    }
    if (!ok) { disk2_drive_eject(b); return false; }
    d->media_in = true;
    snprintf(d->name, sizeof(d->name), "%s", name);
    snprintf(msg, (size_t)msglen, "%s: %s (%s)", b->name, name, kind);
    return true;
}

bool disk2_drive_insert_file(block_t *b, const char *path, char *msg, int msglen) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(msg, (size_t)msglen, "cannot open %s", path); return false; }
    uint8_t *buf = malloc(4 << 20);
    if (!buf) { fclose(f); snprintf(msg, (size_t)msglen, "out of memory"); return false; }
    int len = (int)fread(buf, 1, 4 << 20, f);
    fclose(f);
    const char *base = strrchr(path, '/');
    bool ok = disk2_drive_insert(b, buf, len, base ? base + 1 : path, msg, msglen);
    free(buf);
    return ok;
}

void disk2_drive_set_write_protect(block_t *b, bool on) { self(b)->wp_switch = on; }
/* The spindle turns while the motor has its supply; without it the drive has stopped. */
bool disk2_drive_spinning(const block_t *b) {
    const d2drive_t *d = self(b);
    const drive_t *in = d->cable.in;
    return d->speed > 0.05 && strong(in[A2DISK_12V_A], 1) && (strong(in[A2DISK_GND_A], 0) || strong(in[A2DISK_GND_B], 0));
}
int  disk2_drive_halftrack(const block_t *b) { return self(b)->halftrack; }
bool disk2_drive_written(const block_t *b) { return self(b)->dirty; }

/* ------------------------------------------------------------------------ */
/* The drive                                                                 */
/* ------------------------------------------------------------------------ */

static void let_go(d2drive_t *d) {
    for (int pin = 1; pin <= A2DISK_PINS; pin++) d->cable.out[pin] = DRV_Z;
}

/* The head sits where the energized phase pulls it: phase p holds at half tracks p, p+4, ... */
static void stepper(d2drive_t *d, uint8_t phases) {
    for (int dir = 1; dir >= -1; dir -= 2) {
        int want = (d->halftrack + dir) & 3;
        if ((phases & (1 << want)) && !(phases & (1 << (d->halftrack & 3)))) {
            int h = d->halftrack + dir;
            if (h >= 0 && h < 70) d->halftrack = h;
            return;
        }
    }
}

/* One clock of the card's sequencer. The drive's logic runs from +5 V and its motor and stepper
 * from +12 V, both against the cable's ground; the inputs are TTL, so an open line reads high. */
static ps_t drive_step(block_t *b) {
    d2drive_t *d = self(b);
    const drive_t *in = d->cable.in;
    bool ground = strong(in[A2DISK_GND_A], 0) || strong(in[A2DISK_GND_B], 0);
    bool logic = ground && strong(in[A2DISK_5V_A], 1);
    bool motor_supply = ground && strong(in[A2DISK_12V_A], 1);
    if (!logic) {
        let_go(d);
        d->speed -= d->speed / SPINUP_STEPS;
        return b->now + STEP_PS;
    }
#define HIGH(pin) (DRV_STRENGTH(in[pin]) == S_Z || DRV_LEVEL(in[pin]))
    bool enabled = !HIGH(A2DISK_ENABLE);
    double target = enabled && motor_supply ? 1.0 : 0.0;
    d->speed += (target - d->speed) / SPINUP_STEPS;
    if (enabled && motor_supply) {
        uint8_t phases = (uint8_t)((HIGH(A2DISK_PH0) ? 1 : 0) | (HIGH(A2DISK_PH1) ? 2 : 0) |
                                   (HIGH(A2DISK_PH2) ? 4 : 0) | (HIGH(A2DISK_PH3) ? 8 : 0));
        stepper(d, phases);
    }
    bool protect = d->wp_switch || d->media_wp;
    int q = d->halftrack * 2;
    flux_track_t *t = d->media_in && d->tmap[q] >= 0 ? &d->tracks[d->tmap[q]] : NULL;
    double samples = d->speed * STEP_US / FLUX_SAMPLE_US;
    bool pulse = false;
    if (enabled && !HIGH(A2DISK_WR_REQ)) {
        if (t && !protect) { flux_head_write(&d->head, t, STEP_US, samples, HIGH(A2DISK_WR_DATA)); d->dirty = true; }
        else flux_head_write(&d->head, NULL, STEP_US, samples, 0);
        d->was_writing = true;
    } else {
        if (d->was_writing) { flux_head_reset(&d->head); d->was_writing = false; }
        flux_head_read(&d->head, d->speed > 0.05 ? t : NULL, STEP_US, samples, d->halftrack / 69.0, d->speed);
        pulse = flux_head_pulse(&d->head) && enabled;
    }
#undef HIGH
    let_go(d);
    /* the read pulse and the write protect sensor reach the card only while enabled */
    if (enabled) {
        d->cable.out[A2DISK_RD_DATA] = DRV_BIT(pulse);
        d->cable.out[A2DISK_WR_PROT] = DRV_BIT(protect);
    }
    return b->now + STEP_PS;
}

static void drive_plugged(block_t *b, port_t *p) { (void)p; if (!self(b)->cable.link) let_go(self(b)); }

static block_t *drive_create(void) {
    d2drive_t *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    if (!port_init_wires(&d->cable, &d->blk, "CABLE", A2DISK_FAMILY, A2DISK_PINS)) { port_free(&d->cable); free(d); return NULL; }
    d->blk.cls = &DISK2_DRIVE_BLOCK;
    d->blk.self = d;
    snprintf(d->blk.name, sizeof d->blk.name, "Disk II");
    d->blk.ports = &d->cable;
    d->blk.nports = 1;
    memset(d->tmap, -1, sizeof d->tmap);
    flux_head_init(&d->head, 0xD15C2u);
    let_go(d);
    return &d->blk;
}

static void drive_destroy(block_t *b) {
    d2drive_t *d = self(b);
    disk2_drive_eject(b);
    port_free(&d->cable);
    free(d);
}

/* ---- save states ----
 *
 * The drive's own record: the head, the spindle, the stepper and the diskette in it, every track's
 * magnetic surface as it now is, with the drive's writes. */
static void drive_save(block_t *b, state_out_t *o) {
    d2drive_t *d = self(b);
    state_put_struct(o, "Disk II drive", d, offsetof(d2drive_t, tmap), sizeof *d, NULL, 0);
    for (int t = 0; t < d->ntracks; t++) {
        state_u32(o, (uint32_t)d->tracks[t].samples);
        state_blob(o, d->tracks[t].mag, ((size_t)d->tracks[t].samples + 7) / 8);
    }
}

static const char *drive_load(block_t *b, state_in_t *in) {
    d2drive_t *d = self(b);
    for (int t = 0; t < DISK2_QTRACKS; t++) flux_track_free(&d->tracks[t]);
    state_get_struct(in, "Disk II drive", d, offsetof(d2drive_t, tmap), sizeof *d, NULL, 0);
    if (!state_ok(in)) { d->ntracks = 0; return NULL; }
    if (d->ntracks < 0 || d->ntracks > DISK2_QTRACKS) { d->ntracks = 0; return "its diskette is damaged in the state file"; }
    for (int t = 0; t < d->ntracks; t++) {
        uint32_t samples = state_get_u32(in);
        if (!state_ok(in) || samples > (1u << 24)) { d->ntracks = t; return state_ok(in) ? "its diskette is damaged in the state file" : NULL; }
        if (!flux_track_alloc(&d->tracks[t], (int)samples)) { d->ntracks = t; return "out of memory"; }
        state_get_blob(in, d->tracks[t].mag, ((size_t)samples + 7) / 8);
    }
    return NULL;
}

const block_class_t DISK2_DRIVE_BLOCK = {
    .type = "disk2-drive", .title = "Disk II drive",
    .create = drive_create, .destroy = drive_destroy,
    .step = drive_step, .plugged = drive_plugged,
    .state_version = 1, .save = drive_save, .load = drive_load,
};
