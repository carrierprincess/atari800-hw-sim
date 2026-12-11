/* chips.c - the owner's chip collection from the command line (chips/chip_shelf.h).
 *
 *   chips list                                  the shelf's list (FOLDER/index.tsv)
 *   chips show ID                               one chip: part, label, origin, hash, wear
 *   chips burn PART FILE [LABEL]                a new blank PART on the bench, FILE (.bin, .rom or
 *                                               .hex) programmed onto it through the programmer
 *                                               block, verified, put on the shelf
 *   chips factory PART FILE [LABEL]             a mask ROM of PART made from a dump of exactly its
 *                                               size (the only other way from a file to a chip)
 *   chips copy ID [PART] [LABEL]                the chip read in the programmer, a blank PART (the
 *                                               same part when not given) programmed and verified
 *                                               from it, the copy put on the shelf as a new chip
 *   chips label ID LABEL                        a new label
 *   chips save ID FILE                          what the chip reads, read in the programmer, to FILE
 *                                               (.hex for Intel HEX, else raw)
 * The folder is $FUJIBENCH_CHIPS or ~/.local/share/fujibench/chips. Every chip goes through the
 * bench as blocks: a programmer and the chip, linked by its ZIF socket. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/eprom_programmer/eprom_programmer.h"
#include "blocks/memchip/memchip.h"
#include "chips/chip_record.h"
#include "chips/chip_shelf.h"
#include "graph/block.h"

static char msg[512];
static const char *dir;

static int fail(const char *what) {
    fprintf(stderr, "chips: %s%s%s\n", what, *msg ? ": " : "", msg);
    return 1;
}

static uint8_t *read_all(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(msg, sizeof msg, "cannot open %s", path); return NULL; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = n > 0 ? malloc((size_t)n) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    if (!b) snprintf(msg, sizeof msg, "cannot read %s", path);
    else *len = (size_t)n;
    return b;
}

static const char *base_name(const char *p) {
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

/* Runs the bench until the programmer is done (up to half an hour of bench time). */
static bool prog_run(graph_t *g, block_t *prog, const char *op) {
    if (!prog_start(prog, op, msg, sizeof msg)) return false;
    for (int i = 0; i < 180000 && prog_busy(prog); i++) graph_run(g, g->now + 10000000000ull);
    snprintf(msg, sizeof msg, "%s", prog_status(prog));
    return !prog_busy(prog) && strstr(msg, "\"state\":\"done\"") != NULL;
}

/* Puts a chip on the shelf under a new id, with an origin. */
static int shelve(block_t *chip, const char *label, const char *origin) {
    size_t len;
    uint8_t *rec = memchip_record(chip, label, origin, &len);
    chip_record_t c;
    if (!rec || !chip_record_parse(rec, len, &c)) return fail("the chip has no record");
    char id[40];
    chip_shelf_new_id(dir, c.part, c.sha256, id);
    size_t nlen;
    uint8_t *nrec = chip_record_make(id, c.part, label, origin, c.contents, c.size, c.state, c.state_len, c.wear,
                                     c.damaged, &nlen);
    free(rec);
    if (!nrec || !chip_shelf_put(dir, nrec, nlen, msg, sizeof msg)) return fail("put on the shelf");
    free(nrec);
    printf("%s\n", id);
    return 0;
}

static block_t *take(const char *id) {
    size_t len;
    uint8_t *rec = chip_shelf_take(dir, id, &len, msg, sizeof msg);
    if (!rec) return NULL;
    block_t *chip = memchip_from_record(rec, len, msg, sizeof msg);
    free(rec);
    return chip;
}

/* A chip put back on the shelf as it is now (wear, damage), under its own id and origin. */
static bool put_back(const char *id, block_t *chip) {
    size_t len;
    uint8_t *old = chip_shelf_take(dir, id, &len, msg, sizeof msg);
    if (!old) return false;
    chip_record_t o, c;
    chip_record_parse(old, len, &o);
    char *origin = strndup(o.origin, o.origin_len);
    size_t rl;
    uint8_t *rec = memchip_record(chip, o.label, origin, &rl);
    bool ok = rec && chip_record_parse(rec, rl, &c);
    size_t nl;
    uint8_t *nrec = ok ? chip_record_make(id, c.part, o.label, origin, c.contents, c.size, c.state, c.state_len, c.wear,
                                          c.damaged, &nl) : NULL;
    ok = nrec && chip_shelf_put(dir, nrec, nl, msg, sizeof msg);
    free(nrec);
    free(rec);
    free(origin);
    free(old);
    return ok;
}

