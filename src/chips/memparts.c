/* memparts.c - the parts table: see memparts.h. */
#include "memparts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Pinouts, pin 1 first. */
#define P24_LOW "A7 A6 A5 A4 A3 A2 A1 A0 D0 D1 D2 GND D3 D4 D5 D6 D7 "
#define P28_LOW "A7 A6 A5 A4 A3 A2 A1 A0 D0 D1 D2 GND D3 D4 D5 D6 D7 /CE A10 /OE A11 A9 A8 "
#define P32_LOW "A12 A7 A6 A5 A4 A3 A2 A1 A0 D0 D1 D2 GND D3 D4 D5 D6 D7 /CE A10 /OE A11 A9 A8 A13 A14 "

static const char PIN_2716[]   = P24_LOW "CE/PGM A10 /OE VPP A9 A8 VCC";
static const char PIN_2732[]   = P24_LOW "/CE A10 /OE/VPP A11 A9 A8 VCC";
static const char PIN_2764[]   = "VPP A12 " P28_LOW "NC /PGM VCC";
static const char PIN_27128[]  = "VPP A12 " P28_LOW "A13 /PGM VCC";
static const char PIN_27256[]  = "VPP A12 " P28_LOW "A13 A14 VCC";
static const char PIN_27512[]  = "A15 A12 A7 A6 A5 A4 A3 A2 A1 A0 D0 D1 D2 GND D3 D4 D5 D6 D7 /CE A10 /OE/VPP A11 A9 A8 "
                                 "A13 A14 VCC";
static const char PIN_28C64B[] = "NC A12 " P28_LOW "NC /WE VCC";
static const char PIN_28C256[] = "A14 A12 " P28_LOW "A13 /WE VCC";
static const char PIN_39SF010[] = "NC A16 A15 " P32_LOW "NC /WE VCC";
static const char PIN_39SF020[] = "NC A16 A15 " P32_LOW "A17 /WE VCC";
static const char PIN_39SF040[] = "A18 A16 A15 " P32_LOW "A17 /WE VCC";
/* mask ROMs: the selects as each mask made them (the polarities the boards' models use) */
static const char PIN_2332_HL[] = P24_LOW "A11 A10 /CS1 CS2 A9 A8 VCC";        /* /CS1 low, CS2 high */
static const char PIN_2332_LL[] = P24_LOW "A11 A10 /CS1 /CS2 A9 A8 VCC";       /* both low */
static const char PIN_2316_HLH[] = P24_LOW "CS3 A10 /CS1 CS2 A9 A8 VCC";        /* CS3 high, /CS1 low, CS2 high */
static const char PIN_2364[]   = P24_LOW "A11 A10 /CS A12 A9 A8 VCC";
static const char PIN_23128[]  = "NC A12 " P28_LOW "A13 NC VCC";
/* the 9464 (8K, 28 pins) as the ColecoVision's logic board wires its U2: A11 on 20, the select on
 * 22, A12 on 23; 1, 2, 27 and 28 not connected inside */
static const char PIN_9464[]   = "NC NC A7 A6 A5 A4 A3 A2 A1 A0 D0 D1 D2 GND D3 D4 D5 D6 D7 A11 A10 /CS A12 A9 A8 VCC NC NC";

/* Sources. The Intel and Atmel figures are from the parts' data sheets; the mask ROMs' timing is
 * that of the MOS 2332/2364 family (450 ns), since no data sheet of the custom parts gives one. */
#define INTEL_2716  "Intel 2716 data sheet"
#define INTEL_2732A "Intel 2732A data sheet"
#define INTEL_2764A "Intel 2764A data sheet"
#define INTEL_27C   "Intel 27C64/27C128/27C256/27C512 data sheets (Quick-Pulse Programming)"
#define ATMEL_28C   "Atmel AT28C64B / AT28C256 data sheets"
#define SST_39SF    "SST39SF010A/020A/040 data sheet"
#define MASK_SRC    "mask ROM; timing of the MOS 2332/2364 family"

