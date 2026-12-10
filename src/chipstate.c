/* chipstate.c - live register and internal state of the 6502 and custom chips,
 * shown as a tabbed window and as small cards pinned to chips on the board. */
#include "chipstate.h"
#include "ui_common.h"
#include "atari800_roms.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

/* ------------------------------------------------------------------------ */
/* Memory reads without side effects                                         */
/* ------------------------------------------------------------------------ */

/* Reads what the CPU would see at `ad`, except hardware registers, which are
 * not read (reading some of them changes chip state). *ok is false there. */
static uint8_t peek(const atari800_t *a, uint16_t ad, bool *ok) {
    *ok = true;
    if (ad >= 0xD800u) return a->os_rom[ad - 0xD800u];
    if (ad >= 0xC000u) { *ok = false; return 0xFF; }
    if (ad >= 0xA000u && (a->left_cart.kind == CART_LEFT_8K || a->left_cart.kind == CART_LEFT_16K))
        return a->left_cart.rom[ad - 0x8000u];   /* buffer is laid out from $8000 */
    if (ad >= 0x8000u && ad < 0xA000u) {
        if (a->left_cart.kind == CART_LEFT_16K) return a->left_cart.rom[ad - 0x8000u];
        if (a->right_cart.kind == CART_RIGHT_8K) return a->right_cart.rom[ad - 0x8000u];
    }
    return atari800_dram_peek(a, ad);
}

/* ------------------------------------------------------------------------ */
/* 6502 disassembly                                                          */
/* ------------------------------------------------------------------------ */

enum { M_IMP, M_ACC, M_IMM, M_ZP, M_ZPX, M_ZPY, M_IZX, M_IZY, M_ABS, M_ABX, M_ABY, M_IND, M_REL };
static const uint8_t mode_len[] = { 1, 1, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 2 };

