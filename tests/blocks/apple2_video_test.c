/* apple2_video_test.c - the Apple II Plus main board's own jacks: composite video into a set
 * through a cable, the speaker lead, and the game socket's annunciators. Pulling the video cable
 * leaves the set with nothing to lock to. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/apple2/apple2.h"
#include "blocks/monitor/monitor.h"
#include "apple2_test_roms.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void run(block_t *a2, block_t *tv, int frames) {
    for (int f = 0; f < frames; f++) {
        apple2_run(a2, APPLE2_FRAME_CYCLES);
        if (!monitor_run(tv, 0, 0)) monitor_run_dead(tv, APPLE2_FRAME_CYCLES / APPLE2_CPU_HZ);
    }
}

static void type(block_t *a2, block_t *tv, const char *s) {
    for (; *s; s++) {
        apple2_type_char(a2, *s);
        for (int i = 0; i < 30 && !apple2_keys_idle(a2); i++) run(a2, tv, 1);
        run(a2, tv, 2);
    }
}

static bool locked(block_t *tv) { return monitor_tv(tv)->h_locked && monitor_tv(tv)->v_locked; }

int main(void) {
    graph_t g;
    graph_init(&g);
    block_t *a2 = APPLE2_BLOCK.create(), *tv = monitor_create(TV_STD_NTSC);
    a2_test_board_roms(a2);
    graph_add(&g, a2);
    graph_add(&g, tv);
    monitor_tv(tv)->input = TV_IN_MONITOR;
    port_t *vout = block_port(a2, "VIDEO OUT"), *vin = block_port(tv, "VIDEO IN");
    CHECK(vout && vout->kind == PORT_SIGNAL && vout->dir == PORT_OUT && !strcmp(vout->family, VIDEO_COMPOSITE_FAMILY));
    CHECK(link_refusal(vout, block_port(tv, "ANTENNA")) != NULL);

    /* no cable: nothing to lock to */
    run(a2, tv, 120);
    CHECK(!locked(tv));

    /* cabled: the set locks; the text screen has no color burst, so the killer keeps color off */
    CHECK(graph_link(&g, vout, vin) != NULL);
    char why[200];
    CHECK(graph_audit(&g, why, sizeof why) == 0);
    run(a2, tv, 150);
    printf("text: h %s, v %s, color %s, %.0f Hz lines, %.2f Hz fields\n", monitor_tv(tv)->h_locked ? "locked" : "free",
           monitor_tv(tv)->v_locked ? "locked" : "free", monitor_tv(tv)->color_on ? "on" : "off",
           monitor_tv(tv)->h_freq, monitor_tv(tv)->v_freq);
    CHECK(locked(tv) && !monitor_tv(tv)->color_on);
    /* a text screen shows light and dark on the set */
    const uint32_t *px = monitor_image(tv);
    int lit = 0;
    for (int i = 0; i < TV_W * monitor_rows(tv); i++) lit += (px[i] & 0xFF) > 0x80;
    printf("text: %d lit pixels\n", lit);
    if (getenv("APPLE2_SHOT_TEXT")) {
        FILE *f = fopen(getenv("APPLE2_SHOT_TEXT"), "wb");
        if (f) { fwrite(monitor_image(tv), 4, (size_t)TV_W * monitor_rows(tv), f); fclose(f); }
    }
    CHECK(lit > 100);

    /* low resolution graphics: the burst comes on and so does the set's color */
    type(a2, tv, "GR\nCOLOR=13\nFOR I=0 TO 39:VLIN 0,39 AT I:NEXT\n");
    run(a2, tv, 120);
    printf("graphics: color %s, burst %.1f IRE\n", monitor_tv(tv)->color_on ? "on" : "off", monitor_tv(tv)->burst_ire);
    CHECK(locked(tv) && monitor_tv(tv)->color_on);
    if (getenv("APPLE2_SHOT_GR")) {
        FILE *f = fopen(getenv("APPLE2_SHOT_GR"), "wb");
        if (f) { fwrite(monitor_image(tv), 4, (size_t)TV_W * monitor_rows(tv), f); fclose(f); }
    }

    /* the cable pulled: the set loses the picture */
    graph_unlink(&g, vin);
    CHECK(graph_audit(&g, why, sizeof why) == 0);
    run(a2, tv, 120);
    CHECK(!locked(tv) && !vin->src);

    /* the speaker lead carries the bell's clicks */
    port_t *spk = block_port(a2, "SPEAKER");
    CHECK(spk && spk->kind == PORT_SIGNAL && !strcmp(spk->family, AUDIO_FAMILY));
    uint32_t clicks = apple2_speaker_clicks(a2);
    uint64_t from = spk->sig->wr;
    type(a2, tv, "\a\n");
    int changes = 0;
    for (uint64_t i = from + 1; i < spk->sig->wr; i++)
        changes += spk->sig->buf[i & (spk->sig->size - 1)] != spk->sig->buf[(i - 1) & (spk->sig->size - 1)];
    printf("bell: %u clicks, %d level changes on the speaker lead\n", apple2_speaker_clicks(a2) - clicks, changes);
    CHECK(changes > 50);

    /* the game socket: AN0 follows $C059/$C058 */
    port_t *game = block_port(a2, "GAME I/O");
    CHECK(DRV_LEVEL(game->out[A2GAME_AN0]) == 0);
    type(a2, tv, "POKE 49241,0\n");
    CHECK(DRV_LEVEL(game->out[A2GAME_AN0]) == 1 && DRV_STRENGTH(game->out[A2GAME_5V]) == S_SUPPLY);

    /* the RAM fitted is the board's own parameter: Applesoft finds the top of 16K */
    block_t *small = APPLE2_BLOCK.create();
    a2_test_board_roms(small);
    CHECK(apple2_set_ram_kb(small, 16) && !apple2_set_ram_kb(small, 24));
    char msg[160];
    static const uint8_t short_image[16];
    CHECK(!apple2_set_rom(small, short_image, sizeof short_image, msg, sizeof msg));       /* not 12K: refused */
    CHECK(!apple2_set_chargen(small, short_image, sizeof short_image, msg, sizeof msg));
    apple2_power_on(small);
    graph_add(&g, small);
    graph_unlink(&g, vin);
    CHECK(graph_link(&g, block_port(small, "VIDEO OUT"), vin) != NULL);
    run(small, tv, 120);
    type(small, tv, "PRINT PEEK(116)\n");
    run(small, tv, 30);
    char row[41];
    bool found = false;
    for (int r = 0; r < 24; r++) { apple2_text_row(small, r, row); if (!strncmp(row, "64 ", 3)) found = true; if (row[0] != 32) printf("  | %s\n", row); }
    CHECK(found);
    graph_remove(&g, small);
    APPLE2_BLOCK.destroy(small);

    /* a board with empty system ROM sockets: the 6502 runs on whatever floats on the bus, and
     * no BASIC comes up; with an empty character generator socket every dot of the text is lit */
    block_t *bare = APPLE2_BLOCK.create();
    graph_add(&g, bare);
    for (int f = 0; f < 120; f++) apple2_run(bare, APPLE2_FRAME_CYCLES);
    bool title = false;
    for (int r = 0; r < 24; r++) { apple2_text_row(bare, r, row); if (strstr(row, "APPLE ][")) title = true; }
    CHECK(!title);
    graph_remove(&g, bare);
    APPLE2_BLOCK.destroy(bare);

    graph_remove(&g, tv);
    graph_remove(&g, a2);
    tv->cls->destroy(tv);
    APPLE2_BLOCK.destroy(a2);
    printf(fails ? "%d checks failed\n" : "Apple II Plus jacks: all checks passed\n", fails);
    return fails != 0;
}
