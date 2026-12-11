/* savestate_kim1_test.c - the save state proof (savestate_proof.h) on a KIM-1 with its hookup on
 * the application connector, running its monitor after RS, the display the picture. Its 6530-002
 * and -003 are built from the dumps KIM1_U2_ROM and KIM1_U3_ROM (defaults in the research
 * folder): the masks are fixed when the board is built, so the fresh process builds it the same. */
#include "savestate_proof.h"

#include "blocks/kim1/kim1.h"
#include "blocks/kim1_hookup/kim1_hookup.h"
#include "blocks/kim1_supply/kim1_supply.h"
#include "blocks/mos6502/mos6502.h"

#define ROMS "/home/user/dev/research/references/kim1/roms-zimmers/"

static block_t *find(graph_t *g, const char *type) {
    for (int i = 0; i < g->nblocks; i++) if (!strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    return NULL;
}

static block_t *make_kim(char *why, size_t len) {
    static uint8_t rom2[1024], rom3[1024];
    const char *u2 = getenv("KIM1_U2_ROM") ? getenv("KIM1_U2_ROM") : ROMS "6530-002.bin";
    const char *u3 = getenv("KIM1_U3_ROM") ? getenv("KIM1_U3_ROM") : ROMS "6530-003.bin";
    size_t n2 = 0, n3 = 0;
    uint8_t *d2 = proof_read_file(u2, &n2), *d3 = proof_read_file(u3, &n3);
    if (!d2 || !d3 || n2 != 1024 || n3 != 1024) {
        snprintf(why, len, "cannot read the 6530 dumps %s and %s", u2, u3);
        free(d2);
        free(d3);
        return NULL;
    }
    memcpy(rom2, d2, 1024);
    memcpy(rom3, d3, 1024);
    free(d2);
    free(d3);
    kim1_build_t build = { { "6530-002", rom2, 1024 }, { "6530-003", rom3, 1024 } };
    return kim1_create(&build, why, len);
}

static block_t *make(void *ctx, const char *type, const char *name, const state_param_t *params, int nparams,
                     char *why, size_t len) {
    (void)ctx;
    (void)name;
    if (!strcmp(type, "kim1")) {
        block_t *k = make_kim(why, len);
        for (int i = 0; k && i < nparams; i++) {
            const char *no = block_set(k, params[i].key, params[i].value);
            if (no) { snprintf(why, len, "%s", no); KIM1_BLOCK.destroy(k); return NULL; }
        }
        return k;
    }
    if (!strcmp(type, "kim1-hookup")) return state_make_block(&KIM1_HOOKUP_BLOCK, params, nparams, why, len);
    if (!strcmp(type, "kim1-supply")) return state_make_block(&KIM1_SUPPLY_BLOCK, params, nparams, why, len);
    snprintf(why, len, "no %s on this bench", type);
    return NULL;
}

static void run_ms(block_t *kim, int ms) { kim1_run_cycles(kim, (uint64_t)ms * 1000); }

/* the KIM-1 has no power-on reset: its supply on, it waits 100 ms, then RS is pressed for 60 ms */
static void start(block_t *kim) {
    run_ms(kim, 100);
    block_set(kim, "key RS", "down");
    run_ms(kim, 60);
    block_set(kim, "key RS", "up");
    run_ms(kim, 200);
}

static bool build(graph_t *g) {
    char msg[256];
    block_t *kim = make_kim(msg, sizeof msg), *hook = kim1_hookup_create(), *psu = kim1_supply_create();
    if (!kim || !hook || !psu) { printf("%s\n", msg); return false; }
    snprintf(kim->name, sizeof kim->name, "KIM-1 1");
    snprintf(hook->name, sizeof hook->name, "Hookup 1");
    snprintf(psu->name, sizeof psu->name, "Supply 1");
    graph_add(g, kim);
    graph_add(g, hook);
    graph_add(g, psu);
    if (!graph_link(g, block_port(psu, "LEADS"), block_port(hook, "POWER")) ||
        !graph_link(g, kim1_application_port(kim), block_port(hook, "EDGE"))) return false;
    block_set(kim, "box", "open");      /* saved open, it must load open (a KIM-1 is built closed) */
    start(kim);
    return true;
}

static void frame(graph_t *g) { kim1_run_cycles(find(g, "kim1"), KIM1_FRAME_CYCLES); }

static uint32_t pc(graph_t *g) {
    mos6502_regs_t r;
    mos6502_regs(kim1_cpu(find(g, "kim1")), &r);
    return r.pc;
}

/* the display as the eye sees it: each segment's brightness; and whether the box is open */
static uint64_t picture(graph_t *g) {
    struct { float bright[6][7]; int closed; } p;
    memset(&p, 0, sizeof p);
    kim1_display(find(g, "kim1"), p.bright);
    p.closed = kim1_closed(find(g, "kim1"));
    return proof_fnv(&p, sizeof p);
}

/* the supply's mains switch */
static void power(graph_t *g, bool on) {
    block_t *kim = find(g, "kim1");
    block_set(find(g, "kim1-supply"), "power", on ? "on" : "off");
    kim->cls->plugged(kim, kim1_application_port(kim));
    if (on) start(kim);
}

int main(int argc, char **argv) {
    static const proof_machine_t pm = {
        .name = "kim1", .n = 30, .m = 30, .build = build, .make = make, .frame = frame, .pc = pc,
        .picture = picture, .power = power };
    return proof_main(&pm, argc, argv);
}
