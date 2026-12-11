/* fujinet_referee.c - runs one scenario on an 800XL with a FujiNet on its SIO port, our model
 * (blocks/fujinet) or the stock firmware (blocks/fujinet_stock), and records what crossed the
 * SIO cable and what the screen shows, so the two can be compared byte for byte
 * (tests/fujinet_referee.sh).
 *
 * The recording is made by an SIO breakout box between the computer's jack and the FujiNet's
 * plug: a block with two SIO ports that passes every line straight through, the device lines
 * held up as the computer's own pull-ups hold them, and records the edges on DATA OUT and
 * DATA IN. Afterwards it decodes them as a logic analyzer with auto-baud does: each burst of
 * edges (split at a gap of more than ten bits at 19,200 baud) gets the bit time its pulses fit,
 * so bytes sent at high speed (HSIO) decode too, and are marked with their rate. It treats
 * both FujiNets the same.
 *
 *   fujinet_referee --block ours|stock --frames N --trace FILE --screen FILE [--shot FILE.png]
 *                   [--sd DIR] [--config FNCONFIG.INI (stock)] [--hsioindex N (ours)] [--flash DIR (ours)] [--plug-at FRAME] [--type-at FRAME --type TEXT]...
 *                   [--echo-port PORT --echo-log FILE] [--no-basic] [--option-at FRAME]
 *                   [--after-typing N]   (stop N frames after the last typed key was taken)
 *
 * The stock firmware runs in real time beside the bench, so with it the bench is paced to the
 * wall clock; our model answers in line (A800HW_FN_SYNC), as the command line has it. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "blocks/atari800/atari800.h"
#include "blocks/fujinet/fujinet.h"
#include "blocks/fujinet_stock/fujinet_stock.h"
#include "paste.h"
#include "png_out.h"

#define CPU_HZ 1789773.0
#define BIT_CYCLES (CPU_HZ / 19200.0)
#define MAX_EV (1 << 22)
#define MAX_EDGE (1 << 23)

/* ---- the breakout box ---- */

typedef struct { uint64_t cycle; char kind; uint8_t v; bool ok; int baud; } ev_t;

typedef struct {                         /* one data line's edges: cycle << 1 | new level */
    uint64_t *e;
    int       n, level_prev;
} rx_t;

typedef struct {
    block_t blk;
    port_t  p[2];                        /* 0: toward the computer, 1: toward the FujiNet */
    uint64_t cycle;
    rx_t    rx_out, rx_in;
    int     cmd_prev, mtr_prev, proc_prev, int_prev;
    ev_t   *ev;
    int     nev;
} tap_t;

static void ev_add(tap_t *t, char kind, uint8_t v, bool ok) {
    if (t->nev < MAX_EV) t->ev[t->nev++] = (ev_t){ t->cycle, kind, v, ok, 0 };
}

static void rx_cycle(tap_t *t, rx_t *r, int level) {
    if (level != r->level_prev && r->n < MAX_EDGE) r->e[r->n++] = t->cycle << 1 | (uint64_t)level;
    r->level_prev = level;
}

#define E_AT(x) ((double)((x) >> 1))
#define E_LV(x) ((int)((x) & 1))

/* The line's level at cycle c, from edges [lo, hi) of the burst (high before the first). */
static int level_at(const uint64_t *e, int lo, int hi, double c) {
    int lv = 1;
    for (int i = lo; i < hi && E_AT(e[i]) <= c; i++) lv = E_LV(e[i]);
    return lv;
}

/* Decodes one line's edges into bytes, burst by burst. */
static void rx_decode(tap_t *t, const rx_t *r, char kind) {
    const double gap = 10.5 * BIT_CYCLES;
    for (int lo = 0; lo < r->n;) {
        int hi = lo + 1;
        while (hi < r->n && !(E_LV(r->e[hi - 1]) == 1 && E_AT(r->e[hi]) - E_AT(r->e[hi - 1]) > gap)) hi++;
        /* the bit time: the shortest pulse, averaged with the pulses within half a bit of it */
        double minw = 1e18;
        for (int i = lo + 1; i < hi; i++) {
            double w = E_AT(r->e[i]) - E_AT(r->e[i - 1]);
            if (w < minw) minw = w;
        }
        double sum = 0, cnt = 0;
        for (int i = lo + 1; i < hi; i++) {
            double w = E_AT(r->e[i]) - E_AT(r->e[i - 1]);
            if (w < 1.5 * minw) { sum += w; cnt++; }
        }
        double bit = cnt ? sum / cnt : BIT_CYCLES;
        if (bit > 0.9 * BIT_CYCLES) bit = BIT_CYCLES;   /* standard speed, or no short pulse */
        int baud = bit == BIT_CYCLES ? 0 : (int)(CPU_HZ / bit + 0.5);
        /* UART: a falling edge from idle starts a byte; sample mid-bit; stop bit at 9.5 bits */
        int i = lo;
        while (i < hi) {
            if (E_LV(r->e[i]) != 0) { i++; continue; }
            double t0 = E_AT(r->e[i]);
            unsigned v = 0;
            for (int b = 0; b < 8; b++) v |= (unsigned)level_at(r->e, lo, hi, t0 + (1.5 + b) * bit) << b;
            double stop = t0 + 9.5 * bit;
            bool ok = level_at(r->e, lo, hi, stop) == 1;
            if (t->nev < MAX_EV) t->ev[t->nev++] = (ev_t){ (uint64_t)t0, kind, (uint8_t)v, ok, baud };
            while (i < hi && E_AT(r->e[i]) <= stop) i++;
            if (!ok) while (i < hi && E_LV(r->e[i]) == 0) i++;   /* wait for the line to rise */
        }
        lo = hi;
    }
}

