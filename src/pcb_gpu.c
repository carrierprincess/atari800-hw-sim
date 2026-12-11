/* pcb_gpu.c - draws the board art on the GPU.
 *
 * As in KiCad, the board's geometry is uploaded once and stays on the GPU; a frame sends only a
 * view transform and the colors. Shapes are drawn instanced, four vertices each, and the picture
 * is drawn into its own target, which the bench window then shows under its parts and labels. */
#include "pcb_gpu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pcb_shaders.h"

struct pcb_gpu {
    const pcb_art_t *art;
    sg_buffer quad, shapes, colors, tris;
    sg_shader shape_shd, fill_shd;
    sg_pipeline shape_pip, fill_pip;
    sg_image target;
    sg_view target_att, target_tex;
    sg_sampler smp;
    snk_image_t snk;
    int tw, th;                 /* the target's size */
    int w, h;
    float x0, y0, scale;
    uint8_t *shape_rgba, *run_rgba;
    bool have_view;
};

typedef struct { float u[3][4]; } pcb_params_t;

static sg_shader make_shader(const char *vs_glsl, sg_range vs_spirv, const char *fs_glsl, sg_range fs_spirv,
                             const char *const *attrs, int nattrs, const char *label) {
    sg_shader_desc d = { .label = label };
#if defined(SOKOL_VULKAN)
    (void)vs_glsl; (void)fs_glsl;
    d.vertex_func.bytecode = vs_spirv;
    d.fragment_func.bytecode = fs_spirv;
#else
    static char vs[8192], fs[8192];
    (void)vs_spirv; (void)fs_spirv;
#if defined(SOKOL_GLES3)
    snprintf(vs, sizeof vs, "%s%s", PCB_GLSL_ES, vs_glsl);
    snprintf(fs, sizeof fs, "%s%s", PCB_GLSL_ES, fs_glsl);
#else
    snprintf(vs, sizeof vs, "%s%s", PCB_GLSL_CORE, vs_glsl);
    snprintf(fs, sizeof fs, "%s%s", PCB_GLSL_CORE, fs_glsl);
#endif
    d.vertex_func.source = vs;
    d.fragment_func.source = fs;
#endif
    d.vertex_func.entry = "main";
    d.fragment_func.entry = "main";
    for (int i = 0; i < nattrs; i++) {
        d.attrs[i].glsl_name = attrs[i];
        d.attrs[i].base_type = SG_SHADERATTRBASETYPE_FLOAT;
    }
    d.uniform_blocks[0] = (sg_shader_uniform_block){
        .stage = SG_SHADERSTAGE_VERTEX,
        .size = sizeof(pcb_params_t),
        .spirv_set0_binding_n = 0,
        .glsl_uniforms[0] = { .glsl_name = "u", .type = SG_UNIFORMTYPE_FLOAT4, .array_count = 3 },
    };
    return sg_make_shader(&d);
}

static const sg_blend_state BLEND = {
    .enabled = true,
    .src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA, .dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
    .src_factor_alpha = SG_BLENDFACTOR_ONE, .dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
};

