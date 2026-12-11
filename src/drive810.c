/* drive810.c - Atari 810 disk drive at chip level (see drive810.h). */
#include "drive810.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ATARI_PHI2_HZ   1789772.5
#define FULL_RATE       (D810_TRACK_BYTES * (288.0 / 60.0) / D810_CPU_HZ)   /* bytes per drive clock */
#define SPINUP_CLOCKS   75000.0                                            /* ~150 ms time constant */
#define MAX_STEP        ((D810_TRACKS + 1) * D810_STEPS_PER_TRACK)

/* Physical order of the 18 sectors around a track, each 7 after the last, as the 810 formats. */
static const uint8_t sector_order[D810_SPT] = { 18, 7, 14, 3, 10, 17, 6, 13, 2, 9, 16, 5, 12, 1, 8, 15, 4, 11 };

static bool flux_default = true;
void drive810_default_flux(bool on) { flux_default = on; }

void drive810_init(drive810_t *d) {
    memset(d, 0, sizeof(*d));
    d->drive_code = 0;
    d->tx_inverted = false;     /* PB0 drives DATA IN directly: the ROM idles PB0 high */
    d->data_inverted = true;
    d->sio_data_in = 1;
    d->last_byte = -1;
    d->read_ok = d->write_ok = true;
    d->flux_on = flux_default;
    d->head_gain = d->head_noise = 1.0f;
    d->fx.rng = 0x810F1u;
    d->fx.period = 4.0;
    drive810_reset(d);
}

void drive810_use_rom(drive810_t *d, const uint8_t *rom, int len) {
    memset(d->rom, 0xFF, sizeof(d->rom));
    memcpy(d->rom, rom, (size_t)(len < 2048 ? len : 2048));
    d->rom_loaded = true;
}

bool drive810_load_rom(drive810_t *d, const char *path, char *msg, int msglen) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(msg, (size_t)msglen, "810 ROM: cannot open %s", path); return false; }
    uint8_t buf[2048];
    size_t n = fread(buf, 1, sizeof(buf), f);
    int extra = fgetc(f);
    fclose(f);
    if (n != 2048 || extra != EOF) {
        snprintf(msg, (size_t)msglen, "810 ROM: %s is not a 2K image", path);
        return false;
    }
    drive810_use_rom(d, buf, 2048);
    snprintf(msg, (size_t)msglen, "810 ROM loaded from %s", path);
    return true;
}

void drive810_reset(drive810_t *d) {
    d->pins = m6502_init(&d->cpu, &(m6502_desc_t){0});
    riot6532_reset(&d->riot);
    fd1771_reset(&d->fdc);
    d->motor_on = false;
}

/* ------------------------------------------------------------------------ */
/* Media                                                                     */
/* ------------------------------------------------------------------------ */

static int put(uint16_t *t, int pos, uint16_t cell) {
    if (pos < D810_TRACK_BYTES) t[pos] = cell;
    return pos + 1;
}

/* Lay down a track as the 810 formats it (media values): 6 x 00, index mark, 16 x 00, then per
 * sector: ID mark, track, 0, sector, 0, CRC, 17 x 00, data mark, 128 bytes, CRC, and between
 * sectors 9 x 00, 3 x FF, 6 x 00; zeros to the end of the revolution. */
static void format_track(drive810_t *d, int trk, const uint8_t *sectors, int nsec) {
    uint16_t *t = d->track[trk];
    for (int i = 0; i < D810_TRACK_BYTES; i++) t[i] = 0x00;
    int pos = 6;
    pos = put(t, pos, FD_CELL_MARK | 0xFC);
    pos += 16;
    for (int k = 0; k < D810_SPT; k++) {
        int sec = sector_order[k];
        int lsn = trk * D810_SPT + sec;           /* logical sector number, 1-based */
        uint8_t id[4] = { (uint8_t)trk, 0, (uint8_t)sec, 0 };
        uint16_t crc = fd_crc16(0xFFFF, 0xFE);
        pos = put(t, pos, FD_CELL_MARK | 0xFE);
        for (int i = 0; i < 4; i++) { crc = fd_crc16(crc, id[i]); pos = put(t, pos, id[i]); }
        pos = put(t, pos, crc >> 8);
        pos = put(t, pos, crc & 0xFF);
        pos += 17;
        crc = fd_crc16(0xFFFF, 0xFB);
        pos = put(t, pos, FD_CELL_MARK | 0xFB);
        for (int i = 0; i < 128; i++) {
            uint8_t b = (sectors && lsn <= nsec) ? sectors[(lsn - 1) * 128 + i] : 0;
            if (d->data_inverted) b = (uint8_t)~b;
            crc = fd_crc16(crc, b);
            pos = put(t, pos, b);
        }
        pos = put(t, pos, crc >> 8);
        pos = put(t, pos, crc & 0xFF);
        if (k < D810_SPT - 1) {
            pos += 9;
            for (int i = 0; i < 3; i++) pos = put(t, pos, 0xFF);
            pos += 6;
        }
    }
}