/* Generated from the 151 documented NMOS 6502 opcodes; others decode as ???. */
static const struct { char mn[4]; uint8_t mode; } op6502[256] = {
    {"BRK",M_IMP}, {"ORA",M_IZX}, {"???",M_IMP}, {"???",M_IMP},  /* 00 */
    {"???",M_IMP}, {"ORA",M_ZP}, {"ASL",M_ZP}, {"???",M_IMP},  /* 04 */
    {"PHP",M_IMP}, {"ORA",M_IMM}, {"ASL",M_ACC}, {"???",M_IMP},  /* 08 */
    {"???",M_IMP}, {"ORA",M_ABS}, {"ASL",M_ABS}, {"???",M_IMP},  /* 0C */
    {"BPL",M_REL}, {"ORA",M_IZY}, {"???",M_IMP}, {"???",M_IMP},  /* 10 */
    {"???",M_IMP}, {"ORA",M_ZPX}, {"ASL",M_ZPX}, {"???",M_IMP},  /* 14 */
    {"CLC",M_IMP}, {"ORA",M_ABY}, {"???",M_IMP}, {"???",M_IMP},  /* 18 */
    {"???",M_IMP}, {"ORA",M_ABX}, {"ASL",M_ABX}, {"???",M_IMP},  /* 1C */
    {"JSR",M_ABS}, {"AND",M_IZX}, {"???",M_IMP}, {"???",M_IMP},  /* 20 */
    {"BIT",M_ZP}, {"AND",M_ZP}, {"ROL",M_ZP}, {"???",M_IMP},  /* 24 */
    {"PLP",M_IMP}, {"AND",M_IMM}, {"ROL",M_ACC}, {"???",M_IMP},  /* 28 */
    {"BIT",M_ABS}, {"AND",M_ABS}, {"ROL",M_ABS}, {"???",M_IMP},  /* 2C */
    {"BMI",M_REL}, {"AND",M_IZY}, {"???",M_IMP}, {"???",M_IMP},  /* 30 */
    {"???",M_IMP}, {"AND",M_ZPX}, {"ROL",M_ZPX}, {"???",M_IMP},  /* 34 */
    {"SEC",M_IMP}, {"AND",M_ABY}, {"???",M_IMP}, {"???",M_IMP},  /* 38 */
    {"???",M_IMP}, {"AND",M_ABX}, {"ROL",M_ABX}, {"???",M_IMP},  /* 3C */
    {"RTI",M_IMP}, {"EOR",M_IZX}, {"???",M_IMP}, {"???",M_IMP},  /* 40 */
    {"???",M_IMP}, {"EOR",M_ZP}, {"LSR",M_ZP}, {"???",M_IMP},  /* 44 */
    {"PHA",M_IMP}, {"EOR",M_IMM}, {"LSR",M_ACC}, {"???",M_IMP},  /* 48 */
    {"JMP",M_ABS}, {"EOR",M_ABS}, {"LSR",M_ABS}, {"???",M_IMP},  /* 4C */
    {"BVC",M_REL}, {"EOR",M_IZY}, {"???",M_IMP}, {"???",M_IMP},  /* 50 */
    {"???",M_IMP}, {"EOR",M_ZPX}, {"LSR",M_ZPX}, {"???",M_IMP},  /* 54 */
    {"CLI",M_IMP}, {"EOR",M_ABY}, {"???",M_IMP}, {"???",M_IMP},  /* 58 */
    {"???",M_IMP}, {"EOR",M_ABX}, {"LSR",M_ABX}, {"???",M_IMP},  /* 5C */
    {"RTS",M_IMP}, {"ADC",M_IZX}, {"???",M_IMP}, {"???",M_IMP},  /* 60 */
    {"???",M_IMP}, {"ADC",M_ZP}, {"ROR",M_ZP}, {"???",M_IMP},  /* 64 */
    {"PLA",M_IMP}, {"ADC",M_IMM}, {"ROR",M_ACC}, {"???",M_IMP},  /* 68 */
    {"JMP",M_IND}, {"ADC",M_ABS}, {"ROR",M_ABS}, {"???",M_IMP},  /* 6C */
    {"BVS",M_REL}, {"ADC",M_IZY}, {"???",M_IMP}, {"???",M_IMP},  /* 70 */
    {"???",M_IMP}, {"ADC",M_ZPX}, {"ROR",M_ZPX}, {"???",M_IMP},  /* 74 */
    {"SEI",M_IMP}, {"ADC",M_ABY}, {"???",M_IMP}, {"???",M_IMP},  /* 78 */
    {"???",M_IMP}, {"ADC",M_ABX}, {"ROR",M_ABX}, {"???",M_IMP},  /* 7C */
    {"???",M_IMP}, {"STA",M_IZX}, {"???",M_IMP}, {"???",M_IMP},  /* 80 */
    {"STY",M_ZP}, {"STA",M_ZP}, {"STX",M_ZP}, {"???",M_IMP},  /* 84 */
    {"DEY",M_IMP}, {"???",M_IMP}, {"TXA",M_IMP}, {"???",M_IMP},  /* 88 */
    {"STY",M_ABS}, {"STA",M_ABS}, {"STX",M_ABS}, {"???",M_IMP},  /* 8C */
    {"BCC",M_REL}, {"STA",M_IZY}, {"???",M_IMP}, {"???",M_IMP},  /* 90 */
    {"STY",M_ZPX}, {"STA",M_ZPX}, {"STX",M_ZPY}, {"???",M_IMP},  /* 94 */
    {"TYA",M_IMP}, {"STA",M_ABY}, {"TXS",M_IMP}, {"???",M_IMP},  /* 98 */
    {"???",M_IMP}, {"STA",M_ABX}, {"???",M_IMP}, {"???",M_IMP},  /* 9C */
    {"LDY",M_IMM}, {"LDA",M_IZX}, {"LDX",M_IMM}, {"???",M_IMP},  /* A0 */
    {"LDY",M_ZP}, {"LDA",M_ZP}, {"LDX",M_ZP}, {"???",M_IMP},  /* A4 */
    {"TAY",M_IMP}, {"LDA",M_IMM}, {"TAX",M_IMP}, {"???",M_IMP},  /* A8 */
    {"LDY",M_ABS}, {"LDA",M_ABS}, {"LDX",M_ABS}, {"???",M_IMP},  /* AC */
    {"BCS",M_REL}, {"LDA",M_IZY}, {"???",M_IMP}, {"???",M_IMP},  /* B0 */
    {"LDY",M_ZPX}, {"LDA",M_ZPX}, {"LDX",M_ZPY}, {"???",M_IMP},  /* B4 */
    {"CLV",M_IMP}, {"LDA",M_ABY}, {"TSX",M_IMP}, {"???",M_IMP},  /* B8 */
    {"LDY",M_ABX}, {"LDA",M_ABX}, {"LDX",M_ABY}, {"???",M_IMP},  /* BC */
    {"CPY",M_IMM}, {"CMP",M_IZX}, {"???",M_IMP}, {"???",M_IMP},  /* C0 */
    {"CPY",M_ZP}, {"CMP",M_ZP}, {"DEC",M_ZP}, {"???",M_IMP},  /* C4 */
    {"INY",M_IMP}, {"CMP",M_IMM}, {"DEX",M_IMP}, {"???",M_IMP},  /* C8 */
    {"CPY",M_ABS}, {"CMP",M_ABS}, {"DEC",M_ABS}, {"???",M_IMP},  /* CC */
    {"BNE",M_REL}, {"CMP",M_IZY}, {"???",M_IMP}, {"???",M_IMP},  /* D0 */
    {"???",M_IMP}, {"CMP",M_ZPX}, {"DEC",M_ZPX}, {"???",M_IMP},  /* D4 */
    {"CLD",M_IMP}, {"CMP",M_ABY}, {"???",M_IMP}, {"???",M_IMP},  /* D8 */
    {"???",M_IMP}, {"CMP",M_ABX}, {"DEC",M_ABX}, {"???",M_IMP},  /* DC */
    {"CPX",M_IMM}, {"SBC",M_IZX}, {"???",M_IMP}, {"???",M_IMP},  /* E0 */
    {"CPX",M_ZP}, {"SBC",M_ZP}, {"INC",M_ZP}, {"???",M_IMP},  /* E4 */
    {"INX",M_IMP}, {"SBC",M_IMM}, {"NOP",M_IMP}, {"???",M_IMP},  /* E8 */
    {"CPX",M_ABS}, {"SBC",M_ABS}, {"INC",M_ABS}, {"???",M_IMP},  /* EC */
    {"BEQ",M_REL}, {"SBC",M_IZY}, {"???",M_IMP}, {"???",M_IMP},  /* F0 */
    {"???",M_IMP}, {"SBC",M_ZPX}, {"INC",M_ZPX}, {"???",M_IMP},  /* F4 */
    {"SED",M_IMP}, {"SBC",M_ABY}, {"???",M_IMP}, {"???",M_IMP},  /* F8 */
    {"???",M_IMP}, {"SBC",M_ABX}, {"INC",M_ABX}, {"???",M_IMP},  /* FC */
};

