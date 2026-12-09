/* sokol_impl.c - Sokol + Nuklear single-TU implementation. */
#define SOKOL_IMPL
#define SOKOL_NO_ENTRY
#ifndef __EMSCRIPTEN__
#define SAUDIO_USE_ALSA
#endif
#include "sokol/sokol_app.h"
#include "sokol/sokol_audio.h"
#include "sokol/sokol_gfx.h"
#include "sokol/sokol_log.h"
#include "sokol/sokol_time.h"
#include "sokol/sokol_glue.h"
#define NK_INCLUDE_FIXED_TYPES
#define NK_INCLUDE_STANDARD_IO
#define NK_INCLUDE_STANDARD_VARARGS
#define NK_INCLUDE_DEFAULT_ALLOCATOR
#define NK_INCLUDE_VERTEX_BUFFER_OUTPUT
#define NK_INCLUDE_FONT_BAKING
#define NK_INCLUDE_DEFAULT_FONT
#define NK_UINT_DRAW_INDEX
#define NK_IMPLEMENTATION
#include "nuklear/nuklear.h"
#define SOKOL_NUKLEAR_IMPL
#include "sokol/sokol_nuklear.h"