/* ------------------------------------------------------------------------ */
/* Flux                                                                      */
/* ------------------------------------------------------------------------ */
/* With flux on, the disk is not bytes. Each track is a ring of magnetization, and a 1 in FM is
 * a reversal of it: a clock reversal at the start of every 8 us bit cell and a data reversal in
 * the middle of the cell for a 1. Address marks leave some clock reversals out.
 *
 * Reading: the head passes over the surface at the spindle's actual speed and every reversal
 * becomes a pulse. The read chain is a behavioral block (head, A109 comparator and the pulse
 * shaping around it are not yet on the nets): pulses lose height and move apart when their
 * neighbors crowd them, more on the inner tracks, they carry noise, and one that is too small
 * is lost. A data separator locks a 4 us window onto the pulses, shifts clock and data bits
 * into a 16 bit register, and finds the byte boundary from the address mark patterns, as the
 * 1771 does. Only then does the 1771 model see a byte.
 *
 * Writing: the 1771 times its own bits (64 us a byte) and each 1 flips the write current; the
 * surface under the head takes the current's direction. Writing at the wrong speed therefore
 * puts the bits in the wrong place, and what was there before stays on either side. */

#define FX_DELAY     24.0      /* us from reversal to separator: lets a pulse see its next neighbor */
#define FX_SLICE     0.30      /* comparator threshold, as a fraction of a clean isolated pulse */

static uint16_t *fx_track(const drive810_t *d, int trk) { return d->mag + (size_t)trk * D810_FLUX_HALFCELLS; }

static bool fx_alloc(drive810_t *d) {
    if (!d->mag) d->mag = calloc((size_t)D810_TRACKS * D810_FLUX_HALFCELLS, sizeof(uint16_t));
    return d->mag != NULL;
}

/* The 16 half cells of a byte cell, first in bit 15: clock and data bits interleaved. */
static uint16_t fx_cell_bits(uint16_t cell) {
    uint8_t data = (uint8_t)cell, clock = 0xFF;
    if (cell & FD_CELL_MARK) clock = data == 0xFC ? 0xD7 : 0xC7;
    uint16_t v = 0;
    for (int i = 7; i >= 0; i--) v = (uint16_t)(v << 2 | ((clock >> i) & 1) << 1 | ((data >> i) & 1));
    return v;
}

/* A mark pattern in the shift register: returns the cell, or 0 when it is not one. */
static uint16_t fx_mark(uint16_t sr) {
    switch (sr) {
    case 0xF57E: return FD_CELL_MARK | 0xFE;
    case 0xF56F: return FD_CELL_MARK | 0xFB;
    case 0xF56E: return FD_CELL_MARK | 0xFA;
    case 0xF56B: return FD_CELL_MARK | 0xF9;
    case 0xF56A: return FD_CELL_MARK | 0xF8;
    case 0xF77A: return FD_CELL_MARK | 0xFC;
    default:     return 0;
    }
}

static uint8_t fx_data_bits(uint16_t sr) {
    uint8_t b = 0;
    for (int i = 7; i >= 0; i--) b = (uint8_t)(b << 1 | ((sr >> (2 * i)) & 1));
    return b;
}