pcb_gpu_t *pcb_gpu_create(const pcb_art_t *art) {
    pcb_gpu_t *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    g->art = art;
    int ns = art->nshapes ? art->nshapes : 1, nr = art->nruns ? art->nruns : 1;
    g->shape_rgba = calloc((size_t)ns, 4);
    g->run_rgba = calloc((size_t)nr, 4);
    if (!g->shape_rgba || !g->run_rgba) { free(g->shape_rgba); free(g->run_rgba); free(g); return NULL; }

    static const float corners[8] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    static const float none[8] = { 0 };
    g->quad = sg_make_buffer(&(sg_buffer_desc){ .data = SG_RANGE(corners), .label = "pcb-quad" });
    g->shapes = sg_make_buffer(&(sg_buffer_desc){
        .data = art->nshapes ? (sg_range){ art->shapes, (size_t)art->nshapes * sizeof(pcb_shape_t) } : (sg_range){ none, sizeof none * 4 },
        .label = "pcb-shapes" });
    g->colors = sg_make_buffer(&(sg_buffer_desc){
        .size = (size_t)ns * 4, .usage = { .vertex_buffer = true, .write_transient = true }, .label = "pcb-colors" });
    g->tris = sg_make_buffer(&(sg_buffer_desc){
        .data = art->ntri_verts ? (sg_range){ art->tri, (size_t)art->ntri_verts * 2 * sizeof(float) } : (sg_range){ none, sizeof none },
        .label = "pcb-fills" });

    static const char *const shape_attrs[] = { "a_corner", "i_place", "i_par", "i_color" };
    static const char *const fill_attrs[] = { "a_pos" };
    g->shape_shd = make_shader(pcb_shape_vert_glsl, SG_RANGE(pcb_shape_vert_spirv), pcb_shape_frag_glsl,
                               SG_RANGE(pcb_shape_frag_spirv), shape_attrs, 4, "pcb-shape");
    g->fill_shd = make_shader(pcb_fill_vert_glsl, SG_RANGE(pcb_fill_vert_spirv), pcb_fill_frag_glsl,
                              SG_RANGE(pcb_fill_frag_spirv), fill_attrs, 1, "pcb-fill");
    g->shape_pip = sg_make_pipeline(&(sg_pipeline_desc){
        .shader = g->shape_shd,
        .layout = {
            .buffers = { [1] = { .stride = sizeof(pcb_shape_t), .step_func = SG_VERTEXSTEP_PER_INSTANCE },
                         [2] = { .stride = 4, .step_func = SG_VERTEXSTEP_PER_INSTANCE } },
            .attrs = { [0] = { .buffer_index = 0, .format = SG_VERTEXFORMAT_FLOAT2 },
                       [1] = { .buffer_index = 1, .offset = 0, .format = SG_VERTEXFORMAT_FLOAT4 },
                       [2] = { .buffer_index = 1, .offset = 16, .format = SG_VERTEXFORMAT_FLOAT4 },
                       [3] = { .buffer_index = 2, .format = SG_VERTEXFORMAT_UBYTE4N } },
        },
        .primitive_type = SG_PRIMITIVETYPE_TRIANGLE_STRIP,
        .colors[0] = { .pixel_format = SG_PIXELFORMAT_RGBA8, .blend = BLEND },
        .depth.pixel_format = SG_PIXELFORMAT_NONE,
        .sample_count = 1,
        .label = "pcb-shape" });
    g->fill_pip = sg_make_pipeline(&(sg_pipeline_desc){
        .shader = g->fill_shd,
        .layout.attrs[0] = { .format = SG_VERTEXFORMAT_FLOAT2 },
        .colors[0] = { .pixel_format = SG_PIXELFORMAT_RGBA8, .blend = BLEND },
        .depth.pixel_format = SG_PIXELFORMAT_NONE,
        .sample_count = 1,
        .label = "pcb-fill" });
    g->smp = sg_make_sampler(&(sg_sampler_desc){ .min_filter = SG_FILTER_NEAREST, .mag_filter = SG_FILTER_NEAREST,
                                                 .wrap_u = SG_WRAP_CLAMP_TO_EDGE, .wrap_v = SG_WRAP_CLAMP_TO_EDGE });
    return g;
}

static void drop_target(pcb_gpu_t *g) {
    if (!g->tw) return;
    snk_destroy_image(g->snk);
    sg_destroy_view(g->target_att);
    sg_destroy_view(g->target_tex);
    sg_destroy_image(g->target);
    g->tw = g->th = 0;
}

void pcb_gpu_destroy(pcb_gpu_t *g) {
    if (!g) return;
    drop_target(g);
    sg_destroy_pipeline(g->shape_pip); sg_destroy_pipeline(g->fill_pip);
    sg_destroy_shader(g->shape_shd); sg_destroy_shader(g->fill_shd);
    sg_destroy_buffer(g->quad); sg_destroy_buffer(g->shapes); sg_destroy_buffer(g->colors); sg_destroy_buffer(g->tris);
    sg_destroy_sampler(g->smp);
    free(g->shape_rgba); free(g->run_rgba);
    free(g);
}

