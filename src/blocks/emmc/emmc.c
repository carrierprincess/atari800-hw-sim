/* emmc.c - the FORESEE FEMDRW008G-88A39 eMMC: see emmc.h. */
#define _FILE_OFFSET_BITS 64
#include "emmc.h"

#include <fcntl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "graph/state.h"
#include "links/chip_pins.h"
#include "links/emmc.h"

#define US          1000000ull
#define STEP_PS     (10 * US)
#define INIT_PS     (20000 * US)            /* busy after the first CMD1 */
#define PROG_PS     (200 * US)              /* a block */
#define ERASE_PS    (2000 * US)             /* a group */
#define CHUNK_SECS  128                     /* the sparse store's unit: 64 KB */
#define NCHUNKS     ((EMMC_SEC_COUNT + CHUNK_SECS - 1) / CHUNK_SECS)

enum { ST_IDLE, ST_READY, ST_IDENT, ST_STBY, ST_TRAN, ST_DATA, ST_RCV, ST_PRG, ST_DIS };
/* card status bits (JESD84-B51 6.13) */
#define S_OUT_OF_RANGE   (1u << 31)
#define S_ADDRESS_ERROR  (1u << 30)
#define S_BLOCK_LEN_ERR  (1u << 29)
#define S_ERASE_SEQ_ERR  (1u << 28)
#define S_COM_CRC_ERROR  (1u << 23)
#define S_ILLEGAL_CMD    (1u << 22)
#define S_READY_FOR_DATA (1u << 8)
#define S_SWITCH_ERROR   (1u << 7)
#define S_CLEAR_ON_READ  (S_OUT_OF_RANGE | S_ADDRESS_ERROR | S_BLOCK_LEN_ERR | S_ERASE_SEQ_ERR | \
                          S_COM_CRC_ERROR | S_ILLEGAL_CMD | S_SWITCH_ERROR)

typedef struct {
    block_t  blk;
    port_t   ports[2];                      /* PINS, BUS */
    emmc_end_t end;
    bool     powered;
    /* the contents */
    int      fd;                            /* an image file, or -1 */
    char     image[512];                    /* its path ("" for none) */
    uint8_t *chunk[NCHUNKS];                /* without one: the written chunks, NULL reads erased */
    /* registers */
    uint8_t  cid[16], csd[16], ext_csd[512];
    uint16_t rca;
    uint32_t status;                        /* error bits waiting for the next response */
    int      state;
    bool     init_started;
    ps_t     init_done, busy_until;
    int      after_busy;                    /* the state when the programming ends */
    /* the command coming in */
    uint8_t  cmd[6];
    int      cmd_n;
    /* data */
    uint32_t addr;                          /* the next sector */
    uint32_t count;                         /* blocks left (CMD23), 0 open-ended */
    bool     multi;
    uint8_t  wbuf[EMMC_BLOCK + 2];
    int      wn;
    uint32_t erase_start, erase_end;
    bool     ext_pending;                   /* CMD8: the EXT_CSD goes out as the data block */
    emmc_info_t info;
} mmc_t;

static mmc_t *self(const block_t *b) { return b->self; }
#define PINS(m) (&(m)->ports[0])
#define BUS(m)  (&(m)->ports[1])

/* ---- the contents ---- */

static void sector_read(mmc_t *m, uint32_t s, uint8_t *out) {
    if (m->fd >= 0) {
        ssize_t n = pread(m->fd, out, EMMC_BLOCK, (off_t)s * EMMC_BLOCK);
        if (n < EMMC_BLOCK) memset(out + (n > 0 ? n : 0), 0, (size_t)(EMMC_BLOCK - (n > 0 ? n : 0)));
        return;
    }
    uint8_t *c = m->chunk[s / CHUNK_SECS];
    if (c) memcpy(out, c + (size_t)(s % CHUNK_SECS) * EMMC_BLOCK, EMMC_BLOCK);
    else memset(out, 0, EMMC_BLOCK);
}

