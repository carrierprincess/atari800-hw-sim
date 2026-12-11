/* fw_fujinet_iec.c - the FujiNet firmware for the Commodore serial bus: see fw_fujinet_iec.h.
 *
 * From the FujiNet project (fujinet-firmware, commit a1e381289f71b4dfef4f135ca7135de4f381096c):
 * lib/bus/iec/IECBusHandler.cpp (task, atnRequest, receiveIECByteATN, receiveIECByte,
 * transmitIECByte, waitTimeout and the pin waits), lib/bus/iec/IECFileDevice.cpp,
 * lib/bus/iec/virtualDevice.cpp and lib/bus/iec/iec.cpp, written again in C. The library's
 * waits block; here each wait is a point where the module's loop pass ends and the next pass
 * picks up, with the same condition, the same abort on a change of ATN and the same timeout.
 * The ESP32 serves the falling edge of ATN in an interrupt between passes of task(); here that
 * is the check at the top of each pass, which runs every loop step (1 us) the task is idle. */
#include "fw_fujinet_iec.h"
#include "fniec_dev.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define US          1000000ull          /* picoseconds in a microsecond */
#define STEP_PS     US

/* m_flags */
enum { P_ATN = 0x80, P_LISTENING = 0x40, P_TALKING = 0x20, P_DONE = 0x10, P_RESET = 0x08 };

/* wait conditions (waitTimeout's TC_*) */
enum { TC_NONE, TC_DATA_LOW, TC_DATA_HIGH, TC_CLK_LOW, TC_CLK_HIGH, TC_DELAY };

enum { PT_RUN = -1 };

static bool rd(fniec_t *f, int g) {
    drive_t d = f->in[g];
    if (DRV_STRENGTH(d) > S_Z) f->last[g] = DRV_LEVEL(d);
    return f->last[g];
}
static bool readATN(fniec_t *f)   { return rd(f, f->pin_atn); }
static bool readCLK(fniec_t *f)   { return rd(f, f->pin_clk); }
static bool readDATA(fniec_t *f)  { return rd(f, f->pin_data); }
static bool readRESET(fniec_t *f) { return rd(f, f->pin_reset); }
/* open collector, as pinModeFastExt does it: INPUT (let go) for true, OUTPUT low for false */
static void writeCLK(fniec_t *f, bool v)  { f->out[f->pin_clk] = v ? DRV_Z : DRV_LO; }
static void writeDATA(fniec_t *f, bool v) { f->out[f->pin_data] = v ? DRV_Z : DRV_LO; }

/* waitTimeout(): 1 when the condition is met (or, waiting for nothing, the time is up), 0 when
 * ATN changed against what the handler believes or the time ran out first, PT_RUN meanwhile. */
static int wait_poll(fniec_t *f, int cond, ps_t until) {
    switch (cond) {
    case TC_DATA_LOW:  if (!readDATA(f)) return 1; break;
    case TC_DATA_HIGH: if (readDATA(f)) return 1; break;
    case TC_CLK_LOW:   if (!readCLK(f)) return 1; break;
    case TC_CLK_HIGH:  if (readCLK(f)) return 1; break;
    case TC_DELAY:     return f->now >= until ? 1 : PT_RUN;
    }
    if (((f->flags & P_ATN) != 0) == readATN(f)) return 0;
    if (until && f->now >= until) return cond == TC_NONE;
    return PT_RUN;
}

/* A wait inside a coroutine: co is the coroutine's state, res gets the result. */
#define WAIT(co, res, cond, tmo, ret)                                                          \
    do {                                                                                       \
        (co)->until = ((tmo) != 0) ? f->now + (ps_t)(tmo) * US : 0;                                   \
        (co)->lc = __LINE__; /* fallthrough */                                                  \
    case __LINE__: {                                                                           \
        int r_ = wait_poll(f, (cond), (co)->until);                                            \
        if (r_ == PT_RUN) return ret;                                                          \
        res = r_;                                                                              \
    }                                                                                          \
    } while (0)
#define WAIT_ATN(co, state, ret)                                                               \
    do {                                                                                       \
        (co)->lc = __LINE__; /* fallthrough */                                                  \
    case __LINE__:                                                                             \
        if (readATN(f) != (state)) return ret;                                                 \
    } while (0)
