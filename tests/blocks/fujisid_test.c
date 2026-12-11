/* fujisid_test.c - the FujiSID board (blocks/fujisid) with a 6581 (blocks/mos6581) in its socket,
 * then with the socket empty, driven only through its edge fingers as the computer's slot drives
 * them, and heard at its LINE ports. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/cart/cart.h"
#include "blocks/fujisid/fujisid.h"
#include "blocks/mos6581/mos6581.h"
#include "blocks/pcm5102a/pcm5102a.h"
#include "blocks/rp2350/fujisid/fw_fujisid.h"
#include "blocks/rp2350/rp2350.h"
#include "blocks/w25q16/w25q16.h"
#include "chips/chip_record.h"
#include "links/atari_cart.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* The computer's slot, as a bare port the test drives. */
static const block_class_t SLOT = { .type = "slot", .title = "Slot" };
#define A cart_addr_fingers
#define D cart_data_fingers
#define US 1000000ull                   /* ps */

static graph_t g;
static block_t host = { .cls = &SLOT };
static port_t slot;

static void run_for(ps_t t) { graph_run(&g, g.now + t); }

/* One access to the cartridge control page ($D5xx): a write of `data`, or a read when it is
 * negative (the byte read, or -1 when nothing drives the bus). An Atari cycle: PHI2 high for
 * about 280 ns. */
static int control(unsigned addr, int data) {
    port_t *p = &slot;
    for (int i = 0; i < 13; i++) p->out[A[i]] = DRV_BIT(((0xD500 | addr) >> i) & 1);
    p->out[CARTP_S4] = p->out[CARTP_S5] = DRV_HI;
    p->out[CARTP_RW] = DRV_BIT(data < 0);
    for (int i = 0; i < 8; i++) p->out[D[i]] = data < 0 ? DRV_Z : DRV_BIT((data >> i) & 1);
    p->out[CARTP_CCTL] = DRV_LO;
    p->out[CARTP_PHI2] = DRV_HI;
    port_exchange(p);
    run_for(280000);
    port_exchange(p);
    int v = 0, driven = 0;
    for (int i = 0; i < 8; i++) {
        if (DRV_STRENGTH(p->in[D[i]]) > S_Z) driven++;
        v |= DRV_LEVEL(p->in[D[i]]) << i;
    }
    p->out[CARTP_PHI2] = DRV_LO;
    port_exchange(p);
    p->out[CARTP_CCTL] = DRV_HI;
    p->out[CARTP_RW] = DRV_HI;
    for (int i = 0; i < 8; i++) p->out[D[i]] = DRV_Z;
    port_exchange(p);
    run_for(280000);
    return data >= 0 ? 0 : driven == 8 ? v : -1;
}

/* A read of the cartridge window $A000-$BFFF (S5 low). */
static int window(unsigned addr) {
    port_t *p = &slot;
    for (int i = 0; i < 13; i++) p->out[A[i]] = DRV_BIT((addr >> i) & 1);
    p->out[CARTP_S5] = DRV_LO;
    p->out[CARTP_RW] = DRV_HI;
    p->out[CARTP_PHI2] = DRV_HI;
    port_exchange(p);
    int v = 0, driven = 0;
    for (int i = 0; i < 8; i++) {
        if (DRV_STRENGTH(p->in[D[i]]) > S_Z) driven++;
        v |= DRV_LEVEL(p->in[D[i]]) << i;
    }
    p->out[CARTP_S5] = DRV_HI;
    p->out[CARTP_PHI2] = DRV_LO;
    port_exchange(p);
    return driven == 8 ? v : -1;
}

/* A LINE port's samples from wr0 on: their count, and their rms about a straight line. The line
 * outputs' coupling capacitors (10 uF into 47k, 0.47 s) are still charging from power-up for the
 * whole of the test, so what they drift by is taken out with the line that fits it best. */
