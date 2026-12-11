/* disk2_card.c - the Apple Disk II interface card as a block: see disk2_card.h. */
#include "disk2_card.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "graph/state.h"


#define MOTOR_HOLD 2040000u             /* Q3 cycles the 556 holds the motor after "off" */

typedef struct {
    block_t  blk;
    port_t   ports[3];
    uint8_t  p5[256];                   /* boot PROM, at $Cn00-$CnFF */
    bool     p5_in;                     /* its socket holds a chip */
    uint8_t  lss[256];                  /* the P6 PROM unscrambled: index state<<4 | Q7<<3 | Q6<<2 | MSB<<1 | no pulse */

    /* 74LS259 */
    uint8_t  phases;
    bool     motor, drive2, q6, q7;
    /* sequencer */
    uint8_t  state;                     /* 74LS174 */
    uint8_t  reg;                       /* 74LS323 */
    uint8_t  bus;                       /* the data bus as the 323 sees it */
    uint32_t off_in;                    /* the 556: Q3 cycles until it lets go */
    bool     rd_was;                    /* RD DATA at the last clock (74LS174 Q4) */
    bool     rd_q3;                     /* RD DATA at the clock before (74LS174 Q3) */
    /* what the slot's lines were at the last settle */
    bool     q3_was, devsel_was;
    bool     powered;                   /* the slot's +5 V reached the card at the last settle */
} d2card_t;

static d2card_t *self(const block_t *b) { return b->self; }

static uint8_t rev4(uint8_t v) { return (uint8_t)((v & 1) << 3 | (v & 2) << 1 | (v & 4) >> 1 | (v & 8) >> 3); }

/* Put the P6 PROM in the order the state machine is usually drawn in. The chip's address pins
 * are A7..A0 = state 0, state 2, state 3, /pulse, Q7, Q6, register MSB, state 1, and its top
 * four data pins carry the next state with the bits in reverse order. */
static void set_p6(d2card_t *c, const uint8_t *prom) {
    for (int i = 0; i < 256; i++) {
        int s = i >> 4, q7 = (i >> 3) & 1, q6 = (i >> 2) & 1, msb = (i >> 1) & 1, nopulse = i & 1;
        int pin = (s & 1) << 7 | ((s >> 2) & 1) << 6 | ((s >> 3) & 1) << 5 | nopulse << 4 | q7 << 3 | q6 << 2 | msb << 1 | ((s >> 1) & 1);
        uint8_t b = prom[pin];
        c->lss[i] = (uint8_t)(rev4(b >> 4) << 4 | (b & 15));
    }
}

static bool prom_bytes(size_t len, char *msg, int msglen) {
    if (len == 256) return true;
    snprintf(msg, (size_t)msglen, "a PROM image is 256 bytes, this is %zu", len);
    return false;
}

bool disk2_card_set_p5(block_t *b, const uint8_t *data, size_t len, char *msg, int msglen) {
    if (!prom_bytes(len, msg, msglen)) return false;
    memcpy(self(b)->p5, data, 256);
    self(b)->p5_in = true;
    snprintf(msg, (size_t)msglen, "Disk II card P5 PROM: 256 bytes");
    return true;
}

bool disk2_card_set_p6(block_t *b, const uint8_t *data, size_t len, char *msg, int msglen) {
    if (!prom_bytes(len, msg, msglen)) return false;
    set_p6(self(b), data);
    snprintf(msg, (size_t)msglen, "Disk II card P6 PROM: 256 bytes");
    return true;
}

static bool load_prom(block_t *b, const char *path, bool p6, char *msg, int msglen) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(msg, (size_t)msglen, "cannot open %s", path); return false; }
    uint8_t buf[257];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    bool ok = p6 ? disk2_card_set_p6(b, buf, n, msg, msglen) : disk2_card_set_p5(b, buf, n, msg, msglen);
    if (ok) snprintf(msg, (size_t)msglen, "Disk II card %s PROM from %s", p6 ? "P6" : "P5", path);
    return ok;
}