#define DELAY(co, us, ret) do { int d_; WAIT(co, d_, TC_DELAY, us, ret); (void)d_; } while (0)
/* waitPinCLK(state, timeout) */
#define WAIT_CLK(co, res, state, tmo, ret) WAIT(co, res, (state) ? TC_CLK_HIGH : TC_CLK_LOW, tmo, ret)
/* waitPinDATA(state, timeout): DATA low only counts while ATN went the way the handler knows */
#define WAIT_DATA(co, res, state, tmo, ret)                                                    \
    do {                                                                                       \
        WAIT(co, res, (state) ? TC_DATA_HIGH : TC_DATA_LOW, tmo, ret);                         \
        if (res) res = (state) || (f->flags & P_ATN) || readATN(f);                            \
    } while (0)
#define CALL(co, res, fn, ret)                                                                 \
    do {                                                                                       \
        (co)->lc = __LINE__; /* fallthrough */                                                  \
    case __LINE__: {                                                                           \
        int r_ = fn;                                                                           \
        if (r_ == PT_RUN) return ret;                                                          \
        res = r_;                                                                              \
    }                                                                                          \
    } while (0)

/* ------------------------------------------------------------------------ */
/* Bytes                                                                     */
/* ------------------------------------------------------------------------ */

/* receiveIECByteATN(data) */
static int rx_atn_byte(fniec_t *f, uint8_t *data) {
    co_t *co = &f->co_rxa;
    int ok;
    switch (co->lc) {
    case 0:
        WAIT_CLK(co, ok, 1, 0, PT_RUN);                 /* wait for CLK=1 */
        if (!ok) goto fail;
        writeDATA(f, true);                             /* ready for data */
        WAIT_CLK(co, ok, 0, 0, PT_RUN);                 /* wait for CLK=0, as long as it takes */
        if (!ok) goto fail;
        *data = 0;
        for (co->i = 0; co->i < 8; co->i++) {
            if (co->i == 7 && data == &f->primary) {
                /* JiffyDOS detection: a host that holds CLK low for more than 200 us before the
                 * last bit of the primary address asks for it. Not served here (see header). */
                WAIT_CLK(co, ok, 1, 200, PT_RUN);
            }
            WAIT_CLK(co, ok, 1, 1000, PT_RUN);          /* data valid */
            if (!ok) goto fail;
            *data >>= 1;
            if (readDATA(f)) *data |= 0x80;
            WAIT_CLK(co, ok, 0, 1000, PT_RUN);          /* data not valid */
            if (!ok) goto fail;
        }
        writeDATA(f, false);                            /* acknowledge */
        co->lc = 0;
        return 1;
    }
fail:
    co->lc = 0;
    return 0;
}

/* receiveIECByte(canWriteOk) */
static int rx_byte(fniec_t *f, bool can_write) {
    co_t *co = &f->co_rx;
    int ok;
    switch (co->lc) {
    case 0:
        co->eoi = false;
        writeDATA(f, true);                             /* ready for data */
        WAIT_CLK(co, ok, 0, 200, PT_RUN);
        if (!ok) {
            if (!readATN(f)) { co->why = "ATN during EOI wait"; goto fail; }
            /* no CLK=0 within 200 us: the talker signals EOI; acknowledge it for 80 us */
            co->eoi = true;
            writeDATA(f, false);
            { int d; WAIT(co, d, TC_NONE, 80, PT_RUN); if (!d) goto fail; }
            writeDATA(f, true);
            WAIT_CLK(co, ok, 0, 1000, PT_RUN);
            if (!ok) { co->why = "no CLK low after EOI"; goto fail; }
        }
        co->byte = 0;
        for (co->i = 0; co->i < 8; co->i++) {
            WAIT_CLK(co, ok, 1, 1000, PT_RUN);
            if (!ok) { co->why = "no CLK high for a bit"; goto fail; }
            co->byte >>= 1;
            if (readDATA(f)) co->byte |= 0x80;
            WAIT_CLK(co, ok, 0, 1000, PT_RUN);
            if (!ok) { co->why = "no CLK low after a bit"; goto fail; }
        }
        co->lc = 0;
        if (can_write) {
            writeDATA(f, false);                        /* acknowledge */
            dev_write(f, f->cur, co->byte, co->eoi);
            return 1;
        }
        return 0;
    }
fail:
    fniec_logf(f, "receive failed: %s (bit %d, ATN %d CLK %d DATA %d)", co->why ? co->why : "?", co->i, readATN(f), readCLK(f), readDATA(f));
    co->why = NULL;
    co->lc = 0;
    return 0;
}