static void sector_write(mmc_t *m, uint32_t s, const uint8_t *in) {
    if (m->fd >= 0) {
        if (pwrite(m->fd, in, EMMC_BLOCK, (off_t)s * EMMC_BLOCK) != EMMC_BLOCK) m->status |= S_ADDRESS_ERROR;
        return;
    }
    uint8_t **c = &m->chunk[s / CHUNK_SECS];
    if (!*c && !(*c = calloc(CHUNK_SECS, EMMC_BLOCK))) { m->status |= S_ADDRESS_ERROR; return; }
    memcpy(*c + (size_t)(s % CHUNK_SECS) * EMMC_BLOCK, in, EMMC_BLOCK);
}

static void sector_erase(mmc_t *m, uint32_t s) {
    static const uint8_t zero[EMMC_BLOCK];
    if (m->fd >= 0) { sector_write(m, s, zero); return; }
    uint8_t *c = m->chunk[s / CHUNK_SECS];
    if (c) memset(c + (size_t)(s % CHUNK_SECS) * EMMC_BLOCK, 0, EMMC_BLOCK);
}

/* ---- registers ---- */

/* Puts v into bits [hi:lo] of a 128-bit register held high byte first. */
static void put_bits(uint8_t *r, int hi, int lo, uint32_t v) {
    for (int b = lo; b <= hi; b++) {
        int byte = 15 - b / 8, bit = b % 8;
        if ((v >> (b - lo)) & 1) r[byte] |= (uint8_t)(1 << bit);
        else r[byte] &= (uint8_t)~(1 << bit);
    }
}

static void registers_reset(mmc_t *m) {
    memset(m->cid, 0, 16);
    put_bits(m->cid, 127, 120, 0xD6);              /* MID */
    put_bits(m->cid, 113, 112, 0x01);              /* CBX: BGA */
    put_bits(m->cid, 111, 104, 0x03);              /* OID */
    const char *pnm = "88A398";
    for (int i = 0; i < 6; i++) put_bits(m->cid, 103 - 8 * i, 96 - 8 * i, (uint8_t)pnm[i]);
    memset(m->csd, 0, 16);
    put_bits(m->csd, 127, 126, 3);                 /* CSD_STRUCTURE: version in EXT_CSD */
    put_bits(m->csd, 125, 122, 4);                 /* SPEC_VERS: 4.0 and later */
    put_bits(m->csd, 103, 96, 0x32);               /* TRAN_SPEED: 26 MHz */
    put_bits(m->csd, 83, 80, 9);                   /* READ_BL_LEN: 512 */
    put_bits(m->csd, 73, 62, 0xFFF);               /* C_SIZE: over 2 GB, the size in EXT_CSD */
    put_bits(m->csd, 25, 22, 9);                   /* WRITE_BL_LEN: 512 */
    memset(m->ext_csd, 0, sizeof m->ext_csd);
    uint8_t *e = m->ext_csd;
    e[215] = (EMMC_SEC_COUNT >> 24) & 0xFF; e[214] = (EMMC_SEC_COUNT >> 16) & 0xFF;
    e[213] = (EMMC_SEC_COUNT >> 8) & 0xFF;  e[212] = EMMC_SEC_COUNT & 0xFF;
    e[226] = 0x20;                                 /* BOOT_SIZE_MULTI */
    e[224] = 0x01;                                 /* HC_ERASE_GRP_SIZE */
    e[221] = 0x08;                                 /* HC_WP_GRP_SIZE */
    e[197] = 0x1F;                                 /* DRIVER_STRENGTH */
    e[196] = 0x57;                                 /* DEVICE_TYPE */
    e[192] = 0x08;                                 /* EXT_CSD_REV: 5.1 */
    e[181] = 0x00;                                 /* ERASED_MEM_CONT */
    e[179] = 0x08;                                 /* PARTITION_CONFIG (the data sheet's value) */
    e[183] = 0x00;                                 /* BUS_WIDTH: 1 bit after power-on */
    e[185] = 0x00;                                 /* HS_TIMING */
}

/* ---- answers ---- */

static void respond(mmc_t *m, const uint8_t *r, int n) {
    for (int i = 0; i < n; i++) emmc_put(&m->end, (uint16_t)(EMMC_CMD | r[i]));
}

static uint32_t status_word(mmc_t *m) {
    uint32_t s = m->status | (uint32_t)m->state << 9;
    if (m->state == ST_TRAN || (m->state == ST_RCV && m->wn == 0)) s |= S_READY_FOR_DATA;
    m->status &= ~S_CLEAR_ON_READ;
    return s;
}

