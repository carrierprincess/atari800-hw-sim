/* mos6581_scenes.h - the register writes the SID tests play, shared by the reSID reference
 * program (mos6581_resid_ref.cc) and the test (mos6581_test.c). Each scene is a list of writes,
 * each at a cycle; a scene runs for its `cycles`. Each cycle: the writes due, then one clock,
 * then the output and a read of OSC3 and ENV3 are recorded. */
#ifndef MOS6581_SCENES_H
#define MOS6581_SCENES_H

#include <stdint.h>

typedef struct { uint32_t cycle; uint8_t addr, value; } sid_write_t;
typedef struct { const char *name; uint32_t cycles; const sid_write_t *w; int n; } sid_scene_t;

#define SCENE(name, cycles, list) { name, cycles, list, (int)(sizeof list / sizeof list[0]) }

/* Waveforms on voice 3, read back on OSC3 and heard with the volume up: triangle, sawtooth,
 * pulse, noise, the four combined waveforms, ring modulation and hard sync from voice 2, and
 * the test bit. */
static const sid_write_t scene_waves[] = {
    { 0, 0x18, 0x0f }, { 0, 0x13, 0x00 }, { 0, 0x14, 0xf0 },      /* volume 15; voice 3 sustain 15 */
    { 0, 0x0e, 0x00 }, { 0, 0x0f, 0x10 },                         /* voice 3 frequency 0x1000 */
    { 0, 0x10, 0x00 }, { 0, 0x11, 0x08 },                         /* pulse width 0x800 */
    { 0, 0x12, 0x11 },                                            /* triangle, gate */
    { 9000, 0x12, 0x21 },                                         /* sawtooth */
    { 18000, 0x12, 0x41 },                                        /* pulse */
    { 27000, 0x10, 0x00 }, { 27000, 0x11, 0x03 },                 /* pulse width 0x300 */
    { 36000, 0x12, 0x81 },                                        /* noise */
    { 45000, 0x12, 0x31 },                                        /* sawtooth + triangle */
    { 54000, 0x12, 0x51 },                                        /* pulse + triangle */
    { 63000, 0x12, 0x61 },                                        /* pulse + sawtooth */
    { 72000, 0x12, 0x71 },                                        /* all three */
    { 81000, 0x07, 0x00 }, { 81000, 0x08, 0x07 },                 /* voice 2 frequency 0x700 */
    { 81000, 0x12, 0x15 },                                        /* triangle, ring modulated by voice 2 */
    { 90000, 0x12, 0x23 },                                        /* sawtooth, synced to voice 2 */
    { 99000, 0x12, 0x89 },                                        /* noise with the test bit */
    { 101000, 0x12, 0x81 },                                       /* test bit off */
    { 106000, 0x12, 0x00 },                                       /* no waveform: the DAC input floats */
};

/* The envelope generator on voice 3 (read back on ENV3): attack, decay to sustain, release,
 * a gate pulse in mid-attack, the ADSR delay bug (a rate written below the counter), and
 * every attack and release rate up to 7. */
static const sid_write_t scene_adsr[] = {
    { 0, 0x18, 0x0f }, { 0, 0x0e, 0x00 }, { 0, 0x0f, 0x20 },      /* voice 3 frequency 0x2000 */
    { 0, 0x13, 0x24 }, { 0, 0x14, 0x86 },                         /* A 2 D 4 S 8 R 6 */
    { 10, 0x12, 0x21 },                                           /* sawtooth, gate */
    { 60000, 0x12, 0x20 },                                        /* gate off: release */
    { 120000, 0x13, 0x55 }, { 120000, 0x14, 0xa3 }, { 120000, 0x12, 0x21 },
    { 125000, 0x12, 0x20 }, { 127000, 0x12, 0x21 },               /* release in mid-attack, again */
    { 150000, 0x13, 0x09 },                                       /* decay rate 9 while decaying */
    { 152000, 0x13, 0x00 },                                       /* then rate 0, below the counter */
    { 200000, 0x12, 0x20 },
    { 200500, 0x14, 0x00 },                                       /* release rate 0 */
    { 230000, 0x13, 0x00 }, { 230000, 0x14, 0xf0 }, { 230000, 0x12, 0x21 },
    { 232000, 0x13, 0x70 }, { 232000, 0x14, 0xf7 }, { 232000, 0x12, 0x20 },
    { 240000, 0x12, 0x21 },
};

