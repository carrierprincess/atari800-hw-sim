/* gnss_test.c - the L76KB-A58 GNSS module under a sky, through an active antenna on its lead.
 *
 * There is no board block for this yet, so the test plays the board with a small block of its
 * own ("test board"), wired as FujiMesh wires the module:
 *   - its "U3" port is the module's footprint: it grounds the GND pads, puts a supply on VCC and
 *     on V_BCKP, idles RXD high (or sends commands on it) and reads TXD, 1PPS and VDD_RF;
 *   - its "U3 RF" port is pad 11's copper and its "J4" port the U.FL jack: RF_IN is linked to
 *     "U3 RF" and the antenna's lead to "J4", both with rf_link_attach, and the board carries the
 *     sky's signal between them as the trace does. VDD_RF reaches the jack's center through
 *     10 ohm and 47 nH (DC passes as a strong drive), and the shield is ground;
 *   - it decodes the UART bits on TXD into lines, and times the 1PPS edges.
 *
 * Checks: no fix at first, then a fix at the sky's place after the cold start's 30 s, valid
 * checksums, 1PPS once fixed; a hot start from V_BCKP; the faults (lead unplugged, antenna
 * unpowered, VCC off); "fix time" fast; PCAS01 and PCAS02. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/gnss_antenna/gnss_antenna.h"
#include "blocks/l76k/l76k.h"
#include "blocks/sky/sky.h"
#include "links/chip_pins.h"
#include "links/rf_coax.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

#define S(x)  ((ps_t)((x) * 1e12))
#define MS(x) ((ps_t)((x) * 1e9))

enum { GND1 = 1, TXD = 2, RXD = 3, PPS = 4, VBCKP = 6, VCC = 8, GND2 = 10, GND3 = 12, VDDRF = 14 };

#define LAT  47.6205
#define LON -122.3493

/* ------------------------------------------------------------------------ */
/* The test board                                                            */
/* ------------------------------------------------------------------------ */

#define MAX_LINES 6000
#define MAX_PPS   200

typedef struct { ps_t t; char s[100]; } line_t;

typedef struct {
    block_t  blk;
    port_t   ports[3];                  /* U3, U3 RF, J4 */
    rf_end_t pad, jack;
    ps_t     step;
    bool     vcc, bckp, bias;           /* the regulator on, the backup supply, the feed fitted */
    /* receiving TXD */
    uint32_t baud;
    int      rx_bit;
    ps_t     rx_start;
    uint8_t  rx_byte;
    char     cur[100];
    int      ncur;
    line_t  *lines;
    int      nlines;
    drive_t  last_txd;
    int      txd_changes;
    /* sending on RXD */
    char     out[128];
    int      nout, sent, tx_bit;
    ps_t     tx_start;
    /* 1PPS */
    bool     pps_was;
    ps_t     rise[MAX_PPS], fall[MAX_PPS];
    int      nrise, nfall;
    drive_t  vddrf;
} tb_t;

static tb_t *tb_self(const block_t *b) { return b->self; }

static void tb_line(tb_t *t, ps_t now) {
    if (t->nlines < MAX_LINES) {
        t->lines[t->nlines].t = now;
        memcpy(t->lines[t->nlines].s, t->cur, (size_t)t->ncur);
        t->lines[t->nlines].s[t->ncur] = 0;
        t->nlines++;
    }
    t->ncur = 0;
}

static void tb_char(tb_t *t, uint8_t c, ps_t now) {
    if (c == '\r') return;
    if (c == '\n') { tb_line(t, now); return; }
    if (t->ncur < (int)sizeof t->cur - 1) t->cur[t->ncur++] = (char)c;
}

static ps_t half_bits(uint32_t baud, int n) { return (ps_t)n * 1000000000000ull / (2ull * baud); }