/* transmitIECByte(numData) */
static int tx_byte(fniec_t *f, int num) {
    co_t *co = &f->co_tx;
    int ok;
    switch (co->lc) {
    case 0:
        co->verify = readDATA(f);                       /* receiver already ready: send EOI */
        writeCLK(f, true);                              /* ready to send */
        WAIT_DATA(co, ok, 1, 0, PT_RUN);                /* ready to receive, as long as it takes */
        if (!ok) goto fail;
        if (num == 1 || co->verify) {
            /* last byte: hold CLK=1 until the receiver acknowledges the EOI (DATA low, then high) */
            WAIT_DATA(co, ok, 0, co->verify ? 0 : 1000, PT_RUN);
            if (!ok) goto fail;
            WAIT_DATA(co, ok, 1, 1000, PT_RUN);
            if (!ok) goto fail;
        }
        if (num == 0) goto fail;                        /* nothing to send: an error (FILE NOT FOUND) */
        writeCLK(f, false);                             /* data not valid */
        co->byte = dev_read(f, f->cur);
        for (co->i = 0; co->i < 8; co->i++) {
            writeCLK(f, false);
            writeDATA(f, (co->byte & 1) != 0);
            { int d; WAIT(co, d, TC_NONE, 80, PT_RUN); if (!d) goto fail; }
            writeCLK(f, true);                          /* data valid */
            { int d; WAIT(co, d, TC_NONE, 60, PT_RUN); if (!d) goto fail; }
            co->byte >>= 1;
        }
        writeCLK(f, false);                             /* busy */
        writeDATA(f, true);
        WAIT_DATA(co, ok, 0, 1000, PT_RUN);             /* receiver busy */
        if (!ok) goto fail;
        co->lc = 0;
        return 1;
    }
fail:
    co->lc = 0;
    return 0;
}

/* ------------------------------------------------------------------------ */
/* The bus task                                                              */
/* ------------------------------------------------------------------------ */

static void atn_request(fniec_t *f) {
    if (readATN(f)) return;
    f->flags |= P_ATN;
    f->flags &= (uint8_t)~P_DONE;
    f->cur = NULL;
    f->atn_start_pending = true;                        /* m_timeoutStart = 0xFFFFFFFF */
    writeCLK(f, true);
    writeDATA(f, false);                                /* "I am here" */
}

static bool is_unlisten_untalk(uint8_t p) { return p == 0x3F || p == 0x5F; }