#define EPROM_NMOS(nm, wh, pins_, sz, pl, ta, tc, to, vpp, vppabs, pg) \
    { nm, "Intel", wh, MP_EPROM, pins_, sz, pl, ta, tc, to, 4.75f, 5.25f, 7.0f, vppabs, 7.0f, \
      ALG_STANDARD, pg, 5.0f, vpp, 50000000u, 1, 0, 5000000u, 0, 0, 0, 0, 0, 0, 0, INTEL_2716 }

static const mempart_t PARTS[] = {
    /* UV EPROMs, NMOS, 50 ms programming */
    EPROM_NMOS("2716", "2K x 8 UV EPROM, 25 V", 24, 2048, PIN_2716, 450, 450, 120, 25.0f, 26.0f, PGM_CEPGM_HIGH),
    EPROM_NMOS("2732", "4K x 8 UV EPROM, 25 V", 24, 4096, PIN_2732, 450, 450, 150, 25.0f, 26.0f, PGM_CE_LOW_OEVPP),
    { "2732A", "Intel", "4K x 8 UV EPROM, 21 V", MP_EPROM, 24, 4096, PIN_2732, 250, 250, 100,
      4.75f, 5.25f, 7.0f, 22.0f, 7.0f, ALG_STANDARD, PGM_CE_LOW_OEVPP, 5.0f, 21.0f, 50000000u, 1, 0,
      5000000u, 0, 0, 0, 0, 0, 0, 0, INTEL_2732A },
    EPROM_NMOS("2764", "8K x 8 UV EPROM, 21 V", 28, 8192, PIN_2764, 250, 250, 100, 21.0f, 22.0f, PGM_PIN_PGM_LOW),
    EPROM_NMOS("27128", "16K x 8 UV EPROM, 21 V", 28, 16384, PIN_27128, 250, 250, 100, 21.0f, 22.0f, PGM_PIN_PGM_LOW),
    /* UV EPROMs, 12.5 V, inteligent programming */
    { "2764A", "Intel", "8K x 8 UV EPROM, 12.5 V", MP_EPROM, 28, 8192, PIN_2764, 250, 250, 100,
      4.75f, 5.25f, 7.0f, 14.0f, 7.0f, ALG_INTELLIGENT, PGM_PIN_PGM_LOW, 6.0f, 12.5f, 1000000u, 25, 3,
      400000u, 0, 0, 0, 0, 0, 0, 0, INTEL_2764A },
    { "27128A", "Intel", "16K x 8 UV EPROM, 12.5 V", MP_EPROM, 28, 16384, PIN_27128, 250, 250, 100,
      4.75f, 5.25f, 7.0f, 14.0f, 7.0f, ALG_INTELLIGENT, PGM_PIN_PGM_LOW, 6.0f, 12.5f, 1000000u, 25, 3,
      400000u, 0, 0, 0, 0, 0, 0, 0, INTEL_2764A },
    { "27256", "Intel", "32K x 8 UV EPROM, 12.5 V", MP_EPROM, 28, 32768, PIN_27256, 250, 250, 100,
      4.75f, 5.25f, 7.0f, 14.0f, 7.0f, ALG_INTELLIGENT, PGM_CE_LOW, 6.0f, 12.5f, 1000000u, 25, 3,
      400000u, 0, 0, 0, 0, 0, 0, 0, INTEL_2764A },
    /* UV EPROMs, CMOS, Quick-Pulse */
    { "27C64", "Intel", "8K x 8 CMOS UV EPROM, 12.75 V", MP_EPROM, 28, 8192, PIN_2764, 150, 150, 65,
      4.5f, 5.5f, 7.0f, 14.0f, 7.0f, ALG_QUICK_PULSE, PGM_PIN_PGM_LOW, 6.25f, 12.75f, 100000u, 25, 0,
      60000u, 0, 0, 0, 0, 0, 0, 0, INTEL_27C },
    { "27C128", "Intel", "16K x 8 CMOS UV EPROM, 12.75 V", MP_EPROM, 28, 16384, PIN_27128, 150, 150, 65,
      4.5f, 5.5f, 7.0f, 14.0f, 7.0f, ALG_QUICK_PULSE, PGM_PIN_PGM_LOW, 6.25f, 12.75f, 100000u, 25, 0,
      60000u, 0, 0, 0, 0, 0, 0, 0, INTEL_27C },
    { "27C256", "Intel", "32K x 8 CMOS UV EPROM, 12.75 V", MP_EPROM, 28, 32768, PIN_27256, 150, 150, 65,
      4.5f, 5.5f, 7.0f, 14.0f, 7.0f, ALG_QUICK_PULSE, PGM_CE_LOW, 6.25f, 12.75f, 100000u, 25, 0,
      60000u, 0, 0, 0, 0, 0, 0, 0, INTEL_27C },
    { "27C512", "Intel", "64K x 8 CMOS UV EPROM, 12.75 V", MP_EPROM, 28, 65536, PIN_27512, 150, 150, 65,
      4.5f, 5.5f, 7.0f, 14.0f, 7.0f, ALG_QUICK_PULSE, PGM_CE_LOW_OEVPP, 6.25f, 12.75f, 100000u, 25, 0,
      60000u, 0, 0, 0, 0, 0, 0, 0, INTEL_27C },
    /* EEPROMs */
    { "AT28C64B", "Atmel", "8K x 8 EEPROM, 64 byte pages", MP_EEPROM, 28, 8192, PIN_28C64B, 150, 150, 70,
      4.5f, 5.5f, 6.25f, 0.0f, 6.25f, ALG_EEPROM_28C, 0, 5.0f, 0.0f, 10000000u, 0, 0, 0,
      64, 0, 0, 10000000u, 0, 0, 100000u, ATMEL_28C },
    { "AT28C256", "Atmel", "32K x 8 EEPROM, 64 byte pages", MP_EEPROM, 28, 32768, PIN_28C256, 150, 150, 70,
      4.5f, 5.5f, 6.25f, 0.0f, 6.25f, ALG_EEPROM_28C, 0, 5.0f, 0.0f, 10000000u, 0, 0, 0,
      64, 0, 0, 10000000u, 0, 0, 10000u, ATMEL_28C },
    /* flash */
    { "SST39SF010A", "SST", "128K x 8 flash, 4K sectors", MP_FLASH, 32, 131072, PIN_39SF010, 70, 70, 35,
      4.5f, 5.5f, 7.0f, 0.0f, 7.0f, ALG_FLASH_SST, 0, 5.0f, 0.0f, 20000u, 0, 0, 0,
      0, 4096, 25000000u, 100000000u, 0xBF, 0xB5, 100000u, SST_39SF },
    { "SST39SF020A", "SST", "256K x 8 flash, 4K sectors", MP_FLASH, 32, 262144, PIN_39SF020, 70, 70, 35,
      4.5f, 5.5f, 7.0f, 0.0f, 7.0f, ALG_FLASH_SST, 0, 5.0f, 0.0f, 20000u, 0, 0, 0,
      0, 4096, 25000000u, 100000000u, 0xBF, 0xB6, 100000u, SST_39SF },
    { "SST39SF040", "SST", "512K x 8 flash, 4K sectors", MP_FLASH, 32, 524288, PIN_39SF040, 70, 70, 35,
      4.5f, 5.5f, 7.0f, 0.0f, 7.0f, ALG_FLASH_SST, 0, 5.0f, 0.0f, 20000u, 0, 0, 0,
      0, 4096, 25000000u, 100000000u, 0xBF, 0xB7, 100000u, SST_39SF },
    /* the machines' mask ROMs: read only, contents from the owner's dump (the factory import) */
#define MASK_T(nm, mk, wh, pins_, sz, pl, t) \
    { nm, mk, wh, MP_MASK, pins_, sz, pl, t, t, t, 4.75f, 5.25f, 7.0f, 0.0f, 7.0f, ALG_NONE, 0, \
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, MASK_SRC }
#define MASK(nm, mk, wh, pins_, sz, pl) MASK_T(nm, mk, wh, pins_, sz, pl, 450)
/* Atari's mask ROMs run on the 1.79 MHz 6502C, which leaves about 370 ns from address to data:
 * they are taken at the family's 300 ns grade (an assumption until a part's own grade is known). */
#define MASK_ATARI(nm, wh, pins_, sz, pl) MASK_T(nm, "Atari", wh, pins_, sz, pl, 300)
    MASK_ATARI("CO12399B", "Atari 800 OS card A402: floating point, 2K mask ROM", 24, 2048, PIN_2316_HLH),
    MASK_ATARI("CO12499B", "Atari 800 OS card A403: OS $E000, 4K mask ROM", 24, 4096, PIN_2332_LL),
    MASK_ATARI("CO14599B", "Atari 800 OS card A401: OS $F000, 4K mask ROM", 24, 4096, PIN_2332_HL),
    MASK_ATARI("CO61598B", "Atari XL/XE OS, 16K mask ROM", 28, 16384, PIN_23128),
    MASK_ATARI("CO24947A", "Atari BASIC rev C, 8K mask ROM", 24, 8192, PIN_2364),
    MASK("CO19156", "Atari", "Atari 5200 BIOS, 2K mask ROM", 24, 2048, PIN_2316_HLH),
    MASK("251913-01", "Commodore", "C64 KERNAL and BASIC, 16K mask ROM", 28, 16384, PIN_23128),
    MASK("901225-01", "Commodore", "C64 character ROM, 4K mask ROM", 24, 4096, PIN_2332_HL),
    MASK("901226-01", "Commodore", "C64 BASIC, 8K mask ROM", 24, 8192, PIN_2364),
    MASK("901227-03", "Commodore", "C64 KERNAL rev 3, 8K mask ROM", 24, 8192, PIN_2364),
    MASK("9464C-0036", "Coleco", "ColecoVision BIOS (U2, Coleco R73108), 8K mask ROM", 28, 8192, PIN_9464),
#undef MASK
#undef MASK_ATARI
#undef MASK_T
};