/* Lay a track's byte cells down as flux, as an ideal writer at exact speed would. */
static void fx_encode_track(drive810_t *d, int trk) {
    uint16_t *m = fx_track(d, trk);
    const uint16_t *t = d->track[trk];
    bool pol = false;
    for (int i = 0; i < D810_TRACK_BYTES; i++) {
        uint16_t bits = fx_cell_bits(t[i] & (FD_CELL_MARK | 0xFF));
        for (int h = 0; h < 16; h++) {
            if (bits & (0x8000u >> h)) pol = !pol;
            m[i * 16 + h] = pol ? 0xFFFF : 0;
        }
    }
    /* Close the ring: an odd number of reversals would leave a splice at the index. That is
     * what a real first write leaves too, and the gap there is long enough to hide it. */
    d->cells_stale[trk] = false;
}

/* Read a track's flux back into byte cells with a noiseless head at exact speed (for the disk
 * view and for saving the image; the running drive never uses this). */
static void fx_decode_track(drive810_t *d, int trk) {
    const uint16_t *m = fx_track(d, trk);
    uint16_t *t = d->track[trk];
    int n = 0, nbits = 0, acc = 0;
    uint16_t sr = 0;
    int pol = m[D810_FLUX_HALFCELLS - 1] >> 15;
    /* Window of 16 samples centered on where reversals are written (sample 0 of a half cell);
     * a reversal that drifted is followed by re-centering on it. */
    int phase = 8;
    bool seen = false;
    for (int i = 0; i < D810_FLUX_SAMPLES + 16 * 16 && n < D810_TRACK_BYTES; i++) {
        int k = i % D810_FLUX_SAMPLES;
        int b = (m[k >> 4] >> (k & 15)) & 1;
        if (b != pol) { pol = b; seen = true; acc = phase - 8; phase -= acc / 2; }
        if (++phase >= 16) {
            phase = 0;
            sr = (uint16_t)(sr << 1 | (seen ? 1 : 0));
            seen = false;
            nbits++;
            uint16_t mk = fx_mark(sr);
            if (mk) { t[n++] = mk; nbits = 0; }
            else if (nbits == 16) { t[n++] = fx_data_bits(sr); nbits = 0; }
        }
    }
    while (n < D810_TRACK_BYTES) t[n++] = 0;
    d->cells_stale[trk] = false;
}

static void fx_fresh(const drive810_t *cd, int trk) {
    drive810_t *d = (drive810_t *)cd;
    if (d->flux_on && d->mag && d->media_in && d->cells_stale[trk]) fx_decode_track(d, trk);
}

static void fx_reader_reset(drive810_t *d) {
    d->fx.have = 0;
    d->fx.pq_n = 0;
    d->fx.nbits = 0;
    d->fx.sr = 0;
    d->fx.seen = false;
    d->fx.win_end = d->fx.t - FX_DELAY + d->fx.period;
}

void drive810_set_flux(drive810_t *d, bool on) {
    if (on == d->flux_on && (!on || d->mag || !d->media_in)) return;
    if (on) {
        if (!fx_alloc(d)) return;
        if (d->media_in) for (int t = 0; t < D810_TRACKS; t++) fx_encode_track(d, t);
        d->flux_on = true;
        d->fx.writing = false;
        fx_reader_reset(d);
    } else {
        if (d->mag && d->media_in) for (int t = 0; t < D810_TRACKS; t++) fx_fresh(d, t);
        d->flux_on = false;
        d->last_byte = -1;
    }
}

double drive810_flux_jitter(drive810_t *d) {
    double j = d->fx.jitter_n ? d->fx.jitter_acc / d->fx.jitter_n : 0.0;
    d->fx.jitter_acc = 0.0;
    d->fx.jitter_n = 0;
    return j;
}

static double fx_gauss(drive810_t *d) {      /* about unit variance: sum of four uniforms */
    double s = 0.0;
    for (int i = 0; i < 4; i++) {
        d->fx.rng = d->fx.rng * 1664525u + 1013904223u;
        s += (double)(d->fx.rng >> 8) / 16777216.0 - 0.5;
    }
    return s * 1.7320508;
}

