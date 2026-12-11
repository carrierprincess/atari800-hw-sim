/* savestate_fnkim1_test.c - the save state proof (savestate_proof.h) on a KIM-1 with the FujiNet
 * for the KIM-1 cabled to both its connectors and the KIM-1's supply on the FujiNet's J5, saved in
 * the middle of a paper tape load over the teletype, or (FNK_PROOF=cassette) in the middle of a
 * cassette load.
 *
 * The KIM-1 is started with RS, the FujiNet brings the console up with RUBOUT, and is told to load
 * sum.prg (our own program, tests/fujinet_kim1/sum.s) from its SD folder and start it; the bench is
 * saved half a second into the tape, and the 45 frames compared run past the end of the load. With
 * FNK_PROOF=cassette the FujiNet types "00F1 00.17F9 01.1873 G" (the saved status cleared, the
 * ID set, the monitor's LOAD) and plays sum.prg as a cassette (11.8 s long); the bench is saved a
 * second before the tape's end, with every stage of the cassette in mid-swing, and the 2 s of
 * frames compared run through the tape's end and the monitor's return ("KIM", "0000"). The card's
 * RP2354B runs its firmware (the flash file from tools/kim1card_flash.py), its eMMC up. A frame is 1/60 s of the bench run through the graph; the
 * picture is the KIM-1's display as the eye sees it, the FujiNet's printout and what it has typed,
 * its status, and the card's state.
 *
 * Environment: KIM1_U2_ROM, KIM1_U3_ROM (the 6530 dumps, never in the repository; defaults in the
 * research folder), FNK_SD (the SD folder holding sum.prg), FNK_CARD (the card's flash file). The
 * fresh process gets none of FNK_SD and FNK_CARD: the bench is made from the file alone. */
#include "savestate_proof.h"

#include "blocks/kim1/kim1.h"
#include "blocks/fujinet_kim1/fujinet_kim1.h"
#include "blocks/kim1_supply/kim1_supply.h"
#include "blocks/mos6502/mos6502.h"
#include "blocks/rp2350/rp2350.h"
#include "blocks/rp2350/kim1card/fw_kim1card.h"

#define ROMS "/home/user/dev/research/references/kim1/roms-zimmers/"
#define MS   1000000000ull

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
    if (!strcmp(type, "fujinet-kim1")) return state_make_block(&FUJINET_KIM1_BLOCK, params, nparams, why, len);
    if (!strcmp(type, "kim1-supply")) return state_make_block(&KIM1_SUPPLY_BLOCK, params, nparams, why, len);
    snprintf(why, len, "no %s on this bench", type);
    return NULL;
}

static void run_ms(graph_t *g, uint64_t ms) { graph_run(g, g->now + ms * MS); }

static bool cassette;

/* the KIM-1 has no power-on reset: on, it waits 100 ms, then RS is pressed for 60 ms */
static void start(graph_t *g) {
    block_t *kim = find(g, "kim1");
    run_ms(g, 100);
    block_set(kim, "key RS", "down");
    run_ms(g, 60);
    block_set(kim, "key RS", "up");
}

static int kim_prompts(block_t *fn) {
    size_t n;
    const char *p = fujinet_kim1_printout(fn, &n);
    char t[3] = { 0 };
    int k = 0;
    for (size_t i = 0; i < n; i++) {
        char c = (char)(p[i] & 0x7F);
        if (!c) continue;
        t[0] = t[1]; t[1] = t[2]; t[2] = c;
        if (!memcmp(t, "KIM", 3)) k++;
    }
    return k;
}