/* Hardware register names (write side), for readable disassembly. */
static const char *hw_name(uint16_t ad) {
    static const char *gtia[32] = {
        "HPOSP0", "HPOSP1", "HPOSP2", "HPOSP3", "HPOSM0", "HPOSM1", "HPOSM2", "HPOSM3",
        "SIZEP0", "SIZEP1", "SIZEP2", "SIZEP3", "SIZEM", "GRAFP0", "GRAFP1", "GRAFP2",
        "GRAFP3", "GRAFM", "COLPM0", "COLPM1", "COLPM2", "COLPM3", "COLPF0", "COLPF1",
        "COLPF2", "COLPF3", "COLBK", "PRIOR", "VDELAY", "GRACTL", "HITCLR", "CONSOL" };
    static const char *pokey[16] = {
        "AUDF1", "AUDC1", "AUDF2", "AUDC2", "AUDF3", "AUDC3", "AUDF4", "AUDC4",
        "AUDCTL", "STIMER", "SKRES", "POTGO", NULL, "SEROUT", "IRQEN", "SKCTL" };
    static const char *antic[16] = {
        "DMACTL", "CHACTL", "DLISTL", "DLISTH", "HSCROL", "VSCROL", NULL, "PMBASE",
        NULL, "CHBASE", "WSYNC", "VCOUNT", "PENH", "PENV", "NMIEN", "NMIRES" };
    static const char *pia[4] = { "PORTA", "PACTL", "PORTB", "PBCTL" };
    switch (ad & 0xFF00u) {
    case 0xD000: return gtia[ad & 0x1F];
    case 0xD200: return pokey[ad & 0x0F];
    case 0xD300: return pia[ad & 0x03];
    case 0xD400: return antic[ad & 0x0F];
    default:     return NULL;
    }
}

/* Operand text for an instruction at pc with operand bytes b1, b2. */
static void format_arg(int mode, uint16_t pc, uint8_t b1, uint8_t b2, char *arg, size_t n) {
    uint16_t w = (uint16_t)(b1 | (b2 << 8));
    const char *hw = hw_name(w);
    char tgt[16];
    if (hw) snprintf(tgt, sizeof(tgt), "%s", hw); else snprintf(tgt, sizeof(tgt), "$%04X", w);
    arg[0] = 0;
    switch (mode) {
    case M_ACC: snprintf(arg, n, "A"); break;
    case M_IMM: snprintf(arg, n, "#$%02X", b1); break;
    case M_ZP:  snprintf(arg, n, "$%02X", b1); break;
    case M_ZPX: snprintf(arg, n, "$%02X,X", b1); break;
    case M_ZPY: snprintf(arg, n, "$%02X,Y", b1); break;
    case M_IZX: snprintf(arg, n, "($%02X,X)", b1); break;
    case M_IZY: snprintf(arg, n, "($%02X),Y", b1); break;
    case M_ABS: snprintf(arg, n, "%s", tgt); break;
    case M_ABX: snprintf(arg, n, "%s,X", tgt); break;
    case M_ABY: snprintf(arg, n, "%s,Y", tgt); break;
    case M_IND: snprintf(arg, n, "($%04X)", w); break;
    case M_REL: snprintf(arg, n, "$%04X", (uint16_t)(pc + 2 + (int8_t)b1)); break;
    default: break;
    }
}

