/* bench_drive.c - the Atari 810 on the command-line bench: see bench_drive.h. */
#include "bench_drive.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bench_cart.h"
#include "bench_fujinet.h"
#include "blocks/atari810/atari810.h"

static block_t *drive;

block_t *bench_810(void) {
    if (!drive) {
        drive = ATARI810_BLOCK.create();
        if (drive) graph_add(bench_graph(), drive);
    }
    return drive;
}

bool bench_810_attached(const atari800_t *a) {
    const port_t *in = drive ? &drive->ports[0] : NULL;
    if (!in || !in->link) return false;
    const port_t *far = in->link->a == in ? in->link->b : in->link->a;
    return far->owner == &a->blk;
}

void bench_810_set_attached(atari800_t *a, bool on) {
    block_t *d = bench_810();
    if (!d || on == bench_810_attached(a)) return;
    bool fuji = bench_fujinet_attached(a);
    if (fuji) bench_fujinet_set_attached(a, false);
    if (on) {
        link_t *l = graph_link(bench_graph(), atari800_sio_port(a), &d->ports[0]);
        sio_cable_cfg_t cfg;
        sio_cable_defaults(&cfg, 1.0f);
        if (l) sio_cable_link_attach(l, &cfg);
    } else {
        graph_unlink(bench_graph(), &d->ports[0]);
    }
    if (fuji) bench_fujinet_set_attached(a, true);
}

static uint8_t *read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = n > 0 && n < 64L * 1024 * 1024 ? malloc((size_t)n) : NULL;
    if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); buf = NULL; }
    fclose(f);
    *len = buf ? (size_t)n : 0;
    return buf;
}

bool bench_810_insert_file(const char *path, char *msg, int msglen) {
    size_t len;
    uint8_t *buf = read_file(path, &len);
    if (!buf) { snprintf(msg, (size_t)msglen, "cannot read %s", path); return false; }
    const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    bool ok = atari810_insert(bench_810(), buf, len, base, false, msg, msglen);
    free(buf);
    if (ok) snprintf(msg, (size_t)msglen, "810: %s in the drive", base);
    return ok;
}

bool bench_810_save_file(const char *path, char *msg, int msglen) {
    size_t len;
    uint8_t *img = drive ? atari810_image(drive, &len) : NULL;
    if (!img) { snprintf(msg, (size_t)msglen, "no diskette in the 810"); return false; }
    FILE *f = fopen(path, "wb");
    bool ok = f && fwrite(img, 1, len, f) == len;
    if (f) ok = (fclose(f) == 0) && ok;
    free(img);
    snprintf(msg, (size_t)msglen, ok ? "810: diskette saved to %s" : "write error saving %s", path);
    return ok;
}

bool bench_810_rom_file(const char *path, char *msg, int msglen) {
    size_t len;
    uint8_t *buf = read_file(path, &len);
    if (!buf) { snprintf(msg, (size_t)msglen, "810 ROM: cannot open %s", path); return false; }
    bool ok = atari810_set_rom(bench_810(), buf, len, msg, msglen);
    free(buf);
    if (ok) snprintf(msg, (size_t)msglen, "810 ROM loaded from %s", path);
    return ok;
}

sio_cable_t *bench_810_cable(void) {
    return drive ? sio_cable_of_link(drive->ports[0].link) : NULL;
}
