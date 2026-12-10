/* bench.c - lays separate boards out on one bench (see bench.h). */
#include "bench.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

board_data_t *bench_compose(const bench_place_t *pl, int n) {
    int nz = 0, nn = 0, np = 0, nc = 0, nt = 0, nv = 0;
    for (int i = 0; i < n; i++) {
        const board_data_t *b = pl[i].bd;
        nz += b->nzones; nn += b->nnets; np += b->npads; nc += b->ncomps; nt += b->ntraces; nv += b->nvias;
    }
    bd_zone_t *zones = calloc((size_t)nz, sizeof(*zones));
    const char **nets = calloc((size_t)nn, sizeof(*nets));
    bd_pad_t *pads = calloc((size_t)np, sizeof(*pads));
    bd_comp_t *comps = calloc((size_t)nc, sizeof(*comps));
    bd_trace_t *traces = calloc((size_t)nt, sizeof(*traces));
    bd_via_t *vias = calloc((size_t)(nv ? nv : 1), sizeof(*vias));
    board_data_t *out = calloc(1, sizeof(*out));

    int z = 0, ne = 0, pa = 0, co = 0, tr = 0, vi = 0;
    for (int i = 0; i < n; i++) {
        const board_data_t *b = pl[i].bd;
        float dx = pl[i].dx, dy = pl[i].dy;
        for (int k = 0; k < b->nzones; k++, z++) {
            zones[z] = b->zones[k];
            zones[z].box[0] += dx; zones[z].box[1] += dy; zones[z].box[2] += dx; zones[z].box[3] += dy;
        }
        int net0 = ne, pad0 = pa;
        for (int k = 0; k < b->nnets; k++) nets[ne++] = b->nets[k];
        for (int k = 0; k < b->npads; k++, pa++) {
            pads[pa] = b->pads[k];
            pads[pa].x += dx; pads[pa].y += dy;
            if (pads[pa].net >= 0) pads[pa].net += net0;
        }
        for (int k = 0; k < b->ncomps; k++, co++) {
            comps[co] = b->comps[k];
            comps[co].first_pad += pad0;
        }
        for (int k = 0; k < b->ntraces; k++, tr++) {
            traces[tr] = b->traces[k];
            traces[tr].x0 += dx; traces[tr].y0 += dy; traces[tr].x1 += dx; traces[tr].y1 += dy;
            if (traces[tr].net >= 0) traces[tr].net += net0;
        }
        for (int k = 0; k < b->nvias; k++, vi++) {
            vias[vi] = b->vias[k];
            vias[vi].x += dx; vias[vi].y += dy;
            if (vias[vi].net >= 0) vias[vi].net += net0;
        }
        float o[4] = { b->outline[0] + dx, b->outline[1] + dy, b->outline[2] + dx, b->outline[3] + dy };
        if (i == 0) memcpy(out->outline, o, sizeof(o));
        if (o[0] < out->outline[0]) out->outline[0] = o[0];
        if (o[1] < out->outline[1]) out->outline[1] = o[1];
        if (o[2] > out->outline[2]) out->outline[2] = o[2];
        if (o[3] > out->outline[3]) out->outline[3] = o[3];
    }

    /* The boards' parts and nets carry their own prefixes; two of the same would be one wire in
     * the simulator, so refuse them rather than join them silently. */
    bool clash = false;
    for (int a = 0; a < nc && !clash; a++)
        for (int b = a + 1; b < nc; b++)
            if (!strcmp(comps[a].ref, comps[b].ref)) {
                fprintf(stderr, "bench: part %s is on two boards\n", comps[a].ref);
                clash = true;
                break;
            }

    out->zones = zones;   out->nzones = nz;
    out->nets = nets;     out->nnets = nn;
    out->pads = pads;     out->npads = np;
    out->comps = comps;   out->ncomps = nc;
    out->traces = traces; out->ntraces = nt;
    out->vias = vias;     out->nvias = nv;
    if (clash) { bench_free(out); return NULL; }
    return out;
}

void bench_free(board_data_t *bd) {
    if (!bd) return;
    free((void *)bd->zones);
    free((void *)bd->nets);
    free((void *)bd->pads);
    free((void *)bd->comps);
    free((void *)bd->traces);
    free((void *)bd->vias);
    free(bd);
}