int chipstate_disasm(const atari800_t *a, uint16_t pc, char *out, int outlen) {
    bool ok, ok1, ok2;
    uint8_t op = peek(a, pc, &ok);
    if (!ok) { snprintf(out, (size_t)outlen, "$%04X  --        (hardware)", pc); return 1; }
    int mode = op6502[op].mode;
    int len = mode_len[mode];
    uint8_t b1 = peek(a, (uint16_t)(pc + 1), &ok1), b2 = peek(a, (uint16_t)(pc + 2), &ok2);
    char bytes[12], arg[32];
    if (len == 1)      snprintf(bytes, sizeof(bytes), "%02X      ", op);
    else if (len == 2) snprintf(bytes, sizeof(bytes), "%02X %02X   ", op, b1);
    else               snprintf(bytes, sizeof(bytes), "%02X %02X %02X", op, b1, b2);
    format_arg(mode, pc, b1, b2, arg, sizeof(arg));
    snprintf(out, (size_t)outlen, "$%04X  %s  %s %s", pc, bytes, op6502[op].mn, arg);
    return len;
}

int chipstate_disasm_bytes(uint16_t pc, uint8_t op, uint8_t b1, uint8_t b2, char *out, int outlen) {
    int mode = op6502[op].mode;
    char arg[32];
    format_arg(mode, pc, b1, b2, arg, sizeof(arg));
    snprintf(out, (size_t)outlen, "%s %s", op6502[op].mn, arg);
    return mode_len[mode];
}

/* ------------------------------------------------------------------------ */
/* Decoders                                                                  */
/* ------------------------------------------------------------------------ */

static const char *cpu_status(const atari800_t *a) {
    if (!a->cpu_running)        return "stopped (no clock or no power)";
    if (a->cpu_in_reset)        return "held in reset";
    if (a->antic.wsync_halt)    return "waiting on WSYNC";
    if (a->antic.halt_active)   return "halted for ANTIC DMA";
    return "running";
}

static void flags_str(uint8_t p, char *out) {
    const char *on = "NV-BDIZC", *off = "nv-bdizc";
    for (int i = 0; i < 8; i++) out[i] = (p & (0x80 >> i)) ? on[i] : off[i];
    out[8] = 0;
}

static const char *antic_mode_name(uint8_t ir, char *buf, size_t n) {
    int m = ir & 0x0F;
    static const char *names[16] = {
        "blank", "jump", "mode 2 (40 col text)", "mode 3 (40 col descenders)",
        "mode 4 (40 col 4-color text)", "mode 5 (40 col tall 4-color)", "mode 6 (20 col text)",
        "mode 7 (20 col tall text)", "mode 8 (40 px 4-color)", "mode 9 (80 px 2-color)",
        "mode A (80 px 4-color)", "mode B (160 px 2-color)", "mode C (160 px 2-color thin)",
        "mode D (160 px 4-color)", "mode E (160 px 4-color thin)", "mode F (320 px hires)" };
    if (m == 0)      snprintf(buf, n, "blank %d line%s", ((ir >> 4) & 7) + 1, ((ir >> 4) & 7) ? "s" : "");
    else if (m == 1) snprintf(buf, n, "%s", (ir & 0x40) ? "JVB (jump, wait for VBLANK)" : "JMP");
    else snprintf(buf, n, "%s%s%s%s", names[m], (ir & 0x40) ? " LMS" : "", (ir & 0x10) ? " HSCROL" : "",
                  (ir & 0x20) ? " VSCROL" : "");
    if (ir & 0x80) { size_t l = strlen(buf); snprintf(buf + l, n - l, " DLI"); }
    return buf;
}

