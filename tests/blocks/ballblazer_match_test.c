/* ballblazer_match_test.c - two Atari 5200s, each with a FujiNet 5200 cartridge and a CX52 on jack
 * 1, play the FujiNet Ballblazer against each other through a relay (server/c of the
 * fujinet-atari5200-ballblazer project) the script started on this machine.
 *
 * Nothing of the game is in the repository: each cartridge's microSD is a folder (BB_SD_HOST,
 * BB_SD_GUEST) holding the image the owner fetched and the two appkeys FujiNet's Lobby leaves
 * there, the player's name (creator 1, app 1, key 0) and the room's server URL (key $2B).
 *
 * The consoles run in one graph, paced to the wall clock (the relay and the network are real).
 * Each controller is driven by a script that reads only what is on that console's screen and
 * RAM, as a player looking at it would: CONFIG's file list (#, #), the lobby (the guest
 * challenges with fire), the host's options (# until one minute, START), then a match of
 * scripted stick and fire moves from a seed of its own.
 *
 * A clip on each console's bus (atari5200_probe) sees the netcode's gate write the tick it fed
 * (FED, STAT+$22/$23, as the project's emu/rig.lua does): every BB_SIM_EVERY ticks it hashes the
 * sim's RAM (the cells in the project's src/gen/simcells.inc, FNV-1a, as rig.lua does). At
 * BB_SHOTS ticks the next whole frame is saved for each console.
 *
 * BB_LEAVE: "none"; "unplug": after GAME OVER (or at BB_LEAVE_TICK) the guest's power cord is
 * pulled and stays out; "replug": pulled and put back after a second.
 * BB_SECS: the most 5200 time the match may take (default 900 s, room for a long sudden-death
 * overtime: the scripted players can be scoreless for minutes). A match not over by then (or not
 * at BB_LEAVE_TICK) fails as that, and the guest is pulled out there to end the run; its leave
 * is not judged, since no match ended for it to leave.
 * BB_PROXY_MS: when set, both consoles reach the relay through a proxy in this process that
 * holds every byte that many milliseconds in each direction.
 * BB_HOST_NAME, BB_GUEST_NAME: the Lobby usernames (2-8 letters or digits; Roxxi and Candi).
 * BB_HOST_ADDR, BB_GUEST_ADDR: each cart's address on its network (its ESP32-S3's "address"; a
 * 127.0.0.x on this machine), as two homes reach the relay from two addresses; unset, both go out
 * from the host's own. Through the proxy, each console's bytes go on from its own address.
 * BB_TV: "off" leaves the sets out: the consoles' RF leads go to nothing, as on a bench with no
 * television, and no pictures are taken (the players read the consoles' RAM, never the picture).
 *
 * Prints SIM lines, STAT lines and a VERDICT; the script compares with the relay's log. */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "a5200_cable.h"
#include "blocks/atari5200/atari5200.h"
#include "blocks/cx52/cx52.h"
#include "blocks/esp32s3/fw_fujinet_2600.h"
#include "blocks/fujinet5200/fujinet5200.h"
#include "blocks/monitor/monitor.h"
#include "blocks/rp2350/fn5200/fw_fn5200.h"
#include "png_out.h"

#define FRAME_PS  16683000000ull       /* one NTSC field, near enough: the pacing step */
#define STAT      0x021C
#define G_STATE   0x00A1                /* $01 title, $02 options, $04 pre-serve, $80 play, $08 over */
#define G_MINUTES 0x12D9
#define SCORE0    0x23DC
#define SCORE1    0x33DC
#define MAX_TICK  65536

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* ---- the sim's RAM, from the project's own table ---- */
static struct { uint16_t a, n; } regions[64];
static int nregions;

static bool load_regions(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[256];
    while (fgets(line, sizeof line, f) && nregions < 64) {
        unsigned a, n;
        if (sscanf(line, " .word $%x, %u", &a, &n) == 2) regions[nregions++] = (typeof(regions[0])){ (uint16_t)a, (uint16_t)n };
    }
    fclose(f);
    return nregions > 0;
}