const mempart_t *mempart_find(const char *part) {
    if (!part) return NULL;
    for (size_t i = 0; i < sizeof PARTS / sizeof PARTS[0]; i++)
        if (!strcmp(PARTS[i].part, part)) return &PARTS[i];
    return NULL;
}

const mempart_t *mempart_at(int i) {
    return i >= 0 && (size_t)i < sizeof PARTS / sizeof PARTS[0] ? &PARTS[i] : NULL;
}

bool mempart_pins(const mempart_t *p, mempins_t *o) {
    memset(o, 0, sizeof *o);
    const char *s = p->pinlist;
    int pin = 0;
    while (*s) {
        while (*s == ' ') s++;
        if (!*s) break;
        char name[12];
        int n = 0;
        while (s[n] && s[n] != ' ' && n < (int)sizeof name - 1) { name[n] = s[n]; n++; }
        name[n] = 0;
        s += n;
        pin++;
        if (name[0] == 'A' && name[1] >= '0' && name[1] <= '9') {
            int a = atoi(name + 1);
            if (a > 18) return false;
            o->addr[a] = (int8_t)pin;
            if (a + 1 > o->naddr) o->naddr = (int8_t)(a + 1);
        } else if (name[0] == 'D' && name[1] >= '0' && name[1] <= '7' && !name[2]) o->data[name[1] - '0'] = (int8_t)pin;
        else if (!strcmp(name, "/CE")) o->ce = (int8_t)pin;
        else if (!strcmp(name, "/OE")) o->oe = (int8_t)pin;
        else if (!strcmp(name, "/WE")) o->we = (int8_t)pin;
        else if (!strcmp(name, "/PGM")) o->pgm = (int8_t)pin;
        else if (!strcmp(name, "CE/PGM")) o->cepgm = (int8_t)pin;
        else if (!strcmp(name, "/OE/VPP")) o->oevpp = (int8_t)pin;
        else if (!strcmp(name, "VPP")) o->vpp = (int8_t)pin;
        else if (!strcmp(name, "VCC")) o->vcc = (int8_t)pin;
        else if (!strcmp(name, "GND")) o->gnd = (int8_t)pin;
        else if (!strcmp(name, "NC")) { }
        else if (strstr(name, "CS") && o->ncs < 3) {
            o->cs_high[o->ncs] = name[0] != '/';
            o->cs[o->ncs++] = (int8_t)pin;
        } else return false;
    }
    return pin == p->pins && o->vcc && o->gnd && (1u << o->naddr) == p->size;
}
