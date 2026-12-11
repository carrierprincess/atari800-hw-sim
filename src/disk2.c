/* disk2.c - Apple Disk II at flux level.
 *
 * The interface card is eight chips. A 74LS259 holds the eight switches a program flips by
 * touching $C0n0-$C0nF: four stepper phases, the motor, drive select, and Q6 and Q7. Reading
 * and writing are done by a state machine: a 74LS174 holds four state bits, the P6 PROM maps
 * state, Q6, Q7, the data register's top bit and the read pulse to the next state and a command
 * for the 74LS323 data register, 2 million times a second. There is no data separator and no
 * byte framing in hardware: the PROM's states find the bits and DOS finds the bytes.
 *
 * The PROM here is the real one (roms/apple2_roms.c), in the chip's own pin order, and the disk
 * is a magnetic surface (flux.h). Reading runs the head over it at the spindle's speed; writing
 * puts the level of the state machine's top state bit on the surface, as the drive's write
 * current follows the card's WR DATA line. */
#include "disk2.h"
#include "../roms/apple2_roms.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STEP_US         0.489975    /* half a processor cycle at 1.0205 MHz */
#define MOTOR_HOLD      2040000u    /* the 555 keeps the motor on about a second after "off" */
#define SPINUP_CLOCKS   100000.0    /* ~50 ms time constant */

static uint8_t rev4(uint8_t v) { return (uint8_t)((v & 1) << 3 | (v & 2) << 1 | (v & 4) >> 1 | (v & 8) >> 3); }

disk2_t *disk2_create(void) {
    disk2_t *d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    memset(d->tmap, -1, sizeof(d->tmap));
    flux_head_init(&d->head, 0xD15C2u);
    /* Put the PROM in the order the state machine is usually drawn in. The chip's address pins
     * are A7..A0 = state 0, state 2, state 3, /pulse, Q7, Q6, register MSB, state 1, and its top
     * four data pins carry the next state with the bits in reverse order. */
    for (int i = 0; i < 256; i++) {
        int s = i >> 4, q7 = (i >> 3) & 1, q6 = (i >> 2) & 1, msb = (i >> 1) & 1, nopulse = i & 1;
        int pin = (s & 1) << 7 | ((s >> 2) & 1) << 6 | ((s >> 3) & 1) << 5 | nopulse << 4 | q7 << 3 | q6 << 2 | msb << 1 | ((s >> 1) & 1);
        uint8_t b = rom_disk2_p6[pin];
        d->lss[i] = (uint8_t)(rev4(b >> 4) << 4 | (b & 15));
    }
    return d;
}

void disk2_eject(disk2_t *d) {
    for (int i = 0; i < d->ntracks; i++) flux_track_free(&d->tracks[i]);
    d->ntracks = 0;
    memset(d->tmap, -1, sizeof(d->tmap));
    d->media_in = d->dirty = false;
    d->name[0] = 0;
}

void disk2_destroy(disk2_t *d) {
    if (!d) return;
    disk2_eject(d);
    free(d);
}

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