static void r1(mmc_t *m, int index) {
    uint32_t s = status_word(m);
    uint8_t r[6] = { (uint8_t)(index & 0x3F), (uint8_t)(s >> 24), (uint8_t)(s >> 16), (uint8_t)(s >> 8), (uint8_t)s, 0 };
    r[5] = (uint8_t)(emmc_crc7(r, 5) << 1 | 1);
    respond(m, r, 6);
}

static void r2(mmc_t *m, const uint8_t *reg) {
    uint8_t r[17] = { 0x3F };
    memcpy(r + 1, reg, 15);
    r[16] = (uint8_t)(emmc_crc7(reg, 15) << 1 | 1);
    respond(m, r, 17);
}

static void r3(mmc_t *m, bool ready) {
    uint32_t ocr = 0x40FF8080u | (ready ? 0x80000000u : 0);    /* sector mode, 2.7-3.6 V, 1.7-1.95 V */
    uint8_t r[6] = { 0x3F, (uint8_t)(ocr >> 24), (uint8_t)(ocr >> 16), (uint8_t)(ocr >> 8), (uint8_t)ocr, 0xFF };
    respond(m, r, 6);
}

static void send_block(mmc_t *m, const uint8_t *data) {
    for (int i = 0; i < EMMC_BLOCK; i++) emmc_put(&m->end, data[i]);
    uint16_t crc = emmc_crc16(data, EMMC_BLOCK);
    emmc_put(&m->end, (uint16_t)(crc >> 8));
    emmc_put(&m->end, (uint16_t)(crc & 0xFF));
}

static void go_busy(mmc_t *m, ps_t now, ps_t t, int then) {
    m->state = ST_PRG;
    m->busy_until = now + t;
    m->after_busy = then;
}

/* ---- commands ---- */

static bool in_range(mmc_t *m, uint32_t a) {
    if (a < EMMC_SEC_COUNT) return true;
    m->status |= S_OUT_OF_RANGE;
    return false;
}