static ps_t tb_step(block_t *b) {
    tb_t *t = tb_self(b);
    ps_t now = b->now;
    port_t *u = &t->ports[0], *pad = &t->ports[1], *j = &t->ports[2];

    /* what the module drives */
    drive_t txd = u->in[TXD];
    if (txd != t->last_txd) { t->txd_changes++; t->last_txd = txd; }
    bool low = DRV_STRENGTH(txd) > S_Z && !DRV_LEVEL(txd);
    if (t->rx_bit < 0) {
        if (low) { t->rx_bit = 0; t->rx_start = now; t->rx_byte = 0; }
    } else if (now >= t->rx_start + half_bits(t->baud, 2 * t->rx_bit + 1)) {
        int k = t->rx_bit++;
        if (k == 0 && !low) t->rx_bit = -1;
        else if (k >= 1 && k <= 8 && !low) t->rx_byte |= (uint8_t)(1u << (k - 1));
        else if (k == 9) {
            if (!low) tb_char(t, t->rx_byte, now);
            t->rx_bit = -1;
        }
    }
    bool pps = DRV_STRENGTH(u->in[PPS]) > S_Z && DRV_LEVEL(u->in[PPS]);
    if (pps && !t->pps_was && t->nrise < MAX_PPS) t->rise[t->nrise++] = now;
    if (!pps && t->pps_was && t->nfall < MAX_PPS) t->fall[t->nfall++] = now;
    t->pps_was = pps;
    t->vddrf = u->in[VDDRF];

    /* what the board drives on the footprint */
    for (int k = 1; k <= u->npins; k++) u->out[k] = DRV_Z;
    u->out[GND1] = u->out[GND2] = u->out[GND3] = DRIVE(S_SUPPLY, 0);
    u->out[VCC] = t->vcc ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    u->out[VBCKP] = t->bckp ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    bool rxd = true;
    if (t->sent < t->nout) {
        if (t->tx_bit < 0) { t->tx_bit = 0; t->tx_start = now; }
        int k = (int)((now - t->tx_start) * t->baud / 1000000000000ull);
        if (k >= 10) { t->sent++; t->tx_bit = -1; }
        else rxd = k == 0 ? false : k == 9 ? true : (t->out[t->sent] >> (k - 1)) & 1;
    }
    u->out[RXD] = DRV_BIT(rxd);

    /* the antenna feed and the RF trace from pad 11 to the jack */
    bool dc = t->bias && DRV_STRENGTH(t->vddrf) >= S_STRONG && DRV_LEVEL(t->vddrf);
    j->out[RF_CENTER] = pad->out[RF_CENTER] = dc ? DRV_HI : DRV_Z;
    j->out[RF_SHIELD] = pad->out[RF_SHIELD] = DRIVE(S_SUPPLY, 0);
    t->pad.sky_tx = t->jack.sky_rx;
    return now + t->step;
}

static void tb_plugged(block_t *b, port_t *p) {
    (void)b;
    if (p->media) rf_unplugged(p);
}

static const block_class_t TB_BLOCK = { .type = "test-board", .title = "test board", .step = tb_step, .plugged = tb_plugged };

static block_t *tb_create(void) {
    tb_t *t = calloc(1, sizeof *t);
    t->lines = calloc(MAX_LINES, sizeof *t->lines);
    t->blk.cls = &TB_BLOCK;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "test board");
    port_init_wires(&t->ports[0], &t->blk, "U3", "pins-l76kb-a58", L76K_NPADS);
    rf_port_init(&t->ports[1], &t->blk, "U3 RF", RF_GNSS_FAMILY, &t->pad);
    rf_port_init(&t->ports[2], &t->blk, "J4", RF_GNSS_FAMILY, &t->jack);
    t->blk.ports = t->ports;
    t->blk.nports = 3;
    t->step = MS(0.01);
    t->vcc = t->bckp = t->bias = true;
    t->baud = 9600;
    t->rx_bit = -1;
    t->tx_bit = -1;
    return &t->blk;
}