static const char *dma_kind_name(int k) {
    switch (k) {
    case ANTIC_DMA_NONE:    return "none (CPU has the bus)";
    case ANTIC_DMA_REFRESH: return "DRAM refresh";
    case ANTIC_DMA_DLIST:   return "display list";
    case ANTIC_DMA_DLIST_LO:
    case ANTIC_DMA_DLIST_HI: return "display list address";
    case ANTIC_DMA_PF:      return "playfield";
    case ANTIC_DMA_CHAR:    return "character glyph";
    case ANTIC_DMA_MISSILE: return "missiles";
    default:                return "player";
    }
}

static const char *pokey_dist(uint8_t c) {
    static const char *d[8] = { "5+17 poly", "5 poly", "5+4 poly", "5 poly", "17 poly", "pure", "4 poly", "pure" };
    return (c & 0x10) ? "volume only" : d[c >> 5];
}

/* Output frequency of POKEY channel `ch` (0..3) in Hz, or 0 when it is the low half of a pair. */
static double pokey_freq(const pokey_t *p, int ch) {
    const double f179 = 1789772.5, f64 = f179 / 28.0, f15 = f179 / 114.0;
    uint8_t ac = p->audctl;
    bool join12 = ac & 0x10, join34 = ac & 0x08;
    if ((ch == 0 && join12) || (ch == 2 && join34)) return 0;
    double base = (ac & 0x01) ? f15 : f64;
    if ((ch == 0 && (ac & 0x40)) || (ch == 2 && (ac & 0x20))) base = f179;
    if (ch == 1 && join12) base = (ac & 0x40) ? f179 : base;
    if (ch == 3 && join34) base = (ac & 0x20) ? f179 : base;
    double div;
    if ((ch == 1 && join12) || (ch == 3 && join34)) {
        int lo = p->audf[ch - 1], hi = p->audf[ch];
        bool fast = (ch == 1) ? (ac & 0x40) : (ac & 0x20);
        div = hi * 256.0 + lo + (fast ? 7 : 1);
    } else {
        bool fast = (ch == 0 && (ac & 0x40)) || (ch == 2 && (ac & 0x20));
        div = p->audf[ch] + (fast ? 4 : 1);
    }
    return base / (2.0 * div);
}

static struct nk_color atari_color(uint8_t c) {
    uint32_t v = gtia_ntsc_palette_tbl[c];
    return nk_rgb((int)(v & 0xFF), (int)((v >> 8) & 0xFF), (int)((v >> 16) & 0xFF));
}

/* ------------------------------------------------------------------------ */
/* Card lines                                                                */
/* ------------------------------------------------------------------------ */

cs_chip_t chipstate_kind_of_part(const atari800_t *a, int part) {
    if (part < 0 || part >= a->sim.nparts) return CS_NONE;
    const char *n = a->sim.parts[part].name;
    if (!n) return CS_NONE;
    if (strstr(n, "6502"))  return CS_CPU;
    if (strstr(n, "ANTIC")) return CS_ANTIC;
    if (strstr(n, "GTIA"))  return CS_GTIA;
    if (strstr(n, "POKEY")) return CS_POKEY;
    if (strstr(n, "PIA"))   return CS_PIA;
    return CS_NONE;
}

const char *chipstate_title(cs_chip_t k) {
    static const char *t[CS_COUNT] = { "6502B CPU", "ANTIC", "GTIA", "POKEY", "6520 PIA" };
    return (k >= 0 && k < CS_COUNT) ? t[k] : "";
}

