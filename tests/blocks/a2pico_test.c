/* a2pico_test.c - the A2Pico running softSP in slot 7 of an Apple II Plus, each a block, joined
 * by the slot only.
 *
 *   A2PICO_FLASH  the Pico's flash, a W25Q16JV record (tools/softsp_firmware_data.sh); "" for a
 *                 card whose flash was never written (the ROM image was missing)
 *
 * Checked, each on a bench of its own:
 *   id         the II Plus at its monitor, the card put into slot 7: typing C701, C703, C705 and
 *              C707 shows the v6a ROM's SmartPort ID bytes 20 00 03 00, read through the slot
 *   autostart  the card in slot 7 at power-on: the Pico is through its start-up (6.02 ms) long
 *              before the II Plus's power-up reset lets /RES rise (0.24 s); softSP's reset handler
 *              puts $3C at $C707 then, the Autostart ROM's slot scan finds a disk controller's
 *              signature at $C701-$C707 and jumps to $C700; the reaction times of the a2pico PIO
 *              programs are printed
 *   unpowered  the card's +5 V finger open (J4 pad 25): the Pico never runs, nothing answers at
 *              $C7xx, no jump to $C700, the II Plus ends at BASIC
 *   blank      A2PICO_FLASH "": the Pico runs nothing, the same symptom
 * A2PICO_CASE picks one; all run by default. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/apple2/apple2.h"
#include "blocks/a2pico/a2pico.h"
#include "blocks/rp2040/rp2040.h"
#include "blocks/rp2040/softsp/fw_softsp.h"
#include "net_sim.h"
#include "apple2_test_roms.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct { graph_t g; block_t *a2, *card; } bench_t;

static void audit(bench_t *b) {
    char why[200];
    int n = graph_audit(&b->g, why, sizeof why);
    if (n) printf("graph_audit: %d fault(s): %s\n", n, why);
    CHECK(n == 0);
}

static void bench_up(bench_t *b, const char *flash, bool card_in) {
    memset(b, 0, sizeof *b);
    graph_init(&b->g);
    b->a2 = APPLE2_BLOCK.create();
    b->card = a2pico_create();
    CHECK(b->card != NULL);
    if (!b->card) exit(1);
    a2_test_board_roms(b->a2);
    if (flash && *flash) {
        const char *why = block_set(b->card, "u1", flash);
        if (why) { printf("not run: u1: %s\n", why); exit(1); }
    }
    graph_add(&b->g, b->a2);
    graph_add(&b->g, b->card);
    if (card_in) CHECK(graph_link(&b->g, block_port(b->a2, "SLOT 7"), block_port(b->card, "EDGE")) != NULL);
    audit(b);
}

static void bench_down(bench_t *b) {
    while (b->g.nblocks) graph_remove(&b->g, b->g.blocks[0]);
    A2PICO_BLOCK.destroy(b->card);
    APPLE2_BLOCK.destroy(b->a2);
}

static void frames(bench_t *b, int n) { while (n-- > 0) apple2_run(b->a2, APPLE2_FRAME_CYCLES); }

static void type(bench_t *b, const char *s) {
    for (; *s; s++) {
        apple2_type_char(b->a2, *s);
        for (int i = 0; i < 30 && !apple2_keys_idle(b->a2); i++) frames(b, 1);
        frames(b, 2);
    }
}

static bool on_screen(const bench_t *b, const char *text) {
    for (int row = 0; row < 24; row++) {
        char line[41];
        apple2_text_row(b->a2, row, line);
        if (strstr(line, text)) return true;
    }
    return false;
}

static void show(const bench_t *b) {
    for (int row = 0; row < 24; row++) {
        char line[41];
        apple2_text_row(b->a2, row, line);
        int n = 40;
        while (n > 0 && line[n - 1] == ' ') n--;
        if (n) printf("  | %.*s\n", n, line);
    }
}

static unsigned pc(const bench_t *b) {
    char regs[80];
    apple2_cpu_regs(b->a2, regs, sizeof regs);
    return (unsigned)strtoul(regs + 3, NULL, 16);
}

/* Runs the II Plus from power-on for up to `cycles`, one cycle at a time: the first cycle at which
 * the 6502 runs from $C700-$C7FF, or -1; and the first at which the Pico's firmware runs. */
static long pico_up_at;
static long run_to_slot7(bench_t *b, long cycles) {
    pico_up_at = -1;
    for (long c = 0; c < cycles; c++) {
        apple2_run(b->a2, 1);
        if (pico_up_at < 0 && rp2040_running(a2pico_pico(b->card))) pico_up_at = c;
        if ((pc(b) & 0xFF00) == 0xC700) return c;
    }
    return -1;
}

static void status(const bench_t *b, softsp_status_t *st) {
    memset(st, 0, sizeof *st);
    void *fw = rp2040_firmware(a2pico_pico(b->card));
    if (fw) softsp_status(fw, st);
}

static bool want(const char *name) {
    const char *c = getenv("A2PICO_CASE");
    return !c || !*c || !strcmp(c, name);
}

#define BOOT_CYCLES 3000000L            /* about three seconds of the II Plus */