static void tb_destroy(block_t *b) {
    tb_t *t = tb_self(b);
    for (int i = 0; i < 3; i++) port_free(&t->ports[i]);
    free(t->lines);
    free(t);
}

/* Sends a command with its checksum on RXD. */
static void tb_send(tb_t *t, const char *body) {
    uint8_t cs = 0;
    for (const char *c = body; *c; c++) cs ^= (uint8_t)*c;
    t->nout = snprintf(t->out, sizeof t->out, "$%s*%02X\r\n", body, cs);
    t->sent = 0;
    t->tx_bit = -1;
}

/* ------------------------------------------------------------------------ */
/* NMEA                                                                      */
/* ------------------------------------------------------------------------ */

static bool checksum_ok(const char *s) {
    const char *star = strchr(s, '*');
    if (s[0] != '$' || !star || strlen(star) != 3) return false;
    uint8_t cs = 0;
    for (const char *c = s + 1; c < star; c++) cs ^= (uint8_t)*c;
    return (unsigned)strtoul(star + 1, NULL, 16) == cs;
}

/* Field n (0 is the address) of a sentence, without its checksum. */
static void field(const char *s, int n, char *out, size_t len) {
    const char *p = s;
    for (int i = 0; i < n && p; i++) { p = strchr(p, ','); if (p) p++; }
    size_t k = 0;
    if (p) while (p[k] && p[k] != ',' && p[k] != '*' && k + 1 < len) { out[k] = p[k]; k++; }
    out[k] = 0;
}

static int gga_quality(const char *s) { char f[24]; field(s, 6, f, sizeof f); return atoi(f); }

static double nmea_deg(const char *v, const char *hemi, int dw) {
    char d[4] = { 0 };
    memcpy(d, v, (size_t)dw);
    double x = atof(d) + atof(v + dw) / 60.0;
    return *hemi == 'S' || *hemi == 'W' ? -x : x;
}

static bool is(const line_t *l, const char *type) { return strlen(l->s) > 6 && !strncmp(l->s + 3, type, 3); }

/* ------------------------------------------------------------------------ */
/* The bench                                                                 */
/* ------------------------------------------------------------------------ */

typedef struct {
    graph_t g;
    block_t *sky, *ant, *gps, *tb;
} bench_t;

static void bench_build(bench_t *b, bool lead) {
    graph_init(&b->g);
    b->sky = sky_create();
    b->ant = gnss_antenna_create();
    b->gps = l76k_create();
    b->tb = tb_create();
    CHECK(block_set(b->sky, "lat", "47.6205") == NULL);
    CHECK(block_set(b->sky, "lon", "-122.3493") == NULL);
    CHECK(block_set(b->sky, "alt", "56") == NULL);
    CHECK(block_set(b->sky, "utc", "2026-12-11T18:30:00Z") == NULL);
    CHECK(block_set(b->sky, "utc", "2026-02-30T00:00:00Z") != NULL);
    CHECK(block_set(b->ant, "lead", "3") == NULL);
    CHECK(block_set(b->gps, "fix time", "datasheet") == NULL);
    CHECK(block_set(b->gps, "fix time", "soon") != NULL);
    graph_add(&b->g, b->sky);
    graph_add(&b->g, b->ant);
    graph_add(&b->g, b->gps);
    graph_add(&b->g, b->tb);
    link_t *l = graph_link(&b->g, block_port(b->sky, "SKY1"), block_port(b->ant, "SKY"));
    CHECK(l && rf_link_attach(l));
    if (lead) {
        l = graph_link(&b->g, block_port(b->ant, "COAX"), block_port(b->tb, "J4"));
        CHECK(l && rf_link_attach(l));
    }
    l = graph_link(&b->g, block_port(b->tb, "U3 RF"), block_port(b->gps, "RF_IN"));
    CHECK(l && rf_link_attach(l));
    CHECK(graph_link(&b->g, block_port(b->tb, "U3"), block_port(b->gps, "PINS")) != NULL);
    /* a lead does not go into a sky port, nor the sky into a receiver */
    CHECK(link_refusal(block_port(b->ant, "COAX"), block_port(b->sky, "SKY2")) != NULL);
    char why[160];
    CHECK(graph_audit(&b->g, why, sizeof why) == 0);
}

