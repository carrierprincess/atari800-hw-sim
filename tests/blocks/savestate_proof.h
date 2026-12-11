/* savestate_proof.h - the save state proof, shared by each machine's test.
 *
 * A machine's test describes its bench (how it is built, how one frame is run, the processor's
 * program counter, the picture, the power switch) and calls proof_main. The proof:
 *   1. builds the bench and runs N frames; saves the whole bench to a file;
 *   2. runs M more frames, recording the program counter and a hash of the picture after each;
 *   3. in a fresh process (this program run again with --load), builds nothing: the bench is made
 *      from the file by block type alone, loaded, and run M frames: every record must match;
 *   4. loads the file back into the bench that ran on, and runs M frames: must match again;
 *   5. power-cycles the machine, runs a few frames, loads the file, runs M frames: must match;
 *   6. a file with another format number is refused with a message saying so, and the bench is
 *      left as it was.
 * The bench is run through its blocks and links only, as every other test of the machine does. */
#ifndef SAVESTATE_PROOF_H
#define SAVESTATE_PROOF_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "graph/block.h"
#include "graph/state.h"

typedef struct {
    const char *name;
    int n, m;                                   /* frames before the save, frames compared */
    bool     (*build)(graph_t *g);
    /* the kinds of block the bench is made of: a block in the file is rebuilt from its type and
     * parameters (state_make_block); or make, for a bench that builds its blocks itself */
    const block_class_t *const *classes;
    block_t *(*make)(void *ctx, const char *type, const char *name, const state_param_t *params, int nparams,
                     char *why, size_t len);
    void     (*frame)(graph_t *g);
    uint32_t (*pc)(graph_t *g);
    uint64_t (*picture)(graph_t *g);            /* a hash of what the machine shows */
    void     (*power)(graph_t *g, bool on);     /* the machine's power switch */
    /* the bench's cable models (an SIO cable); NULL when it has none */
    void        (*link_made)(void *ctx, link_t *l);
    const char *(*model_kind)(const link_t *l);
    void        (*model_save)(const link_t *l, state_out_t *o);
    const char *(*model_load)(link_t *l, state_in_t *in);
} proof_machine_t;

static int proof_fails;
#define PCHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); proof_fails++; } } while (0)

static uint64_t proof_fnv(const void *p, size_t n) {
    const uint8_t *b = p;
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 0x100000001b3ull; }
    return h;
}

static const proof_machine_t *proof_pm;

/* A block of the bench: the one of that name and type already on it, or one made fresh */
static block_t *proof_make(void *ctx, const char *type, const char *name, const state_param_t *params, int nparams,
                           char *why, size_t len) {
    graph_t *g = ctx;
    for (int i = 0; i < g->nblocks; i++)
        if (!strcmp(g->blocks[i]->name, name) && !strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    if (proof_pm->make) return proof_pm->make(ctx, type, name, params, nparams, why, len);
    for (int i = 0; proof_pm->classes && proof_pm->classes[i]; i++)
        if (!strcmp(proof_pm->classes[i]->type, type)) return state_make_block(proof_pm->classes[i], params, nparams, why, len);
    snprintf(why, len, "no %s on this bench", type);
    return NULL;
}

static state_bench_t proof_ops(const proof_machine_t *pm, graph_t *g) {
    proof_pm = pm;
    return (state_bench_t){ .ctx = g, .make = proof_make, .link_made = pm->link_made, .model_kind = pm->model_kind,
                            .model_save = pm->model_save, .model_load = pm->model_load };
}

static void proof_record(const proof_machine_t *pm, graph_t *g, int m, uint32_t *pc, uint64_t *pic) {
    for (int i = 0; i < m; i++) {
        pm->frame(g);
        pc[i] = pm->pc(g);
        pic[i] = pm->picture(g);
    }
}

static int proof_compare(const char *what, int m, const uint32_t *pc0, const uint64_t *pic0, const uint32_t *pc1,
                         const uint64_t *pic1) {
    int first = -1;
    for (int i = 0; i < m && first < 0; i++) if (pc0[i] != pc1[i] || pic0[i] != pic1[i]) first = i;
    if (first < 0) printf("%s: %d of %d frames identical (PC and picture hash), last PC $%04X\n", what, m, m, pc1[m - 1]);
    else printf("FAIL %s: frame %d differs: PC $%04X/$%04X, picture %016llx/%016llx\n", what, first + 1, pc0[first],
                pc1[first], (unsigned long long)pic0[first], (unsigned long long)pic1[first]);
    if (first >= 0) proof_fails++;
    return first < 0;
}

static uint8_t *proof_read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)n);
    if (d && fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = NULL; }
    fclose(f);
    *len = (size_t)n;
    return d;
}

static double proof_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