int chipstate_card_lines(const atari800_t *a, cs_chip_t k, char L[][CS_LINE_LEN], int max) {
    int n = 0;
#define LINE(...) do { if (n < max) snprintf(L[n++], CS_LINE_LEN, __VA_ARGS__); } while (0)
    char buf[64];
    switch (k) {
    case CS_CPU: {
        const m6502_t *c = &a->cpu;
        char fl[9];
        flags_str(c->P, fl);
        LINE("PC $%04X  A $%02X  X $%02X  Y $%02X", a->op_pc, c->A, c->X, c->Y);
        LINE("SP $%02X   P %s", c->S, fl);
        chipstate_disasm(a, a->op_pc, buf, sizeof(buf));
        LINE("%s", buf + 7);
        LINE("%s", cpu_status(a));
        break;
    }
    case CS_ANTIC: {
        const antic_t *an = &a->antic;
        LINE("line %3d  cycle %3d  VCOUNT %d", an->scan_y, an->cycle_x, an->scan_y >> 1);
        LINE("DL $%04X  IR $%02X %s", an->dlist, an->ir, antic_mode_name(an->ir, buf, sizeof(buf)));
        LINE("DMA %s $%04X", dma_kind_name(an->dma_kind), an->dma_addr);
        LINE("DMACTL $%02X  HSCROL %d  NMIEN $%02X", an->dmactl, an->hscrol, an->nmien);
        break;
    }
    case CS_GTIA: {
        const gtia_t *g = &a->gtia;
        LINE("PF0 $%02X PF1 $%02X PF2 $%02X PF3 $%02X", g->colpf[0], g->colpf[1], g->colpf[2], g->colpf[3]);
        LINE("BK $%02X  PRIOR $%02X  GRACTL $%02X", g->colbk, g->prior, g->gractl);
        LINE("HPOSP %3d %3d %3d %3d", g->hposp[0], g->hposp[1], g->hposp[2], g->hposp[3]);
        LINE("now: hue %d lum %d%s", g->cur_hue, g->cur_lum, g->cur_csync ? "  SYNC" : "");
        break;
    }
    case CS_POKEY: {
        const pokey_t *p = &a->pokey;
        for (int ch = 0; ch < 4; ch++) {
            double f = pokey_freq(p, ch);
            int vol = p->audc[ch] & 15;
            if (f > 0) LINE("%d: %7.1f Hz  %-9s vol %2d", ch + 1, f, pokey_dist(p->audc[ch]), vol);
            else       LINE("%d: low byte of pair     vol %2d", ch + 1, vol);
        }
        break;
    }
    case CS_PIA: {
        const pia6520_t *p = &a->pia;
        LINE("A: OR $%02X  DDR $%02X  CR $%02X", p->ora, p->ddra, p->cra);
        LINE("B: OR $%02X  DDR $%02X  CR $%02X", p->orb, p->ddrb, p->crb);
        LINE("IRQ A %s  B %s", pia6520_irqa(p) ? "on" : "off", pia6520_irqb(p) ? "on" : "off");
        break;
    }
    default: break;
    }
#undef LINE
    return n;
}

/* ------------------------------------------------------------------------ */
/* The Chip State window                                                     */
/* ------------------------------------------------------------------------ */

static void kv(struct nk_context *ctx, const char *k, const char *fmt, ...) {
    char v[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v, sizeof(v), fmt, ap);
    va_end(ap);
    nk_layout_row_begin(ctx, NK_DYNAMIC, 15, 2);
    nk_layout_row_push(ctx, 0.30f);
    nk_label_colored(ctx, k, NK_TEXT_LEFT, COL_DIMTEXT);
    nk_layout_row_push(ctx, 0.70f);
    nk_label_colored(ctx, v, NK_TEXT_LEFT, COL_TEXT);
    nk_layout_row_end(ctx);
}

static void swatch_row(struct nk_context *ctx, const char *const *names, const uint8_t *vals, int count) {
    nk_layout_row_dynamic(ctx, 30, count);
    for (int i = 0; i < count; i++) {
        struct nk_rect r;
        if (nk_widget(&r, ctx) == NK_WIDGET_INVALID) continue;
        struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
        nk_fill_rect(cv, nk_rect(r.x + 2, r.y + 1, r.w - 4, 13), 2, atari_color(vals[i]));
        nk_stroke_rect(cv, nk_rect(r.x + 2, r.y + 1, r.w - 4, 13), 2, 1, COL_CHIP_EDGE);
        char t[24];
        snprintf(t, sizeof(t), "%s $%02X", names[i], vals[i]);
        text_at(cv, ctx, r.x + 3, r.y + 23, 0, t, COL_DIMTEXT);
    }
}

static void tab_cpu(struct nk_context *ctx, const atari800_t *a) {
    const m6502_t *c = &a->cpu;
    char fl[9], line[64];
    flags_str(c->P, fl);
    kv(ctx, "Registers", "A $%02X   X $%02X   Y $%02X   SP $%02X", c->A, c->X, c->Y, c->S);
    kv(ctx, "Flags", "%s   ($%02X)", fl, c->P);
    kv(ctx, "State", "%s", cpu_status(a));
    kv(ctx, "Instructions", "%llu since power-on", (unsigned long long)a->instr_count);
    nk_layout_row_dynamic(ctx, 15, 1);
    nk_label_colored(ctx, "Executing now and next:", NK_TEXT_LEFT, COL_DIMTEXT);
    uint16_t pc = a->op_pc;
    for (int i = 0; i < 6; i++) {
        int len = chipstate_disasm(a, pc, line, sizeof(line));
        nk_layout_row_dynamic(ctx, 15, 1);
        nk_label_colored(ctx, line, NK_TEXT_LEFT, i == 0 ? COL_TRACE : COL_TEXT);
        pc = (uint16_t)(pc + len);
    }
    nk_layout_row_dynamic(ctx, 15, 1);
    nk_label_colored(ctx, "Recent instruction addresses (newest first):", NK_TEXT_LEFT, COL_DIMTEXT);
    char hist[128] = "";
    for (int i = 1; i <= 10; i++) {
        size_t l = strlen(hist);
        snprintf(hist + l, sizeof(hist) - l, "%04X ", a->pc_hist[(uint8_t)(a->pc_hist_pos - i) & 15]);
    }
    nk_layout_row_dynamic(ctx, 15, 1);
    nk_label_colored(ctx, hist, NK_TEXT_LEFT, COL_TEXT);
}