static void bench_free(bench_t *b) {
    graph_remove(&b->g, b->tb);
    graph_remove(&b->g, b->gps);
    graph_remove(&b->g, b->ant);
    graph_remove(&b->g, b->sky);
    tb_destroy(b->tb);
    b->gps->cls->destroy(b->gps);
    b->ant->cls->destroy(b->ant);
    b->sky->cls->destroy(b->sky);
}

static tb_t *TB(bench_t *b) { return tb_self(b->tb); }

/* The first GGA at or after `from` with a fix, or -1. */
static int first_fix(const tb_t *t, ps_t from) {
    for (int i = 0; i < t->nlines; i++)
        if (t->lines[i].t >= from && is(&t->lines[i], "GGA") && gga_quality(t->lines[i].s) == 1) return i;
    return -1;
}

static int count_type(const tb_t *t, const char *type, ps_t from, ps_t to) {
    int n = 0;
    for (int i = 0; i < t->nlines; i++)
        if (t->lines[i].t >= from && t->lines[i].t < to && is(&t->lines[i], type)) n++;
    return n;
}

static int bad_checksums(const tb_t *t, ps_t from) {
    int n = 0;
    for (int i = 0; i < t->nlines; i++)
        if (t->lines[i].t >= from && !checksum_ok(t->lines[i].s)) { n++; if (n == 1) printf("  bad: %s\n", t->lines[i].s); }
    return n;
}

/* ------------------------------------------------------------------------ */
/* Tests                                                                     */
/* ------------------------------------------------------------------------ */