/* A byte from the separator (or, while writing, the 1771's own byte clock) reaches the 1771. */
static int fx_to_fdc(drive810_t *d, int trk, uint16_t cell) {
    int w = fd1771_byte(&d->fdc, cell, d->write_protect);
    if (trk >= 0 && d->fdc.active_sector >= 1 && d->fdc.active_sector <= D810_SPT)
        d->touch[trk][d->fdc.active_sector] |= d->fdc.active_write ? 2 : 1;
    return w;
}

/* The read chain: one reversal at `tc`, its neighbors `gp` before and `gn` after (us). */
static void fx_pulse(drive810_t *d, int trk, double tc, double gp, double gn, double speed) {
    double pw = (1.3 + 0.9 * (trk < 0 ? 0 : trk) / (D810_TRACKS - 1)) / (speed > 0.2 ? speed : 0.2);
    double a = d->read_ok ? d->head_gain * speed : 0.0;
    double xp = pw / gp, xn = pw / gn;
    a *= 1.0 - 0.5 * (xp * xp + xn * xn);                     /* neighbors of opposite sign cancel */
    a += fx_gauss(d) * 0.04 * d->head_noise;
    if (a < FX_SLICE) { d->fx.dropped++; return; }
    double shift = 0.25 * pw * (xp * xp * xp - xn * xn * xn);  /* pushed away from the closer one */
    double jit = fx_gauss(d) * 0.05 * d->head_noise / a;
    if (d->fx.pq_n < 32) {
        d->fx.pq[(d->fx.pq_head + d->fx.pq_n) & 31] = tc + shift + jit + FX_DELAY;
        d->fx.pq_n++;
    }
    d->fx.pulses++;
}

static void fx_reversal(drive810_t *d, int trk, double tt, double speed) {
    if (d->fx.have == 2) fx_pulse(d, trk, d->fx.t_cur, d->fx.t_cur - d->fx.t_prev, tt - d->fx.t_cur, speed);
    else if (d->fx.have == 1) fx_pulse(d, trk, d->fx.t_cur, 1e9, tt - d->fx.t_cur, speed);
    d->fx.t_prev = d->fx.t_cur;
    d->fx.t_cur = tt;
    d->fx.have = d->fx.have ? 2 : 1;
}

/* The data separator, one controller clock (1 us) at a time. */
static void fx_separate(drive810_t *d, int trk, double ts) {
    if (ts >= d->fx.win_end) {               /* a half cell has ended: its bit goes in */
        d->fx.win_end += d->fx.period;
        if (ts >= d->fx.win_end) d->fx.win_end = ts + d->fx.period;     /* after a stall */
        d->fx.sr = (uint16_t)(d->fx.sr << 1 | (d->fx.seen ? 1 : 0));
        d->fx.seen = false;
        d->fx.nbits++;
        uint16_t mk = fx_mark(d->fx.sr);
        if (mk) { d->fx.marks++; d->fx.nbits = 0; d->fx.period_locked = d->fx.period; fx_to_fdc(d, trk, mk); }
        else if (d->fx.nbits >= 16) { d->fx.nbits = 0; fx_to_fdc(d, trk, fx_data_bits(d->fx.sr)); }
    }
    while (d->fx.pq_n && d->fx.pq[d->fx.pq_head] <= ts) {
        double tp = d->fx.pq[d->fx.pq_head];
        d->fx.pq_head = (d->fx.pq_head + 1) & 31;
        d->fx.pq_n--;
        double e = tp - (d->fx.win_end - d->fx.period * 0.5);          /* + = late in its window */
        if (e < -d->fx.period * 0.5) e += d->fx.period;                 /* it belonged to the one just ended */
        d->fx.jitter_acc += e < 0 ? -e : e;
        d->fx.jitter_n++;
        d->fx.seen = true;
        d->fx.win_end += 0.3 * e;                                       /* pull the window onto it */
        d->fx.period += 0.01 * e;
        if (d->fx.period < 3.6) d->fx.period = 3.6;
        if (d->fx.period > 4.4) d->fx.period = 4.4;
    }
}

