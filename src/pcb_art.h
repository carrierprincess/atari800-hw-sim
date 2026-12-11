/* pcb_art.h - the drawn board: every piece of copper, silkscreen and outline in a KiCad board
 * file, as shapes the GPU can draw (see pcb_art.c and pcb_gpu.c). */
#ifndef PCB_ART_H
#define PCB_ART_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "board_data.h"

/* What a shape is drawn as. The numbers are the shader's. */
enum {
    PCB_CAPSULE = 0,    /* a = half length, b = half width: a track or a line with round ends */
    PCB_CIRCLE,         /* a = radius */
    PCB_RECT,           /* a, b = half size */
    PCB_ROUNDRECT,      /* a, b = half size, c = corner radius */
    PCB_OVAL,           /* a, b = half size */
    PCB_RING,           /* a = radius, b = half line width: an unfilled circle */
    PCB_ARC,            /* a = radius, b = half line width, c = half the angle it spans */
};

/* Drawing classes, in the order a view draws them (back to front). */
enum {
    PCB_C_BOARD = 0,    /* the board itself, inside its outline */
    PCB_C_COPPER_BACK,  /* the far copper layer of this view */
    PCB_C_COPPER_IN2,
    PCB_C_COPPER_IN1,
    PCB_C_COPPER_FRONT, /* the near copper layer of this view */
    PCB_C_VIA,
    PCB_C_HOLE_VIA,
    PCB_C_HOLE_PAD,
    PCB_C_SILK,
    PCB_C_EDGE,
    PCB_C_COUNT
};

#define PCB_LAYER_PAD 0x80  /* set in a shape's layer when the shape is a pad's copper */

typedef struct {
    float x, y;         /* center on the bench (mm) */
    float cs, sn;       /* direction of the shape's own x axis */
    float a, b, c;      /* see the shape kinds */
    float kind;
} pcb_shape_t;

typedef struct {
    int first, count;   /* vertices in tri[] */
    int net;            /* bench net, or -1 */
    uint8_t cls;
    uint8_t layer;      /* the board file's copper layer: 0 front, 1 back, 2 inner 1, 3 inner 2 (copper classes only) */
    uint8_t board;
} pcb_run_t;

typedef struct {
    pcb_shape_t *shapes;        /* sorted by class */
    int32_t *shape_net;         /* bench net of each shape, or -1 */
    uint8_t *shape_layer;       /* as pcb_run_t.layer; 4 and 5 are front and back silkscreen; see PCB_LAYER_PAD */
    uint8_t *shape_board;
    int nshapes;
    int cls_first[PCB_C_COUNT + 1];
    float *tri;                 /* x, y per vertex; three vertices per triangle */
    int ntri_verts;
    pcb_run_t *runs;            /* filled areas, sorted by class */
    int nruns;
    float box[16][4];           /* each board's panels on the bench (x0, y0, x1, y1), for callers that hide a board */
    int nboards;
} pcb_art_t;

typedef struct {
    const char *path;           /* the .kicad_pcb file */
    const board_data_t *bd;     /* the board's nets, in the order the bench holds them */
    int net_base;               /* bench index of the board's first net */
    float dx, dy;               /* where the board lies on the bench */
    float y0;                   /* y of the board's top edge at its own origin */
    const char *net_prefix;     /* what the bench puts before this board's net names, or NULL */
} pcb_art_src_t;

/* Reads the boards. A board whose file cannot be read is left out and named in err; NULL only when
 * none could be read. */
pcb_art_t *pcb_art_load(const pcb_art_src_t *src, int n, char *err, size_t errlen);
void pcb_art_free(pcb_art_t *art);

/* Finds a board file from the working directory or from beside the program. */
bool pcb_art_find(const char *rel, char *out, size_t outlen);

#endif