static void cold_start_then_hot(void) {
    bench_t b;
    bench_build(&b, true);
    tb_t *t = TB(&b);

    graph_run(&b.g, S(35));
    printf("cold start: %d lines in 35 s\n", t->nlines);
    for (int i = 0; i < t->nlines && i < 11; i++) printf("  %.3f %s\n", t->lines[i].t / 1e12, t->lines[i].s);
    CHECK(t->nlines > 200);
    CHECK(bad_checksums(t, 0) == 0);
    CHECK(gnss_antenna_powered(b.ant));
    CHECK(DRV_STRENGTH(t->vddrf) == S_SUPPLY && DRV_LEVEL(t->vddrf));

    /* NMEA with no fix at first */
    int first_gga = -1;
    for (int i = 0; i < t->nlines && first_gga < 0; i++) if (is(&t->lines[i], "GGA")) first_gga = i;
    CHECK(first_gga >= 0 && gga_quality(t->lines[first_gga].s) == 0);
    CHECK(count_type(t, "RMC", 0, S(29)) >= 25);
    for (int i = 0; i < t->nlines && t->lines[i].t < S(29); i++)
        if (is(&t->lines[i], "GGA")) CHECK(gga_quality(t->lines[i].s) == 0);

    /* then a fix at the sky's place after the cold start's 30 s */
    int f = first_fix(t, 0);
    CHECK(f >= 0);
    if (f >= 0) {
        const line_t *l = &t->lines[f];
        printf("first fix at %.3f s: %s\n", l->t / 1e12, l->s);
        CHECK(l->t >= S(30) && l->t < S(32));
        char la[24], ns[4], lo[24], ew[4], tm[24], alt[16];
        field(l->s, 1, tm, sizeof tm);
        field(l->s, 2, la, sizeof la); field(l->s, 3, ns, sizeof ns);
        field(l->s, 4, lo, sizeof lo); field(l->s, 5, ew, sizeof ew);
        field(l->s, 9, alt, sizeof alt);
        CHECK(fabs(nmea_deg(la, ns, 2) - LAT) < 2e-6);
        CHECK(fabs(nmea_deg(lo, ew, 3) - LON) < 2e-6);
        CHECK(fabs(atof(alt) - 56) < 0.05);
        CHECK(!strncmp(tm, "1830", 4));
        for (int i = f; i < t->nlines; i++)
            if (is(&t->lines[i], "RMC")) {
                char st[4], date[12];
                field(t->lines[i].s, 2, st, sizeof st);
                field(t->lines[i].s, 9, date, sizeof date);
                CHECK(!strcmp(st, "A") && !strcmp(date, "111226"));
                break;
            }
    }
    CHECK(l76k_has_fix(b.gps));

    /* 1PPS: none before the fix, then one each second, 100 ms wide */
    ps_t fix_t = f >= 0 ? t->lines[f].t : S(35);
    int before = 0;
    for (int i = 0; i < t->nrise; i++) if (t->rise[i] < S(29.9)) before++;
    CHECK(before == 0);
    printf("1PPS: %d rising edges, first at %.6f s\n", t->nrise, t->nrise ? t->rise[0] / 1e12 : 0.0);
    CHECK(t->nrise >= 4 && t->nrise <= 6);
    for (int i = 0; i < t->nrise; i++) {
        double frac = fmod(t->rise[i] / 1e12, 1.0);
        CHECK(frac < 30e-6);                            /* on the UTC second, within the steps */
        if (i) CHECK(llabs((long long)(t->rise[i] - t->rise[i - 1]) - (long long)S(1)) < (long long)MS(0.03));
        if (i < t->nfall) CHECK(llabs((long long)(t->fall[i] - t->rise[i]) - (long long)MS(100)) < (long long)MS(0.03));
    }
    CHECK(t->nrise && t->rise[0] <= fix_t);

    /* VCC off, V_BCKP kept: TXD silent and let go, VDD_RF off, the antenna unpowered */
    t->vcc = false;
    graph_run(&b.g, S(36));
    int changes = t->txd_changes, lines = t->nlines, rises = t->nrise;
    graph_run(&b.g, S(40));
    CHECK(t->txd_changes == changes && t->nlines == lines && t->nrise == rises);
    CHECK(t->last_txd == DRV_Z && t->vddrf == DRV_Z);
    CHECK(!gnss_antenna_powered(b.ant) && !l76k_running(b.gps));

    /* VCC back with the RTC domain kept: a hot start, fixed within 2 s and the next update */
    t->vcc = true;
    graph_run(&b.g, S(46));
    f = first_fix(t, S(40));
    CHECK(f >= 0);
    if (f >= 0) printf("hot start: fixed at %.3f s, %.3f s after VCC came back\n", t->lines[f].t / 1e12, t->lines[f].t / 1e12 - 40);
    CHECK(f >= 0 && t->lines[f].t >= S(42) && t->lines[f].t <= S(43.2));
    CHECK(bad_checksums(t, S(40)) == 0);

    /* both supplies off: the RTC domain loses everything, so the next start is cold again */
    t->vcc = t->bckp = false;
    graph_run(&b.g, S(47));
    t->vcc = t->bckp = true;
    graph_run(&b.g, S(70));
    CHECK(first_fix(t, S(47)) < 0);
    graph_run(&b.g, S(80));
    f = first_fix(t, S(47));
    CHECK(f >= 0 && t->lines[f].t >= S(77) && t->lines[f].t < S(79));

    /* the antenna's lead pulled out after the fix: the fix goes, and does not come back */
    graph_unlink(&b.g, block_port(b.ant, "COAX"));
    CHECK(graph_audit(&b.g, NULL, 0) == 0);
    graph_run(&b.g, S(82));
    CHECK(!l76k_has_fix(b.gps));
    int n0 = t->nlines;
    graph_run(&b.g, S(95));
    CHECK(first_fix(t, S(82)) < 0 && t->nlines > n0);
    bench_free(&b);
}