/* One drive clock (2 us) of surface passing the head. */
static void fx_tick(drive810_t *d) {
    d->fx.t += 2.0;
    int trk = drive810_head_track(d);
    bool surf = d->media_in && d->mag && trk >= 0;
    int np = (int)(d->spin_pos * 256.0);
    if (np >= D810_FLUX_SAMPLES) np -= D810_FLUX_SAMPLES;
    int n = np - d->fx.pos;
    if (n < 0) n += D810_FLUX_SAMPLES;
    double speed = d->spin_rate / FULL_RATE;
    uint16_t *m = surf ? fx_track(d, trk) : NULL;

    if (d->fdc.wg && !d->fx.writing) {       /* write gate came on: the head stops reading */
        d->fx.writing = true;
        d->fx.wr_clock = 0;
        d->fx.wr_bits = 0;
    }
    if (d->fx.writing) {
        if ((d->fx.wr_clock & 31) == 0) {    /* a byte every 64 us of the 1771's own clock */
            if (!d->fdc.wg) {
                d->fx.writing = false;
                fx_reader_reset(d);
                d->fx.pos = np;
                if (m) d->fx.pol = (m[np >> 4] >> (np & 15)) & 1;
                return;
            }
            int w = fx_to_fdc(d, trk, FD_CELL_NONE);
            d->fx.wr_bits = w >= 0 ? fx_cell_bits((uint16_t)w) : 0;
        }
        if ((d->fx.wr_clock & 1) == 0) {     /* a half cell every 4 us */
            if (d->fx.wr_bits & 0x8000u) d->fx.wr_pol = !d->fx.wr_pol;
            d->fx.wr_bits = (uint16_t)(d->fx.wr_bits << 1);
        }
        d->fx.wr_clock++;
        if (m && d->write_ok && !d->write_protect && n > 0) {
            int k = d->fx.pos;
            for (int i = 0; i < n; i++) {
                if (++k >= D810_FLUX_SAMPLES) k = 0;
                uint16_t bit = (uint16_t)(1u << (k & 15));
                if (d->fx.wr_pol) m[k >> 4] |= bit; else m[k >> 4] &= (uint16_t)~bit;
            }
            d->cells_stale[trk] = true;
            d->dirty = true;
        }
        d->fx.pos = np;
        return;
    }

    if (m && n > 0) {
        int k = d->fx.pos;
        for (int i = 1; i <= n; i++) {
            if (++k >= D810_FLUX_SAMPLES) k = 0;
            int b = (m[k >> 4] >> (k & 15)) & 1;
            if (b != d->fx.pol) {
                d->fx.pol = b;
                fx_reversal(d, trk, d->fx.t - 2.0 + 2.0 * i / n, speed);
            }
        }
    }
    d->fx.pos = np;
    if (d->fx.have && d->fx.t - d->fx.t_cur > 16.0) {      /* nothing follows it */
        fx_pulse(d, trk, d->fx.t_cur, d->fx.have == 2 ? d->fx.t_cur - d->fx.t_prev : 1e9, 1e9, speed);
        d->fx.have = 0;
    }
    fx_separate(d, trk, d->fx.t - FX_DELAY - 1.0);
    fx_separate(d, trk, d->fx.t - FX_DELAY);
}

void drive810_insert(drive810_t *d, const uint8_t *sectors, int nsec, bool write_protect) {
    for (int t = 0; t < D810_TRACKS; t++) format_track(d, t, sectors, nsec);
    if (d->flux_on && fx_alloc(d)) {
        for (int t = 0; t < D810_TRACKS; t++) fx_encode_track(d, t);
        fx_reader_reset(d);
    }
    d->media_in = true;
    d->write_protect = write_protect;
    d->dirty = false;
}

void drive810_insert_unreadable(drive810_t *d, bool write_protect) {
    for (int t = 0; t < D810_TRACKS; t++)
        for (int i = 0; i < D810_TRACK_BYTES; i++) d->track[t][i] = 0x00;
    if (d->flux_on && fx_alloc(d)) {
        for (int t = 0; t < D810_TRACKS; t++) fx_encode_track(d, t);
        fx_reader_reset(d);
    }
    d->media_in = true;
    d->write_protect = write_protect;
    d->dirty = false;
}

void drive810_eject(drive810_t *d) {
    d->media_in = false;
    d->dirty = false;
}

