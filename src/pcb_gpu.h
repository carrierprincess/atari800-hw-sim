/* pcb_gpu.h - draws a pcb_art_t on the GPU into a picture the bench window shows (see pcb_gpu.c). */
#ifndef PCB_GPU_H
#define PCB_GPU_H

#include <stdint.h>

#include "pcb_art.h"
#include "sokol_headers.h"

typedef struct pcb_gpu pcb_gpu_t;

pcb_gpu_t *pcb_gpu_create(const pcb_art_t *art);
void pcb_gpu_destroy(pcb_gpu_t *g);

/* This frame's colors, RGBA, for the caller to fill: one per shape and one per filled area.
 * Alpha 0 leaves the item out. */
uint8_t *pcb_gpu_shape_colors(pcb_gpu_t *g);
uint8_t *pcb_gpu_run_colors(pcb_gpu_t *g);

/* Where the picture goes this frame: its size in framebuffer pixels, the bench point at its top
 * left corner (mm), and pixels per mm. */
void pcb_gpu_view(pcb_gpu_t *g, int w, int h, float x0_mm, float y0_mm, float px_per_mm);

/* Draws the picture. Call once a frame, outside any pass, after pcb_gpu_view. */
void pcb_gpu_render(pcb_gpu_t *g);

/* The picture, for nk_draw_image. */
struct nk_image pcb_gpu_image(pcb_gpu_t *g);

#endif