/* the II Plus with nothing in slot 7, or a card that does not answer: no jump into $C7xx, and
 * the Autostart ROM, finding no disk controller, ends at BASIC */
static void no_answer(bench_t *b, const char *what) {
    long at = run_to_slot7(b, BOOT_CYCLES);
    show(b);
    CHECK(at < 0);
    CHECK(!rp2040_running(a2pico_pico(b->card)));
    CHECK(on_screen(b, "APPLE ][") && on_screen(b, "]"));
    printf("%s: the Pico %s, %s\n", what, rp2040_running(a2pico_pico(b->card)) ? "runs" : "does not run",
           at < 0 ? "no jump to $C700, the II Plus is at BASIC" : "the 6502 ran from $C7xx");
}

int main(void) {
    const char *flash = getenv("A2PICO_FLASH");
    if (!flash) { printf("not run: set A2PICO_FLASH (tools/softsp_firmware_data.sh)\n"); return 1; }
    bench_t b;

    /* the card's one port is its edge, and only an Apple II slot takes it */
    bench_up(&b, flash, false);
    CHECK(b.card->nports == 1 && block_port(b.card, "EDGE") && block_port(b.card, "EDGE")->tight);
    CHECK(link_refusal(block_port(b.a2, "GAME I/O"), block_port(b.card, "EDGE")) != NULL);
    CHECK(link_refusal(block_port(b.a2, "SLOT 7"), block_port(b.card, "EDGE")) == NULL);
    CHECK(!rp2040_running(a2pico_pico(b.card)));             /* out of a slot it has no supply */
    bench_down(&b);

    if (*flash && want("id")) {
        bench_up(&b, flash, false);
        frames(&b, 120);
        type(&b, "CALL -151\n");
        CHECK(graph_link(&b.g, block_port(b.a2, "SLOT 7"), block_port(b.card, "EDGE")) != NULL);
        audit(&b);
        CHECK(rp2040_starting(a2pico_pico(b.card)));          /* plugged in: it starts */
        frames(&b, 2);
        CHECK(rp2040_running(a2pico_pico(b.card)));
        type(&b, "C701\nC703\nC705\nC707\n");
        show(&b);
        CHECK(on_screen(&b, "C701- 20"));
        CHECK(on_screen(&b, "C703- 00"));
        CHECK(on_screen(&b, "C705- 03"));
        CHECK(on_screen(&b, "C707- 00"));
        softsp_status_t st;
        status(&b, &st);
        printf("id: C701- 20, C703- 00, C705- 03, C707- 00 read through slot 7; %u address words, %u bytes driven\n",
               st.addr_words, st.bytes_out);
        bench_down(&b);
    }

    if (*flash && want("autostart")) {
        bench_up(&b, flash, true);
        CHECK(rp2040_starting(a2pico_pico(b.card)));
        long at = run_to_slot7(&b, BOOT_CYCLES);
        /* the Pico's start-up (RP2040_BOOT_PS) from the moment the slot's +5 V reached it, at the
         * II Plus's power-on */
        double up_ms = (pico_up_at + 1) / (APPLE2_CPU_HZ / 1000.0);       /* the time after that cycle */
        printf("start-up: the Pico's firmware runs from cycle %ld (%.3f ms; its start-up is %.3f ms)\n", pico_up_at,
               up_ms, RP2040_BOOT_PS / 1e9);
        CHECK(pico_up_at >= 0 && up_ms * 1e9 >= RP2040_BOOT_PS && up_ms * 1e9 < RP2040_BOOT_PS + 2e6);
        softsp_status_t st;
        status(&b, &st);
        CHECK(at >= 0);
        CHECK(st.id7 == 0x00);              /* the scan's first read put back SmartPort's $00 */
        printf("autostart: the 6502 jumped to $C7xx at cycle %ld (%.1f ms from power-on)\n", at,
               at / (APPLE2_CPU_HZ / 1000.0));
        printf("timing (clocks of 5 ns): ENBL fall to data driven %d, fall to write sampled %d, "
               "rise to data released %d, rise to address transceiver %d\n",
               st.fall_to_data, st.fall_to_sample, st.rise_to_release, st.rise_to_addr);
        CHECK(st.fall_to_data > 0 && st.fall_to_data * 5 < 489);   /* before PHI0 falls */
        /* from the pin's edge: 2 synchronizer clocks, the wait's own clock and its 31 of delay,
         * the nop and its 31, then the set: 67 clocks, 335 ns */
        CHECK(st.rise_to_addr == 67);
        frames(&b, 60);
        bench_down(&b);
    }

    if (*flash && want("unpowered")) {
        bench_up(&b, flash, false);
        net_sim_t *s = A2PICO_BLOCK.sim(b.card);
        CHECK(net_sim_apply_fault(s, "A2P_J4.25:open"));
        CHECK(graph_link(&b.g, block_port(b.a2, "SLOT 7"), block_port(b.card, "EDGE")) != NULL);
        audit(&b);
        no_answer(&b, "unpowered");
        bench_down(&b);
    }

    if (want("blank")) {
        bench_up(&b, "", true);
        no_answer(&b, "blank flash");
        bench_down(&b);
    }

    printf("%s\n", fails ? "FAILED" : "a2pico: all checks pass");
    return fails ? 1 : 0;
}