static bool build(graph_t *g) {
    char msg[256];
    block_t *kim = make_kim(msg, sizeof msg), *fn = fujinet_kim1_create(), *psu = kim1_supply_create();
    if (!kim || !fn || !psu) { printf("%s\n", msg); return false; }
    snprintf(kim->name, sizeof kim->name, "KIM-1 1");
    snprintf(fn->name, sizeof fn->name, "FujiNet KIM-1 1");
    const char *sd = getenv("FNK_SD"), *card = getenv("FNK_CARD");
    if (!sd || !card) { printf("FNK_SD and FNK_CARD are needed\n"); return false; }
    const char *why;
    if ((why = block_set(fn, "sd", sd)) || (why = block_set(fn, "card flash", card))) { printf("%s\n", why); return false; }
    graph_add(g, kim);
    graph_add(g, fn);
    graph_add(g, psu);
    if (!graph_link(g, block_port(psu, "LEADS"), block_port(fn, "POWER")) ||
        !graph_link(g, kim1_application_port(kim), block_port(fn, "APPLICATION")) ||
        !graph_link(g, kim1_expansion_port(kim), block_port(fn, "EXPANSION"))) return false;
    start(g);
    for (int t = 0; t < 3000 && !kim_prompts(fn); t += 10) run_ms(g, 10);
    if (!kim_prompts(fn)) { printf("no KIM prompt on the teletype\n"); return false; }
    if (cassette) {
        size_t n0, n;
        fujinet_kim1_typed(fn, &n0);
        const char *keys = "00F1 00.17F9 01.1873 G";
        if ((why = block_set(fn, "type", keys))) { printf("type: %s\n", why); return false; }
        for (n = n0; n < n0 + strlen(keys) && g->now < 20000 * MS; fujinet_kim1_typed(fn, &n)) run_ms(g, 10);
        run_ms(g, 50);
        if ((why = block_set(fn, "play", "sum.prg 01"))) { printf("play: %s\n", why); return false; }
        /* 198 characters of 7.452 ms each bit: a second before the end, less the frame proof_main runs */
        run_ms(g, 198 * 8 * 7452 / 1000 - 1000 - 1000 / 60);
        printf("console up; LOAD typed; playing sum.prg; at %.3f s\n", g->now / 1e12);
        return true;
    }
    if ((why = block_set(fn, "load", "sum.prg 0200"))) { printf("load: %s\n", why); return false; }
    printf("console up at %.3f s; loading sum.prg\n", g->now / 1e12);
    return true;
}

/* the load's end is printed once in each run, to show the save fell inside it */
static void frame(graph_t *g) {
    static bool told;
    graph_run(g, g->now + 1000 * MS / 60);
    const char *st = fujinet_kim1_status(find(g, "fujinet-kim1"));
    if (!told && (!strcmp(st, "loaded") || !strcmp(st, "played"))) { told = true; printf("tape %s at %.3f s\n", st, g->now / 1e12); }
}

static uint32_t pc(graph_t *g) {
    mos6502_regs_t r;
    mos6502_regs(kim1_cpu(find(g, "kim1")), &r);
    return r.pc;
}

/* What can be seen: the KIM-1's display (each segment's brightness) and its box, the teletype's
 * printout, what the FujiNet has typed, its status, and the card (running, storage, counts). */
static uint64_t picture(graph_t *g) {
    block_t *kim = find(g, "kim1"), *fn = find(g, "fujinet-kim1");
    struct { float bright[6][7]; int closed; uint64_t print, typed; size_t nprint, ntyped; char status[64];
             uint32_t card[8]; } p;
    memset(&p, 0, sizeof p);
    kim1_display(kim, p.bright);
    p.closed = kim1_closed(kim);
    const char *pr = fujinet_kim1_printout(fn, &p.nprint);
    p.print = proof_fnv(pr, p.nprint);
    const uint8_t *ty = fujinet_kim1_typed(fn, &p.ntyped);
    p.typed = proof_fnv(ty, p.ntyped);
    snprintf(p.status, sizeof p.status, "%s", fujinet_kim1_status(fn));
    kim1card_state_t cs;
    kim1card_state(fujinet_kim1_card(fn), &cs);
    uint32_t card[8] = { rp2350_running(fujinet_kim1_card(fn)), cs.storage, cs.sectors, cs.reads, cs.writes,
                         cs.bank_loads, cs.commands, cs.status };
    memcpy(p.card, card, sizeof card);
    return proof_fnv(&p, sizeof p);
}

/* the supply's switch: both boards go dark and come up again from cold */
static void power(graph_t *g, bool on) {
    block_set(find(g, "kim1-supply"), "power", on ? "on" : "off");
    if (on) start(g);
}

int main(int argc, char **argv) {
    cassette = getenv("FNK_PROOF") && !strcmp(getenv("FNK_PROOF"), "cassette");
    static proof_machine_t pm = {
        .name = "fujinet-kim1", .n = 30, .m = 45, .build = build, .make = make, .frame = frame, .pc = pc,
        .picture = picture, .power = power };
    if (cassette) { pm.name = "fujinet-kim1-cassette"; pm.n = 1; pm.m = 120; }
    return proof_main(&pm, argc, argv);
}