int main(int argc, char **argv) {
    char dbuf[1024];
    msg[0] = 0;
    if (argc < 2) {
        fprintf(stderr, "usage: chips list | show ID | burn PART FILE [LABEL] | factory PART FILE [LABEL] |\n"
                        "             copy ID [PART] [LABEL] | label ID LABEL | save ID FILE\n");
        return 2;
    }
    dir = chip_shelf_dir(dbuf, sizeof dbuf, msg, sizeof msg);
    if (!dir) return fail("no collection folder");
    const char *cmd = argv[1];

    if (!strcmp(cmd, "list")) {
        if (chip_shelf_index(dir, msg, sizeof msg) < 0) return fail("list");
        char path[1100];
        snprintf(path, sizeof path, "%s/index.tsv", dir);
        size_t len;
        uint8_t *t = read_all(path, &len);
        if (!t) return fail("list");
        fwrite(t, 1, len, stdout);
        free(t);
        return 0;
    }
    if (!strcmp(cmd, "show") && argc == 3) {
        size_t len;
        uint8_t *rec = chip_shelf_take(dir, argv[2], &len, msg, sizeof msg);
        if (!rec) return fail("show");
        const uint8_t *nl = memchr(rec + 8, '\n', len - 8);
        if (nl) fwrite(rec + 8, 1, (size_t)(nl - rec - 8), stdout);
        putchar('\n');
        free(rec);
        return 0;
    }
    if (!strcmp(cmd, "label") && argc == 4) return chip_shelf_label(dir, argv[2], argv[3], msg, sizeof msg) ? 0 : fail("label");

    graph_t g;
    graph_init(&g);
    if ((!strcmp(cmd, "burn") || !strcmp(cmd, "factory")) && (argc == 4 || argc == 5)) {
        size_t len;
        uint8_t *data = read_all(argv[3], &len);
        if (!data) return fail(cmd);
        block_t *chip = memchip_create(argv[2], msg, sizeof msg);
        if (!chip) return fail("no such part");
        graph_add(&g, chip);
        const char *label = argc == 5 ? argv[4] : base_name(argv[3]);
        char *origin;
        if (!strcmp(cmd, "factory")) {
            if (!memchip_factory(chip, data, len, msg, sizeof msg)) return fail("factory");
            origin = chip_origin_add(NULL, 0, "what", "made", "from", base_name(argv[3]), "by", "factory", NULL);
        } else {
            block_t *prog = eprom_programmer_create();
            graph_add(&g, prog);
            if (!graph_link(&g, memchip_pins(chip), prog_zif(prog))) { snprintf(msg, sizeof msg, "it does not go in"); return fail("ZIF"); }
            if (!prog_select(prog, argv[2], msg, sizeof msg) ||
                !prog_buffer_load_file(prog, data, len, argv[3], msg, sizeof msg) || !prog_run(&g, prog, "program"))
                return fail("program");
            graph_unlink(&g, memchip_pins(chip));
            origin = chip_origin_add(NULL, 0, "what", "burned", "from", base_name(argv[3]), "by", "programmer", NULL);
        }
        free(data);
        int r = shelve(chip, label, origin);
        free(origin);
        return r;
    }
    if ((!strcmp(cmd, "copy") && argc >= 3 && argc <= 5) || (!strcmp(cmd, "save") && argc == 4)) {
        block_t *src = take(argv[2]);
        if (!src) return fail("take");
        graph_add(&g, src);
        block_t *prog = eprom_programmer_create();
        graph_add(&g, prog);
        if (!graph_link(&g, memchip_pins(src), prog_zif(prog)) || !prog_select(prog, memchip_part(src), msg, sizeof msg) ||
            !prog_run(&g, prog, "copy"))
            return fail("read the chip");
        graph_unlink(&g, memchip_pins(src));
        if (!put_back(argv[2], src)) return fail("put the chip back");
        if (!strcmp(cmd, "save")) {
            size_t n = strlen(argv[3]);
            bool hex = n > 4 && !strcmp(argv[3] + n - 4, ".hex");
            size_t len;
            uint8_t *out = prog_buffer_save(prog, hex ? "hex" : "bin", &len);
            FILE *f = out ? fopen(argv[3], "wb") : NULL;
            if (!f || fwrite(out, 1, len, f) != len) return fail("write the file");
            fclose(f);
            free(out);
            return 0;
        }
        const char *part = argc >= 4 ? argv[3] : memchip_part(src);
        block_t *blank = memchip_create(part, msg, sizeof msg);
        if (!blank) return fail("no such part");
        graph_add(&g, blank);
        if (!graph_link(&g, memchip_pins(blank), prog_zif(prog))) { snprintf(msg, sizeof msg, "it does not go in"); return fail("ZIF"); }
        /* picking another part clears the buffer: what was read goes back into it */
        size_t blen;
        const uint8_t *b = prog_buffer(prog, &blen);
        uint8_t *image = malloc(blen);
        if (!image) return fail("out of memory");
        memcpy(image, b, blen);
        if (!prog_select(prog, part, msg, sizeof msg) || !prog_buffer_load(prog, image, blen, 0, 1, msg, sizeof msg) ||
            !prog_run(&g, prog, "program") || !prog_run(&g, prog, "verify"))
            return fail("program the copy");
        free(image);
        graph_unlink(&g, memchip_pins(blank));
        size_t len;
        uint8_t *srec = chip_shelf_take(dir, argv[2], &len, msg, sizeof msg);
        chip_record_t s;
        chip_record_parse(srec, len, &s);
        char label[160];
        snprintf(label, sizeof label, "%s", argc == 5 ? argv[4] : s.label);
        char *origin = chip_origin_add(s.origin, s.origin_len, "what", "copied", "from", argv[2], "by", "programmer", NULL);
        int r = shelve(blank, label, origin);
        free(origin);
        free(srec);
        return r;
    }
    fprintf(stderr, "chips: no such command, or the wrong number of arguments\n");
    return 2;
}