int drive810_extract(const drive810_t *d, uint8_t *sectors, int nsec) {
    int good = 0;
    for (int trk = 0; trk < D810_TRACKS; trk++) {
        fx_fresh(d, trk);
        const uint16_t *t = d->track[trk];
        for (int p = 0; p < D810_TRACK_BYTES; p++) {
            if (t[p] != (FD_CELL_MARK | 0xFE)) continue;
            uint8_t id[6];
            for (int i = 0; i < 6; i++) id[i] = (uint8_t)t[(p + 1 + i) % D810_TRACK_BYTES];
            uint16_t crc = fd_crc16(0xFFFF, 0xFE);
            for (int i = 0; i < 4; i++) crc = fd_crc16(crc, id[i]);
            if (crc != (uint16_t)(id[4] << 8 | id[5])) continue;
            int lsn = id[0] * D810_SPT + id[2];
            if (id[2] < 1 || id[2] > D810_SPT || lsn > nsec) continue;
            for (int q = 7; q < 7 + 40; q++) {
                uint16_t c = t[(p + q) % D810_TRACK_BYTES];
                if ((c & FD_CELL_MARK) && (c & 0xFF) >= 0xF8 && (c & 0xFF) <= 0xFB) {
                    uint16_t dc = fd_crc16(0xFFFF, (uint8_t)c);
                    uint8_t buf[128];
                    for (int i = 0; i < 128; i++) {
                        buf[i] = (uint8_t)t[(p + q + 1 + i) % D810_TRACK_BYTES];
                        dc = fd_crc16(dc, buf[i]);
                    }
                    uint8_t c1 = (uint8_t)t[(p + q + 129) % D810_TRACK_BYTES];
                    uint8_t c2 = (uint8_t)t[(p + q + 130) % D810_TRACK_BYTES];
                    if (dc == (uint16_t)(c1 << 8 | c2)) {
                        for (int i = 0; i < 128; i++)
                            sectors[(lsn - 1) * 128 + i] = d->data_inverted ? (uint8_t)~buf[i] : buf[i];
                        good++;
                    }
                    break;
                }
            }
        }
    }
    return good;
}

/* ------------------------------------------------------------------------ */
/* Mechanism                                                                 */
/* ------------------------------------------------------------------------ */

double drive810_rpm(const drive810_t *d) {
    return d->spin_rate / FULL_RATE * 288.0;
}

int drive810_scan_track(const drive810_t *d, int trk, d810_rec_t *out, int max) {
    int n = 0;
    if (trk < 0 || trk >= D810_TRACKS) return 0;
    fx_fresh(d, trk);
    const uint16_t *t = d->track[trk];
    for (int p = 0; p < D810_TRACK_BYTES && n < max; p++) {
        if (t[p] != (FD_CELL_MARK | 0xFE)) continue;
        d810_rec_t r = { 0 };
        uint8_t id[6];
        for (int i = 0; i < 6; i++) id[i] = (uint8_t)t[(p + 1 + i) % D810_TRACK_BYTES];
        uint16_t crc = fd_crc16(0xFFFF, 0xFE);
        for (int i = 0; i < 4; i++) crc = fd_crc16(crc, id[i]);
        r.track = id[0];
        r.sector = id[2];
        r.id_pos = (uint16_t)p;
        r.end_pos = (uint16_t)((p + 7) % D810_TRACK_BYTES);
        if (crc == (uint16_t)(id[4] << 8 | id[5])) r.flags |= D810R_ID_OK;
        for (int q = 7; q < 7 + 40; q++) {
            uint16_t c = t[(p + q) % D810_TRACK_BYTES];
            if (c == (FD_CELL_MARK | 0xFE)) break;
            if ((c & FD_CELL_MARK) && (c & 0xFF) >= 0xF8 && (c & 0xFF) <= 0xFB) {
                uint16_t dc = fd_crc16(0xFFFF, (uint8_t)c);
                for (int i = 0; i < 128; i++) dc = fd_crc16(dc, (uint8_t)t[(p + q + 1 + i) % D810_TRACK_BYTES]);
                uint8_t c1 = (uint8_t)t[(p + q + 129) % D810_TRACK_BYTES];
                uint8_t c2 = (uint8_t)t[(p + q + 130) % D810_TRACK_BYTES];
                r.flags |= D810R_DATA;
                if (dc == (uint16_t)(c1 << 8 | c2)) r.flags |= D810R_DATA_OK;
                r.data_pos = (uint16_t)((p + q) % D810_TRACK_BYTES);
                r.end_pos = (uint16_t)((p + q + 131) % D810_TRACK_BYTES);
                break;
            }
        }
        out[n++] = r;
    }
    return n;
}