/* ---- one console ---- */
typedef struct {
    const char *name;
    block_t *con, *cart, *pad, *tv;      /* tv: the set on the console's RF lead */
    const uint8_t *ram;
    uint32_t sim[MAX_TICK / 1];        /* the hash at each sampled tick, 0 none */
    bool     have[MAX_TICK];
    int      shot_pending;              /* the tick whose frame to save next, -1 none */
    int      shot_wait;                 /* frames still to show before it is saved */
    int      frame;                     /* frames since this console was switched on */
    bool     on;
    /* the script */
    int      phase, presses, hold, next_move;
    int      sel, sel_up;                /* the lobby cursor, as the guest counts its presses */
    bool     fired;
    float    x, y;
    bool     fire;
    uint32_t rng;
    int      match_tick0;               /* host tick when SES reached 5 */
    int      over_tick;
} console_t;

static const int sim_every_default = 128;
static int sim_every = 128;
static bool shot_at[MAX_TICK];
static const char *out_dir = ".";

static uint32_t simhash(const uint8_t *ram) {
    uint32_t h = 2166136261u;
    for (int r = 0; r < nregions; r++)
        for (int a = regions[r].a; a < regions[r].a + regions[r].n; a++) h = (h ^ ram[a]) * 16777619u;
    return h;
}

static void probe(void *ctx, uint16_t addr, uint8_t data) {
    console_t *c = ctx;
    /* GAME OVER: the tick whose logic wrote it (the consoles reach it at different times) */
    if (addr == G_STATE && data == 0x08 && !c->over_tick && c->ram[STAT + 0x19] == 1)
        c->over_tick = c->ram[STAT + 0x22] | c->ram[STAT + 0x23] << 8;
    if (addr != STAT + 0x23 || c->ram[STAT + 0x19] != 1) return;
    int tick = c->ram[STAT + 0x22] | data << 8;
    if (tick % sim_every == 0 && !c->have[tick]) {
        c->sim[tick] = simhash(c->ram);
        c->have[tick] = true;
        printf("SIM %s %d %08X\n", c->name, tick, c->sim[tick]);
    }
    if (shot_at[tick] && c->shot_pending < 0) c->shot_pending = tick;
}

/* What the console's set shows. */
static void save_frame(console_t *c, const char *tag) {
    if (!c->tv) return;
    char p[1024];
    snprintf(p, sizeof p, "%s/%s-%s.png", out_dir, c->name, tag);
    png_write_rgba(p, monitor_image(c->tv), TV_W, monitor_rows(c->tv));
}

static int tick_of(const console_t *c) { return c->ram[STAT + 5] | c->ram[STAT + 6] << 8; }
static int ses(const console_t *c) { return c->ram[STAT + 0x1A]; }

static uint32_t lcg(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return *s >> 8; }

/* The player. Presses are held 6 frames and released for 12; the script looks at the screen
 * only between presses. */