static void command(mmc_t *m, int idx, uint32_t arg, ps_t now) {
    int st = m->state;
    bool addressed = (arg >> 16) == m->rca;
    switch (idx) {
    case 0:                                         /* GO_IDLE_STATE */
        if (arg == 0) {
            registers_reset(m);
            m->state = ST_IDLE; m->rca = 0; m->init_started = false;
        }
        return;
    case 1:                                         /* SEND_OP_COND */
        if (st != ST_IDLE) break;
        if (!m->init_started) { m->init_started = true; m->init_done = now + INIT_PS; }
        r3(m, now >= m->init_done);
        if (now >= m->init_done) m->state = ST_READY;
        return;
    case 2:                                         /* ALL_SEND_CID */
        if (st != ST_READY) break;
        r2(m, m->cid); m->state = ST_IDENT;
        return;
    case 3:                                         /* SET_RELATIVE_ADDR */
        if (st != ST_IDENT) break;
        m->rca = (uint16_t)(arg >> 16);
        r1(m, 3); m->state = ST_STBY;
        return;
    case 9: case 10:                                /* SEND_CSD, SEND_CID */
        if (st != ST_STBY || !addressed) break;
        r2(m, idx == 9 ? m->csd : m->cid);
        return;
    case 7:                                         /* SELECT/DESELECT_CARD */
        if (addressed && (st == ST_STBY || st == ST_DIS)) { r1(m, 7); m->state = st == ST_STBY ? ST_TRAN : ST_PRG; return; }
        if (!addressed && (st == ST_TRAN || st == ST_DATA || st == ST_PRG)) { m->state = st == ST_PRG ? ST_DIS : ST_STBY; return; }
        if (!addressed) return;
        break;
    case 13:                                        /* SEND_STATUS */
        if (!addressed || st < ST_STBY) break;
        r1(m, 13);
        return;
    case 12:                                        /* STOP_TRANSMISSION */
        if (st == ST_DATA) { r1(m, 12); m->state = ST_TRAN; m->multi = false; return; }
        if (st == ST_RCV) { r1(m, 12); m->multi = false; m->wn = 0; go_busy(m, now, PROG_PS / 4, ST_TRAN); return; }
        break;
    case 16:                                        /* SET_BLOCKLEN */
        if (st != ST_TRAN) break;
        if (arg != EMMC_BLOCK) m->status |= S_BLOCK_LEN_ERR;
        r1(m, 16);
        return;
    case 23:                                        /* SET_BLOCK_COUNT */
        if (st != ST_TRAN) break;
        m->count = arg & 0xFFFF;
        r1(m, 23);
        return;
    case 8:                                         /* SEND_EXT_CSD */
        if (st != ST_TRAN) break;
        r1(m, 8);
        m->state = ST_DATA; m->multi = false; m->ext_pending = true;
        return;
    case 6: {                                       /* SWITCH */
        if (st != ST_TRAN) break;
        int access = (arg >> 24) & 3, index = (arg >> 16) & 0xFF, value = (arg >> 8) & 0xFF;
        r1(m, 6);
        bool writable = index == 183 || index == 185 || index == 179 || index == 175;
        if (access != 3 || !writable || (index == 183 && value != 0 && value != 1 && value != 2)) m->status |= S_SWITCH_ERROR;
        else m->ext_csd[index] = (uint8_t)value;
        go_busy(m, now, 50 * US, ST_TRAN);
        return;
    }
    case 17: case 18:                               /* READ_SINGLE_BLOCK, READ_MULTIPLE_BLOCK */
        if (st != ST_TRAN) break;
        in_range(m, arg);
        r1(m, idx);
        if (!(arg < EMMC_SEC_COUNT)) return;
        m->addr = arg; m->multi = idx == 18; m->state = ST_DATA;
        if (idx == 17) m->count = 1;
        return;
    case 24: case 25:                               /* WRITE_BLOCK, WRITE_MULTIPLE_BLOCK */
        if (st != ST_TRAN) break;
        in_range(m, arg);
        r1(m, idx);
        if (!(arg < EMMC_SEC_COUNT)) return;
        m->addr = arg; m->multi = idx == 25; m->state = ST_RCV; m->wn = 0;
        if (idx == 24) m->count = 1;
        return;
    case 35: case 36:                               /* ERASE_GROUP_START, _END */
        if (st != ST_TRAN) break;
        if (in_range(m, arg)) { if (idx == 35) m->erase_start = arg; else m->erase_end = arg; }
        r1(m, idx);
        return;
    case 38: {                                      /* ERASE */
        if (st != ST_TRAN) break;
        r1(m, 38);
        uint32_t a = m->erase_start, b = m->erase_end;
        if (b < a) { m->status |= S_ERASE_SEQ_ERR; return; }
        uint32_t group = m->ext_csd[175] & 1 ? 1024 : 1;     /* HC: 512 KB groups; else by block */
        if (group > 1) { a -= a % group; b = b - b % group + group - 1; }
        if (b >= EMMC_SEC_COUNT) b = EMMC_SEC_COUNT - 1;
        for (uint32_t s = a; s <= b; s++) sector_erase(m, s);
        go_busy(m, now, ERASE_PS * ((b - a) / 1024 + 1), ST_TRAN);
        return;
    }
    default:
        break;
    }
    m->status |= S_ILLEGAL_CMD;
    m->info.illegal++;
}

static void take_cmd_byte(mmc_t *m, uint8_t c, ps_t now) {
    if (m->cmd_n == 0 && (c & 0xC0) != 0x40) return;     /* not a start bit and host bit: idle line */
    m->cmd[m->cmd_n++] = c;
    if (m->cmd_n < 6) return;
    m->cmd_n = 0;
    if ((m->cmd[5] & 1) == 0 || (m->cmd[5] >> 1) != emmc_crc7(m->cmd, 5)) {
        m->status |= S_COM_CRC_ERROR;
        m->info.crc_errors++;
        return;
    }
    uint32_t arg = (uint32_t)m->cmd[1] << 24 | (uint32_t)m->cmd[2] << 16 | (uint32_t)m->cmd[3] << 8 | m->cmd[4];
    int idx = m->cmd[0] & 0x3F;
    /* while programming only status, select and stop are taken */
    if (m->state == ST_PRG && idx != 13 && idx != 7 && idx != 12) { m->status |= S_ILLEGAL_CMD; m->info.illegal++; return; }
    command(m, idx, arg, now);
}

