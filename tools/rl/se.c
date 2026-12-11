/* se.c - Stella's libretro core as a small library for training: one console per process.
 *
 * The core is the referee build (stella_ref_libretro.so: Stella's own core with a fixed, seedable
 * power-on state). This file only loads it, holds the sticks and console switches, and hands back
 * the picture, the 128 bytes of RAM and the core's save states.
 *
 * Sticks use fujibench's switch bits (UP 1, DOWN 2, LEFT 4, RIGHT 8, FIRE 16); console switches
 * are SE_RESET and SE_SELECT. */
#define _POSIX_C_SOURCE 200809L
#include <dlfcn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"

enum { SE_RESET = 8, SE_SELECT = 2 };

static struct {
    void (*init)(void), (*deinit)(void), (*run)(void), (*reset)(void);
    bool (*load_game)(const struct retro_game_info *);
    void (*set_env)(retro_environment_t), (*set_video)(retro_video_refresh_t);
    void (*set_audio)(retro_audio_sample_t), (*set_audio_batch)(retro_audio_sample_batch_t);
    void (*set_poll)(retro_input_poll_t), (*set_state)(retro_input_state_t);
    void (*set_port)(unsigned, unsigned);
    size_t (*ser_size)(void);
    bool (*ser)(void *, size_t), (*unser)(const void *, size_t);
    void *(*mem_data)(unsigned);
    size_t (*mem_size)(unsigned);
    void (*seed)(uint32_t);
} c;

static const struct { const char *k, *v; } opts[] = {
    {"stella_console", "ntsc"}, {"stella_palette", "standard"}, {"stella_filter", "disabled"},
    {"stella_crop_hoverscan", "disabled"}, {"stella_crop_voverscan", "0"}, {"stella_phosphor", "off"},
    {"stella_messages", "disabled"}, {"stella_reload", "disabled"},
    {"stella_detect_pal60", "disabled"}, {"stella_detect_ntsc50", "disabled"}, {"stella_stereo", "off"},
};

static bool env_cb(unsigned cmd, void *data) {
    switch (cmd & 0xffff) {
    case RETRO_ENVIRONMENT_GET_VARIABLE & 0xffff: {
        struct retro_variable *v = data;
        for (size_t i = 0; i < sizeof opts / sizeof opts[0]; i++)
            if (!strcmp(v->key, opts[i].k)) { v->value = opts[i].v; return true; }
        v->value = NULL;
        return false;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)data = false; return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_XRGB8888;
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION: return false;
    case RETRO_ENVIRONMENT_SET_VARIABLES: case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS: case RETRO_ENVIRONMENT_SET_GEOMETRY:
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO: case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
    case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS: case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
        return true;
    case RETRO_ENVIRONMENT_GET_FASTFORWARDING: *(bool *)data = false; return true;
    default: return false;
    }
}

static uint8_t stick[2];
static int console;
static void poll_cb(void) {}
static int16_t state_cb(unsigned port, unsigned device, unsigned index, unsigned id) {
    (void)index;
    if (port > 1 || device != RETRO_DEVICE_JOYPAD) return 0;
    uint8_t s = stick[port];
    int16_t m = 0;
    if (s & 1) m |= 1 << RETRO_DEVICE_ID_JOYPAD_UP;
    if (s & 2) m |= 1 << RETRO_DEVICE_ID_JOYPAD_DOWN;
    if (s & 4) m |= 1 << RETRO_DEVICE_ID_JOYPAD_LEFT;
    if (s & 8) m |= 1 << RETRO_DEVICE_ID_JOYPAD_RIGHT;
    if (s & 16) m |= 1 << RETRO_DEVICE_ID_JOYPAD_B;
    if (port == 0 && (console & SE_RESET)) m |= 1 << RETRO_DEVICE_ID_JOYPAD_START;
    if (port == 0 && (console & SE_SELECT)) m |= 1 << RETRO_DEVICE_ID_JOYPAD_SELECT;
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return m;
    return (m >> id) & 1;
}

static uint32_t *vbuf;
static unsigned vw, vh;
static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch) {
    if (!data) return;
    if (w != vw || h != vh) { free(vbuf); vbuf = malloc((size_t)w * h * 4); vw = w; vh = h; }
    for (unsigned y = 0; y < h; y++) memcpy(vbuf + (size_t)y * w, (const uint8_t *)data + y * pitch, (size_t)w * 4);
}
static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch_cb(const int16_t *d, size_t n) { (void)d; return n; }

static uint8_t *rom;
static size_t romlen;

/* Returns 0, or -1 with the reason on stderr. */
int se_open(const char *core, const char *path, uint32_t seed) {
    void *h = dlopen(core, RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "se: %s\n", dlerror()); return -1; }
#define S(f, n) if (!(*(void **)&c.f = dlsym(h, n))) { fprintf(stderr, "se: no %s in the core\n", n); return -1; }
    S(init, "retro_init") S(deinit, "retro_deinit") S(run, "retro_run") S(reset, "retro_reset")
    S(load_game, "retro_load_game") S(set_env, "retro_set_environment") S(set_video, "retro_set_video_refresh")
    S(set_audio, "retro_set_audio_sample") S(set_audio_batch, "retro_set_audio_sample_batch")
    S(set_poll, "retro_set_input_poll") S(set_state, "retro_set_input_state")
    S(set_port, "retro_set_controller_port_device") S(ser_size, "retro_serialize_size")
    S(ser, "retro_serialize") S(unser, "retro_unserialize") S(mem_data, "retro_get_memory_data")
    S(mem_size, "retro_get_memory_size")
#undef S
    *(void **)&c.seed = dlsym(h, "retro_stellaref_set_seed");
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "se: cannot open %s\n", path); return -1; }
    fseek(f, 0, SEEK_END);
    romlen = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    rom = malloc(romlen);
    if (fread(rom, 1, romlen, f) != romlen) { fclose(f); return -1; }
    fclose(f);
    c.set_env(env_cb);
    c.set_video(video_cb);
    c.set_audio(audio_cb);
    c.set_audio_batch(audio_batch_cb);
    c.set_poll(poll_cb);
    c.set_state(state_cb);
    if (c.seed) c.seed(seed);
    c.init();
    struct retro_game_info gi = { path, rom, romlen, NULL };
    if (!c.load_game(&gi)) { fprintf(stderr, "se: the core refused %s\n", path); return -1; }
    c.set_port(0, RETRO_DEVICE_JOYPAD);
    c.set_port(1, RETRO_DEVICE_JOYPAD);
    return 0;
}

void se_input(int s0, int s1, int con) { stick[0] = (uint8_t)s0; stick[1] = (uint8_t)s1; console = con; }

/* Runs n frames with the inputs held; the picture is the last frame's. */
void se_run(int n) { for (int i = 0; i < n; i++) c.run(); }

const uint32_t *se_frame(int *w, int *h) { *w = (int)vw; *h = (int)vh; return vbuf; }

int se_ram(uint8_t *out, int len) {
    const uint8_t *m = c.mem_data(RETRO_MEMORY_SYSTEM_RAM);
    int n = (int)c.mem_size(RETRO_MEMORY_SYSTEM_RAM);
    if (!m) return 0;
    if (len < n) n = len;
    memcpy(out, m, (size_t)n);
    return n;
}

int se_state_size(void) { return (int)c.ser_size(); }
int se_save(void *buf, int n) { return c.ser(buf, (size_t)n) ? 0 : -1; }
int se_load(const void *buf, int n) { return c.unser(buf, (size_t)n) ? 0 : -1; }