static int proof_main(const proof_machine_t *pm, int argc, char **argv) {
    uint32_t *pc0 = calloc((size_t)pm->m, sizeof *pc0), *pc1 = calloc((size_t)pm->m, sizeof *pc1);
    uint64_t *pic0 = calloc((size_t)pm->m, sizeof *pic0), *pic1 = calloc((size_t)pm->m, sizeof *pic1);
    static graph_t g;
    graph_init(&g);
    state_bench_t ops = proof_ops(pm, &g);

    setvbuf(stdout, NULL, _IOLBF, 0);
    if (getenv("PROOF_ALARM")) alarm((unsigned)atoi(getenv("PROOF_ALARM")));     /* for a debugger */
    if (argc == 3 && !strcmp(argv[1], "--load")) {         /* the fresh process */
        size_t len;
        uint8_t *d = proof_read_file(argv[2], &len);
        if (!d) { printf("cannot read %s\n", argv[2]); return 1; }
        const char *e = graph_state_load(&g, &ops, d, len);
        if (e) { printf("refused: %s\n", e); return 1; }
        char why[160];
        if (graph_audit(&g, why, sizeof why)) { printf("audit: %s\n", why); return 1; }
        /* saved again at once, the bench writes the same file back */
        state_out_t again = { 0 };
        graph_state_save(&g, &ops, &again);
        size_t diff = 0, first = 0;
        for (size_t i = 0; i < len && i < again.len; i++) if (d[i] != again.buf[i] && !diff++) first = i;
        if (again.len != len || diff) {
            printf("saved again: %zu bytes (file %zu), %zu differ, the first at %zu\n", again.len, len, diff, first);
            if (getenv("PROOF_DUMP")) { FILE *f = fopen(getenv("PROOF_DUMP"), "wb"); fwrite(again.buf, 1, again.len, f); fclose(f); }
            return 1;
        }
        state_out_free(&again);
        proof_record(pm, &g, pm->m, pc1, pic1);
        for (int i = 0; i < pm->m; i++) printf("%u %llu\n", pc1[i], (unsigned long long)pic1[i]);
        return 0;
    }

    const char *dir = getenv("SAVESTATE_DIR") ? getenv("SAVESTATE_DIR") : ".";
    char path[512];
    snprintf(path, sizeof path, "%s/%s.fbstate", dir, pm->name);
    if (!pm->build(&g)) { printf("FAIL: the bench could not be built\n"); return 1; }
    char why[160];
    PCHECK(graph_audit(&g, why, sizeof why) == 0);
    double t0 = proof_now();
    for (int i = 0; i < pm->n; i++) pm->frame(&g);
    double t1 = proof_now();

    /* 1, 2: save, run on and record */
    state_out_t o = { 0 };
    bool saved = graph_state_save(&g, &ops, &o);
    double t2 = proof_now();
    if (!saved) { printf("FAIL: not saved: %s\n", o.why); return 1; }
    FILE *f = fopen(path, "wb");
    PCHECK(f && fwrite(o.buf, 1, o.len, f) == o.len);
    if (f) fclose(f);
    printf("%s: %d frames in %.1f s; saved %zu bytes in %.3f s after frame %d, PC $%04X\n", pm->name, pm->n, t1 - t0, o.len,
           t2 - t1, pm->n, pm->pc(&g));
    proof_record(pm, &g, pm->m, pc0, pic0);

    /* 3: a fresh process, the bench made from the file */
    char cmd[1200];
    snprintf(cmd, sizeof cmd, "'%s' --load '%s'", argv[0], path);
    FILE *p = popen(cmd, "r");
    int got = 0;
    char line[300];
    while (p && fgets(line, sizeof line, p)) {
        unsigned pc;
        unsigned long long h;
        if (got < pm->m && sscanf(line, "%u %llu", &pc, &h) == 2) { pc1[got] = pc; pic1[got] = h; got++; }
        else printf("  fresh process: %s", line);
    }
    int rc = p ? pclose(p) : -1;
    PCHECK(rc == 0 && got == pm->m);
    if (got == pm->m) proof_compare("loaded in a fresh process", pm->m, pc0, pic0, pc1, pic1);

    /* 4: back into the bench that ran on */
    double t3 = proof_now();
    const char *e = graph_state_load(&g, &ops, o.buf, o.len);
    double t4 = proof_now();
    PCHECK(e == NULL);
    if (e) printf("  refused: %s\n", e);
    printf("loaded %zu bytes in %.3f s\n", o.len, t4 - t3);
    memset(pc1, 0, (size_t)pm->m * sizeof *pc1);
    proof_record(pm, &g, pm->m, pc1, pic1);
    proof_compare("loaded into the same bench", pm->m, pc0, pic0, pc1, pic1);

    /* 5: across a power cycle */
    if (pm->power) {
        pm->power(&g, false);
        for (int i = 0; i < 3; i++) pm->frame(&g);
        pm->power(&g, true);
        for (int i = 0; i < 5; i++) pm->frame(&g);
        e = graph_state_load(&g, &ops, o.buf, o.len);
        PCHECK(e == NULL);
        proof_record(pm, &g, pm->m, pc1, pic1);
        proof_compare("loaded after a power cycle", pm->m, pc0, pic0, pc1, pic1);
    } else printf("power cycle: not run, the %s block has no power switch\n", pm->name);

    /* 6: a state of another format is refused and changes nothing */
    uint8_t *old = malloc(o.len);
    memcpy(old, o.buf, o.len);
    old[strlen(STATE_MAGIC)] = STATE_FORMAT - 1;
    uint32_t pc_before = pm->pc(&g);
    e = graph_state_load(&g, &ops, old, o.len);
    printf("older format: %s\n", e ? e : "(taken)");
    PCHECK(e && strstr(e, "older build"));
    PCHECK(pm->pc(&g) == pc_before);
    free(old);
    state_out_free(&o);
    printf("%s: %s\n", proof_fails ? "FAILED" : "ok", pm->name);
    return proof_fails != 0;
}

#endif