static void play(console_t *c, bool host) {
    unsigned keys = 0;
    if (c->hold > 0) { c->hold--; if (c->hold == 6) cx52_set(c->pad, 0, 0, 0, false, false); return; }
    int s = ses(c);
    uint8_t st = c->ram[G_STATE];
    #define PRESS(k, xx, yy, f) do { keys = (k); c->hold = 18; cx52_set(c->pad, xx, yy, keys, f, false); c->presses++; } while (0)
    switch (c->phase) {
    case 0:                                  /* CONFIG: open host 1, down past /FujiNet, open the image */
        if (c->frame == 200 || c->frame == 420) PRESS(CX52_KEY(CX52_POUND), 0, 0, false);
        if (c->frame == 330) PRESS(0, 0, 1, false);
        if (c->frame > 420) c->phase = 1;
        return;
    case 1:                                                 /* the lobby */
        if (s == 4 || s == 5) { c->phase = 2; return; }
        /* the guest tries each player listed in turn, as a person would when the one under the
         * cursor is busy in another match: fire, then down; up to the top after eight */
        if (!host && s == 3 && c->frame % 40 == 0) {
            if (c->sel_up > 0) { PRESS(0, 0, -1, false); c->sel_up--; }
            else if (!c->fired) { PRESS(0, 0, 0, true); c->fired = true; }
            else if (c->sel < 7) { PRESS(0, 0, 1, false); c->sel++; c->fired = false; }
            else { c->sel_up = c->sel; c->sel = 0; c->fired = false; }
        }
        return;
    case 2:                                                 /* the title and options: the host's keypad */
        if (st & 0x84) { c->phase = 3; c->next_move = c->frame; return; }
        if (!host || s != 5) return;
        if (st == 0x01 || (st == 0x02 && c->ram[G_MINUTES] != 1)) { if (c->frame % 30 == 0) PRESS(CX52_KEY(CX52_POUND), 0, 0, false); }
        else if (st == 0x02 && c->frame % 30 == 0) PRESS(CX52_KEY(CX52_START), 0, 0, false);
        return;
    case 3:                                                 /* the match */
        if (st == 0x08) { c->phase = 4; cx52_set(c->pad, 0, 0, 0, false, false); return; }
        /* the project's own rig fuzz (LS_FUZZ): a new stick every 8 frames, half the time
         * straight ahead (a random walk never scores); the bottom button down 3 frames in 8 */
        if (c->frame % 8 == 0) {
            uint32_t r = lcg(&c->rng);
            c->x = (r & 0xFF) >= 0xE5 ? 0 : ((float)(r & 0xFF) / 127.5f - 1);
            r = lcg(&c->rng);
            c->y = (r & 0x80) ? -1 : (r & 0x7F) >= 0x72 ? 0 : ((float)(r & 0x7F) / 63.5f - 1);
        }
        c->fire = lcg(&c->rng) % 8 < 3;
        cx52_set(c->pad, c->x, c->y, 0, c->fire, false);
        return;
    default: return;
    }
}

static const char *make_console(console_t *c, const char *name, const char *bios, const uint8_t *flash, size_t n,
                                const char *sd, const char *addr, bool tv, uint32_t seed, graph_t *g) {
    c->name = name;
    c->con = atari5200_create(); c->cart = fujinet5200_create(); c->pad = cx52_create();
    c->tv = tv ? monitor_create(TV_STD_NTSC) : NULL;
    if (!c->con || !c->cart || !c->pad || (tv && !c->tv)) return "out of memory";
    if (tv) snprintf(c->tv->name, sizeof c->tv->name, "TV %s", name);
    const char *why = block_set(c->con, "bios", bios);
    if (!why) why = fujinet5200_program(c->cart, flash, n);
    if (!why) why = block_set(c->cart, "sd", sd);
    if (!why && addr) why = block_set(c->cart, "address", addr);
    if (why) return why;
    graph_add(g, c->con); graph_add(g, c->cart); graph_add(g, c->pad);
    if (tv) {
        graph_add(g, c->tv);
        if (!graph_link(g, atari5200_rf_port(c->con), block_port(c->tv, "ANTENNA"))) return "RF lead";
        monitor_tv(c->tv)->input = TV_IN_RF;
        monitor_tv(c->tv)->channel_hz = 61.25e6;
    }
    if (!graph_link(g, atari5200_cart_port(c->con), &c->cart->ports[0])) return "cart link";
    link_t *cab = graph_link(g, atari5200_controller_port(c->con, 0), &c->pad->ports[0]);
    if (!cab || !a5200_cable_link_attach(cab)) return "controller cable";
    c->ram = atari5200_ram(c->con);
    c->shot_pending = -1;
    c->rng = seed;
    atari5200_probe(c->con, probe, c);
    return NULL;
}

static void power(console_t *c, bool on) {
    block_set(c->con, "power", on ? "on" : "off");
    c->on = on;
    if (on) c->frame = 0;
}

