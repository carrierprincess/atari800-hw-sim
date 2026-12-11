// mos6581_resid_ref.cc - plays a scene of mos6581_scenes.h on reSID itself and writes, for each
// cycle, reSID's 16-bit filter output (the external filter switched off) and OSC3 and ENV3 as
// read after the cycle: 4 bytes a cycle (int16 little-endian, then the two bytes).
//
// reSID (Dag Lem and others, GPL v2 or later) is not in this repository: tests/mos6581_resid.sh
// builds it from a checkout (RESID_DIR) next to this program.
//
//   mos6581_resid_ref 6581|8580 <scene> [spread] > out.bin
//
// With "spread" the scene's writes are made one a cycle (sid_scene_spread).
//
// Set up as the block has the chip: EXT IN part of the circuit (voice mask 0x0f) and at rest
// (input(0) after the model is chosen, as reSID's constructor does for a 6581 only), single
// cycle clocking (SAMPLE_FAST, which also pipelines the 8580's writes by a cycle).
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "sid.h"

extern "C" {
#include "mos6581_scenes.h"
}

int main(int argc, char **argv) {
    if (argc != 3 && !(argc == 4 && !strcmp(argv[3], "spread"))) {
        fprintf(stderr, "usage: mos6581_resid_ref 6581|8580 scene [spread]\n");
        return 2;
    }
    const sid_scene_t *sc = nullptr;
    for (int i = 0; i < SID_NSCENES; i++)
        if (!strcmp(sid_scenes[i].name, argv[2])) sc = &sid_scenes[i];
    if (!sc) { fprintf(stderr, "no scene %s\n", argv[2]); return 2; }
    srand(1);                       // reSID fills its noise table with rand() as the SID is made
    reSID::SID *sid = new reSID::SID();
    sid->set_chip_model(strcmp(argv[1], "8580") ? reSID::MOS6581 : reSID::MOS8580);
    sid->set_voice_mask(0x0f);
    sid->input(0);
    sid->enable_external_filter(false);
    uint32_t *at = (uint32_t *)malloc(sizeof(uint32_t) * (sc->n + 1));
    if (argc == 4) sid_scene_spread(sc, at);
    else for (int k = 0; k < sc->n; k++) at[k] = sc->w[k].cycle;
    int k = 0;
    for (uint32_t cyc = 0; cyc < sc->cycles; cyc++) {
        while (k < sc->n && at[k] == cyc) { sid->write(sc->w[k].addr, sc->w[k].value); k++; }
        sid->clock();
        int out = sid->output();
        unsigned char rec[4] = { (unsigned char)(out & 0xff), (unsigned char)((out >> 8) & 0xff),
                                 (unsigned char)sid->read(0x1b), (unsigned char)sid->read(0x1c) };
        fwrite(rec, 1, 4, stdout);
    }
    return 0;
}
