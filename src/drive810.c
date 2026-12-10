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

void drive810_init(drive810_t *d) {
    memset(d, 0, sizeof(*d));
    d->drive_code = 0;
    d->tx_inverted = false;     /* PB0 drives DATA IN directly: the ROM idles PB0 high */
    d->data_inverted = true;
    d->sio_data_in = 1;
    d->last_byte = -1;
    d->read_ok = d->write_ok = true;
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

void drive810_insert(drive810_t *d, const uint8_t *sectors, int nsec, bool write_protect) {
    for (int t = 0; t < D810_TRACKS; t++) format_track(d, t, sectors, nsec);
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