static void stat_line(console_t *c) {
    static const char *names[] = { "ACTIVE", "ROLE", "DROPPED", "WHY", "PSCR", "TLO", "THI", "SLIP", "REJ", "TMO",
        "ERR", "HOLD", "PEND", "LEAD", "STL", "RSY", "HLD", "GATE", "WAITED", "DELAY", "WMLO", "WMHI", "CRCLO",
        "CRCHI", "MIS", "MODE", "SES", "POLL" };
    printf("STAT %s tick=%d A1=%02X SCORE=%d-%d", c->name, tick_of(c), c->ram[G_STATE], c->ram[SCORE0], c->ram[SCORE1]);
    for (int i = 0; i < 28; i++) printf(" %s=%02X", names[i], c->ram[STAT + i]);
    printf("\n");
}

/* ---- a proxy that delays every byte ---- */
typedef struct { struct timespec at; int n; uint8_t b[4096]; } chunk_t;
typedef struct { int a, b, ms; } pair_t;
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

static void *pump(void *arg) {
    pair_t *p = arg;
    enum { Q = 4096 };
    static __thread chunk_t *q[2];
    q[0] = calloc(Q, sizeof(chunk_t)); q[1] = calloc(Q, sizeof(chunk_t));
    double at[2][Q]; int head[2] = { 0, 0 }, tail[2] = { 0, 0 };
    int fd[2] = { p->a, p->b };
    bool open = true;
    while (open || head[0] != tail[0] || head[1] != tail[1]) {
        double t = now_s(), wait = 0.05;
        for (int d = 0; d < 2; d++)
            while (head[d] != tail[d] && at[d][head[d] % Q] <= t) {
                chunk_t *c = &q[d][head[d] % Q];
                if (send(fd[!d], c->b, (size_t)c->n, MSG_NOSIGNAL) < 0) open = false;
                head[d]++;
            }
        for (int d = 0; d < 2; d++)
            if (head[d] != tail[d] && at[d][head[d] % Q] - t < wait) wait = at[d][head[d] % Q] - t;
        if (!open) { if (head[0] == tail[0] && head[1] == tail[1]) break; usleep(1000); continue; }
        struct pollfd pf[2] = { { fd[0], POLLIN, 0 }, { fd[1], POLLIN, 0 } };
        int r = poll(pf, 2, wait > 0 ? (int)(wait * 1000) + 1 : 0);
        if (r <= 0) continue;
        for (int d = 0; d < 2; d++) {
            if (!(pf[d].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            chunk_t *c = &q[d][tail[d] % Q];
            int n = (int)recv(fd[d], c->b, sizeof c->b, 0);
            if (n <= 0) { open = false; continue; }
            c->n = n;
            at[d][tail[d] % Q] = now_s() + p->ms / 1000.0;
            tail[d]++;
        }
    }
    close(p->a); close(p->b);
    free(q[0]); free(q[1]);
    free(p);
    return NULL;
}

static struct { int lfd, relay_port, ms; } proxy;

static void *proxy_accept(void *arg) {
    (void)arg;
    for (;;) {
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        int a = accept(proxy.lfd, (struct sockaddr *)&from, &fl);
        if (a < 0) { if (errno == EINTR) continue; return NULL; }
        int b = socket(AF_INET, SOCK_STREAM, 0), one = 1;
        from.sin_port = 0;                  /* on from the console's own address */
        if (bind(b, (struct sockaddr *)&from, sizeof from) < 0) { close(a); close(b); continue; }
        struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = htons((uint16_t)proxy.relay_port) };
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(b, (struct sockaddr *)&sa, sizeof sa) < 0) { close(a); close(b); continue; }
        setsockopt(a, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        setsockopt(b, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        pair_t *p = malloc(sizeof *p);
        *p = (pair_t){ a, b, proxy.ms };
        pthread_t th;
        pthread_create(&th, NULL, pump, p);
        pthread_detach(th);
    }
}

static int proxy_start(int relay_port, int ms) {
    proxy.relay_port = relay_port;
    proxy.ms = ms;
    proxy.lfd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(proxy.lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = 0 };
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t sl = sizeof sa;
    if (bind(proxy.lfd, (struct sockaddr *)&sa, sizeof sa) || listen(proxy.lfd, 4) ||
        getsockname(proxy.lfd, (struct sockaddr *)&sa, &sl)) return -1;
    pthread_t th;
    pthread_create(&th, NULL, proxy_accept, NULL);
    pthread_detach(th);
    return ntohs(sa.sin_port);
}

/* ---- the microSD folders' appkeys ---- */
static bool write_key(const char *sd, const char *file, const char *value) {
    char p[1200];
    snprintf(p, sizeof p, "%s/FujiNet", sd);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/FujiNet/%s", sd, file);
    FILE *f = fopen(p, "wb");
    if (!f) return false;
    fputs(value, f);
    return fclose(f) == 0;
}

static uint8_t *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *b = malloc(4u << 20);
    *n = fread(b, 1, 4u << 20, f);
    fclose(f);
    return b;
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    const char *bios = getenv("A5200_BIOS"), *flash = getenv("FN5200_FLASH"), *cells = getenv("BB_SIMCELLS");
    const char *sd_host = getenv("BB_SD_HOST"), *sd_guest = getenv("BB_SD_GUEST");
    const char *leave = getenv("BB_LEAVE") ? getenv("BB_LEAVE") : "none";
    int relay_port = getenv("BB_PORT") ? atoi(getenv("BB_PORT")) : 9802;
    int proxy_ms = getenv("BB_PROXY_MS") ? atoi(getenv("BB_PROXY_MS")) : 0;
    int leave_tick = getenv("BB_LEAVE_TICK") ? atoi(getenv("BB_LEAVE_TICK")) : 0;
    int max_secs = getenv("BB_SECS") ? atoi(getenv("BB_SECS")) : 900;
    if (getenv("BB_OUT")) out_dir = getenv("BB_OUT");
    if (getenv("BB_SIM_EVERY")) sim_every = atoi(getenv("BB_SIM_EVERY"));
    if (sim_every <= 0) sim_every = sim_every_default;
    for (const char *s = getenv("BB_SHOTS") ? getenv("BB_SHOTS") : "600,1800,3000"; *s; ) {
        int t = atoi(s);
        if (t > 0 && t < MAX_TICK) shot_at[t] = true;
        s += strcspn(s, ",");
        if (*s) s++;
    }
    if (!bios || !flash || !cells || !sd_host || !sd_guest) {
        printf("SKIP: needs A5200_BIOS, FN5200_FLASH, BB_SIMCELLS, BB_SD_HOST and BB_SD_GUEST\n");
        return 0;
    }
    if (!load_regions(cells)) { printf("FAIL: no sim cells in %s\n", cells); return 1; }
    int port = relay_port;
    if (proxy_ms > 0 && (port = proxy_start(relay_port, proxy_ms)) < 0) { printf("FAIL: proxy\n"); return 1; }
    char url[64];
    snprintf(url, sizeof url, "TCP://127.0.0.1:%d/", port);
    const char *host_name = getenv("BB_HOST_NAME") ? getenv("BB_HOST_NAME") : "Roxxi";
    const char *guest_name = getenv("BB_GUEST_NAME") ? getenv("BB_GUEST_NAME") : "Candi";
    if (!write_key(sd_host, "00010100.key", host_name) || !write_key(sd_guest, "00010100.key", guest_name) ||
        !write_key(sd_host, "0001012b.key", url) || !write_key(sd_guest, "0001012b.key", url)) {
        printf("FAIL: appkeys\n");
        return 1;
    }
    size_t n;
    uint8_t *img = slurp(flash, &n);
    if (!img) { printf("FAIL: %s\n", flash); return 1; }

    static console_t host, guest;
    graph_t g;
    graph_init(&g);
    bool tv = !(getenv("BB_TV") && !strcmp(getenv("BB_TV"), "off"));
    const char *why = make_console(&host, "host", bios, img, n, sd_host, getenv("BB_HOST_ADDR"), tv, 0x524F5858u, &g);
    if (!why) why = make_console(&guest, "guest", bios, img, n, sd_guest, getenv("BB_GUEST_ADDR"), tv, 0x43414E44u, &g);
    if (why) { printf("FAIL: %s\n", why); return 1; }
    char au[200] = "";
    CHECK(graph_audit(&g, au, sizeof au) == 0, "graph audit: %s", au);

    power(&host, true);
    ps_t t = 0;
    double w0 = now_s();
    int frames = 0, left_at = -1, replug_at = -1, end_at = -1, guest_on_at = 360;
    bool lobby_shot = false, matched_shot = false, over_shot = false, capped = false;
    const int cap = max_secs * 60;
    while (frames < cap || left_at >= 0) {
        if (frames == guest_on_at) power(&guest, true);
        t += FRAME_PS;
        graph_run(&g, t);
        if (tv) { monitor_run(host.tv, 0, 0); monitor_run(guest.tv, 0, 0); }
        frames++;
        /* pace: never run ahead of the wall clock (the relay and the network are real) */
        double ahead = (double)t / 1e12 - (now_s() - w0);
        if (ahead > 0.002) usleep((useconds_t)(ahead * 1e6));
        console_t *cs[2] = { &host, &guest };
        for (int i = 0; i < 2; i++) {
            console_t *c = cs[i];
            if (!c->on) continue;
            c->frame++;
            /* the shot: the whole frame the set shows one frame after the tick */
            if (c->shot_pending >= 0 && ++c->shot_wait > 1) {
                char tag[32];
                snprintf(tag, sizeof tag, "tick%05d", c->shot_pending);
                save_frame(c, tag);
                c->shot_pending = -1;
                c->shot_wait = 0;
            }
            if (left_at < 0 || c == &host) play(c, c == &host);
        }
        if (!lobby_shot && ses(&host) == 3 && ses(&guest) == 3 && guest.frame > 900) {
            save_frame(&host, "lobby"); save_frame(&guest, "lobby"); lobby_shot = true;
        }
        if (!matched_shot && ses(&host) == 5 && ses(&guest) == 5 && host.ram[G_STATE] == 0x01) {
            save_frame(&host, "title"); save_frame(&guest, "title"); matched_shot = true;
            host.match_tick0 = tick_of(&host);
            printf("MATCH frame %d host %s\n", frames, host.ram[STAT + 1] == 0 ? "seat 0" : "seat 1?");
        }
        if (frames % 600 == 0) {
            stat_line(&host); stat_line(&guest);
            if (getenv("BB_TRACE")) { char tag[32]; snprintf(tag, sizeof tag, "f%05d", frames); save_frame(&host, tag); save_frame(&guest, tag); }
        }
        bool over = host.phase == 4 && guest.phase == 4;
        if (over && !over_shot) {
            save_frame(&host, "over"); save_frame(&guest, "over"); over_shot = true;
            printf("OVER host tick %d guest tick %d score %d-%d / %d-%d\n", host.over_tick, guest.over_tick,
                   host.ram[SCORE0], host.ram[SCORE1], guest.ram[SCORE0], guest.ram[SCORE1]);
            if (!strcmp(leave, "none")) end_at = frames + 120;
        }
        bool leave_now = strcmp(leave, "none") && left_at < 0 &&
                         (leave_tick ? (host.phase == 3 && tick_of(&host) >= leave_tick) : (over && frames > 0));
        if (!leave_now && left_at < 0 && frames >= cap) {
            if (!leave_tick && over_shot) break;    /* over, and the cap reached in the 2 s after */
            capped = true;
            printf("CAP frame %d host tick %d: %s\n", frames, tick_of(&host),
                   leave_tick ? "the match has not reached the leave tick" : "the match is not over");
            if (!strcmp(leave, "none")) break;
            leave_now = true;                   /* pulled out to end the run; not judged */
        }
        if (leave_now) {
            stat_line(&host); stat_line(&guest);
            save_frame(&host, "before-leave"); save_frame(&guest, "before-leave");
            printf("LEAVE %s at frame %d host tick %d\n", leave, frames, tick_of(&host));
            power(&guest, false);
            left_at = frames;
            if (!strcmp(leave, "replug")) replug_at = frames + 60;
            end_at = frames + 15 * 60;
        }
        if (replug_at == frames) { power(&guest, true); guest.phase = 9; }
        if (left_at >= 0 && host.ram[STAT + 4] && end_at > frames + 120) end_at = frames + 120;
        if (end_at == frames) break;
    }
    double wall = now_s() - w0;
    stat_line(&host); stat_line(&guest);
    save_frame(&host, "end");
    if (guest.on) save_frame(&guest, "end");

    /* ---- the verdict ---- */
    int compared = 0, differ = 0, first_diff = -1, host_only = 0;
    for (int k = 0; k < MAX_TICK; k++) {
        if (host.have[k] && guest.have[k]) { compared++; if (host.sim[k] != guest.sim[k]) { differ++; if (first_diff < 0) first_diff = k; } }
        else if (host.have[k] != guest.have[k]) host_only++;
    }
    const uint8_t *h = host.ram;
    printf("RESULT sim hashes compared %d, differ %d (first at tick %d), on one side only %d\n", compared, differ, first_diff, host_only);
    printf("RESULT ran %d frames (%.1f s of 5200 time) in %.1f s of wall time\n", frames, frames / 60.0, wall);
    CHECK(host.phase >= 3 && guest.phase >= 3, "both consoles reached the match (host phase %d, guest %d)", host.phase, guest.phase);
    CHECK(compared >= 4, "at least 4 sim hashes on both sides (%d)", compared);
    CHECK(differ == 0, "sim hashes differ at %d ticks, first %d", differ, first_diff);
    for (int i = 7; i <= 0x0A; i++) CHECK(h[STAT + i] == 0, "host diagnostic STAT+%02X = %02X", i, h[STAT + i]);
    CHECK(h[STAT + 0x18] == 0, "host CRC mismatches (MIS) = %02X", h[STAT + 0x18]);
    if (capped) {
        if (leave_tick) CHECK(false, "match not at tick %d by frame %d", leave_tick, cap);
        else CHECK(false, "match not over by frame %d", cap);
        if (leave_tick) printf("RESULT match not at tick %d by frame %d\n", leave_tick, cap);
        else printf("RESULT match not over by frame %d\n", cap);
    } else if (!strcmp(leave, "none")) {
        CHECK(over_shot, "both reached GAME OVER");
        CHECK(host.over_tick == guest.over_tick, "GAME OVER at the same tick (%d, %d)", host.over_tick, guest.over_tick);
        CHECK(host.ram[SCORE0] == guest.ram[SCORE0] && host.ram[SCORE1] == guest.ram[SCORE1], "the same score on both");
        const uint8_t *gr = guest.ram;
        for (int i = 7; i <= 0x0A; i++) CHECK(gr[STAT + i] == 0, "guest diagnostic STAT+%02X = %02X", i, gr[STAT + i]);
        CHECK(gr[STAT + 0x18] == 0, "guest CRC mismatches (MIS) = %02X", gr[STAT + 0x18]);
    } else {
        CHECK(left_at >= 0, "the guest left");
        CHECK(h[STAT + 2] == 1 && h[STAT + 4] == 1, "host shows the peer-left screen (DROPPED %d, PSCR %d)", h[STAT + 2], h[STAT + 4]);
        int want_why = !strcmp(leave, "unplug") ? 0 : 1;
        CHECK(h[STAT + 3] == want_why, "host's notice is %s (WHY %d)", want_why ? "OPPONENT LEFT" : "CONNECTION LOST", h[STAT + 3]);
        printf("RESULT host notice: %s (WHY=%d) after %d frames\n", h[STAT + 3] ? "OPPONENT LEFT" : "CONNECTION LOST",
               h[STAT + 3], frames - left_at);
    }
    printf("VERDICT %s (%d failed)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
