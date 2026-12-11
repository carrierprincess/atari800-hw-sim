/* memchip.h - one byte-wide memory chip of any part in memparts.h: a mask ROM, a UV EPROM, an
 * EEPROM or a flash chip, at its pins.
 *
 * The chip sees only its pins: their levels, and the voltage on each (NaN for a pin that floats).
 * It works out what it drives from them, at the time it is given, so pulse widths and access
 * times are real:
 *
 * - Reading: selected (/CE or a mask's chip selects, and /OE), it drives the byte at the address
 *   once tACC has passed since the address last changed, tCE since it was selected and tOE since
 *   /OE fell. Asked sooner, it still drives the word it drove before, as a real one does before
 *   its outputs change. Below its supply range it drives nothing.
 * - UV EPROM: each bit is a floating gate charge. Erased (no charge) it reads 1; it reads 0 once
 *   the charge passes the sense threshold, which rises with VCC (why parts verify at a raised
 *   VCC). A program pulse (the part's pulse condition with VPP up) charges the bits written 0 at a
 *   rate that grows steeply with VPP; a pulse never takes charge away. UV light through the
 *   window (memchip_uv) takes it away from every bit at once. Each bit charges and erases a little
 *   faster or slower than the next, by the chip's serial number.
 * - EEPROM (Atmel AT28C): bytes written with /WE (address on the falling edge, data on the
 *   rising), gathered into a page for up to 150 us after each, then written in the self-timed
 *   cycle tWC. Reads during the cycle give DATA polling on D7 and a bit toggling on D6. Software
 *   data protection (AA/5555, 55/2AAA, A0/5555), its disable (AA 55 80 AA 55 20) and, on the
 *   AT28C64B, the software chip erase (AA 55 80 AA 55 10).
 * - Flash (SST39SF): byte program (AA 55 A0, then the byte; it only clears bits), 4K sector erase
 *   (AA 55 80 AA 55, 30 at the sector), chip erase (AA 55 80 AA 55 10) and the ID read (AA 55 90,
 *   F0 to leave), each self-timed with DATA polling and the toggle bit.
 * - A voltage past the part's absolute maximum rating on any pin damages it: from then on it no
 *   longer programs or writes, and it keeps what it held (assumption, owner unconfirmed: what
 *   damage does is the owner's call; this is the proposed default, in part).
 * - Wear: every write cycle (a page, a sector, a UV erase) is counted; nothing fails on the count.
 */
#ifndef CHIPS_MEMCHIP_H
#define CHIPS_MEMCHIP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "graph/wire.h"
#include "memparts.h"

#define MEMCHIP_MAX_PINS 32

typedef struct {
    const mempart_t *part;
    mempins_t pins;
    uint32_t serial;            /* the chip's own: which bits are quick or slow */

    uint8_t *bytes;             /* mask, EEPROM, flash: the contents. EPROM: what reads at cache_vcc */
    float   *u;                 /* EPROM: each bit's charge, divided by uv_scale */
    double   uv_scale;          /* EPROM: what UV has left of every charge (renormalized when small) */
    double   uv_dose;           /* EPROM: total dose taken, W*s/cm^2 */
    uint64_t uv_t;              /* when memchip_uv was last called; 0: not since the window was covered */
    float    cache_vcc;
    bool     cache_stale;

    bool     damaged;
    char     damage[96];
    uint32_t *wear;             /* write cycles per page (EEPROM) or sector (flash); NULL for others */
    uint32_t nwear;
    uint32_t erasures;          /* EPROM: UV erasures counted (each dose of 15 W*s/cm^2) */
    double   dose_counted;

    /* reading */
    uint64_t now;
    uint64_t t_addr, t_sel, t_oe;
    unsigned addr;
    bool     sel, oe;
    uint8_t  word;              /* the word the outputs hold */

    /* programming (EPROM) */
    bool     pulsing;
    uint64_t pulse_t;
    unsigned pulse_addr;
    uint8_t  pulse_data;
    float    pulse_vpp, pulse_vcc;

    /* writing (EEPROM, flash) */
    bool     we_was_low;
    unsigned we_addr;
    uint8_t  cmd[6];
    unsigned cmd_addr[6];
    int      ncmd;
    bool     sdp;               /* EEPROM software data protection on */
    bool     id_mode;           /* flash: reading the ID */
    int      busy;              /* 0, or what the self-timed cycle is doing */
    uint64_t busy_until, load_until;
    unsigned busy_addr;
    uint8_t  busy_data;
    uint8_t  page[128];
    bool     page_has[128];
    unsigned page_base;
    bool     toggle;
    bool     last_oe_active;
} memchip_t;

bool    memchip_init(memchip_t *m, const mempart_t *part, uint32_t serial);
void    memchip_free(memchip_t *m);
/* The factory: a mask ROM's contents, exactly its size. False for any other part or size. */
bool    memchip_set_mask(memchip_t *m, const uint8_t *data, size_t len);
/* in[1..pins]: the level on each pin; volts[1..pins]: the voltage on each (NaN floating).
 * out[1..pins]: what the chip drives, DRV_Z where nothing. now: picoseconds. */
void    memchip_eval(memchip_t *m, uint64_t now, const drive_t *in, const float *volts, drive_t *out);
/* UV through the window: the irradiance in mW/cm^2 at 2537 A since the last call, up to now. */
void    memchip_uv(memchip_t *m, uint64_t now, float mw_cm2);
/* The chip loses its supply all at once (pulled from its socket): a self-timed write that has
 * not finished is lost, a command half given is forgotten, and its read timing starts afresh. */
void    memchip_power_lost(memchip_t *m);
/* Lets a self-timed write that has run its time finish (before the chip is put away). */
void    memchip_catch_up(memchip_t *m, uint64_t now);
/* For instruments, records and tests: the byte that reads at an address with VCC at vcc. */
uint8_t memchip_peek(memchip_t *m, uint32_t addr, float vcc);

/* The chip's own state, for keeping it in the collection: contents and cells, wear, damage. */
size_t  memchip_state_size(const memchip_t *m);
void    memchip_state_save(memchip_t *m, uint8_t *out);
bool    memchip_state_load(memchip_t *m, const uint8_t *in, size_t len);

#endif