bool disk2_card_load_p5(block_t *b, const char *path, char *msg, int msglen) { return load_prom(b, path, false, msg, msglen); }
bool disk2_card_load_p6(block_t *b, const char *path, char *msg, int msglen) { return load_prom(b, path, true, msg, msglen); }

bool disk2_card_motor(const block_t *b) { return self(b)->motor; }

/* ------------------------------------------------------------------------ */
/* The card on its pins                                                      */
/* ------------------------------------------------------------------------ */

static bool strong(drive_t v, int level) { return DRV_STRENGTH(v) >= S_STRONG && DRV_LEVEL(v) == level; }
/* A TTL input: an open line reads high. */
static bool ttl(const port_t *p, int pin) { return DRV_STRENGTH(p->in[pin]) == S_Z || DRV_LEVEL(p->in[pin]); }

static void let_go(port_t *p) { for (int pin = 1; pin <= p->npins; pin++) p->out[pin] = DRV_Z; }

/* The slot's supplies on a drive header, as the card's traces carry them. */
static void supply_header(port_t *h, const port_t *slot) {
    static const int gnd[] = { A2DISK_GND_A, A2DISK_GND_B, A2DISK_GND_C, A2DISK_GND_D };
    static const int p5[] = { A2DISK_5V_A, A2DISK_5V_B };
    static const int p12[] = { A2DISK_12V_A, A2DISK_12V_B, A2DISK_12V_C, A2DISK_12V_D };
    for (int i = 0; i < 4; i++) h->out[gnd[i]] = slot->in[A2SLOT_GND];
    for (int i = 0; i < 2; i++) h->out[p5[i]] = slot->in[A2SLOT_5V];
    for (int i = 0; i < 4; i++) h->out[p12[i]] = slot->in[A2SLOT_12V];
    h->out[A2DISK_M12V] = slot->in[A2SLOT_M12V];
}

/* The sequencer's clock edge: the P6's outputs, from the 74LS174 as it stands, are clocked into
 * the 74LS174's state bits and act on the 74LS323. The 74LS132 gate takes the synchronizer's Q3
 * and, through a 74LS05 inverter, its Q4 (RD DATA into D4, Q4 into D3): the P6's /pulse input
 * is low after a sample high and then a sample low, so the card acts on RD DATA's falling edge.
 * With clear set the 556's output has just fallen: the edge reaches the 74LS323, while /MR
 * holds the 74LS174 clear. */
static void seq_edge(d2card_t *c, bool rd, bool wr_prot, bool clear) {
    bool pulse = c->rd_q3 && !c->rd_was;
    uint8_t b = c->lss[c->state << 4 | (c->q7 ? 8 : 0) | (c->q6 ? 4 : 0) | (c->reg >> 7) << 1 | (pulse ? 0 : 1)];
    if (!(b & 8)) c->reg = 0;                                            /* clear */
    else switch (b & 3) {
    case 1: c->reg = (uint8_t)(c->reg << 1 | ((b >> 2) & 1)); break;     /* shift left, a 0 or a 1 in */
    case 2: c->reg = (uint8_t)(c->reg >> 1 | (wr_prot ? 0x80 : 0)); break;
    case 3: c->reg = c->bus; break;                                      /* load from the data bus */
    default: break;
    }
    if (clear) { c->state = 0; c->rd_q3 = c->rd_was = false; return; }
    c->state = b >> 4;
    c->rd_q3 = c->rd_was;
    c->rd_was = rd;
}

/* WR PROT as the card sees it now: low at either header is low, an open line reads high */
static bool wr_prot_now(d2card_t *c) {
    bool wp = true;
    for (int k = 0; k < 2; k++) {
        port_t *h = &c->ports[DISK2_CARD_DRIVE1 + k];
        if (h->link) wp = wp && ttl(h, A2DISK_WR_PROT);
    }
    return wp;
}

/* The 556's output falls (it timed out, or /RES reset it). The clock gate's output is the NAND
 * of Q3 and that output: with Q3 high it rises now, one more edge for the sequencer. */