static int ev_cmp(const void *a, const void *b) {
    const ev_t *x = a, *y = b;
    if (x->cycle != y->cycle) return x->cycle < y->cycle ? -1 : 1;
    return (x->kind == '>' || x->kind == '<') - (y->kind == '>' || y->kind == '<');
}

static int level_of(drive_t d) { return DRV_STRENGTH(d) == S_Z ? 1 : DRV_LEVEL(d); }

static ps_t tap_step(block_t *b) {
    tap_t *t = b->self;
    port_t *a = &t->p[0], *f = &t->p[1];
    for (int pin = 1; pin <= SIO_PINS; pin++) {
        if (sio_pin_from_device(pin)) f->out[pin] = DRV_PULLUP;
        else f->out[pin] = a->in[pin];
    }
    if (f->link) port_step_far(f);
    for (int pin = 1; pin <= SIO_PINS; pin++)
        a->out[pin] = sio_pin_from_device(pin) && f->link ? f->in[pin] : DRV_Z;
    int cmd = level_of(a->in[SIO_COMMAND]), mtr = level_of(a->in[SIO_MOTOR]);
    int in = level_of(drive_join(f->out[SIO_DATA_IN], f->in[SIO_DATA_IN]));
    int proc = level_of(drive_join(f->out[SIO_PROCEED], f->in[SIO_PROCEED]));
    int intr = level_of(drive_join(f->out[SIO_INTERRUPT], f->in[SIO_INTERRUPT]));
    if (cmd != t->cmd_prev) { ev_add(t, 'C', (uint8_t)cmd, true); t->cmd_prev = cmd; }
    if (mtr != t->mtr_prev) { ev_add(t, 'M', (uint8_t)mtr, true); t->mtr_prev = mtr; }
    if (proc != t->proc_prev) { ev_add(t, 'P', (uint8_t)proc, true); t->proc_prev = proc; }
    if (intr != t->int_prev) { ev_add(t, 'I', (uint8_t)intr, true); t->int_prev = intr; }
    rx_cycle(t, &t->rx_out, level_of(a->in[SIO_DATA_OUT]));
    rx_cycle(t, &t->rx_in, in);
    t->cycle++;
    return b->now + 558730;
}

static const block_class_t TAP = { .type = "sio-breakout", .title = "SIO breakout box", .step = tap_step };

static tap_t *tap_new(void) {
    tap_t *t = calloc(1, sizeof *t);
    t->ev = calloc(MAX_EV, sizeof *t->ev);
    t->rx_out.e = calloc(MAX_EDGE, sizeof *t->rx_out.e);
    t->rx_in.e = calloc(MAX_EDGE, sizeof *t->rx_in.e);
    t->blk.cls = &TAP;
    t->blk.self = t;
    snprintf(t->blk.name, sizeof t->blk.name, "Breakout");
    port_init_wires(&t->p[0], &t->blk, "SIO A", SIO_FAMILY, SIO_PINS);
    port_init_wires(&t->p[1], &t->blk, "SIO B", SIO_FAMILY, SIO_PINS);
    t->blk.ports = t->p;
    t->blk.nports = 2;
    t->rx_out.level_prev = t->rx_in.level_prev = 1;
    t->cmd_prev = t->mtr_prev = t->proc_prev = t->int_prev = -1;
    return t;
}

/* ---- the loopback echo server ---- */

static int echo_port;
static FILE *echo_log;
static struct timespec echo_t0;

static double since(const struct timespec *t0) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)(t.tv_sec - t0->tv_sec) + (t.tv_nsec - t0->tv_nsec) * 1e-9;
}

