/* memparts.h - byte-wide memory chips by part number: mask ROMs, UV EPROMs, EEPROMs and flash,
 * each with its package pinout, size, timing, supply limits and programming algorithm from its
 * data sheet.
 *
 * A part's pins are given as a list of names in pin order, as the data sheet draws them:
 *   A0-A18   address inputs                 D0-D7   data outputs (inputs while writing)
 *   /CE /OE  chip and output enable         /WE     write enable (EEPROM, flash)
 *   /PGM     program pulse input (2764, 27128, 27C64, 27C128)
 *   CE/PGM   the 2716's pin 18: /CE when reading, the active-high program pulse when programming
 *   /OE/VPP  /OE when reading, the programming voltage input when programming (2732, 27C512)
 *   VPP      programming voltage input       VCC GND supply             NC no connection
 *   CS1 /CS1 CS2 /CS2 CS3 /CS3   a mask ROM's chip selects, active high or low as its mask made
 *            them (the polarity is part of the part number)
 *
 * Programming figures are the data sheet's. The cell model's own constants (how long a cell
 * takes to charge at the nominal programming voltage, t_cell_ns) are the model's calibration:
 * they make a typical cell pass in the number of pulses the data sheet says is typical. */
#ifndef CHIPS_MEMPARTS_H
#define CHIPS_MEMPARTS_H

#include <stdbool.h>
#include <stdint.h>

enum { MP_MASK, MP_EPROM, MP_OTP, MP_EEPROM, MP_FLASH };

/* How a part is programmed. */
enum {
    ALG_NONE,          /* a mask ROM: made at the factory, never programmed */
    ALG_STANDARD,      /* one pulse of pulse_ns per byte (the 50 ms algorithm of the NMOS parts) */
    ALG_INTELLIGENT,   /* Intel inteligent programming: pulse_ns pulses until it verifies, up to
                          max_pulses, then one overprogram pulse of overprog x the pulses used */
    ALG_QUICK_PULSE,   /* Intel Quick-Pulse: pulse_ns pulses until it verifies, up to max_pulses,
                          no overprogram; the final verify at VCC = 5.0 V */
    ALG_EEPROM_28C,    /* Atmel AT28C: /WE byte or page writes, self-timed, DATA polling */
    ALG_FLASH_SST,     /* SST39SF: command sequences, embedded byte program and erase */
};

/* What drives the program pulse while VPP is up. */
enum {
    PGM_PIN_PGM_LOW,   /* /PGM low, /CE low, /OE high */
    PGM_CE_LOW,        /* /CE low, /OE high (27C256, no /PGM pin) */
    PGM_CE_LOW_OEVPP,  /* /CE low with VPP on /OE/VPP (2732, 2732A, 27C512) */
    PGM_CEPGM_HIGH,    /* CE/PGM high with /OE high (2716) */
};

typedef struct {
    const char *part;           /* as marked on the chip */
    const char *maker;
    const char *what;           /* one line for the page */
    uint8_t  kind;              /* MP_* */
    uint8_t  pins;              /* package: DIP pin count */
    uint32_t size;              /* bytes */
    const char *pinlist;        /* pin names, pin 1 first */
    /* read timing, ns: address to output, /CE to output, /OE to output */
    uint16_t tacc, tce, toe;
    /* supply: the read range, and the absolute maximum ratings (V) of VCC, the VPP input and
     * any other pin */
    float vcc_min, vcc_max, vcc_abs, vpp_abs, pin_abs;
    /* programming */
    uint8_t  algo, pgm;
    float    prog_vcc, prog_vpp;    /* V */
    uint32_t pulse_ns;              /* program pulse (EEPROM/flash: write cycle, tWC / tBP) */
    uint16_t max_pulses;
    uint8_t  overprog;              /* inteligent: the final pulse is overprog x pulses used */
    uint32_t t_cell_ns;             /* the cell model's charge time at prog_vpp (see above) */
    /* EEPROM and flash */
    uint16_t page;                  /* bytes per page write; 0 none */
    uint32_t sector;                /* bytes per erase sector; 0 none */
    uint32_t sector_erase_ns, chip_erase_ns;
    uint8_t  id_maker, id_device;   /* 0: the part has no ID read */
    uint32_t endurance;             /* write/erase cycles per cell the data sheet rates */
    const char *source;             /* the data sheet the figures come from */
} mempart_t;

/* Pin roles, parsed from the pin list. */
typedef struct {
    int8_t addr[19];            /* pin of A0..A18, 0 when the part has fewer */
    int8_t data[8];
    int8_t naddr;
    int8_t ce, oe, we, pgm, cepgm, oevpp, vpp, vcc, gnd;   /* 0: none */
    int8_t cs[3];               /* mask selects */
    bool   cs_high[3];
    int8_t ncs;
} mempins_t;

const mempart_t *mempart_find(const char *part);
const mempart_t *mempart_at(int i);     /* NULL past the end */
bool mempart_pins(const mempart_t *p, mempins_t *out);

#endif
