/* savestate_c64_test.c - the save state proof (savestate_proof.h) on a PAL Commodore 64 cabled to
 * a PAL set, its box closed. The ROM images are read from C64_ROMS (default /usr/share/vice/C64). */
#include "savestate_proof.h"

#include "blocks/c64/c64.h"
#include "blocks/mos6510/mos6510.h"
#include "blocks/monitor/monitor.h"

#define FRAME_CYCLES (63 * 312)

static block_t *find(graph_t *g, const char *type) {
    for (int i = 0; i < g->nblocks; i++) if (!strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    return NULL;
}

static block_t *make_c64(char *why, size_t len) {
    const char *dir = getenv("C64_ROMS") ? getenv("C64_ROMS") : "/usr/share/vice/C64";
    char basic[512], kernal[512], chargen[512];
    snprintf(basic, sizeof basic, "%s/basic-901226-01.bin", dir);
    snprintf(kernal, sizeof kernal, "%s/kernal-901227-03.bin", dir);
    snprintf(chargen, sizeof chargen, "%s/chargen-901225-01.bin", dir);
    return c64_create(&(c64_params_t){ true, basic, kernal, chargen }, why, len);
}

static block_t *make(void *ctx, const char *type, const char *name, const state_param_t *params, int nparams,
                     char *why, size_t len) {
    (void)ctx;
    (void)name;
    if (!strcmp(type, "c64")) {
        block_t *b = make_c64(why, len);
        for (int i = 0; b && i < nparams; i++) {
            const char *no = block_set(b, params[i].key, params[i].value);
            if (no) { snprintf(why, len, "a c64 cannot be made with %s %s: %s", params[i].key, params[i].value, no); C64_BLOCK.destroy(b); return NULL; }
        }
        return b;
    }
    if (!strcmp(type, "tv")) return state_make_block(&MONITOR_BLOCK, params, nparams, why, len);
    snprintf(why, len, "no %s on this bench", type);
    return NULL;
}

static bool build(graph_t *g) {
    char msg[256];
    block_t *c = make_c64(msg, sizeof msg), *tv = monitor_create(TV_STD_PAL);
    if (!c || !tv) { printf("%s\n", msg); return false; }
    snprintf(c->name, sizeof c->name, "C64 1");
    snprintf(tv->name, sizeof tv->name, "TV 1");
    graph_add(g, c);
    graph_add(g, tv);
    monitor_tv(tv)->input = TV_IN_MONITOR;
    c64_set_closed(c, true);
    return graph_link(g, c64_av_port(c), block_port(tv, "VIDEO IN")) != NULL;
}

static void frame(graph_t *g) {
    c64_run_cycles(find(g, "c64"), FRAME_CYCLES);
    monitor_run(find(g, "tv"), 0, 0);
}

/* SW1 */
static void power(graph_t *g, bool on) {
    block_set(find(g, "c64"), "power", on ? "on" : "off");
}

static uint32_t pc(graph_t *g) {
    mos6510_regs_t r;
    mos6510_regs(c64_cpu(find(g, "c64")), &r);
    return r.pc;
}

static uint64_t picture(graph_t *g) {
    block_t *tv = find(g, "tv");
    return proof_fnv(monitor_image(tv), (size_t)TV_W * monitor_rows(tv) * 4);
}

int main(int argc, char **argv) {
    static const proof_machine_t pm = { .name = "c64", .n = 140, .m = 20, .build = build, .make = make, .frame = frame,
                                        .pc = pc, .picture = picture, .power = power };
    return proof_main(&pm, argc, argv);
}