static void *echo_server(void *p) {
    (void)p;
    int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)echo_port),
                             .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    if (bind(s, (struct sockaddr *)&a, sizeof a) < 0 || listen(s, 4) < 0) {
        fprintf(stderr, "echo server: port %d: %s\n", echo_port, strerror(errno));
        return NULL;
    }
    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) continue;
        fprintf(echo_log, "%.3f accept\n", since(&echo_t0));
        static const char hello[] = "HELLO FROM ECHO\r\n";
        send(c, hello, sizeof hello - 1, 0);
        fprintf(echo_log, "%.3f sent %zu\n", since(&echo_t0), sizeof hello - 1);
        uint8_t buf[512];
        ssize_t n;
        while ((n = recv(c, buf, sizeof buf, 0)) > 0) {
            fprintf(echo_log, "%.3f got", since(&echo_t0));
            for (ssize_t i = 0; i < n; i++) fprintf(echo_log, " %02X", buf[i]);
            fprintf(echo_log, "\n");
            send(c, buf, (size_t)n, 0);
        }
        fprintf(echo_log, "%.3f closed\n", since(&echo_t0));
        fflush(echo_log);
        close(c);
    }
    return NULL;
}

/* ---- the run ---- */

static void usage(void) {
    fprintf(stderr, "fujinet_referee --block ours|stock --frames N --trace FILE --screen FILE [--shot PNG] [--sd DIR]\n"
                    "                [--plug-at FRAME] [--type-at FRAME --type TEXT]... [--echo-port P --echo-log FILE]\n"
                    "                [--no-basic]\n");
    exit(2);
}