/* One pass of IECBusHandler::task(). Returns when the pass ends or waits. */
static void task(fniec_t *f) {
    co_t *co = &f->co_task;
    int ok;
    switch (co->lc) {
    case 0:
        /* RESET */
        if (readRESET(f)) f->flags |= P_RESET;
        else if (f->flags & P_RESET) {
            f->flags = 0;
            writeCLK(f, true);
            writeDATA(f, true);
            for (int i = 0; i < f->ndev; i++) dev_reset(f, &f->dev[i]);
            fniec_logf(f, "RESET");
        }
        /* ATN */
        if (!(f->flags & P_ATN) && !readATN(f)) atn_request(f);
        if ((f->flags & P_ATN) && !readATN(f) && readCLK(f)) {
            bool waited;
            if (f->atn_start_pending) { f->atn_start = f->now; f->atn_start_pending = false; waited = false; }
            else waited = f->now - f->atn_start > 100 * US;
            if (!waited) goto atn_done;
            f->flags &= (uint8_t)~P_DONE;
            f->primary = 0;
            CALL(co, ok, rx_atn_byte(f, &f->primary), );
            if (ok && (is_unlisten_untalk(f->primary) || dev_find(f, f->primary & 0x1F))) {
                if (is_unlisten_untalk(f->primary)) f->secondary = 0;
                else {
                    CALL(co, ok, rx_atn_byte(f, &f->secondary), );
                    if (!ok) f->secondary = 0;
                }
                WAIT_ATN(co, 1, );
                f->flags &= (uint8_t)~P_ATN;
                if ((f->primary & 0xE0) == 0x20 && (f->cur = dev_find(f, f->primary & 0x1F))) {
                    fniec_logf(f, "LISTEN %d %02X", f->primary & 0x1F, f->secondary);
                    dev_listen(f, f->cur, f->secondary);
                    f->flags &= (uint8_t)~P_TALKING;
                    f->flags |= P_LISTENING;
                    writeDATA(f, false);
                } else if ((f->primary & 0xE0) == 0x40 && (f->cur = dev_find(f, f->primary & 0x1F))) {
                    fniec_logf(f, "TALK %d %02X", f->primary & 0x1F, f->secondary);
                    dev_talk(f, f->cur, f->secondary);
                    f->flags &= (uint8_t)~P_LISTENING;
                    f->flags |= P_TALKING;
                    /* role reversal: wait for the host to set CLK=1 */
                    WAIT_CLK(co, ok, 1, 1000, );
                    if (ok) {
                        writeCLK(f, false);
                        writeDATA(f, true);
                        DELAY(co, 80, );
                        f->tx_duration = 0;
                    }
                } else if (f->primary == 0x3F && (f->flags & P_LISTENING)) {
                    fniec_logf(f, "UNLISTEN");
                    f->flags &= (uint8_t)~P_LISTENING;
                    for (int i = 0; i < f->ndev; i++) dev_unlisten(f, &f->dev[i]);
                } else if (f->primary == 0x5F && (f->flags & P_TALKING)) {
                    fniec_logf(f, "UNTALK");
                    f->flags &= (uint8_t)~P_TALKING;
                    for (int i = 0; i < f->ndev; i++) dev_untalk(f, &f->dev[i]);
                }
                if (!(f->flags & (P_LISTENING | P_TALKING))) {
                    writeCLK(f, true);
                    writeDATA(f, true);
                }
            } else {
                /* not us, or a bad primary address */
                DELAY(co, 150, );
                writeCLK(f, true);
                writeDATA(f, true);
                WAIT_ATN(co, 1, );
                if ((f->primary & 0xE0) == 0x40) f->flags &= (uint8_t)~P_TALKING;
            }
            if ((f->flags & P_LISTENING) && f->cur) {
                fniec_dev_t *d = f->cur;
                dev_task(f, d);
                if (f->cur && dev_can_write(f, d) <= 0) {
                    writeDATA(f, true);                 /* cannot take data: an error */
                    f->flags |= P_DONE;
                }
            }
        } else if ((f->flags & P_ATN) && readATN(f)) {
            f->flags &= (uint8_t)~P_ATN;
        }
    atn_done:
        /* receiving */
        if ((f->flags & (P_ATN | P_LISTENING | P_DONE)) == P_LISTENING && f->cur) {
            f->num = dev_can_write(f, f->cur);
            if (!f->cur) { }
            else if (!readATN(f)) atn_request(f);
            else if (f->num >= 0 && readCLK(f)) {
                CALL(co, ok, rx_byte(f, f->num > 0), );
                if (!ok) f->flags |= P_DONE;
            }
        }
        /* transmitting */
        if ((f->flags & (P_ATN | P_TALKING | P_DONE)) == P_TALKING && f->cur) {
            f->num = dev_can_read(f, f->cur);
            if (!f->cur) { }
            else if (!readATN(f)) atn_request(f);
            else if (f->now - f->tx_start < (ps_t)f->tx_duration * US || f->num < 0) { }
            else {
                CALL(co, ok, tx_byte(f, f->num), );
                if (ok) { f->tx_start = f->now; f->tx_duration = 200; }
                else f->flags |= P_DONE;
            }
        }
        if (!readATN(f) && !(f->flags & P_ATN)) atn_request(f);
        for (int i = 0; i < f->ndev; i++) dev_task(f, &f->dev[i]);
        co->lc = 0;
        return;
    }
}