static void tab_antic(struct nk_context *ctx, const atari800_t *a) {
    const antic_t *an = &a->antic;
    char buf[64];
    static const char *width[4] = { "off", "narrow (32 bytes)", "normal (40 bytes)", "wide (48 bytes)" };
    kv(ctx, "Beam", "line %d   cycle %d   VCOUNT %d", an->scan_y, an->cycle_x, an->scan_y >> 1);
    kv(ctx, "DMACTL", "$%02X  playfield %s, DL %s", an->dmactl, width[an->dmactl & 3], (an->dmactl & 0x20) ? "on" : "off");
    kv(ctx, "  players", "%s%s%s", (an->dmactl & 0x08) ? "players " : "", (an->dmactl & 0x04) ? "missiles " : "",
       (an->dmactl & 0x0C) ? ((an->dmactl & 0x10) ? "(1-line)" : "(2-line)") : "off");
    kv(ctx, "Display list", "$%04X%s", an->dlist, an->dlist_wait_vbl ? "  (waiting for VBLANK)" : "");
    kv(ctx, "Instruction", "$%02X  %s", an->ir, antic_mode_name(an->ir, buf, sizeof(buf)));
    kv(ctx, "Row line", "%d of %d", an->mode_line + 1, an->mode_height ? an->mode_height : 1);
    kv(ctx, "Screen memory", "$%04X", an->msc);
    kv(ctx, "Scroll", "HSCROL %d   VSCROL %d", an->hscrol, an->vscrol);
    kv(ctx, "Bases", "CHBASE $%02X00   PMBASE $%02X00", an->chbase, an->pmbase);
    kv(ctx, "CHACTL", "$%02X", an->chactl);
    kv(ctx, "NMI", "NMIEN $%02X (DLI %s, VBI %s)   NMIST $%02X", an->nmien, (an->nmien & 0x80) ? "on" : "off",
       (an->nmien & 0x40) ? "on" : "off", an->nmist);
    kv(ctx, "DMA this cycle", "%s $%04X", dma_kind_name(an->dma_kind), an->dma_addr);
    kv(ctx, "WSYNC", "%s", an->wsync_halt ? "holding the CPU until cycle 105" : "released");
}

static void tab_gtia(struct nk_context *ctx, const atari800_t *a) {
    const gtia_t *g = &a->gtia;
    static const char *pfn[5] = { "PF0", "PF1", "PF2", "PF3", "BK" };
    static const char *pmn[4] = { "PM0", "PM1", "PM2", "PM3" };
    uint8_t pf[5] = { g->colpf[0], g->colpf[1], g->colpf[2], g->colpf[3], g->colbk };
    swatch_row(ctx, pfn, pf, 5);
    swatch_row(ctx, pmn, g->colpm, 4);
    kv(ctx, "PRIOR", "$%02X   GRACTL $%02X   VDELAY $%02X", g->prior, g->gractl, g->vdelay);
    kv(ctx, "Players X", "%3d %3d %3d %3d", g->hposp[0], g->hposp[1], g->hposp[2], g->hposp[3]);
    kv(ctx, "Players size", "%d %d %d %d", g->sizep[0] & 3, g->sizep[1] & 3, g->sizep[2] & 3, g->sizep[3] & 3);
    kv(ctx, "Player data", "$%02X $%02X $%02X $%02X", g->grafp[0], g->grafp[1], g->grafp[2], g->grafp[3]);
    kv(ctx, "Missiles X", "%3d %3d %3d %3d   data $%02X", g->hposm[0], g->hposm[1], g->hposm[2], g->hposm[3], g->grafm);
    kv(ctx, "Collisions P-PF", "$%X $%X $%X $%X", g->p2pf[0], g->p2pf[1], g->p2pf[2], g->p2pf[3]);
    kv(ctx, "Collisions P-P", "$%X $%X $%X $%X", g->p2pl[0], g->p2pl[1], g->p2pl[2], g->p2pl[3]);
    kv(ctx, "Output now", "hue %d  lum %d%s%s", g->cur_hue, g->cur_lum, g->cur_csync ? "  composite sync" : "",
       g->vblank ? "  VBLANK" : (g->hblank ? "  HBLANK" : ""));
    kv(ctx, "CONSOL out", "$%X", g->consol_out & 0x0F);
}