int main(int argc, char **argv) {
    const char *which = NULL, *trace = NULL, *screen = NULL, *sd = NULL, *elog = NULL, *shot = NULL, *config = NULL,
               *hsioindex = NULL, *flash = NULL;
    int frames = 0, plug_at = 0, ntype = 0, after = 0, option_at = -1;
    bool basic = true;
    struct { int at; const char *text; } type[16];
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        bool more = i + 1 < argc;
        if (!strcmp(a, "--block") && more) which = argv[++i];
        else if (!strcmp(a, "--frames") && more) frames = atoi(argv[++i]);
        else if (!strcmp(a, "--trace") && more) trace = argv[++i];
        else if (!strcmp(a, "--screen") && more) screen = argv[++i];
        else if (!strcmp(a, "--sd") && more) sd = argv[++i];
        else if (!strcmp(a, "--shot") && more) shot = argv[++i];
        else if (!strcmp(a, "--config") && more) config = argv[++i];
        else if (!strcmp(a, "--hsioindex") && more) hsioindex = argv[++i];
        else if (!strcmp(a, "--flash") && more) flash = argv[++i];
        else if (!strcmp(a, "--plug-at") && more) plug_at = atoi(argv[++i]);
        else if (!strcmp(a, "--type-at") && i + 3 < argc && !strcmp(argv[i + 2], "--type") && ntype < 16) {
            type[ntype].at = atoi(argv[i + 1]);
            type[ntype++].text = argv[i + 3];
            i += 3;
        }
        else if (!strcmp(a, "--echo-port") && more) echo_port = atoi(argv[++i]);
        else if (!strcmp(a, "--echo-log") && more) elog = argv[++i];
        else if (!strcmp(a, "--no-basic")) basic = false;
        else if (!strcmp(a, "--after-typing") && more) after = atoi(argv[++i]);
        else if (!strcmp(a, "--option-at") && more) option_at = atoi(argv[++i]);
        else usage();
    }
    bool stock = which && !strcmp(which, "stock");
    if (!which || (!stock && strcmp(which, "ours")) || frames <= 0 || !trace || !screen) usage();

    if (echo_port) {
        echo_log = fopen(elog ? elog : "/dev/null", "w");
        setvbuf(echo_log, NULL, _IOLBF, 0);
        clock_gettime(CLOCK_MONOTONIC, &echo_t0);
        pthread_t th;
        pthread_create(&th, NULL, echo_server, NULL);
        usleep(50000);
    }

    if (!stock) setenv("A800HW_FN_SYNC", "1", 0);
    graph_t g;
    graph_init(&g);
    atari800_t *a = atari800_create_xl(basic);
    tap_t *t = tap_new();
    block_t *fn = stock ? FUJINET_STOCK_BLOCK.create() : FUJINET_BLOCK.create();
    if (!fn) { fprintf(stderr, "cannot make the FujiNet block\n"); return 1; }
    if (sd) {
        if (stock) { const char *why = block_set(fn, "sd", sd); if (why) { fprintf(stderr, "sd: %s\n", why); return 1; } }
        else fujinet_blk_set_sd(fn, sd);
    }
    if (!stock && flash) { const char *why = block_set(fn, "flash", flash); if (why) { fprintf(stderr, "flash: %s\n", why); return 1; } }
    if (!stock && hsioindex) { const char *why = block_set(fn, "hsioindex", hsioindex); if (why) { fprintf(stderr, "hsioindex: %s\n", why); return 1; } }
    if (stock && config) { const char *why = block_set(fn, "config", config); if (why) { fprintf(stderr, "config: %s\n", why); return 1; } }
    graph_add(&g, &a->blk);
    graph_add(&g, &t->blk);
    graph_add(&g, fn);
    graph_link(&g, atari800_sio_port(a), &t->p[0]);
    fn->cls->power(fn, true);                       /* its USB lead, as the bench keeps one in it */
    if (stock) {
        struct timespec t0;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        while (!fujinet_stock_connected(fn) && since(&t0) < 30.0) usleep(10000);
        if (!fujinet_stock_connected(fn)) {
            static char log[8192];
            fujinet_stock_log(fn, log, sizeof log);
            fprintf(stderr, "the stock firmware did not join the hub:\n%s\n", log);
            return 1;
        }
        usleep(300000);                             /* let it settle as a device does after power-up */
    }
    if (plug_at <= 0) graph_link(&g, &t->p[1], &fn->ports[0]);
    atari800_power_on(a);

    paste_t pst;
    memset(&pst, 0, sizeof pst);
    int fc = atari800_frame_cycles(a);
    struct timespec wall0;
    clock_gettime(CLOCK_MONOTONIC, &wall0);
    int last_type = 0, done_at = -1, f;
    for (int k = 0; k < ntype; k++) if (type[k].at > last_type) last_type = type[k].at;
    for (f = 0; f < frames; f++) {
        if (plug_at > 0 && f == plug_at) graph_link(&g, &t->p[1], &fn->ports[0]);
        for (int k = 0; k < ntype; k++)
            if (type[k].at == f) paste_begin(&pst, a, type[k].text);
        if (f == option_at) atari800_set_console_switch(a, CON_SW_OPTION, true);
        if (f == option_at + 30) atari800_set_console_switch(a, CON_SW_OPTION, false);
        if (after > 0 && done_at < 0 && f > last_type && !paste_busy(&pst)) done_at = f;
        if (done_at >= 0 && f >= done_at + after) break;
        for (int part = 0; part < 8; part++) {
            paste_step(&pst, a);
            atari800_run(a, fc / 8);
        }
        if (!stock) fujinet_blk_idle(fn);
        if (stock) {                                /* keep to the wall clock */
            double ahead = (double)(f + 1) * fc / atari800_cpu_hz(a) - since(&wall0);
            if (ahead > 0.001) usleep((useconds_t)(ahead * 1e6));
        }
    }

    int nlines = t->nev;
    rx_decode(t, &t->rx_out, '>');
    rx_decode(t, &t->rx_in, '<');
    int nbytes = t->nev - nlines;
    qsort(t->ev, (size_t)t->nev, sizeof *t->ev, ev_cmp);
    FILE *tf = fopen(trace, "w");
    for (int i = 0; i < t->nev; i++) {
        const ev_t *e = &t->ev[i];
        if (e->kind == '>' || e->kind == '<') {
            fprintf(tf, "%llu %c %02X%s", (unsigned long long)e->cycle, e->kind, e->v, e->ok ? "" : " FRAMING");
            if (e->baud) fprintf(tf, " @%d", e->baud);
            fputc('\n', tf);
        }
        else fprintf(tf, "%llu %c %d\n", (unsigned long long)e->cycle, e->kind, e->v);
    }
    fclose(tf);
    FILE *sf = fopen(screen, "w");
    char *txt = atari_screen_text(a);
    fputs(txt ? txt : "(not a text screen)\n", sf);
    free(txt);
    /* the picture itself, for screens the text reader cannot read (CONFIG draws its own) */
    uint32_t *px = malloc(GTIA_SCREEN_W * GTIA_SCREEN_H * sizeof *px);
    atari800_monitor(a, px);
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < GTIA_SCREEN_W * GTIA_SCREEN_H; i++) { h ^= px[i]; h *= 1099511628211ull; }
    fprintf(sf, "picture %016llx\n", (unsigned long long)h);
    if (shot) png_write_rgba(shot, px, GTIA_SCREEN_W, GTIA_SCREEN_H);
    free(px);
    fclose(sf);
    printf("%s: %d frames (typing done at %d), %d events (%d bytes), %.1f s wall\n", which, f, done_at, t->nev, nbytes, since(&wall0));
    if (stock) {
        printf("%s\n", fujinet_stock_status(fn));
        printf("log: %s/fujinet.log\n", fujinet_stock_dir(fn));
    } else printf("%s\n", fujinet_blk_status(fn));
    graph_unlink(&g, &t->p[1]);
    fn->cls->destroy(fn);
    return 0;
}