static void take_data_byte(mmc_t *m, uint8_t c, ps_t now) {
    if (m->state != ST_RCV) return;                 /* nothing is listening on DAT */
    m->wbuf[m->wn++] = c;
    if (m->wn < EMMC_BLOCK + 2) return;
    m->wn = 0;
    uint16_t crc = (uint16_t)(m->wbuf[EMMC_BLOCK] << 8 | m->wbuf[EMMC_BLOCK + 1]);
    if (crc != emmc_crc16(m->wbuf, EMMC_BLOCK)) {
        emmc_put(&m->end, 0x05);                    /* CRC status "101": not written */
        m->info.crc_errors++;
        m->state = ST_TRAN;
        return;
    }
    emmc_put(&m->end, 0x02);                        /* CRC status "010" */
    sector_write(m, m->addr, m->wbuf);
    m->info.writes++;
    m->addr++;
    bool more = m->multi && (m->count == 0 || --m->count > 0) && m->addr < EMMC_SEC_COUNT;
    if (!m->multi) m->count = 0;
    go_busy(m, now, PROG_PS, more ? ST_RCV : ST_TRAN);
}

/* ---- running ---- */

static void mmc_settle(block_t *b) {
    mmc_t *m = self(b);
    port_t *p = PINS(m);
    drive_t vcc = p->in[EMMC_PIN_VCC], vccq = p->in[EMMC_PIN_VCCQ], vss = p->in[EMMC_PIN_VSS];
    bool on = DRV_STRENGTH(vcc) >= S_STRONG && DRV_LEVEL(vcc) && DRV_STRENGTH(vccq) >= S_STRONG && DRV_LEVEL(vccq) &&
              DRV_STRENGTH(vss) >= S_STRONG && !DRV_LEVEL(vss);
    if (on != m->powered) {
        m->powered = on;
        emmc_flush(&m->end);
        registers_reset(m);
        m->state = ST_IDLE; m->rca = 0; m->init_started = false; m->cmd_n = 0; m->wn = 0;
        m->status = 0; m->ext_pending = false;
    }
    m->end.attached = on;
}

static ps_t mmc_step(block_t *b) {
    mmc_t *m = self(b);
    mmc_settle(b);
    if (!m->powered) return b->now + STEP_PS;
    ps_t now = b->now;
    if (m->state == ST_PRG && now >= m->busy_until) m->state = m->after_busy == ST_PRG ? ST_TRAN : m->after_busy;
    int c;
    while ((c = emmc_get(&m->end)) >= 0) {
        if (c & EMMC_CMD) take_cmd_byte(m, (uint8_t)c, now);
        else take_data_byte(m, (uint8_t)c, now);
    }
    /* reading: a block goes out while the queue has room for it */
    if (m->state == ST_DATA && emmc_tx_room(&m->end) >= EMMC_BLOCK + 2) {
        uint8_t buf[EMMC_BLOCK];
        if (m->ext_pending) {
            send_block(m, m->ext_csd);
            m->ext_pending = false;
            m->state = ST_TRAN;
        } else {
            sector_read(m, m->addr, buf);
            send_block(m, buf);
            m->info.reads++;
            m->addr++;
            bool more = m->multi && (m->count == 0 || --m->count > 0) && m->addr < EMMC_SEC_COUNT;
            if (!more) { m->state = ST_TRAN; m->count = 0; m->multi = false; }
        }
    }
    m->info.state = m->state;
    m->info.bus_width = m->ext_csd[183];
    return now + STEP_PS;
}

static const char *mmc_set(block_t *b, const char *key, const char *value) {
    mmc_t *m = self(b);
    if (!strcmp(key, "image")) {
        if (m->fd >= 0) close(m->fd);
        m->fd = -1;
        m->image[0] = 0;
        if (!*value) return NULL;
        if (strlen(value) >= sizeof m->image) return "the image's path is too long";
        m->fd = open(value, O_RDWR | O_CREAT, 0644);
        if (m->fd < 0) return "cannot open the image";
        snprintf(m->image, sizeof m->image, "%s", value);
        return NULL;
    }
    return "unknown parameter";
}

