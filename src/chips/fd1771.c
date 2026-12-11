/* fd1771.c - Western Digital FD1771 floppy disk controller (see fd1771.h). */
#include "fd1771.h"
#include <string.h>

enum {
    OP_NONE = 0,
    OP_TYPE1,        /* restore, seek, step, step in, step out */
    OP_READ,
    OP_WRITE,
    OP_READ_ADDR,
    OP_READ_TRACK,
    OP_WRITE_TRACK,
};

/* Phases of the byte-synchronous operations */
enum {
    PH_DELAY = 0,    /* head settle / E delay, counted in clocks */
    PH_FIND_ID,      /* looking for an ID address mark */
    PH_ID_BYTES,     /* collecting the 6 ID bytes */
    PH_FIND_DAM,     /* looking for a data address mark after a matching ID */
    PH_DATA,         /* reading or writing the data field */
    PH_CRC,          /* reading or writing the 2 CRC bytes */
    PH_WR_GAP,       /* write: waiting out the gap after the ID before writing */
    PH_WR_SYNC,      /* write: 6 bytes of zeros */
    PH_WR_TAIL,      /* write: one 0xFF after the CRC */
    PH_WAIT_INDEX,   /* read/write track: waiting for the index pulse */
    PH_TRACK,        /* read/write track: one revolution of bytes */
    PH_STEP,         /* type I: stepping */
    PH_VERIFY,       /* type I: verifying the track number */
};

#define CLOCKS_PER_MS   1000        /* 1 MHz controller clock on the 810 */
#define SEARCH_INDEXES  4           /* ID search gives up after this many index pulses */

static const int32_t step_ms[4] = { 12, 12, 20, 40 };   /* 1771 rates doubled at 1 MHz */

uint16_t fd_crc16(uint16_t crc, uint8_t byte) {
    crc ^= (uint16_t)byte << 8;
    for (int i = 0; i < 8; i++)
        crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    return crc;
}

void fd1771_reset(fd1771_t *f) {
    memset(f, 0, sizeof(*f));
    f->type1_status = true;
}

static void finish(fd1771_t *f, uint8_t flags) {
    f->status = (uint8_t)((f->status & (uint8_t)~FDS_BUSY) | flags);
    f->op = OP_NONE;
    f->wg = false;
    f->intrq = true;
    f->active_sector = 0;
    f->active_write = false;
}

static int sector_length(const fd1771_t *f, uint8_t code) {
    if (f->command & 0x08)                 /* b = 1: IBM lengths */
        return 128 << (code & 3);
    return code ? code * 16 : 4096;        /* b = 0: non-IBM lengths */
}

uint8_t fd1771_read(fd1771_t *f, int reg) {
    switch (reg & 3) {
    case 0:
        f->intrq = false;
        return f->status;
    case 1: return f->track;
    case 2: return f->sector;
    default:
        f->drq = false;
        f->status &= (uint8_t)~FDS_DRQ;
        return f->data;
    }
}

static void start_type2(fd1771_t *f, int op) {
    f->op = op;
    f->type1_status = false;
    f->status = FDS_BUSY;
    f->drq = false;
    f->index_count = 0;
    f->phase = (f->command & 0x04) ? PH_DELAY : PH_FIND_ID;
    f->wait = (f->command & 0x04) ? 20 * CLOCKS_PER_MS : 0;
}