uint8_t *pcb_gpu_shape_colors(pcb_gpu_t *g) { return g->shape_rgba; }
uint8_t *pcb_gpu_run_colors(pcb_gpu_t *g) { return g->run_rgba; }

void pcb_gpu_view(pcb_gpu_t *g, int w, int h, float x0_mm, float y0_mm, float px_per_mm) {
    if (w < 1 || h < 1 || px_per_mm <= 0) { g->have_view = false; return; }
    g->w = w; g->h = h; g->x0 = x0_mm; g->y0 = y0_mm; g->scale = px_per_mm;
    g->have_view = true;
    if (w != g->tw || h != g->th) {
        drop_target(g);
        g->target = sg_make_image(&(sg_image_desc){ .usage = { .color_attachment = true }, .width = w, .height = h,
                                                    .pixel_format = SG_PIXELFORMAT_RGBA8, .sample_count = 1, .label = "pcb-target" });
        g->target_att = sg_make_view(&(sg_view_desc){ .color_attachment.image = g->target });
        g->target_tex = sg_make_view(&(sg_view_desc){ .texture.image = g->target });
        g->snk = snk_make_image(&(snk_image_desc_t){ .texture_view = g->target_tex, .sampler = g->smp });
        g->tw = w; g->th = h;
    }
}

struct nk_image pcb_gpu_image(pcb_gpu_t *g) { return nk_image_handle(snk_nkhandle(g->snk)); }

void pcb_gpu_render(pcb_gpu_t *g) {
    if (!g || !g->have_view || !g->tw) return;
    const pcb_art_t *art = g->art;
    if (art->nshapes)
        sg_write_buffer_transient(&(sg_write_buffer_desc){
            .src.data = { g->shape_rgba, (size_t)art->nshapes * 4 }, .dst.buffer = g->colors });

    /* bench mm to clip space; a target whose rows run bottom-up is drawn upside down so it reads the same */
    float flip = sg_query_features().origin_top_left ? 1.0f : -1.0f;
    pcb_params_t p = { 0 };
    p.u[0][0] = 2.0f * g->scale / (float)g->w;
    p.u[0][1] = -2.0f * g->scale / (float)g->h * flip;
    p.u[0][2] = -1.0f - g->x0 * p.u[0][0];
    p.u[0][3] = (1.0f * flip) - g->y0 * p.u[0][1];
    p.u[1][0] = 1.0f / g->scale;

    sg_begin_pass(&(sg_pass){
        .action = { .colors[0] = { .load_action = SG_LOADACTION_CLEAR, .clear_value = { 0, 0, 0, 0 } } },
        .attachments = { .colors[0] = g->target_att },
        .label = "pcb" });
    int run = 0;
    for (int cls = 0; cls < PCB_C_COUNT; cls++) {
        bool bound = false;
        for (; run < art->nruns && art->runs[run].cls == cls; run++) {
            const uint8_t *c = &g->run_rgba[4 * run];
            if (!c[3]) continue;
            if (!bound) {
                sg_apply_pipeline(g->fill_pip);
                sg_apply_bindings(&(sg_bindings){ .vertex_buffers[0] = g->tris });
                bound = true;
            }
            for (int k = 0; k < 4; k++) p.u[2][k] = (float)c[k] / 255.0f;
            sg_apply_uniforms(0, &SG_RANGE(p));
            sg_draw(art->runs[run].first, art->runs[run].count, 1);
        }
        int first = art->cls_first[cls], count = art->cls_first[cls + 1] - first;
        if (count > 0) {
            sg_apply_pipeline(g->shape_pip);
            sg_apply_bindings(&(sg_bindings){
                .vertex_buffers = { g->quad, g->shapes, g->colors },
                .vertex_buffer_offsets = { 0, first * (int)sizeof(pcb_shape_t), first * 4 } });
            sg_apply_uniforms(0, &SG_RANGE(p));
            sg_draw(0, 4, count);
        }
    }
    sg_end_pass();
}