static void motor_drop(d2card_t *c, bool q3_high) {
    if (!c->motor) return;
    c->motor = false;
    c->off_in = 0;
    if (q3_high) seq_edge(c, false, wr_prot_now(c), true);
    else { c->state = 0; c->rd_q3 = c->rd_was = false; }
}

/* One falling edge of Q3: each drive header carries this clock's lines and its
 * drive takes a step, and the sequencer moves on what came back. The sequencer's clock (the
 * 74LS174 and the 74LS323's Cp) is a 74LS132 gate's NAND of Q3 and the 556's motor output
 * (050-0005-01), so it rises as Q3 falls, and only while the motor is on; with the motor off
 * the same 556 output holds the 74LS174's /MR low, clearing the state and the read pulse
 * synchronizer, and the data register keeps what it had. RD DATA and WR PROT are one
 * line each on the card, shared by both headers: a drive drives them only while its /ENABLE is
 * low (Sather, Understanding the Apple II, p. 9-13: the enable "enables ... control of the read
 * pulse and write protect inputs to the controller"). A line low at either header is low; an
 * open line reads high. */
static void lss_clock(d2card_t *c) {
    bool writing = c->q7 && c->motor;
    bool rd = true, wr_prot = true;     /* open inputs read high */
    for (int k = 0; k < 2; k++) {
        port_t *h = &c->ports[DISK2_CARD_DRIVE1 + k];
        drive_t *o = h->out;
        o[A2DISK_PH0] = DRV_BIT(c->phases & 1);
        o[A2DISK_PH1] = DRV_BIT(c->phases & 2);
        o[A2DISK_PH2] = DRV_BIT(c->phases & 4);
        o[A2DISK_PH3] = DRV_BIT(c->phases & 8);
        o[A2DISK_WR_REQ] = DRV_BIT(!writing);
        o[A2DISK_ENABLE] = DRV_BIT(!(c->motor && c->drive2 == (k == 1)));
        o[A2DISK_WR_DATA] = DRV_BIT((c->state >> 3) & 1);
        if (!h->link) continue;
        port_step_far(h);
        rd = rd && ttl(h, A2DISK_RD_DATA);
        wr_prot = wr_prot && ttl(h, A2DISK_WR_PROT);
    }
    if (c->motor) seq_edge(c, rd, wr_prot, false);
}

/* The 74LS259: the device select address's low bit is the switch's new state. */
static void latch(d2card_t *c, int reg) {
    bool on = reg & 1;
    switch (reg >> 1) {
    case 0: case 1: case 2: case 3:
        if (on) c->phases |= (uint8_t)(1 << (reg >> 1)); else c->phases &= (uint8_t)~(1 << (reg >> 1));
        break;
    case 4:
        if (on) { c->motor = true; c->off_in = 0; }
        else if (c->motor && !c->off_in) c->off_in = MOTOR_HOLD;
        break;
    case 5: c->drive2 = on; break;
    case 6: c->q6 = on; break;
    case 7: c->q7 = on; break;
    }
}

/* The card puts nothing on the slot but the data bus. */
static void data_off(port_t *s) { for (int i = 0; i < 8; i++) s->out[a2slot_data_pin(i)] = DRV_Z; }

