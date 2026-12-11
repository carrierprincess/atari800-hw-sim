/* savestate_a2pico_test.c - the save state proof (savestate_proof.h) on an Apple II Plus with the
 * A2Pico running softSP in slot 7: the card's board, its Pico (the PIO state machines, the
 * firmware's RAM copy of the ROM and its $C800 window) and its transceivers and gate are saved
 * with the bench. The card is in the slot two frames before the II Plus is reset (its Pico is
 * through its start-up by then), and the state is saved at that reset, so the frames compared
 * cover the Autostart ROM's slot scan reading the card, the jump to $C700 and softSP's code
 * running from the card's ROM. The ROMs as tests/blocks/apple2_test_roms.h finds them; the Pico's
 * flash from A2PICO_FLASH (tools/softsp_firmware_data.sh). */
#include "savestate_proof.h"
#include "blocks/apple2/apple2.h"
#include "blocks/a2pico/a2pico.h"
#include "apple2_test_roms.h"

static block_t *find(graph_t *g, const char *type) {
    for (int i = 0; i < g->nblocks; i++) if (!strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    return NULL;
}

static const block_class_t *const classes[] = { &APPLE2_BLOCK, &A2PICO_BLOCK, NULL };

static bool build(graph_t *g) {
    const char *flash = getenv("A2PICO_FLASH");
    if (!flash || !*flash) { printf("not run: set A2PICO_FLASH (tools/softsp_firmware_data.sh)\n"); return false; }
    block_t *a2 = APPLE2_BLOCK.create(), *card = A2PICO_BLOCK.create();
    a2_test_board_roms(a2);
    const char *why = block_set(card, "u1", flash);
    if (why) { printf("u1: %s\n", why); return false; }
    graph_add(g, a2);
    graph_add(g, card);
    if (!graph_link(g, block_port(a2, "SLOT 7"), block_port(card, "EDGE"))) return false;
    apple2_run(a2, 2 * APPLE2_FRAME_CYCLES);
    apple2_power_on(a2);
    return true;
}

static void frame(graph_t *g) { apple2_run(find(g, "apple2plus"), APPLE2_FRAME_CYCLES); }

static uint32_t pc(graph_t *g) {
    char regs[80];
    apple2_cpu_regs(find(g, "apple2plus"), regs, sizeof regs);
    return (uint32_t)strtoul(regs + 3, NULL, 16);
}

/* the text screen as the board shows it */
static uint64_t picture(graph_t *g) {
    char rows[24][41];
    for (int r = 0; r < 24; r++) apple2_text_row(find(g, "apple2plus"), r, rows[r]);
    return proof_fnv(rows, sizeof rows);
}

static void power(graph_t *g, bool on) {
    if (on) apple2_power_on(find(g, "apple2plus"));
}

int main(int argc, char **argv) {
    static const proof_machine_t pm = {
        .name = "apple2-a2pico", .n = 0, .m = 60, .build = build, .classes = classes, .frame = frame, .pc = pc,
        .picture = picture, .power = power };
    return proof_main(&pm, argc, argv);
}