static bool insert_sectors(disk2_t *d, const uint8_t *data) {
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
static bool insert_woz(disk2_t *d, const uint8_t *f, int len, char *msg, int msglen) {
    bool v2 = f[3] == '2';
    const uint8_t *tmap = NULL, *trks = NULL;
    uint32_t trks_len = 0;
    for (int at = 12; at + 8 <= len;) {
        uint32_t sz = le32(f + at + 4);
        if ((uint32_t)(len - at - 8) < sz) break;
        if (!memcmp(f + at, "TMAP", 4) && sz >= 160) tmap = f + at + 8;
        if (!memcmp(f + at, "TRKS", 4)) { trks = f + at + 8; trks_len = sz; }
        if (!memcmp(f + at, "INFO", 4) && sz >= 3) d->write_protect = f[at + 8 + 2] != 0;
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

bool disk2_insert(disk2_t *d, const uint8_t *data, int len, const char *name, char *msg, int msglen) {
    disk2_eject(d);
    d->write_protect = false;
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
    if (!ok) { disk2_eject(d); return false; }
    d->media_in = true;
    snprintf(d->name, sizeof(d->name), "%s", name);
    snprintf(msg, (size_t)msglen, "Disk II drive 1: %s (%s)", name, kind);
    return true;
}

/* ------------------------------------------------------------------------ */
/* The card                                                                  */
/* ------------------------------------------------------------------------ */

/* The head sits where the energized phase pulls it: phase p holds at half tracks p, p+4, ... */
static void stepper(disk2_t *d) {
    for (int dir = 1; dir >= -1; dir -= 2) {
        int want = (d->halftrack + dir) & 3;
        if ((d->phases & (1 << want)) && !(d->phases & (1 << (d->halftrack & 3)))) {
            int h = d->halftrack + dir;
            if (h >= 0 && h < 70) d->halftrack = h;
            return;
        }
    }
}

uint8_t disk2_io(disk2_t *d, int reg, bool write, uint8_t val) {
    if (write) d->bus = val;
    bool on = reg & 1;
    switch (reg >> 1) {
    case 0: case 1: case 2: case 3:
        if (on) d->phases |= (uint8_t)(1 << (reg >> 1)); else d->phases &= (uint8_t)~(1 << (reg >> 1));
        stepper(d);
        break;
    case 4:
        if (on) { d->motor = true; d->off_in = 0; }
        else if (d->motor && !d->off_in) d->off_in = MOTOR_HOLD;
        break;
    case 5: d->drive2 = on; break;
    case 6: d->q6 = on; break;
    case 7: d->q7 = on; break;
    }
    return (reg & 1) ? 0 : d->reg;       /* the data register is on the bus for even addresses */
}

static void lss_clock(disk2_t *d) {
    d->clocks++;
    if (d->off_in && !--d->off_in) d->motor = false;
    double target = d->motor && !d->drive2 ? 1.0 : 0.0;
    d->speed += (target - d->speed) / SPINUP_CLOCKS;

    int q = d->halftrack * 2;
    flux_track_t *t = d->media_in && d->tmap[q] >= 0 ? &d->tracks[d->tmap[q]] : NULL;
    double samples = d->speed * STEP_US / FLUX_SAMPLE_US;
    bool writing = d->q7 && d->motor && !d->drive2;
    bool pulse = false, wr_prot = d->write_protect;
    if (d->conn) {
        /* Something else is on the DRIVE 1 connector: the lines go out, and a read pulse is a
         * rising edge on RD DATA. Open inputs read high, as TTL inputs do. */
        disk2_conn_out_t out = { d->phases, !(d->motor && !d->drive2), !writing, (d->state >> 3) & 1 };
        disk2_conn_in_t in = { true, true };
        d->conn(d->conn_ctx, &out, &in);
        pulse = in.rd_data && !d->rd_was;
        d->rd_was = in.rd_data;
        wr_prot = in.wr_prot;
    } else if (writing) {
        if (t && !d->write_protect) { flux_head_write(&d->head, t, STEP_US, samples, (d->state >> 3) & 1); d->dirty = true; }
        else flux_head_write(&d->head, NULL, STEP_US, samples, 0);
        d->was_writing = true;
    } else {
        if (d->was_writing) { flux_head_reset(&d->head); d->was_writing = false; }
        flux_head_read(&d->head, d->speed > 0.05 ? t : NULL, STEP_US, samples, d->halftrack / 69.0, d->speed);
        pulse = flux_head_pulse(&d->head);
    }

    uint8_t b = d->lss[d->state << 4 | (d->q7 ? 8 : 0) | (d->q6 ? 4 : 0) | (d->reg >> 7) << 1 | (pulse ? 0 : 1)];
    d->state = b >> 4;
    if (!(b & 8)) d->reg = 0;                                            /* clear */
    else switch (b & 3) {
    case 1: d->reg = (uint8_t)(d->reg << 1 | ((b >> 2) & 1)); break;     /* shift left, a 0 or a 1 in */
    case 2: d->reg = (uint8_t)(d->reg >> 1 | (wr_prot ? 0x80 : 0)); break;
    case 3: d->reg = d->bus; break;                                      /* load from the data bus */
    default: break;
    }
}

void disk2_cycle(disk2_t *d) {
    lss_clock(d);
    lss_clock(d);
}