static void tab_pokey(struct nk_context *ctx, const atari800_t *a) {
    const pokey_t *p = &a->pokey;
    for (int ch = 0; ch < 4; ch++) {
        char k[16];
        snprintf(k, sizeof(k), "Channel %d", ch + 1);
        double f = pokey_freq(p, ch);
        if (f > 0)
            kv(ctx, k, "AUDF $%02X AUDC $%02X  %.1f Hz  %s  vol %d", p->audf[ch], p->audc[ch], f,
               pokey_dist(p->audc[ch]), p->audc[ch] & 15);
        else
            kv(ctx, k, "AUDF $%02X AUDC $%02X  low byte of 16-bit pair", p->audf[ch], p->audc[ch]);
    }
    uint8_t ac = p->audctl;
    kv(ctx, "AUDCTL", "$%02X %s%s%s%s%s%s%s%s", ac, (ac & 0x80) ? "9-bit poly " : "", (ac & 0x40) ? "ch1 1.79MHz " : "",
       (ac & 0x20) ? "ch3 1.79MHz " : "", (ac & 0x10) ? "join 1+2 " : "", (ac & 0x08) ? "join 3+4 " : "",
       (ac & 0x04) ? "hipass 1 " : "", (ac & 0x02) ? "hipass 2 " : "", (ac & 0x01) ? "15 kHz" : "64 kHz");
    kv(ctx, "IRQ", "IRQEN $%02X   IRQST $%02X", p->irqen, p->irqst);
    kv(ctx, "Serial", "SKCTL $%02X   SKSTAT $%02X", p->skctl, p->skstat);
    kv(ctx, "Keyboard", "KBCODE $%02X%s", p->kbcode, (p->skstat & 0x04) ? "" : "  (key held)");
    kv(ctx, "Paddles", "%d %d %d %d %d %d %d %d", p->pot[0], p->pot[1], p->pot[2], p->pot[3],
       p->pot[4], p->pot[5], p->pot[6], p->pot[7]);
}

static void tab_pia(struct nk_context *ctx, const atari800_t *a) {
    const pia6520_t *p = &a->pia;
    kv(ctx, "Port A", "OR $%02X   DDR $%02X   CR $%02X", p->ora, p->ddra, p->cra);
    kv(ctx, "  use", "joysticks 1 and 2 (directions)");
    kv(ctx, "Port B", "OR $%02X   DDR $%02X   CR $%02X", p->orb, p->ddrb, p->crb);
    kv(ctx, "  use", "joysticks 3 and 4 (directions)");
    kv(ctx, "IRQ A", "%s (flags %d %d)", pia6520_irqa(p) ? "asserted" : "idle", p->irqa1, p->irqa2);
    kv(ctx, "IRQ B", "%s (flags %d %d)", pia6520_irqb(p) ? "asserted" : "idle", p->irqb1, p->irqb2);
}

void chipstate_window(struct nk_context *ctx, atari800_t *a, struct nk_rect r, int *tab) {
    nk_window_set_bounds(ctx, "Chip State", r);
    if (nk_begin(ctx, "Chip State", r, NK_WINDOW_TITLE | NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
        nk_layout_row_dynamic(ctx, 20, CS_COUNT);
        static const char *tabs[CS_COUNT] = { "6502", "ANTIC", "GTIA", "POKEY", "PIA" };
        for (int i = 0; i < CS_COUNT; i++) {
            nk_bool sel = (*tab == i);
            if (nk_selectable_label(ctx, tabs[i], NK_TEXT_CENTERED, &sel) && sel) *tab = i;
        }
        float body_h = r.h - 70.0f;
        nk_layout_row_dynamic(ctx, body_h > 40 ? body_h : 40, 1);
        if (nk_group_begin(ctx, "chipstate_body", 0)) {
            switch (*tab) {
            case CS_CPU:   tab_cpu(ctx, a);   break;
            case CS_ANTIC: tab_antic(ctx, a); break;
            case CS_GTIA:  tab_gtia(ctx, a);  break;
            case CS_POKEY: tab_pokey(ctx, a); break;
            case CS_PIA:   tab_pia(ctx, a);   break;
            default: break;
            }
            nk_group_end(ctx);
        }
    }
    nk_end(ctx);
}