void fd1771_write(fd1771_t *f, int reg, uint8_t val) {
    switch (reg & 3) {
    case 1: f->track = val; return;
    case 2: f->sector = val; return;
    case 3:
        f->data = val;
        f->drq = false;
        f->status &= (uint8_t)~FDS_DRQ;
        return;
    default: break;
    }

    /* Command register */
    if ((val & 0xF0) == 0xD0) {            /* type IV: force interrupt */
        bool was_busy = f->op != OP_NONE;
        f->op = OP_NONE;
        f->wg = false;
        f->status &= (uint8_t)~FDS_BUSY;
        f->irq_conditions = val & 0x0F;
        f->active_sector = 0;
        if (!was_busy) { f->type1_status = true; f->status = 0; }
        f->intrq = (val & 0x08) != 0;
        f->command = val;
        return;
    }
    if (f->op != OP_NONE) return;          /* busy: only force interrupt is accepted */

    f->command = val;
    f->intrq = false;
    f->irq_conditions = 0;

    if (!(val & 0x80)) {                   /* type I */
        f->op = OP_TYPE1;
        f->type1_status = true;
        f->status = FDS_BUSY | ((val & 0x08) ? FDS_HEAD : 0);
        f->drq = false;
        f->index_count = 0;
        f->phase = PH_STEP;
        f->wait = 0;
        switch (val >> 5) {
        case 0:
            if (!(val & 0x10)) {           /* restore: step out until TR00 */
                f->steps_left = 255;
                f->step_dir = -1;
            } else {                       /* seek to the track in the data register */
                f->steps_left = -1;
            }
            break;
        case 1: f->steps_left = 1; break;                       /* step, last direction */
        case 2: f->steps_left = 1; f->step_dir = +1; break;     /* step in */
        default: f->steps_left = 1; f->step_dir = -1; break;    /* step out */
        }
        return;
    }

    switch (val >> 4) {
    case 0x8: case 0x9: start_type2(f, OP_READ); break;
    case 0xA: case 0xB: start_type2(f, OP_WRITE); break;
    case 0xC: start_type2(f, OP_READ_ADDR); break;
    case 0xE: start_type2(f, OP_READ_TRACK); f->phase = PH_WAIT_INDEX; break;
    case 0xF:                              /* DRQ at once: the first byte is due before index */
        start_type2(f, OP_WRITE_TRACK);
        f->phase = PH_WAIT_INDEX;
        f->drq = true;
        f->status |= FDS_DRQ;
        break;
    default: break;
    }
}

static void type1_step(fd1771_t *f) {
    uint8_t cmd = f->command;
    int kind = cmd >> 5;
    bool update = kind == 0 || (cmd & 0x10);   /* restore/seek always update, step only with u */

    if (kind == 0 && (cmd & 0x10)) {           /* seek */
        if (f->track == f->data) { f->steps_left = 0; }
        else f->step_dir = (f->data > f->track) ? +1 : -1;
    }
    if (f->steps_left == 0) {
        if (cmd & 0x04) {                      /* verify */
            f->phase = PH_VERIFY;
            f->wait = 20 * CLOCKS_PER_MS;
            f->index_count = 0;
            f->status |= FDS_HEAD;
            return;
        }
        finish(f, 0);
        return;
    }
    /* Issue one step pulse. TR00 never asserts on the 810. */
    if (update) f->track = (uint8_t)(f->track + f->step_dir);
    if (kind == 0 && !(cmd & 0x10)) {          /* restore */
        if (--f->steps_left == 0) { f->track = 0; finish(f, FDS_SEEK); return; }
    } else if (f->steps_left > 0) {
        f->steps_left--;
    }
    f->wait = step_ms[cmd & 3] * CLOCKS_PER_MS;
}

void fd1771_clock(fd1771_t *f, bool index, bool wprot) {
    bool index_edge = index && !f->ip_prev;
    f->ip_prev = index;

    if (f->type1_status) {
        f->status = (uint8_t)((f->status & (uint8_t)~(FDS_INDEX | FDS_TRACK0 | FDS_WPROT)) |
                              (index ? FDS_INDEX : 0) | (wprot ? FDS_WPROT : 0));
    }
    if (index_edge) {
        f->index_count++;
        if (f->op == OP_NONE && (f->irq_conditions & 0x04)) f->intrq = true;
    }

    if (f->op == OP_NONE) return;
    if (f->wait > 0) { f->wait--; return; }

    switch (f->op) {
    case OP_TYPE1:
        if (f->phase == PH_STEP) type1_step(f);
        else if (f->phase == PH_VERIFY && f->index_count >= SEARCH_INDEXES) finish(f, FDS_SEEK);
        return;
    default:
        if (f->phase == PH_DELAY) {
            if (f->op == OP_WRITE && wprot) { finish(f, FDS_WPROT); return; }
            f->phase = PH_FIND_ID;
            f->index_count = 0;
            return;
        }
        if (f->op == OP_WRITE_TRACK && wprot) { finish(f, FDS_WPROT); return; }
        if (f->op == OP_WRITE && wprot && f->phase == PH_FIND_ID) { finish(f, FDS_WPROT); return; }
        if ((f->phase == PH_FIND_ID || f->phase == PH_FIND_DAM) && f->index_count >= SEARCH_INDEXES) {
            finish(f, FDS_RNF);
            return;
        }
        if (f->phase == PH_WAIT_INDEX && index_edge) {
            f->phase = PH_TRACK;
            f->index_count = 0;
            f->byte_count = 0;
            if (f->op == OP_WRITE_TRACK) {
                if (f->drq) { finish(f, FDS_LOST); return; }   /* first byte never loaded */
                f->wg = true;
            }
            return;
        }
        if (f->phase == PH_TRACK && index_edge) finish(f, 0);
        return;
    }
}