static double line_rms(block_t *fs, int which, uint64_t wr0, uint64_t *n_out) {
    const signal_t *s = fs->ports[which].sig;
    uint64_t n = s->wr - wr0;
    if (n_out) *n_out = n;
    if (n < 2 || n > s->size) return 0;
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (uint64_t i = 0; i < n; i++) {
        double x = (double)i, y = s->buf[(wr0 + i) & (s->size - 1)];
        sx += x; sy += y; sxx += x * x; sxy += x * y;
    }
    double k = ((double)n * sxy - sx * sy) / ((double)n * sxx - sx * sx), c = (sy - k * sx) / (double)n, q = 0;
    for (uint64_t i = 0; i < n; i++) { double d = s->buf[(wr0 + i) & (s->size - 1)] - (c + k * (double)i); q += d * d; }
    return sqrt(q / (double)n);
}

/* A note on voice 1 of a SID (base $00 SID1, $20 SID2), filtered or not, at full volume; then
 * rms of a LINE port over `ms`. */
static double play_on(block_t *fs, unsigned base, int line, bool filtered, double ms, uint64_t *n, double *other) {
    control(base + 0x05, 0x00);         /* attack 0, decay 0 */
    control(base + 0x06, 0xf0);         /* sustain 15, release 0 */
    control(base + 0x00, 0x00);
    control(base + 0x01, 0x10);         /* FREQ $1000: 240 Hz at 985248 Hz */
    control(base + 0x15, 0x00);
    control(base + 0x16, 0x20);         /* cutoff $100 */
    control(base + 0x17, filtered ? 0x01 : 0x00);
    control(base + 0x18, filtered ? 0x1f : 0x0f);
    control(base + 0x04, 0x21);         /* sawtooth, gate */
    run_for(20000 * US);                /* past the coupling's settling: 20 ms */
    uint64_t wr0 = fs->ports[line].sig->wr;
    int line2 = line == FUJISID_PORT_LINE_L ? FUJISID_PORT_LINE_R : FUJISID_PORT_LINE_L;
    uint64_t wr2 = fs->ports[line2].sig->wr;
    run_for((ps_t)(ms * 1000 * US));
    double r = line_rms(fs, line, wr0, n);
    if (other) *other = line_rms(fs, line2, wr2, NULL);
    control(base + 0x04, 0x20);         /* gate off */
    return r;
}
static double play(block_t *fs, bool filtered, double ms, uint64_t *n) {
    return play_on(fs, 0x00, FUJISID_PORT_LINE_L, filtered, ms, n, NULL);
}

/* What the firmware's own SID gives for that note, unfiltered, at a LINE port: its sawtooth is
 * (2048 x 255 >> 7) x 15 x 65536 / 734220 = 5463 of 32768 (litesid.c, reSID 0.16's scale), the
 * DAC's full scale is 2.1 V rms (2.97 V peak), R21/R23 (33k) into R22/R24 (10k) pass 10/33 of it,
 * and R25/R26 (100) into R27/R28 (47k) the rest; a sawtooth's rms is its peak / sqrt 3. */
static double emulated_saw_rms(void) {
    double peak = 5463.0 / 32768.0 * PCM5102A_FULL_SCALE_V * (10e3 / 33e3) * (47e3 / 47.1e3);
    return peak / sqrt(3.0);
}