void drive810_rec_data(const drive810_t *d, int trk, const d810_rec_t *r, uint8_t *buf) {
    const uint16_t *t = d->track[trk];
    for (int i = 0; i < 128; i++) {
        uint8_t b = (uint8_t)t[(r->data_pos + 1 + i) % D810_TRACK_BYTES];
        buf[i] = d->data_inverted ? (uint8_t)~b : b;
    }
}

int drive810_head_track(const drive810_t *d) {
    if (d->head_step % D810_STEPS_PER_TRACK) return -1;
    int t = d->head_step / D810_STEPS_PER_TRACK;
    return t < D810_TRACKS ? t : -1;
}

/* Four-phase stepper on PB2-PB5 (bit set = coil energized), driven two coils at a time:
 * each adjacent pair is a detent, and moving to the next pair is one full step, which is one
 * track (the 810 ROM makes 19 pattern changes to go from track 0 to track 19). Detent phase of
 * head position x is (x + 3) mod 4, so track 0 holds on coils 0 and 3. The carriage stops
 * mechanically at track 0; stepping out against the stop does nothing. */
static int coil_detent(uint8_t coils) {
    switch (coils) {
    case 0x3: return 0;   /* coils 0,1 */
    case 0x6: return 1;   /* coils 1,2 */
    case 0xC: return 2;   /* coils 2,3 */
    case 0x9: return 3;   /* coils 3,0 */
    default:  return -1;  /* single coil or none: holds */
    }
}

static void stepper(drive810_t *d, uint8_t pb) {
    int e = coil_detent((uint8_t)((pb >> 2) & 0x0F));
    if (e < 0) return;
    int here = (d->head_step + 3) & 3;
    if (e == ((here + 1) & 3) && d->head_step < MAX_STEP) d->head_step++;
    else if (e == ((here + 3) & 3) && d->head_step > 0) d->head_step--;
}

static void spindle(drive810_t *d) {
    double target = d->motor_on ? FULL_RATE : 0.0;
    d->spin_rate += (target - d->spin_rate) / SPINUP_CLOCKS;
    d->spin_pos += d->spin_rate;
    if (d->spin_pos >= D810_TRACK_BYTES) d->spin_pos -= D810_TRACK_BYTES;
    if (d->flux_on && (d->mag || !d->media_in)) { fx_tick(d); return; }

    int byte = (int)d->spin_pos;
    if (byte == d->last_byte) return;
    d->last_byte = byte;

    int trk = drive810_head_track(d);
    bool readable = d->media_in && trk >= 0 && d->spin_rate > FULL_RATE * 0.9 && d->read_ok;
    uint16_t cell = readable ? d->track[trk][byte] : FD_CELL_NONE;
    int w = fd1771_byte(&d->fdc, cell, d->write_protect);
    if (readable && d->fdc.active_sector >= 1 && d->fdc.active_sector <= D810_SPT)
        d->touch[trk][d->fdc.active_sector] |= d->fdc.active_write ? 2 : 1;
    if (w >= 0 && readable && d->write_ok && !d->write_protect) {
        d->track[trk][byte] = (uint16_t)w;
        d->dirty = true;
    }
}

/* ------------------------------------------------------------------------ */
/* Board                                                                     */
/* ------------------------------------------------------------------------ */

static uint8_t pa_pins(const drive810_t *d) {
    uint8_t ext = 0xFF;
    if (d->drive_code & 1) ext &= (uint8_t)~0x01;      /* S101B closed */
    if (d->drive_code & 2) ext &= (uint8_t)~0x04;      /* S101A closed */
    if (!d->fdc.wg) ext &= (uint8_t)~0x10;             /* PA4: write gate */
    if (d->pa5_jumper) ext &= (uint8_t)~0x20;
    if (!d->fdc.intrq) ext &= (uint8_t)~0x40;          /* PA6: INTRQ */
    if (!d->fdc.drq) ext &= (uint8_t)~0x80;            /* PA7: DRQ */
    return (uint8_t)(riot6532_pa_out(&d->riot) & ext);
}