/* Deliver a byte read from the disk to the CPU. */
static void deliver(fd1771_t *f, uint8_t b) {
    if (f->drq) f->status |= FDS_LOST;
    f->data = b;
    f->drq = true;
    f->status |= FDS_DRQ;
}

/* Take the next byte the CPU loaded for writing; a missed byte writes zero. */
static uint8_t take(fd1771_t *f) {
    uint8_t b = f->data;
    if (f->drq) { f->status |= FDS_LOST; b = 0; }
    f->drq = true;
    f->status |= FDS_DRQ;
    return b;
}

int fd1771_byte(fd1771_t *f, uint16_t cell, bool wprot) {
    (void)wprot;
    if (f->op == OP_NONE || f->op == OP_TYPE1) {
        if (f->op == OP_TYPE1 && f->phase == PH_VERIFY && f->wait == 0) {
            /* minimal verify: an ID field whose track byte matches */
            if (cell == (FD_CELL_MARK | 0xFE)) { f->id_pos = 0; f->crc = fd_crc16(0xFFFF, 0xFE); f->byte_count = 1; }
            else if (f->byte_count > 0) {
                f->idfield[f->id_pos++] = (uint8_t)cell;
                if (f->id_pos == 6) {
                    f->byte_count = 0;
                    uint16_t c = f->crc;
                    for (int i = 0; i < 4; i++) c = fd_crc16(c, f->idfield[i]);
                    bool crc_ok = c == (uint16_t)(f->idfield[4] << 8 | f->idfield[5]);
                    if (crc_ok && f->idfield[0] == f->track) finish(f, 0);
                    else if (!crc_ok) f->status |= FDS_CRC;
                }
            }
        }
        return -1;
    }
    if (f->phase == PH_DELAY || f->phase == PH_WAIT_INDEX) return -1;
    bool mark = (cell & FD_CELL_MARK) != 0;
    uint8_t b = (uint8_t)cell;
    bool none = (cell & FD_CELL_NONE) != 0;

    switch (f->phase) {
    case PH_FIND_ID:
        if (!none && mark && b == 0xFE) {
            f->phase = PH_ID_BYTES;
            f->id_pos = 0;
            f->crc = fd_crc16(0xFFFF, 0xFE);
        }
        return -1;

    case PH_ID_BYTES: {
        f->idfield[f->id_pos++] = b;
        if (f->op == OP_READ_ADDR) deliver(f, b);
        if (f->id_pos < 6) return -1;
        uint16_t c = f->crc;
        for (int i = 0; i < 4; i++) c = fd_crc16(c, f->idfield[i]);
        bool crc_ok = c == (uint16_t)(f->idfield[4] << 8 | f->idfield[5]);
        if (f->op == OP_READ_ADDR) {
            f->sector = f->idfield[0];
            finish(f, crc_ok ? 0 : FDS_CRC);
            return -1;
        }
        if (f->idfield[0] != f->track || f->idfield[2] != f->sector) { f->phase = PH_FIND_ID; return -1; }
        if (!crc_ok) { f->status |= FDS_CRC; f->phase = PH_FIND_ID; return -1; }
        f->status &= (uint8_t)~FDS_CRC;
        f->field_len = sector_length(f, f->idfield[3]);
        f->active_sector = f->sector;
        f->active_track = f->track;
        if (f->op == OP_READ) {
            f->phase = PH_FIND_DAM;
            f->byte_count = 0;
        } else {
            f->active_write = true;
            f->phase = PH_WR_GAP;
            f->byte_count = 0;
        }
        return -1;
    }

    case PH_FIND_DAM:
        if (++f->byte_count > 30) { f->phase = PH_FIND_ID; return -1; }
        if (!none && mark && b >= 0xF8 && b <= 0xFB) {
            f->status = (uint8_t)((f->status & (uint8_t)~FDS_RECTYPE) | ((uint8_t)(0xFB - b) << 5));
            f->crc = fd_crc16(0xFFFF, b);
            f->phase = PH_DATA;
            f->byte_count = 0;
        }
        return -1;

    case PH_DATA:
        if (f->op == OP_READ) {
            deliver(f, b);
            f->crc = fd_crc16(f->crc, b);
            if (++f->byte_count == f->field_len) { f->phase = PH_CRC; f->byte_count = 0; }
            return -1;
        } else {
            uint8_t w = take(f);
            f->crc = fd_crc16(f->crc, w);
            if (++f->byte_count == f->field_len) { f->phase = PH_CRC; f->byte_count = 0; f->drq = false; f->status &= (uint8_t)~FDS_DRQ; }
            return w;
        }

    case PH_CRC:
        if (f->op == OP_READ) {
            f->idfield[f->byte_count++] = b;
            if (f->byte_count == 2) {
                bool ok = f->crc == (uint16_t)(f->idfield[0] << 8 | f->idfield[1]);
                if (!ok) { finish(f, FDS_CRC); return -1; }
                if (f->command & 0x10) {          /* multiple records */
                    f->sector++;
                    f->phase = PH_FIND_ID;
                    f->index_count = 0;
                    return -1;
                }
                finish(f, 0);
            }
            return -1;
        } else {
            uint8_t w = f->byte_count++ == 0 ? (uint8_t)(f->crc >> 8) : (uint8_t)f->crc;
            if (f->byte_count == 2) f->phase = PH_WR_TAIL;
            return w;
        }

    case PH_WR_GAP:
        f->byte_count++;
        if (f->byte_count == 2) { f->drq = true; f->status |= FDS_DRQ; }
        if (f->byte_count == 11) {
            if (f->drq) { finish(f, FDS_LOST); return -1; }
            f->wg = true;
            f->phase = PH_WR_SYNC;
            f->byte_count = 0;
        }
        return -1;

    case PH_WR_SYNC:
        if (++f->byte_count < 6) return 0x00;
        f->phase = PH_DATA;          /* the mark goes out now, data follows */
        f->byte_count = 0;
        {
            static const uint8_t dam[4] = { 0xFB, 0xFA, 0xF9, 0xF8 };
            uint8_t m = dam[f->command & 3];
            f->crc = fd_crc16(0xFFFF, m);
            return FD_CELL_MARK | m;
        }

    case PH_WR_TAIL:
        finish(f, 0);
        return 0xFF;

    case PH_TRACK:
        if (f->op == OP_READ_TRACK) {
            deliver(f, b);
            return -1;
        } else {
            /* Write track: F7 writes the two CRC bytes, F8-FB and FC/FE are marks that
             * preset the CRC. */
            if (f->byte_count == 1) {        /* second CRC byte pending */
                f->byte_count = 0;
                return (uint8_t)f->crc;
            }
            uint8_t w = take(f);
            if (w == 0xF7) {
                f->byte_count = 1;
                return (uint8_t)(f->crc >> 8);
            }
            if ((w >= 0xF8 && w <= 0xFB) || w == 0xFE) {
                f->crc = fd_crc16(0xFFFF, w);
                return FD_CELL_MARK | w;
            }
            if (w == 0xFC) return FD_CELL_MARK | w;
            f->crc = fd_crc16(f->crc, w);
            return w;
        }

    default:
        return -1;
    }
}
