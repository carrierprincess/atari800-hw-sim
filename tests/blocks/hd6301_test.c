/* hd6301_test.c - the HD6301V1: its instructions' cycles and results against the HD6301V1
 * user's manual (tables 3-2-1 to 3-2-5, 2.7, 2.13, 7.4 and the appendix III questions), and the
 * HD6301 block at its pins: power, mode latched from P20-P22, E from EXTAL, the timer's output
 * compare on P21 and input capture from P20, and the SCI sending on P24 and receiving on P23 at
 * E/128 (7812.5 bit/s with a 4 MHz clock).
 *
 * No referee: there is no HD6301 emulator on disk to compare with, so every expected value here
 * is the handbook's. */
#include <stdio.h>
#include <string.h>

#include "blocks/hd6301/hd6301.h"
#include "links/chip_pins.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define CHECKV(a, b) do { checks++; long _a = (long)(a), _b = (long)(b); \
    if (_a != _b) { printf("FAIL %s:%d %s = %ld, expected %ld\n", __FILE__, __LINE__, #a, _a, _b); fails++; } } while (0)

/* ------------------------------------------------------------------ the processor alone */

static hd6301_t m;
static uint8_t rom[4096];

/* A program at $F000, the vectors pointing at handlers further up, run from reset. */
static void boot(const uint8_t *code, size_t n) {
    memset(rom, 0x01, sizeof rom);                    /* NOP */
    memcpy(rom, code, n);
    static const struct { uint16_t vec, to; } v[] = {
        { 0xFFEE, 0xF900 }, { 0xFFF0, 0xFA00 }, { 0xFFF2, 0xFA20 }, { 0xFFF4, 0xFA40 },
        { 0xFFF6, 0xFA60 }, { 0xFFF8, 0xFA80 }, { 0xFFFA, 0xF800 }, { 0xFFFC, 0xFB00 }, { 0xFFFE, 0xF000 },
    };
    for (size_t i = 0; i < sizeof v / sizeof v[0]; i++) {
        rom[v[i].vec - 0xF000] = (uint8_t)(v[i].to >> 8);
        rom[v[i].vec - 0xF000 + 1] = (uint8_t)v[i].to;
    }
    hd6301_init(&m);
    hd6301_load_rom(&m, rom, sizeof rom);
    m.pin[1] = 0x07;                                  /* P20-P22 high: mode 7 */
    hd6301_release(&m);
    m.sp = 0x00FF;
}

/* Runs one instruction; returns the cycles it took. */
static int insn(void) {
    uint64_t i = m.instructions, c = m.cycles;
    for (int n = 0; n < 100 && m.instructions == i; n++) hd6301_cycle(&m);
    return (int)(m.cycles - c);
}

/* Runs until pc reaches `to` at an instruction boundary; returns the cycles. */
static int run_to(uint16_t to) {
    uint64_t c = m.cycles;
    for (int n = 0; n < 10000; n++) {
        if (m.busy == 0 && m.state == HD_RUN && m.pc == to) break;
        hd6301_cycle(&m);
    }
    return (int)(m.cycles - c);
}

static void cycles_table(void) {
    /* op code bytes and the cycles tables 3-2-1 to 3-2-4 give */
    static const struct { uint8_t b[4]; int n, cycles; const char *name; } t[] = {
        { { 0x8B, 0x01 }, 2, 2, "ADDA #" }, { { 0x9B, 0x80 }, 2, 3, "ADDA dir" }, { { 0xAB, 0x00 }, 2, 4, "ADDA idx" },
        { { 0xBB, 0xF0, 0x00 }, 3, 4, "ADDA ext" }, { { 0xC3, 0, 1 }, 3, 3, "ADDD #" }, { { 0xD3, 0x80 }, 2, 4, "ADDD dir" },
        { { 0xE3, 0x00 }, 2, 5, "ADDD idx" }, { { 0xF3, 0xF0, 0 }, 3, 5, "ADDD ext" }, { { 0x1B }, 1, 1, "ABA" },
        { { 0x6F, 0x00 }, 2, 5, "CLR idx" }, { { 0x7F, 0x00, 0x90 }, 3, 5, "CLR ext" }, { { 0x63, 0x00 }, 2, 6, "COM idx" },
        { { 0x70, 0x00, 0x90 }, 3, 6, "NEG ext" }, { { 0x19 }, 1, 2, "DAA" }, { { 0x3D }, 1, 7, "MUL" },
        { { 0x36 }, 1, 4, "PSHA" }, { { 0x33 }, 1, 3, "PULB" }, { { 0x3C }, 1, 5, "PSHX" }, { { 0x38 }, 1, 4, "PULX" },
        { { 0x6D, 0x00 }, 2, 4, "TST idx" }, { { 0x7D, 0x00, 0x90 }, 3, 4, "TST ext" }, { { 0x97, 0x90 }, 2, 3, "STAA dir" },
        { { 0xE7, 0x00 }, 2, 4, "STAB idx" }, { { 0xDD, 0x90 }, 2, 4, "STD dir" }, { { 0xFD, 0x00, 0x90 }, 3, 5, "STD ext" },
        { { 0x83, 0, 1 }, 3, 3, "SUBD #" }, { { 0x71, 0x0F, 0x90 }, 3, 6, "AIM dir" }, { { 0x61, 0x0F, 0x00 }, 3, 7, "AIM idx" },
        { { 0x72, 0x0F, 0x90 }, 3, 6, "OIM dir" }, { { 0x65, 0x0F, 0x00 }, 3, 7, "EIM idx" }, { { 0x7B, 0x0F, 0x90 }, 3, 4, "TIM dir" },
        { { 0x6B, 0x0F, 0x00 }, 3, 5, "TIM idx" }, { { 0x8C, 0, 0 }, 3, 3, "CPX #" }, { { 0x9C, 0x90 }, 2, 4, "CPX dir" },
        { { 0x09 }, 1, 1, "DEX" }, { { 0x31 }, 1, 1, "INS" }, { { 0xCE, 0, 0x80 }, 3, 3, "LDX #" }, { { 0xBE, 0xF0, 0 }, 3, 5, "LDS ext" },
        { { 0xDF, 0x90 }, 2, 4, "STX dir" }, { { 0xAF, 0x10 }, 2, 5, "STS idx" }, { { 0x35 }, 1, 1, "TXS" },
        { { 0x3A }, 1, 1, "ABX" }, { { 0x18 }, 1, 2, "XGDX" }, { { 0x20, 0x00 }, 2, 3, "BRA" }, { { 0x21, 0x00 }, 2, 3, "BRN" },
        { { 0x27, 0x10 }, 2, 3, "BEQ" }, { { 0x8D, 0x10 }, 2, 5, "BSR" }, { { 0x6E, 0x00 }, 2, 3, "JMP idx" },
        { { 0x7E, 0xF0, 0x10 }, 3, 3, "JMP ext" }, { { 0x9D, 0x90 }, 2, 5, "JSR dir" }, { { 0xAD, 0x00 }, 2, 5, "JSR idx" },
        { { 0xBD, 0xF0, 0x10 }, 3, 6, "JSR ext" }, { { 0x01 }, 1, 1, "NOP" }, { { 0x39 }, 1, 5, "RTS" },
        { { 0x3B }, 1, 10, "RTI" }, { { 0x3F }, 1, 12, "SWI" }, { { 0x3E }, 1, 9, "WAI" }, { { 0x0C }, 1, 1, "CLC" },
        { { 0x06 }, 1, 1, "TAP" }, { { 0x07 }, 1, 1, "TPA" }, { { 0x04 }, 1, 1, "LSRD" }, { { 0x05 }, 1, 1, "ASLD" },
        { { 0x58 }, 1, 1, "ASLB" }, { { 0x68, 0x00 }, 2, 6, "ASL idx" }, { { 0x86, 0x55 }, 2, 2, "LDAA #" },
        { { 0xCC, 1, 2 }, 3, 3, "LDD #" }, { { 0xFC, 0xF0, 0 }, 3, 5, "LDD ext" }, { { 0x10 }, 1, 1, "SBA" },
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        boot(t[i].b, (size_t)t[i].n);
        m.x = 0x0080;
        int c = insn();
        if (c != t[i].cycles) printf("  %s: %d cycles, the handbook says %d\n", t[i].name, c, t[i].cycles);
        CHECKV(c, t[i].cycles);
    }
}

static void results(void) {
    /* ADDA with half carry; ADDD; SUBD; CPX setting all four flags (6801) */
    static const uint8_t p1[] = { 0x86, 0x0F, 0x8B, 0x01, 0xCC, 0x7F, 0xFF, 0xC3, 0x00, 0x01, 0x83, 0x00, 0x02,
                                  0xCE, 0x12, 0x34, 0x8C, 0x12, 0x35 };
    boot(p1, sizeof p1);
    insn(); insn();
    CHECKV(m.a, 0x10); CHECK(m.cc & HD_H); CHECK(!(m.cc & HD_C));
    insn(); insn();
    CHECKV((m.a << 8) | m.b, 0x8000); CHECK(m.cc & HD_V); CHECK(m.cc & HD_N);
    insn();
    CHECKV((m.a << 8) | m.b, 0x7FFE); CHECK(m.cc & HD_V); CHECK(!(m.cc & HD_C));
    insn(); insn();
    CHECK(m.cc & HD_C); CHECK(m.cc & HD_N); CHECK(!(m.cc & HD_Z));
    /* DAA after a BCD add: $19 + $28 = $47; MUL: $C8 * $02 = $0190, C from bit 7 of B */
    static const uint8_t p2[] = { 0x86, 0x19, 0x8B, 0x28, 0x19, 0x86, 0xC8, 0xC6, 0x02, 0x3D,
                                  0x86, 0x99, 0x8B, 0x01, 0x19 };
    boot(p2, sizeof p2);
    insn(); insn(); insn();
    CHECKV(m.a, 0x47);
    insn(); insn(); insn();
    CHECKV((m.a << 8) | m.b, 0x0190); CHECK(m.cc & HD_C);
    insn(); insn(); insn();
    CHECKV(m.a, 0x00); CHECK(m.cc & HD_C); CHECK(m.cc & HD_Z);
    /* AIM, OIM, EIM, TIM on RAM; XGDX; ASLD; LSRD */
    static const uint8_t p3[] = { 0x86, 0xF0, 0x97, 0x90, 0x71, 0x3C, 0x90, 0x72, 0x01, 0x90, 0x75, 0xFF, 0x90,
                                  0x7B, 0x80, 0x90, 0xCC, 0x80, 0x01, 0xCE, 0x55, 0xAA, 0x18, 0x05, 0x04 };
    boot(p3, sizeof p3);
    insn(); insn(); insn();
    CHECKV(m.ram[0x10], 0x30); CHECK(!(m.cc & HD_N)); CHECK(!(m.cc & HD_V));
    insn(); CHECKV(m.ram[0x10], 0x31);
    insn(); CHECKV(m.ram[0x10], 0xCE); CHECK(m.cc & HD_N);
    insn(); CHECK(m.cc & HD_N); CHECK(!(m.cc & HD_Z)); CHECKV(m.ram[0x10], 0xCE);
    insn(); insn(); insn();
    CHECKV(m.x, 0x8001); CHECKV((m.a << 8) | m.b, 0x55AA);
    insn(); CHECKV((m.a << 8) | m.b, 0xAB54); CHECK(!(m.cc & HD_C)); CHECK(m.cc & HD_V);
    insn(); CHECKV((m.a << 8) | m.b, 0x55AA); CHECK(!(m.cc & HD_N));
    /* branches: BNE taken and not taken, BGT, BLS */
    static const uint8_t p4[] = { 0x86, 0x01, 0x81, 0x01, 0x26, 0x10, 0x27, 0x02, 0x01, 0x01, 0x81, 0x00, 0x2E, 0x02,
                                  0x01, 0x01, 0x23, 0x10 };
    boot(p4, sizeof p4);
    insn(); insn(); insn();
    CHECKV(m.pc, 0xF006);
    insn(); CHECKV(m.pc, 0xF00A);
    insn(); insn(); CHECKV(m.pc, 0xF010);
    insn(); CHECKV(m.pc, 0xF012);
    /* JSR / RTS and the stack */
    static const uint8_t p5[] = { 0xBD, 0xF0, 0x10 };
    boot(p5, sizeof p5);
    rom[0x10] = 0x39;
    hd6301_load_rom(&m, rom, sizeof rom);
    insn();
    CHECKV(m.pc, 0xF010); CHECKV(m.sp, 0x00FD); CHECKV(m.ram[0x7F], 0x03); CHECKV(m.ram[0x7E], 0xF0);
    insn(); CHECKV(m.pc, 0xF003); CHECKV(m.sp, 0x00FF);
    /* SWI: the stacked frame (2.7) and RTI */
    static const uint8_t p6[] = { 0x86, 0x11, 0xC6, 0x22, 0xCE, 0x33, 0x44, 0x3F, 0x01 };
    boot(p6, sizeof p6);
    rom[0x800] = 0x3B;
    hd6301_load_rom(&m, rom, sizeof rom);
    insn(); insn(); insn();
    CHECKV(insn(), 12);
    CHECKV(m.pc, 0xF800); CHECKV(m.sp, 0x00F8);
    CHECKV(m.ram[0x7F], 0x08); CHECKV(m.ram[0x7E], 0xF0); CHECKV(m.ram[0x7D], 0x44); CHECKV(m.ram[0x7C], 0x33);
    CHECKV(m.ram[0x7B], 0x11); CHECKV(m.ram[0x7A], 0x22); CHECK(m.cc & HD_I);
    CHECKV(insn(), 10); CHECKV(m.pc, 0xF008); CHECKV(m.a, 0x11); CHECKV(m.x, 0x3344);
}

static void traps_and_interrupts(void) {
    /* an undefined op code traps: 12 cycles, vector $FFEE, the stacked PC is the op code's (7.4) */
    static const uint8_t p1[] = { 0x01, 0x12 };
    boot(p1, sizeof p1);
    insn();
    CHECKV(run_to(0xF900), 12);
    CHECKV((m.ram[0x7E] << 8) | m.ram[0x7F], 0xF001);
    /* an instruction fetched from outside memory (table 2-13-1, mode 7: $0100-$EFFF) traps */
    static const uint8_t p2[] = { 0x7E, 0x20, 0x00 };
    boot(p2, sizeof p2);
    insn();
    CHECKV(run_to(0xF900), 12);
    CHECKV((m.ram[0x7E] << 8) | m.ram[0x7F], 0x2000);
    CHECKV(m.traps, 1);
    /* IRQ1 is a level: masked while I is set; taken after CLI in 12 cycles */
    static const uint8_t p3[] = { 0x01, 0x01, 0x0E, 0x01, 0x01, 0x01 };
    boot(p3, sizeof p3);
    m.irq1_low = true;
    insn(); insn();
    CHECK(m.pc == 0xF002);
    insn();                                           /* CLI */
    int c = run_to(0xFA80);
    CHECK(m.pc == 0xFA80);
    CHECKV((m.ram[0x7E] << 8) | m.ram[0x7F], 0xF005);  /* CLI, NOP, NOP ran (appendix III) */
    CHECKV(c, 2 + 12);
    /* CLI; NOP; SEI does not let an interrupt in; CLI; NOP; NOP; SEI does (appendix III) */
    static const uint8_t p4[] = { 0x0E, 0x01, 0x0F, 0x0E, 0x01, 0x01, 0x0F, 0x01 };
    boot(p4, sizeof p4);
    m.irq1_low = true;
    insn(); insn(); insn();
    CHECKV(m.pc, 0xF003);
    run_to(0xFA80);
    CHECKV((m.ram[0x7E] << 8) | m.ram[0x7F], 0xF006);
    /* NMI on a falling edge, whatever I is; vector $FFFC */
    static const uint8_t p5[] = { 0x01, 0x01, 0x01, 0x01 };
    boot(p5, sizeof p5);
    insn();
    m.nmi_low = true;                                 /* at an instruction boundary: the 12-cycle sequence */
    CHECKV(run_to(0xFB00), 12);
    /* WAI: 9 cycles of stacking, then it waits; an interrupt ends it with the vector fetch */
    static const uint8_t p6[] = { 0x0E, 0x01, 0x01, 0x3E };
    boot(p6, sizeof p6);
    insn(); insn(); insn();
    CHECKV(insn(), 9);
    CHECK(m.state == HD_WAIT);
    for (int i = 0; i < 50; i++) hd6301_cycle(&m);
    CHECK(m.state == HD_WAIT);
    m.irq1_low = true;
    c = run_to(0xFA80);
    CHECKV(c, 4);                                     /* /IRQ1 taken on its second low cycle, which is
                                                         the first of the 3-cycle vector fetch */
    CHECKV(m.sp, 0x00F8);
    /* SLP: the timer keeps running; its output compare interrupt wakes the chip */
    static const uint8_t p7[] = { 0x86, 0x08, 0x97, 0x08, 0xCC, 0x01, 0x00, 0xDD, 0x0B, 0x0E, 0x01, 0x01, 0x1A, 0x01 };
    boot(p7, sizeof p7);
    for (int i = 0; i < 8; i++) insn();
    CHECKV(m.pc, 0xF00D);
    CHECK(m.state == HD_SLEEP);
    run_to(0xFA40);
    CHECK(m.pc == 0xFA40);
    CHECK(m.tcsr & HD_TCSR_OCF);
    CHECKV((m.ram[0x7E] << 8) | m.ram[0x7F], 0xF00D);
}

static void timer_registers(void) {
    /* the counter counts E; writing $09 presets $FFF8; STD $09 sets it (appendix III) */
    static const uint8_t p1[] = { 0x96, 0x09, 0x97, 0x09, 0xCC, 0x5A, 0xF3, 0xDD, 0x09, 0xDC, 0x09 };
    boot(p1, sizeof p1);
    insn(); insn();
    CHECKV(m.frc, 0xFFF8 + 1);                        /* preset in its last cycle, then counted */
    insn(); insn(); insn();
    CHECKV((m.a << 8) | m.b, 0x5AF3 + 4);           /* set in STD's last cycle and counted in it;
                                                         read in LDD's fourth cycle */
    /* TOF: set at $0000, cleared by reading TCSR then $09 */
    hd6301_init(&m); hd6301_load_rom(&m, rom, sizeof rom); m.pin[1] = 7; hd6301_release(&m);
    m.frc = 0xFFFE;
    hd6301_cycle(&m);
    CHECK(!(m.tcsr & HD_TCSR_TOF));
    hd6301_cycle(&m);
    CHECK(m.tcsr & HD_TCSR_TOF);
    hd6301_peek(&m, 0x08);                            /* a peek has no side effects */
    CHECK(m.tcsr & HD_TCSR_TOF);
}

/* ------------------------------------------------------------------ the block at its pins */

static block_t *b;
static port_t *pp;
static bool extal;
static uint64_t ecycles;

static void pin(int n, int v) { pp->in[n] = DRV_BIT(v); }
static void settle(void) { b->cls->settle(b); }
static int out(int n) { return pp->out[n] == DRV_HI ? 1 : pp->out[n] == DRV_LO ? 0 : -1; }

/* One E cycle: four periods of EXTAL. */
static void ecycle(void) {
    for (int i = 0; i < 8; i++) { extal = !extal; pin(HD6301_P_EXTAL, extal); settle(); }
    ecycles++;
}

static void block_boot(const uint8_t *code, size_t n) {
    memset(rom, 0x01, sizeof rom);
    memcpy(rom, code, n);
    rom[0xFFE] = 0xF0; rom[0xFFF] = 0x00;
    if (b) b->cls->destroy(b);
    b = hd6301_create();
    pp = &b->ports[0];
    CHECK(hd6301_block_load_rom(b, rom, sizeof rom) == NULL);
    CHECK(hd6301_block_load_rom(b, rom, 100) != NULL);
    pp->in[HD6301_P_VSS] = DRIVE(S_SUPPLY, 0);
    pin(HD6301_P_NMI, 1); pin(HD6301_P_IRQ1, 1); pin(HD6301_P_STBY, 1); pin(HD6301_P_SC1, 1);
    pin(HD6301_P_RES, 0);
    for (int i = 0; i < 5; i++) pin(hd6301_port_pin(2, i), 1);
    settle();
    CHECKV(out(HD6301_P_E), -1);                      /* no supply: nothing */
    pp->in[HD6301_P_VCC] = DRIVE(S_SUPPLY, 1);
    for (int i = 0; i < 5; i++) ecycle();
    pin(HD6301_P_RES, 1);
    ecycle();                                         /* /RES rises: the reset vector */
    ecycles = 0;
}

static void pins_timer(void) {
    /* E is EXTAL / 4, changing on EXTAL's falling edges */
    block_boot((const uint8_t[]){ 0x20, 0xFE }, 2);
    int e[17], fall[17];
    e[0] = out(HD6301_P_E); fall[0] = 0;
    for (int i = 1; i <= 16; i++) {
        extal = !extal; pin(HD6301_P_EXTAL, extal); settle();
        e[i] = out(HD6301_P_E); fall[i] = !extal;
    }
    int changes = 0, on_rise = 0;
    for (int i = 1; i <= 16; i++) if (e[i] != e[i - 1]) { changes++; if (!fall[i]) on_rise++; }
    CHECKV(changes, 4);                               /* 8 EXTAL periods: 2 periods of E */
    CHECKV(on_rise, 0);                               /* E changes on EXTAL's falling edges */
    CHECKV(hd6301_block_cpu(b)->mode, 7);
    /* output compare: OLVL=1 to P21 when the counter reaches the compare register */
    static const uint8_t p[] = {
        0x86, 0x02, 0x97, 0x01,                       /* DDR2 = $02: P21 is the compare output */
        0x86, 0x01, 0x97, 0x08,                       /* TCSR: OLVL = 1 */
        0xCC, 0x01, 0x00, 0xDD, 0x0B,                 /* OCR = $0100 */
        0x20, 0xFE };
    block_boot(p, sizeof p);
    const hd6301_t *c = hd6301_block_cpu(b);
    int p21 = hd6301_port_pin(2, 1), at = -1;
    CHECKV(out(p21), -1);                              /* an input after reset */
    for (int i = 0; i < 400 && at < 0; i++) { ecycle(); if (out(p21) == 1) at = (int)ecycles; }
    CHECKV(out(p21), 1);
    CHECKV(c->frc, 0x0100);
    CHECK(c->tcsr & HD_TCSR_OCF);
    /* input capture: a falling edge on P20 copies the counter (IEDG = 0) */
    static const uint8_t q[] = { 0x20, 0xFE };
    block_boot(q, sizeof q);
    c = hd6301_block_cpu(b);
    for (int i = 0; i < 100; i++) ecycle();
    pin(hd6301_port_pin(2, 0), 0);
    ecycle();
    CHECK(c->tcsr & HD_TCSR_ICF);
    CHECKV(c->icr, c->frc);
    /* the mode is latched from P20-P22 as /RES rises: P21 low gives mode 5 */
    pin(HD6301_P_RES, 0); ecycle(); ecycle();
    pin(hd6301_port_pin(2, 0), 1); pin(hd6301_port_pin(2, 1), 0);
    pin(HD6301_P_RES, 1); ecycle();
    CHECKV(hd6301_block_cpu(b)->mode, 5);
    pin(hd6301_port_pin(2, 1), 1);
}

static void pins_sci(void) {
    /* RMCR = $05 (E/128), TRCSR = TE|RE; wait for TDRE; send $A5; then echo what comes in */
    static const uint8_t p[] = {
        0x86, 0x05, 0x97, 0x10, 0x86, 0x0A, 0x97, 0x11,
        0x96, 0x11, 0x85, 0x20, 0x27, 0xFA,          /* F008: wait TDRE */
        0x86, 0xA5, 0x97, 0x13,                      /* send $A5 */
        0x96, 0x11, 0x2A, 0xFC,                      /* F012: wait RDRF */
        0xD6, 0x12, 0x96, 0x11, 0x85, 0x20, 0x27, 0xFA, 0xD7, 0x13, 0x20, 0xF0 };
    block_boot(p, sizeof p);
    int tx = hd6301_port_pin(2, 4), rx = hd6301_port_pin(2, 3);
    pin(rx, 1);
    /* the transmitter: find the start bit, then every bit is 128 E cycles long */
    int last = 1, edges[32], ne = 0;
    long start = -1;
    for (long i = 0; i < 4000; i++) {
        ecycle();
        int v = out(tx);
        if (v == 0 && start < 0) start = i;
        if (v >= 0 && last >= 0 && v != last && ne < 32) edges[ne++] = (int)i;
        last = v;
    }
    CHECK(start >= 128 * 10);                         /* the preamble of ten ones comes first */
    /* $A5 = 1010 0101, sent bit 0 first: 0 (start) 1 0 1 0 0 1 0 1 1 (stop) */
    static const int expect[] = { 0, 1, 2, 3, 4, 6, 7, 8 };   /* bit cells where the line changes */
    CHECKV(ne, 8);
    for (int i = 0; i < ne && i < 8; i++) CHECKV(edges[i] - edges[0], expect[i] * 128);
    /* the receiver: $3C sent to P23 at 128 us a bit comes back on P24 */
    uint8_t byte = 0x3C;
    int frame[10] = { 0 };
    for (int i = 0; i < 8; i++) frame[1 + i] = byte >> i & 1;
    frame[9] = 1;
    for (int bit = 0; bit < 10; bit++) for (int i = 0; i < 128; i++) { pin(rx, frame[bit]); ecycle(); }
    pin(rx, 1);
    uint8_t got = 0;
    int t0 = -1;
    for (int i = 0; i < 4000; i++) {
        ecycle();
        if (t0 < 0 && out(tx) == 0) t0 = i;
        if (t0 >= 0 && i - t0 >= 64 + 128 && (i - t0 - 64) % 128 == 0) {
            int k = (i - t0 - 64) / 128;
            if (k >= 1 && k <= 8) got |= (uint8_t)(out(tx) << (k - 1));
        }
    }
    CHECKV(got, 0x3C);
    CHECK(!(hd6301_block_cpu(b)->trcsr & HD_TRCSR_ORFE));
    /* a frame with a 0 where the stop bit should be is a framing error */
    for (int bit = 0; bit < 10; bit++) for (int i = 0; i < 128; i++) { pin(rx, bit == 9 ? 0 : frame[bit]); ecycle(); }
    pin(rx, 1);
    for (int i = 0; i < 300; i++) ecycle();
    CHECK(hd6301_block_cpu(b)->trcsr & HD_TRCSR_ORFE);
    /* power off: nothing driven */
    pp->in[HD6301_P_VCC] = DRV_Z;
    settle();
    CHECKV(out(tx), -1);
    CHECKV(out(HD6301_P_E), -1);
}

int main(void) {
    cycles_table();
    results();
    traps_and_interrupts();
    timer_registers();
    pins_timer();
    pins_sci();
    if (b) b->cls->destroy(b);
    printf("%s  hd6301: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