static uint8_t pb_pins(const drive810_t *d, int cmd, int data_out) {
    uint8_t ext = 0xFF;
    ext &= (uint8_t)~0x02;                             /* PB1: computer on (READY high) */
    if (cmd) ext &= (uint8_t)~0x40;                    /* PB6 = /COMMAND inverted */
    if (data_out) ext &= (uint8_t)~0x80;               /* PB7 = DATA OUT inverted */
    return (uint8_t)(riot6532_pb_out(&d->riot) & ext);
}

void drive810_clock(drive810_t *d, int cmd, int data_out) {
    d->cycles++;
    spindle(d);
    bool index = riot6532_irq(&d->riot);
    fd1771_clock(&d->fdc, index, d->write_protect && d->media_in);
    fd1771_clock(&d->fdc, index, d->write_protect && d->media_in);

    uint8_t pa = pa_pins(d), pb = pb_pins(d, cmd, data_out);
    riot6532_tick(&d->riot, pa);

    if (d->rom_loaded) {
        /* Finish a cycle the board-level drive started before handing over. */
        if (d->bus_pending) {
            /* The 1771 takes a write in PHI1, so the board already gave it this one. */
            uint16_t ad = M6502_GET_ADDR(d->pins) & 0x1FFF;
            bool fdc_w = !(d->pins & M6502_RW) && !(ad & 0x0980);
            if (!(fdc_w && d->bus_fdc_written)) drive810_bus(d, pa, pb);
        }
        d->bus_pending = false;
        d->bus_fdc_written = false;
        d->pins = m6502_tick(&d->cpu, d->pins);
        drive810_bus(d, pa, pb);
    }

    uint8_t pbo = riot6532_pb_out(&d->riot);
    stepper(d, pbo);
    d->motor_on = (riot6532_pa_out(&d->riot) & 0x02) != 0;
    uint8_t tx = (uint8_t)(pbo & 1);
    d->sio_data_in = d->tx_inverted ? (uint8_t)!tx : tx;
}

void drive810_bus(drive810_t *d, uint8_t pa, uint8_t pb) {
    {
        uint16_t addr = M6502_GET_ADDR(d->pins) & 0x1FFF;
        bool rd = (d->pins & M6502_RW) != 0;
        uint8_t v = rd ? 0xFF : M6502_GET_DATA(d->pins);
        if (addr & 0x0800) {
            if (rd) v = d->rom[addr & 0x07FF];
        } else if (addr & 0x0100) {
            bool rs = (addr & 0x0200) != 0;
            if (rd) v = riot6532_read(&d->riot, rs, (uint8_t)addr, pa, pb);
            else riot6532_write(&d->riot, rs, (uint8_t)addr, v);
        } else if (addr & 0x0080) {
            if (rd) v = d->ram[addr & 0x7F];
            else d->ram[addr & 0x7F] = v;
        } else {
            if (rd) v = (uint8_t)~fd1771_read(&d->fdc, addr & 3);
            else fd1771_write(&d->fdc, addr & 3, (uint8_t)~v);
        }
        if (rd) M6502_SET_DATA(d->pins, v);
    }
}

void drive810_mech_tick(drive810_t *d, bool motor, uint8_t coils) {
    d->cycles++;
    d->motor_on = motor;
    stepper(d, (uint8_t)(coils << 2));
    spindle(d);
}

int drive810_clocks_due(drive810_t *d) {
    d->clk_acc += D810_CPU_HZ / ATARI_PHI2_HZ;
    int n = 0;
    while (d->clk_acc >= 1.0) { d->clk_acc -= 1.0; n++; }
    return n;
}

bool drive810_phi2_tick(drive810_t *d, int cmd, int data_out) {
    uint8_t before = d->sio_data_in;
    d->clk_acc += D810_CPU_HZ / ATARI_PHI2_HZ;
    while (d->clk_acc >= 1.0) {
        d->clk_acc -= 1.0;
        drive810_clock(d, cmd, data_out);
    }
    return d->sio_data_in != before;
}