/* ------------------------------------------------------------------------ */
/* The module's loop                                                         */
/* ------------------------------------------------------------------------ */

static fniec_t *create_build(int atn, int clk, int data, int srq, int reset, int led, bool led_high, bool fork) {
    fniec_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->pin_atn = atn; f->pin_clk = clk; f->pin_data = data; f->pin_srq = srq; f->pin_reset = reset;
    f->pin_led = led; f->led_high = led_high; f->fork = fork;
    fniec_setup(f);
    return f;
}
/* fujiapple-iec.h with common.h's bus LED (IO12, LedManager::setup drives it low for off) */
static void *create_fujiapple(void) { return create_build(22, 33, 32, 26, 21, 12, true, false); }
static void *create_fujiapple_fork(void) { return create_build(22, 33, 32, 26, 21, 12, true, true); }
/* iec-nugget.h (bus LED IO5, driven high for off) */
static void *create_nugget(void) { return create_build(32, 33, 14, 27, 34, 5, false, false); }

static void fw_destroy(void *p) {
    fniec_t *f = p;
    fniec_teardown(f);
    free(f);
}

static void fw_boot(void *p, ps_t now, usb_cdc_end_t *usb) {
    fniec_t *f = p;
    (void)usb;
    f->now = now;
    memset(&f->co_task, 0, sizeof f->co_task);
    memset(&f->co_rx, 0, sizeof f->co_rx);
    memset(&f->co_rxa, 0, sizeof f->co_rxa);
    memset(&f->co_tx, 0, sizeof f->co_tx);
    for (int g = 0; g < ESP32S3_NGPIO; g++) f->last[g] = true;
    f->flags = 0;
    f->cur = NULL;
    f->begun = false;
    fniec_power_on(f);
    snprintf(f->status, sizeof f->status, "booted");
}

static void fw_run(void *p, ps_t now, const drive_t in[ESP32S3_NGPIO], drive_t out[ESP32S3_NGPIO], usb_cdc_end_t *usb) {
    fniec_t *f = p;
    (void)usb;
    f->now = now;
    f->in = in;
    f->out = out;
    /* begin(): CLK and DATA let go until the handler pulls them */
    if (!f->begun) { writeCLK(f, true); writeDATA(f, true); f->begun = true; }
    task(f);
    /* systemBus::service(): the bus light is on while a drive has a channel open */
    out[f->pin_led] = fniec_led(f) == f->led_high ? DRV_HI : DRV_LO;
}

static const char *fw_set(void *p, const char *key, const char *value) { return fniec_set(p, key, value); }
static const char *fw_status(const void *p) { return ((const fniec_t *)p)->status; }

const char *fniec_status(const void *fw) { return ((const fniec_t *)fw)->status; }
const uint8_t *fniec_printout(const void *fw, size_t *len) {
    const fniec_t *f = fw;
    *len = f->nprint;
    return f->print;
}
const char *fniec_log(const void *fw) { const fniec_t *f = fw; return f->log ? f->log : ""; }

const esp32s3_fw_t FW_FUJINET_IEC_FUJIAPPLE = {
    .name = "fujinet-iec-fujiapple", .step_ps = STEP_PS,
    .create = create_fujiapple, .destroy = fw_destroy, .boot = fw_boot, .run = fw_run, .set = fw_set, .status = fw_status,
};
const esp32s3_fw_t FW_FUJINET_IEC_FUJIAPPLE_FORK = {
    .name = "fujinet-iec-fujiapple-fork", .step_ps = STEP_PS,
    .create = create_fujiapple_fork, .destroy = fw_destroy, .boot = fw_boot, .run = fw_run, .set = fw_set, .status = fw_status,
};
const esp32s3_fw_t FW_FUJINET_IEC_NUGGET = {
    .name = "fujinet-iec-nugget", .step_ps = STEP_PS,
    .create = create_nugget, .destroy = fw_destroy, .boot = fw_boot, .run = fw_run, .set = fw_set, .status = fw_status,
};