int main(void) {
    graph_init(&g);
    port_init_wires(&slot, &host, "CARTRIDGE", CART_FAMILY, CART_PINS);
    host.ports = &slot;
    host.nports = 1;
    block_t *fs = fujisid_create();
    block_t *sid = mos6581_create();
    CHECK(fs && sid);
    graph_add(&g, &host);
    graph_add(&g, fs);
    graph_add(&g, sid);
    CHECK(graph_link(&g, &slot, block_port(fs, "EDGE")) != NULL);
    CHECK(graph_link(&g, block_port(fs, "U3"), block_port(sid, "PINS")) != NULL);

    /* the firmware in U2, as a chip record */
    uint8_t layout[64];
    size_t ln = fujisid_flash_layout(layout, sizeof layout), rl = 0;
    uint8_t *rec = chip_record_make(NULL, "W25Q128JV", "fujisid", NULL, layout, (uint32_t)ln, NULL, 0, 0, false, &rl);
    CHECK(rec && w25q16_seat_record(fujisid_flash(fs), rec, rl) == NULL);
    free(rec);

    /* the computer off: nothing runs */
    fujisid_rails_t r;
    fujisid_rails(fs, &r);
    CHECK(r.vsys == 0 && r.v12 == 0 && r.v33 == 0 && r.sid_vdd == 0);
    CHECK(fabs(r.cap1 - 470e-12) < 1e-15 && fabs(r.cap2 - 470e-12) < 1e-15);

    /* on: the rails come up, U1 boots from U2 */
    for (int i = 0; i < 13; i++) slot.out[A[i]] = DRV_LO;
    slot.out[CARTP_VCC] = DRIVE(S_SUPPLY, 1);
    slot.out[CARTP_GND] = DRIVE(S_SUPPLY, 0);
    slot.out[CARTP_CCTL] = slot.out[CARTP_S4] = slot.out[CARTP_S5] = slot.out[CARTP_RW] = DRV_HI;
    slot.out[CARTP_PHI2] = DRV_LO;
    port_exchange(&slot);
    /* VREF (R16/R17 and C22, 50 ms) settles before anything is listened to */
    run_for(300000 * US);
    fujisid_rails(fs, &r);
    printf("  rails: VSYS %.2f V, +12V %.2f V, +9V %.2f V, +3V3 %.2f V, SID VDD %.2f V (J5 12V); J6 470p: %.0f pF, %.0f pF\n",
           r.vsys, r.v12, r.v9, r.v33, r.sid_vdd, r.cap1 * 1e12, r.cap2 * 1e12);
    CHECK(fabs(r.vref - 2.35) < 0.01);
    CHECK(fabs(r.v12 - 12.06) < 0.01 && fabs(r.v9 - 9.0) < 1e-9 && fabs(r.v33 - 3.3) < 1e-9 && fabs(r.sid_vdd - 12.06) < 0.01);
    fujisid_state_t st;
    fujisid_state(fujisid_rp(fs), &st);
    CHECK(st.running && st.cart5v);

    /* the SID's clock: one AUDIO OUT sample a cycle at 985248 Hz */
    uint64_t wr0 = fs->ports[FUJISID_PORT_LINE_L].sig->wr, n = 0;
    run_for(10000 * US);
    line_rms(fs, FUJISID_PORT_LINE_L, wr0, &n);
    double rate = fs->ports[FUJISID_PORT_LINE_L].sig->rate;
    printf("  LINE L: %llu samples in 10 ms, rate %.1f Hz\n", (unsigned long long)n, rate);
    CHECK(n >= 9850 && n <= 9854 && fabs(rate - 985248.0) < 1.0);

    /* the map: the SIDs read $33, $D541 and above are not answered */
    CHECK(control(0x00, -1) == 0x33 && control(0x3f, -1) == 0x33);
    CHECK(control(0x41, -1) == -1 && control(0x80, -1) == -1);

    /* a note through the socketed 6581, heard on LINE L; LINE R is silent */
    uint64_t rn = fs->ports[FUJISID_PORT_LINE_R].sig->wr;
    double loud = play(fs, false, 50, &n);
    double right = line_rms(fs, FUJISID_PORT_LINE_R, rn, NULL);
    fujisid_state(fujisid_rp(fs), &st);
    printf("  6581 on 12 V, sawtooth at full volume: LINE L %.3f V rms over %llu samples; LINE R %.4f V rms; %u SID writes\n",
           loud, (unsigned long long)n, right, st.sid_writes);
    /* the 6581 data sheet: 0.25 to 1.2 Vpp on AUDIO OUT for one voice; a sawtooth's rms is
     * Vpp / (2 sqrt 3), and the board passes 10k/15k of it to LINE L (into 47k through 100) */
    double per_vpp = (10e3 / 15e3) * (47e3 / 47.1e3) / (2 * sqrt(3.0));
    CHECK(loud > 0.25 * per_vpp && loud < 1.2 * per_vpp);
    CHECK(right < 0.01 && st.sid_writes >= 9 && st.dropped == 0);

    /* OSC3 through $D540: the chip's oscillator 3, fetched on the SID's bus */
    control(0x0e, 0x00); control(0x0f, 0x40); control(0x12, 0x20);     /* voice 3: sawtooth */
    control(0x40, 0x1b);
    int o1 = control(0x40, -1);
    run_for(1000 * US);
    int o2 = control(0x40, -1);
    printf("  OSC3 through $D540: $%02X, then $%02X 1 ms later\n", o1 & 0xff, o2 & 0xff);
    CHECK(o1 >= 0 && o2 >= 0 && o1 != o2);
    control(0x12, 0x00);

    /* the socket probe found the 6581; the DAC (U5) has locked to the firmware's I2S */
    block_t *u5 = fs->cls->child(fs, 2, NULL);
    pcm5102a_state_t ds;
    pcm5102a_state(u5, &ds);
    fujisid_state(fujisid_rp(fs), &st);
    printf("  socket probe: %s; DAC %s at %.1f Hz after %u frames, mute step %d\n", st.sid1_present == 1 ? "a SID" :
           st.sid1_present == 0 ? "empty" : "not done", ds.locked ? "locked" : "not locked", ds.fs, ds.frames, ds.mute_steps);
    CHECK(st.sid1_present == 1 && ds.powered && ds.locked && fabs(ds.fs - 44100.0) < 1.0 && ds.mute_steps == 0);

    /* SID2, the firmware's own, on LINE R; LINE L stays SID1's (its DAC word 0) */
    double left_quiet = 0;
    double sid2 = play_on(fs, 0x20, FUJISID_PORT_LINE_R, false, 50, NULL, &left_quiet);
    fujisid_state(fujisid_rp(fs), &st);
    printf("  SID2 sawtooth at full volume: LINE R %.4f V rms (expected %.4f), LINE L %.4f V rms, left word %d\n",
           sid2, emulated_saw_rms(), left_quiet, st.dac[0]);
    CHECK(fabs(sid2 / emulated_saw_rms() - 1.0) < 0.1 && left_quiet < 0.005 && st.dac[0] == 0);
    /* SID2's OSC3 through $D540, from the emulation */
    control(0x2e, 0x00); control(0x2f, 0x40); control(0x32, 0x20);     /* SID2 voice 3: sawtooth */
    control(0x40, 0x3b);
    o1 = control(0x40, -1);
    run_for(1000 * US);
    o2 = control(0x40, -1);
    printf("  SID2's OSC3 through $D540: $%02X, then $%02X 1 ms later\n", o1 & 0xff, o2 & 0xff);
    CHECK(o1 >= 0 && o2 >= 0 && o1 != o2);
    control(0x32, 0x00);
    /* $D541 holding the SIDs in reset: XSMT low, the DAC ramps down, LINE R silent */
    control(0x24, 0x21);                /* SID2 sounding again */
    control(0x41, 0x00);                /* reset (no bits set: even parity) */
    run_for(200000 * US);               /* C27 (33k x 1 uF) settling from the step: 200 ms */
    uint64_t rr0 = fs->ports[FUJISID_PORT_LINE_R].sig->wr;
    run_for(50000 * US);
    double held = line_rms(fs, FUJISID_PORT_LINE_R, rr0, NULL);
    pcm5102a_state(u5, &ds);
    printf("  $D541 reset: LINE R %.4f V rms, DAC mute step %d\n", held, ds.mute_steps);
    CHECK(held < 0.002 && ds.mute_steps == 104);
    control(0x41, 0x84);                /* running again: bit 2 and the parity bit */
    run_for(1000 * US);
    fujisid_state(fujisid_rp(fs), &st);
    CHECK(st.sid1_present == 1 && st.config == 0x04);

    /* J6 on the 8580's side: 22 nF on a 6581 moves its filter */
    double f470 = play(fs, true, 50, NULL);
    CHECK(fs->cls->set(fs, "J6", "22n") == NULL);
    fujisid_rails(fs, &r);
    double f22n = play(fs, true, 50, NULL);
    CHECK(fs->cls->set(fs, "J6", "none") == NULL);
    double fnone = play(fs, true, 50, NULL);
    printf("  low pass at $100: 470 pF %.3f V rms, 22 nF (%.0f nF on the pins) %.3f V rms, no shunts %.3f V rms\n",
           f470, r.cap1 * 1e9, f22n, fnone);
    CHECK(fabs(r.cap1 - 22e-9) < 1e-12 && fabs(f470 - f22n) > 0.02 && fabs(f470 - fnone) > 0.02);
    CHECK(fs->cls->set(fs, "J6", "1-2") == NULL && fs->cls->set(fs, "J6", "1-6") != NULL);
    CHECK(fs->cls->set(fs, "J6", "470p") == NULL);

    /* J5: 9 V on a 6581 plays weaker; none is silent */
    CHECK(fs->cls->set(fs, "J5", "9V") == NULL);
    run_for(20000 * US);                /* the chip takes a new supply once it has held 10 ms */
    double nine = play(fs, false, 50, NULL);
    CHECK(fs->cls->set(fs, "J5", "none") == NULL);
    run_for(1000000 * US);              /* C23 (15k x 10 uF) settling from the chip's DC going: 1 s */
    double none = play(fs, false, 50, &n);
    printf("  J5 9V: %.3f V rms (12V: %.3f); none: %.4f V rms over %llu samples\n", nine, loud, none, (unsigned long long)n);
    /* 9 V changes what the 6581's analog stages do (its NMOS resistors' Vdd - Vth): it is not the
     * 12 V sound. none: no output at all */
    CHECK(fabs(nine - loud) > 0.01 && nine > 0.01 && (n == 0 || none < 0.01));
    CHECK(fs->cls->set(fs, "J5", "12V") == NULL);

    /* the socket emptied, then the SIDs reset: the probe reads nothing, and SID1's twin plays on
     * the DAC's left channel, heard on LINE L */
    graph_unlink(&g, block_port(fs, "U3"));
    run_for(1000000 * US);              /* C23 (15k x 10 uF) settling from the chip's DC: 1 s */
    control(0x41, 0x00);
    control(0x41, 0x84);
    run_for(1000 * US);
    fujisid_state(fujisid_rp(fs), &st);
    double twin = play(fs, false, 50, NULL);
    printf("  socket empty: probe %s; SID1 sawtooth on LINE L %.4f V rms (expected %.4f)\n",
           st.sid1_present == 0 ? "empty" : st.sid1_present == 1 ? "a SID" : "not done", twin, emulated_saw_rms());
    CHECK(st.sid1_present == 0 && fabs(twin / emulated_saw_rms() - 1.0) < 0.1);

    /* a cartridge in the pass-through slot answers its window through FujiSID */
    char msg[64];
    block_t *cart = CART_BLOCK.create();
    static uint8_t rom[8192];
    for (unsigned i = 0; i < sizeof rom; i++) rom[i] = (uint8_t)(i * 13 + 5);
    CHECK(cart && cart_set_rom(cart, rom, sizeof rom, "pass"));
    graph_add(&g, cart);
    CHECK(graph_link(&g, block_port(fs, "SLOT"), block_port(cart, "EDGE")) != NULL);
    run_for(100 * US);
    CHECK(window(0x0123) == rom[0x0123] && window(0x1fff) == rom[0x1fff]);
    CHECK(DRV_LEVEL(slot.in[CARTP_RD5]) == 1);
    (void)msg;

    /* the computer's 5 V gone: the SID's bus let go, no sound */
    slot.out[CARTP_VCC] = DRV_Z;
    port_exchange(&slot);
    run_for(1000 * US);
    fujisid_state(fujisid_rp(fs), &st);
    fujisid_rails(fs, &r);
    CHECK(!st.running && r.vsys == 0 && r.sid_vdd == 0);

    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