/* The filter: three voices through it, low, band and high pass, the cutoff swept and the
 * resonance raised, then one voice past it, and EXT IN switched into the filter. */
static const sid_write_t scene_filter[] = {
    { 0, 0x18, 0x1f },                                            /* low pass, volume 15 */
    { 0, 0x00, 0x00 }, { 0, 0x01, 0x08 }, { 0, 0x05, 0x00 }, { 0, 0x06, 0xf0 }, { 0, 0x04, 0x21 },
    { 0, 0x07, 0x00 }, { 0, 0x08, 0x0b }, { 0, 0x0c, 0x00 }, { 0, 0x0d, 0xf0 }, { 0, 0x09, 0x00 },
    { 0, 0x0a, 0x06 }, { 0, 0x0b, 0x41 },
    { 0, 0x0e, 0x00 }, { 0, 0x0f, 0x30 }, { 0, 0x13, 0x00 }, { 0, 0x14, 0xa0 }, { 0, 0x12, 0x81 },
    { 0, 0x15, 0x00 }, { 0, 0x16, 0x10 }, { 0, 0x17, 0x07 },      /* cutoff 0x080, all three voices */
    { 20000, 0x16, 0x40 }, { 40000, 0x16, 0x80 }, { 60000, 0x16, 0xff }, { 60000, 0x15, 0x07 },
    { 80000, 0x17, 0x87 }, { 80000, 0x16, 0x30 },                 /* resonance 8 */
    { 100000, 0x17, 0xf7 },                                       /* resonance 15 */
    { 120000, 0x18, 0x2f },                                       /* band pass */
    { 140000, 0x18, 0x4f },                                       /* high pass */
    { 160000, 0x18, 0x5f },                                       /* notch */
    { 180000, 0x17, 0x43 }, { 180000, 0x18, 0x9f },               /* voices 1-2 filtered; 3 off */
    { 200000, 0x17, 0x4b },                                       /* EXT IN into the filter too */
    { 220000, 0x16, 0x05 }, { 220000, 0x17, 0xf1 }, { 220000, 0x18, 0x1f },
};

/* The output's DC level: no voice sounding, the volume stepped 0-15 with the filter's modes on
 * and off (on a 6581 the step at each volume change is what samples were played with). */
static const sid_write_t scene_dc[] = {
    { 0, 0x18, 0x00 }, { 4000, 0x18, 0x01 }, { 8000, 0x18, 0x03 }, { 12000, 0x18, 0x07 },
    { 16000, 0x18, 0x0f }, { 20000, 0x18, 0x08 }, { 24000, 0x18, 0x00 }, { 28000, 0x18, 0x1f },
    { 32000, 0x18, 0x10 }, { 36000, 0x18, 0x7f }, { 40000, 0x18, 0x70 }, { 44000, 0x17, 0x07 },
    { 44000, 0x18, 0x1f }, { 48000, 0x18, 0x10 }, { 52000, 0x18, 0x8f }, { 56000, 0x18, 0x0f },
    { 56000, 0x17, 0x00 },
};

static const sid_scene_t sid_scenes[] = {
    SCENE("waves", 110000, scene_waves),
    SCENE("adsr", 260000, scene_adsr),
    SCENE("filter", 240000, scene_filter),
    SCENE("dc", 60000, scene_dc),
};
#define SID_NSCENES ((int)(sizeof sid_scenes / sizeof sid_scenes[0]))

/* A scene's writes one a cycle, as a processor makes them: at[k] is the cycle write k is made
 * in, its own cycle or the one after the write before it. (An 8580 in reSID takes only the last
 * of several writes made in one cycle.) */
static inline void sid_scene_spread(const sid_scene_t *sc, uint32_t *at) {
    for (int k = 0; k < sc->n; k++)
        at[k] = (k && at[k - 1] >= sc->w[k].cycle) ? at[k - 1] + 1 : sc->w[k].cycle;
}

#endif