static void no_fix_without(const char *what, bool lead, bool bias) {
    bench_t b;
    bench_build(&b, lead);
    tb_t *t = TB(&b);
    t->bias = bias;
    graph_run(&b.g, S(120));
    printf("%s: %d lines in 120 s, fix %s\n", what, t->nlines, first_fix(t, 0) < 0 ? "never" : "yes");
    CHECK(first_fix(t, 0) < 0);
    CHECK(!l76k_has_fix(b.gps));
    CHECK(t->nrise == 0);
    CHECK(count_type(t, "GGA", 0, S(120)) >= 115);     /* it still reports, with no fix */
    CHECK(bad_checksums(t, 0) == 0);
    CHECK(!gnss_antenna_powered(b.ant));
    /* the module still feeds VDD_RF; only the board's feed or the lead is missing */
    CHECK(DRV_STRENGTH(t->vddrf) == S_SUPPLY && DRV_LEVEL(t->vddrf));
    if (t->nlines) printf("  last: %s\n", t->lines[t->nlines - 1].s);
    bench_free(&b);
}

static void vcc_never_on(void) {
    bench_t b;
    bench_build(&b, true);
    tb_t *t = TB(&b);
    t->vcc = false;
    graph_run(&b.g, S(5));
    CHECK(t->nlines == 0 && t->txd_changes == 0 && t->nrise == 0);
    CHECK(t->last_txd == DRV_Z && t->vddrf == DRV_Z);
    CHECK(!l76k_running(b.gps));
    bench_free(&b);
}

static void fast_and_commands(void) {
    bench_t b;
    bench_build(&b, true);
    tb_t *t = TB(&b);
    CHECK(block_set(b.gps, "fix time", "fast") == NULL);
    t->step = MS(0.001);
    graph_run(&b.g, S(3.5));
    int f = first_fix(t, 0);
    CHECK(f >= 0 && t->lines[f].t < S(3.1));
    if (f >= 0) printf("fast: fixed at %.3f s\n", t->lines[f].t / 1e12);

    /* a command with a bad checksum is ignored */
    tb_send(t, "PCAS01,5");
    t->out[t->nout - 3] ^= 1;
    graph_run(&b.g, S(5));
    CHECK(count_type(t, "GGA", S(3.5), S(5)) >= 1 && bad_checksums(t, 0) == 0);

    /* PCAS01,5: 115200 bps from now on */
    tb_send(t, "PCAS01,5");
    graph_run(&b.g, S(5.1));
    t->baud = 115200;
    t->rx_bit = -1;
    t->ncur = 0;
    graph_run(&b.g, S(8));
    CHECK(count_type(t, "GGA", S(5.9), S(8)) == 2);
    CHECK(bad_checksums(t, S(5.9)) == 0);

    /* PCAS02,500: two updates a second */
    tb_send(t, "PCAS02,500");
    graph_run(&b.g, S(8.1));
    graph_run(&b.g, S(11));
    int n = count_type(t, "GGA", S(9), S(11));
    printf("PCAS02,500: %d GGA in 2 s\n", n);
    CHECK(n == 4);
    /* PCAS03: GGA only */
    tb_send(t, "PCAS03,1,0,0,0,0,0,0,0");
    graph_run(&b.g, S(11.1));
    graph_run(&b.g, S(13));
    CHECK(count_type(t, "GGA", S(12), S(13)) == 2 && count_type(t, "RMC", S(12), S(13)) == 0);
    /* an unknown command is ignored */
    tb_send(t, "PCAS99,1");
    graph_run(&b.g, S(14));
    CHECK(count_type(t, "GGA", S(13), S(14)) == 2);
    CHECK(bad_checksums(t, S(5.9)) == 0);
    bench_free(&b);
}

int main(void) {
    cold_start_then_hot();
    no_fix_without("antenna lead unplugged", false, true);
    no_fix_without("antenna unpowered (no VDD_RF feed)", true, false);
    vcc_never_on();
    fast_and_commands();
    printf("gnss_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