void emmc_info(const block_t *b, emmc_info_t *out) { *out = self(b)->info; }
void emmc_peek(const block_t *b, uint32_t sector, uint8_t *out) { sector_read(self(b), sector, out); }

static void mmc_destroy(block_t *b) {
    mmc_t *m = self(b);
    if (m->fd >= 0) close(m->fd);
    for (size_t i = 0; i < NCHUNKS; i++) free(m->chunk[i]);
    port_free(PINS(m));
    port_free(BUS(m));
    free(m);
}

block_t *emmc_create(void) {
    mmc_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->blk.cls = &EMMC_FEMDRW008G_BLOCK;
    m->blk.self = m;
    m->fd = -1;
    snprintf(m->blk.name, sizeof m->blk.name, "FEMDRW008G");
    if (!port_init_wires(PINS(m), &m->blk, "PINS", "pins-emmc-fbga153", EMMC_NPINS) ||
        !port_init_wires(BUS(m), &m->blk, "BUS", EMMC_FAMILY, EMMC_PINS)) { free(m); return NULL; }
    BUS(m)->media = &m->end;
    m->blk.ports = m->ports;
    m->blk.nports = 2;
    registers_reset(m);
    return &m->blk;
}

/* ---- save states ----
 *
 * The chip's own record: its bus end, supply, registers, where it is in a command or a transfer,
 * and its contents. An image file is not state: it is kept by its path, written in place as the
 * chip runs, and opened again by that path on load. Without one, the written 64 KB chunks are
 * saved, each with its number. */
static const state_keep_t save_keep[] = { STATE_KEEP(mmc_t, fd), STATE_KEEP(mmc_t, chunk) };
#define SAVE_NKEEP ((int)(sizeof save_keep / sizeof save_keep[0]))

static void mmc_save(block_t *b, state_out_t *o) {
    const mmc_t *m = self(b);
    state_put_struct(o, "eMMC", m, offsetof(mmc_t, end), sizeof *m, save_keep, SAVE_NKEEP);
    uint32_t n = 0;
    for (size_t i = 0; i < NCHUNKS; i++) n += m->chunk[i] != NULL;
    state_u32(o, m->fd >= 0 ? 0 : n);
    for (size_t i = 0; m->fd < 0 && i < NCHUNKS; i++)
        if (m->chunk[i]) {
            state_u32(o, (uint32_t)i);
            state_put(o, m->chunk[i], (size_t)CHUNK_SECS * EMMC_BLOCK);
        }
}

static const char *mmc_load(block_t *b, state_in_t *in) {
    mmc_t *m = self(b);
    if (!state_get_struct(in, "eMMC", m, offsetof(mmc_t, end), sizeof *m, save_keep, SAVE_NKEEP)) return NULL;
    if (m->fd >= 0) close(m->fd);
    m->fd = -1;
    for (size_t i = 0; i < NCHUNKS; i++) { free(m->chunk[i]); m->chunk[i] = NULL; }
    if (m->image[0] && (m->fd = open(m->image, O_RDWR | O_CREAT, 0644)) < 0) {
        snprintf(in->why, sizeof in->why, "cannot open its image %.200s", m->image);
        return in->why;
    }
    uint32_t n = state_get_u32(in);
    for (uint32_t k = 0; k < n && state_ok(in); k++) {
        uint32_t i = state_get_u32(in);
        if (!state_ok(in)) break;
        if (i >= NCHUNKS || m->chunk[i]) return "its contents are damaged";
        if (!(m->chunk[i] = malloc((size_t)CHUNK_SECS * EMMC_BLOCK))) return "out of memory";
        state_get(in, m->chunk[i], (size_t)CHUNK_SECS * EMMC_BLOCK);
    }
    return NULL;
}

const block_class_t EMMC_FEMDRW008G_BLOCK = {
    .type = "emmc-femdrw008g", .title = "eMMC 8 GB (FEMDRW008G-88A39)",
    .create = emmc_create, .destroy = mmc_destroy, .settle = mmc_settle, .step = mmc_step, .set = mmc_set,
    .state_version = 1, .save = mmc_save, .load = mmc_load,
};