static void card_settle(block_t *b) {
    d2card_t *c = self(b);
    port_t *s = &c->ports[DISK2_CARD_SLOT];
    bool powered = strong(s->in[A2SLOT_GND], 0) && strong(s->in[A2SLOT_5V], 1);
    if (powered != c->powered || !powered) {
        /* the drives' supplies come and go with the slot's: the headers carry that at once */
        for (int k = 1; k <= 2; k++) {
            supply_header(&c->ports[k], s);
            if (powered != c->powered) port_exchange(&c->ports[k]);
        }
    }
    if (!powered) {
        data_off(s);
        c->phases = 0; c->motor = c->drive2 = c->q6 = c->q7 = false; c->off_in = 0;
        c->q3_was = c->devsel_was = false;
        c->powered = false;
        return;
    }
    c->powered = true;
    if (!ttl(s, A2SLOT_RES)) {                  /* /RES clears the 259 and resets the 556 */
        motor_drop(c, ttl(s, A2SLOT_Q3));
        c->phases = 0; c->drive2 = c->q6 = c->q7 = false;
    }
    bool read = ttl(s, A2SLOT_RW);
    bool devsel = !ttl(s, A2SLOT_DEVSEL), iosel = !ttl(s, A2SLOT_IOSEL);
    int addr = 0;
    if (devsel || iosel)
        for (int i = 0; i < 8; i++) addr |= ttl(s, a2slot_addr_pin(i)) << i;
    if (devsel) {
        if (!c->devsel_was) latch(c, addr & 15);
        if (!read) {
            uint8_t v = 0;
            for (int i = 0; i < 8; i++) v |= ttl(s, a2slot_data_pin(i)) << i;
            c->bus = v;
        }
    }
    c->devsel_was = devsel;
    bool q3 = ttl(s, A2SLOT_Q3);
    if (q3 && !c->q3_was && c->off_in && !--c->off_in) motor_drop(c, true);   /* the 556 times out */
    if (!q3 && c->q3_was) lss_clock(c);
    c->q3_was = q3;
    /* the data bus: the boot PROM on I/O select, the data register on an even device select read */
    int drive = -1;
    if (read && iosel && c->p5_in) drive = c->p5[addr & 0xFF];
    else if (read && devsel && !(addr & 1)) drive = c->reg;
    if (drive < 0) data_off(s);
    else for (int i = 0; i < 8; i++) s->out[a2slot_data_pin(i)] = DRV_BIT((drive >> i) & 1);
}

static void card_plugged(block_t *b, port_t *p) { (void)p; card_settle(b); }

static block_t *card_create(void) {
    d2card_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->blk.cls = &DISK2_CARD_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "Disk II card");
    bool ok = port_init_wires(&c->ports[DISK2_CARD_SLOT], &c->blk, "SLOT", A2SLOT_FAMILY, A2SLOT_PINS) &&
              port_init_wires(&c->ports[DISK2_CARD_DRIVE1], &c->blk, "DRIVE 1", A2DISK_FAMILY, A2DISK_PINS) &&
              port_init_wires(&c->ports[DISK2_CARD_DRIVE2], &c->blk, "DRIVE 2", A2DISK_FAMILY, A2DISK_PINS);
    if (!ok) { for (int i = 0; i < 3; i++) port_free(&c->ports[i]); free(c); return NULL; }
    c->ports[DISK2_CARD_SLOT].tight = true;     /* the edge goes straight into the slot */
    c->blk.ports = c->ports;
    c->blk.nports = 3;
    /* Both PROM sockets empty until files are put in: the boot PROM drives nothing, and the
     * sequencer reads its open data lines as high. */
    uint8_t open_lines[256];
    memset(open_lines, 0xFF, sizeof open_lines);
    set_p6(c, open_lines);
    for (int i = 0; i < 3; i++) let_go(&c->ports[i]);
    return &c->blk;
}

static void card_destroy(block_t *b) {
    d2card_t *c = self(b);
    for (int i = 0; i < 3; i++) port_free(&c->ports[i]);
    free(c);
}

/* ---- save states: the PROMs in their sockets, the latches, the sequencer and the motor timer ---- */
static void card_save(block_t *b, state_out_t *o) {
    state_put_struct(o, "Disk II card", b->self, offsetof(d2card_t, p5), sizeof(d2card_t), NULL, 0);
}

static const char *card_load(block_t *b, state_in_t *in) {
    state_get_struct(in, "Disk II card", b->self, offsetof(d2card_t, p5), sizeof(d2card_t), NULL, 0);
    return NULL;
}

const block_class_t DISK2_CARD_BLOCK = {
    .type = "disk2-card", .title = "Disk II interface card",
    .create = card_create, .destroy = card_destroy,
    .settle = card_settle, .plugged = card_plugged,
    .state_version = 2, .save = card_save, .load = card_load,
};
