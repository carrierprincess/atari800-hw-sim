/* fujinet_stock.c - the FujiNet with the stock firmware as a block: see fujinet_stock.h.
 *
 * The bytes between the ESP32's UART and NetSIO are handled as the FujiNet project's Altirra
 * device does it (fujinet-emulator-bridge/altirra-custom-device/netsio.atdevice, commit
 * 59d41f803cfbc42e2232cf1278e1abfd977bda6b), since that is what the firmware's NetSIO side is
 * built and tested against: the five command-frame bytes go as one data block after the
 * checksum byte; COMMAND going high sends COMMAND OFF with a sync request and the device's ACK
 * follows at once; the data frame of a write is held to the size the device names,
 * and its last byte goes with a sync request, its ACK about 1 ms (1800 machine cycles) later;
 * other bytes go one by one; nothing is sent toward the computer while it holds COMMAND low.
 * One change from that device: COMMAND ON goes when the COMMAND pin falls, as the ESP32 sees
 * the pin itself, not after the fifth byte. The Altirra device gets its bytes from the
 * emulated POKEY whole, at whatever rate; here they come through the ESP32's UART, and at the
 * wrong rate a frame comes out short or garbled. The firmware must still see the command, so
 * that it counts the bad frames and falls back to the other rate, as it does on the board. */
#define _GNU_SOURCE
#include "fujinet_stock.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "board_data.h"
#include "ic_models.h"
#include "net_sim.h"
#include "netsio_hub.h"

#define FN_CPU_HZ 1789773.0             /* the board is stepped at the Atari's machine cycle */
#define FN_STEP_PS ((ps_t)(1e12 / FN_CPU_HZ))
#define ATDEV_HZ 1789760.0              /* the Altirra device's own cycle figure */
#define DATA_ACK_PS (1800.0 * 1e12 / ATDEV_HZ)
#define SYNC_TIMEOUT_MS 1000            /* the hub waits 100 ms; this machine is often loaded */
#define LOG_MAX (256 * 1024)
#define EX_TEMPFAIL 75                  /* the firmware's "restart me" */

typedef struct {
    block_t   blk;
    port_t    sio;
    net_sim_t sim;
    int       p_esp, p_plug, p_usb;
    drive_t   plug_drv[SIO_PINS + 1];
    sio_jack_parts_t plug_parts;
    bool      usb, sio_5v, running;

    /* the ESP32's pins as its firmware sets them */
    uint8_t   tx_level, proceed_level, int_level;

    /* its UART, at the rate the firmware sets */
    double    bit_ps;
    bool      rx_busy;
    double    rx_next;
    int       rx_bit;
    unsigned  rx_shift;
    uint8_t   rx_prev, cmd_prev, mtr_prev;
    uint32_t  framing_errors;
    bool      tx_busy;
    double    tx_next, tx_hold;
    int       tx_bit;
    unsigned  tx_frame;
    uint8_t   tx_buf[NETSIO_MSG_MAX];
    int       tx_len, tx_pos;
    bool      ack_due;
    double    ack_at;
    uint8_t   ack_byte;

    /* the Altirra device's bookkeeping of the computer's bytes */
    uint8_t   out_buf[NETSIO_MSG_MAX];
    int       out_len, write_left;

    /* the firmware */
    netsio_hub_t *hub;
    pid_t     pid;
    int       log_fd;
    pthread_t log_thread;
    bool      log_thread_up;
    pthread_mutex_t log_mu;
    char     *log;
    size_t    log_len;
    uint32_t  starts;
    uint64_t  steps;
    char      program[PATH_MAX], sd[PATH_MAX], config[PATH_MAX], dir[PATH_MAX];
    char      status[256];
    FILE     *netsio_log;
} fsb_t;

static fsb_t *self(const block_t *b) { return b->self; }

/* ---- the log ---- */

static void log_add(fsb_t *f, const char *s, size_t n) {
    pthread_mutex_lock(&f->log_mu);
    if (n >= LOG_MAX) { s += n - LOG_MAX / 2; n = LOG_MAX / 2; }
    if (f->log_len + n > LOG_MAX) {
        size_t cut = f->log_len + n - LOG_MAX / 2;
        if (cut > f->log_len) cut = f->log_len;
        memmove(f->log, f->log + cut, f->log_len - cut);
        f->log_len -= cut;
    }
    memcpy(f->log + f->log_len, s, n);
    f->log_len += n;
    pthread_mutex_unlock(&f->log_mu);
}

static void log_line(fsb_t *f, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void log_line(fsb_t *f, const char *fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof line - 2) n = (int)sizeof line - 2;
    line[n++] = '\n';
    log_add(f, "[fujibench] ", 12);
    log_add(f, line, (size_t)n);
}

static void *log_reader(void *p) {
    fsb_t *f = p;
    char buf[4096];
    char path[PATH_MAX + 16];
    snprintf(path, sizeof path, "%s/fujinet.log", f->dir);
    FILE *file = fopen(path, "a");
    for (;;) {
        ssize_t n = read(f->log_fd, buf, sizeof buf);
        if (n <= 0) { if (n < 0 && errno == EINTR) continue; break; }
        log_add(f, buf, (size_t)n);
        if (file) { fwrite(buf, 1, (size_t)n, file); fflush(file); }
    }
    if (file) fclose(file);
    return NULL;
}

/* ---- the firmware's process ---- */

/* The firmware's config: the starting file with its [BOIP] section pointed at the hub. Written
 * once; after that it is the firmware's own, as its flash would be. */
static bool write_config(fsb_t *f, const char *path) {
    if (access(path, F_OK) == 0) {
        /* keep what the firmware saved, but the hub's port is new each time the block is made */
        FILE *in = fopen(path, "r");
        if (!in) return false;
        char *text = NULL;
        size_t cap = 0;
        FILE *mem = open_memstream(&text, &cap);
        char line[1024];
        bool in_boip = false;
        while (fgets(line, sizeof line, in)) {
            if (line[0] == '[') in_boip = !strncasecmp(line, "[BOIP]", 6);
            if (!in_boip) fputs(line, mem);
        }
        fclose(in);
        fprintf(mem, "[BOIP]\nenabled=1\nhost=127.0.0.1\nport=%d\n\n", netsio_hub_port(f->hub));
        fclose(mem);
        FILE *out = fopen(path, "w");
        if (out) { fputs(text, out); fclose(out); }
        free(text);
        return out != NULL;
    }
    char src[PATH_MAX + 16];
    if (f->config[0]) snprintf(src, sizeof src, "%s", f->config);
    else {
        snprintf(src, sizeof src, "%s", f->program);
        char *slash = strrchr(src, '/');
        snprintf(slash ? slash + 1 : src, sizeof src - (size_t)(slash ? slash + 1 - src : 0), "fnconfig.ini");
    }
    FILE *in = fopen(src, "r");
    FILE *out = fopen(path, "w");
    if (!out) { if (in) fclose(in); return false; }
    if (in) {
        char line[1024];
        bool in_boip = false;
        while (fgets(line, sizeof line, in)) {
            if (line[0] == '[') in_boip = !strncasecmp(line, "[BOIP]", 6);
            if (!in_boip) fputs(line, out);
        }
        fclose(in);
    }
    fprintf(out, "\n[BOIP]\nenabled=1\nhost=127.0.0.1\nport=%d\n\n", netsio_hub_port(f->hub));
    fclose(out);
    return true;
}

static int free_tcp_port(void) {
    int s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) return 0;
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t al = sizeof a;
    int port = 0;
    if (bind(s, (struct sockaddr *)&a, sizeof a) == 0 && getsockname(s, (struct sockaddr *)&a, &al) == 0)
        port = ntohs(a.sin_port);
    close(s);
    return port;
}

static void fw_start(fsb_t *f) {
    if (f->pid > 0 || !f->hub) return;
    if (!f->program[0]) { log_line(f, "no FujiNet-PC program set: the module has nothing to run"); return; }
    char cfg[PATH_MAX + 32];
    snprintf(cfg, sizeof cfg, "%s/fnconfig.ini", f->dir);
    if (!write_config(f, cfg)) { log_line(f, "cannot write %s", cfg); return; }
    char cwd[PATH_MAX];
    snprintf(cwd, sizeof cwd, "%s", f->program);
    char *slash = strrchr(cwd, '/');
    if (slash) *slash = 0; else snprintf(cwd, sizeof cwd, ".");
    char url[64];
    snprintf(url, sizeof url, "http://127.0.0.1:%d", free_tcp_port());

    int pipefd[2];
    if (pipe2(pipefd, O_CLOEXEC) < 0) { log_line(f, "pipe: %s", strerror(errno)); return; }
    pid_t pid = fork();
    if (pid < 0) { close(pipefd[0]); close(pipefd[1]); log_line(f, "fork: %s", strerror(errno)); return; }
    if (pid == 0) {
        dup2(pipefd[1], 1);
        dup2(pipefd[1], 2);
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) dup2(devnull, 0);
        setpgid(0, 0);
        prctl(PR_SET_PDEATHSIG, SIGKILL);       /* the module goes when the bench does */
        if (getppid() == 1) _exit(127);
        if (chdir(cwd) < 0) _exit(127);
        char *argv[10];
        int n = 0;
        argv[n++] = f->program;
        argv[n++] = "-c"; argv[n++] = cfg;
        argv[n++] = "-u"; argv[n++] = url;
        if (f->sd[0]) { argv[n++] = "-s"; argv[n++] = f->sd; }
        argv[n] = NULL;
        execv(f->program, argv);
        _exit(127);
    }
    close(pipefd[1]);
    f->pid = pid;
    f->log_fd = pipefd[0];
    f->starts++;
    log_line(f, "started %s (pid %ld), NetSIO hub 127.0.0.1:%d, web %s, SD %s",
             f->program, (long)pid, netsio_hub_port(f->hub), url, f->sd[0] ? f->sd : "(none)");
    f->log_thread_up = pthread_create(&f->log_thread, NULL, log_reader, f) == 0;
}

static void fw_reap(fsb_t *f, int status) {
    if (f->log_thread_up) pthread_join(f->log_thread, NULL);
    f->log_thread_up = false;
    close(f->log_fd);
    f->log_fd = -1;
    f->pid = 0;
    netsio_hub_drop(f->hub);
    if (WIFEXITED(status)) log_line(f, "the firmware exited with code %d", WEXITSTATUS(status));
    else if (WIFSIGNALED(status)) log_line(f, "the firmware ended on signal %d", WTERMSIG(status));
}

/* The ESP32 loses its supply: the firmware stops where it is. */
static void fw_stop(fsb_t *f) {
    if (f->pid <= 0) return;
    pid_t pid = f->pid;
    kill(pid, SIGKILL);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    fw_reap(f, status);
}

/* Has the firmware ended on its own? It asks to be started again with code 75. */
static void fw_check(fsb_t *f) {
    if (f->pid <= 0) return;
    int status = 0;
    pid_t r = waitpid(f->pid, &status, WNOHANG);
    if (r != f->pid) return;
    fw_reap(f, status);
    if (f->running && WIFEXITED(status) && WEXITSTATUS(status) == EX_TEMPFAIL) fw_start(f);
}

/* ---- the board ---- */

/* U1, the ESP32-WROVER, with the stock firmware's pin use (fujinet-atari-v1): IO21 the UART's
 * transmit onto U4's DATA IN buffer, IO22 PROCEED and IO26 INTERRUPT through U3, IO27 CLOCK IN
 * held released; the inputs IO33 (DATA OUT, pulled up inside), IO39 (COMMAND, R12 on the
 * board) and IO36 (MOTOR). */
static void esp_eval(net_sim_t *s, sim_part_t *p) {
    fsb_t *f = p->user;
    pin_out(s, p, 33, f->tx_level ? DRV_HI : DRV_LO);
    pin_out(s, p, 36, f->proceed_level ? DRV_HI : DRV_LO);
    pin_out(s, p, 11, f->int_level ? DRV_HI : DRV_LO);
    pin_out(s, p, 12, DRV_HI);
    pin_out(s, p, 9, DRV_PULLUP);
    pin_out(s, p, 5, DRV_PULLUP);
}
static const ic_type_t IC_ESP32_STOCK = {
    .name = "ESP32-WROVER",
    .pins = "GND:P 3V3:P EN:m IO36:m IO39:B IO34:m IO35:m IO32:m IO33:B IO25:m IO26:O IO27:O IO14:m IO12:m "
    "GND:P IO13:m SD2:m SD3:m CMD:m CLK:m SD0:m SD1:m IO15:m IO2:m IO0:m IO4:m NC:m NC:m IO5:m "
    "IO18:m IO19:m NC:m IO21:O RXD0:m TXD0:m IO22:O IO23:m GND:P",
    .eval = esp_eval, .tech = TECH_CMOS,
};

static void diode_eval(net_sim_t *s, sim_part_t *p) {
    pin_out(s, p, 2, pin_in(s, p, 1) == 1 ? DRV_HI : DRV_Z);
}
static const ic_type_t IC_STOCK_DIODE = { .name = "DIODE", .pins = "A:M K:O", .eval = diode_eval, .tech = TECH_CMOS };

static void plug_eval(net_sim_t *s, sim_part_t *p) {
    fsb_t *f = p->user;
    for (int pin = 1; pin <= SIO_PINS; pin++)
        if (pin != SIO_GND_A && pin != SIO_GND_B) pin_out(s, p, pin, f->plug_drv[pin]);
}
static const ic_type_t IC_STOCK_PLUG = {
    .name = "SIO PLUG", .pins = "1:B 2:B 3:B 4:m 5:B 6:m 7:B 8:B 9:B 10:B 11:B 12:B 13:B",
    .eval = plug_eval, .tech = TECH_CMOS,
};

static void usb_eval(net_sim_t *s, sim_part_t *p) {
    fsb_t *f = p->user;
    pin_out(s, p, 2, f->usb ? DRIVE(S_SUPPLY, 1) : DRV_PULLDN);
}
static const ic_type_t IC_STOCK_USB = { .name = "USB-C", .pins = "GND:m VBUS:O", .eval = usb_eval, .tech = TECH_CMOS };

static int rail_of(const char *net) { return !strcmp(net, "FN$GND") ? RAIL_GND : RAIL_NONE; }

static int kind_of(const char *ref) {
    const char *r = !strncmp(ref, "FN_", 3) ? ref + 3 : ref;
    if (r[0] == 'U' || r[0] == 'Q' || !strcmp(r, "D7") || !strcmp(r, "D8")) return PART_IC;
    if (r[0] == 'J') return PART_CONNECTOR;
    if (r[0] == 'R') return PART_RESISTOR;
    return PART_OTHER;
}

static int pad_pin(const net_sim_t *s, int part, const char *pad) {
    if (part < 0) return -1;
    const sim_part_t *p = &s->parts[part];
    for (int i = 0; i < p->npins; i++)
        if (!strcmp(s->bd->pads[p->first_pin + i].name, pad)) return p->first_pin + i;
    return -1;
}

static void join_pads(net_sim_t *s, const char *ref, const char *pad_a, const char *pad_b) {
    int part = net_sim_find_part(s, ref);
    if (part < 0 || s->parts[part].removed || s->parts[part].rfault == RF_OPEN) return;
    int a = pad_pin(s, part, pad_a), b = pad_pin(s, part, pad_b);
    if (a < 0 || b < 0 || s->pins[a].net < 0 || s->pins[b].net < 0) return;
    if (s->pins[a].fault == PF_OPEN || s->pins[b].fault == PF_OPEN) return;
    net_sim_join(s, s->pins[a].net, s->pins[b].net);
}

static void wake_all(net_sim_t *s) {
    for (int i = 0; i < s->nparts; i++)
        if (s->parts[i].eval && !s->parts[i].dead) net_sim_mark_dirty(s, i);
}

/* The ESP32 at power-on: its UART idle at 19,200 baud, its open-drain outputs released. */
static void esp_reset(fsb_t *f) {
    f->tx_level = f->proceed_level = f->int_level = 1;
    f->bit_ps = 1e12 / 19200.0;
    f->rx_busy = f->tx_busy = f->ack_due = false;
    f->rx_prev = f->cmd_prev = 1;
    f->mtr_prev = 0;
    f->tx_len = f->tx_pos = 0;
    f->tx_hold = 0;
    f->out_len = f->write_left = 0;
}

static void fs_rebuild(fsb_t *f) {
    net_sim_t *s = &f->sim;
    net_sim_join_begin(s);
    join_pads(s, "FN_R21", "1", "2");
    join_pads(s, "FN_S5", "1", "2");
    net_sim_rebuild(s);
    wake_all(s);
    net_sim_settle(s);
    for (int round = 0; round < 8; round++) {
        bool changed = false;
        for (int i = 0; i < s->nparts; i++) {
            uint8_t power = s->parts[i].power;
            bool dead = s->parts[i].dead;
            net_sim_update_part_power(s, i);
            if (s->parts[i].power != power || s->parts[i].dead != dead) changed = true;
        }
        if (!changed) break;
        net_sim_rebuild(s);
        wake_all(s);
        net_sim_settle(s);
    }
    sio_jack_parts_read(&f->plug_parts, s, f->p_plug);
    bool running = f->p_esp >= 0 && !s->parts[f->p_esp].dead && s->parts[f->p_esp].power == PWR_OK;
    if (running && !f->running) { esp_reset(f); f->running = true; fw_start(f); }
    else if (!running && f->running) { f->running = false; fw_stop(f); esp_reset(f); }
}

static bool strong(drive_t d, int level) { return DRV_STRENGTH(d) >= S_STRONG && DRV_LEVEL(d) == level; }

static bool take_inputs(fsb_t *f) {
    port_t *p = &f->sio;
    bool ground = strong(p->in[SIO_GND_A], 0) || strong(p->in[SIO_GND_B], 0), changed = false;
    for (int pin = 1; pin <= SIO_PINS; pin++) {
        drive_t d = ground ? p->in[pin] : DRV_Z;
        if (pin == SIO_READY && DRV_STRENGTH(d) == S_Z) d = DRV_PULLDN;
        if (d != f->plug_drv[pin]) { f->plug_drv[pin] = d; changed = true; }
    }
    if (changed) net_sim_mark_dirty(&f->sim, f->p_plug);
    bool sio_5v = ground && strong(p->in[SIO_READY], 1);
    if (sio_5v == f->sio_5v) return false;
    f->sio_5v = sio_5v;
    return true;
}

static void give_outputs(fsb_t *f) {
    net_sim_t *s = &f->sim;
    const sim_part_t *pl = &s->parts[f->p_plug];
    for (int pin = 1; pin <= SIO_PINS; pin++) {
        int pi = part_pin(pl, pin);
        drive_t d = DRV_Z;
        if (pi >= 0 && s->pins[pi].root >= 0 && s->pins[pi].fault != PF_OPEN) {
            if (s->nets[s->pins[pi].root].rail == RAIL_GND) d = f->running ? DRIVE(S_SUPPLY, 0) : DRV_Z;
            else d = net_sim_drive_except(s, pi, pi);
        }
        f->sio.out[pin] = d;
    }
}

/* ---- the computer's bytes, toward the firmware (netsio.atdevice) ---- */

static void out_flush(fsb_t *f) {
    if (!f->out_len) return;
    netsio_hub_send(f->hub, f->out_len > 1 ? NETSIO_DATA_BLOCK : NETSIO_DATA_BYTE, f->out_buf, f->out_len);
    f->out_len = 0;
}

static void ack_after(fsb_t *f, uint8_t ack, double at) {
    /* an ACK cuts short whatever was going to the computer ("Sync ACK while still sending") */
    f->tx_len = f->tx_pos = 0;
    f->ack_due = true;
    f->ack_byte = ack;
    f->ack_at = at;
}

static void got_byte(fsb_t *f, uint8_t b, bool cmd_low, double t) {
    if (f->write_left > 0) {
        if (--f->write_left == 0) {
            if (cmd_low) {                      /* the command frame's checksum byte */
                f->out_buf[f->out_len++] = b;
                out_flush(f);
            } else {                            /* the last byte of a write's data frame */
                out_flush(f);
                uint8_t ack;
                uint16_t ws;
                if (netsio_hub_sync(f->hub, NETSIO_DATA_BYTE_SYNC, &b, 1, SYNC_TIMEOUT_MS, &ack, &ws)) {
                    ack_after(f, ack, t + DATA_ACK_PS);
                    f->write_left = ws;
                }
            }
        } else {
            f->out_buf[f->out_len++] = b;
            if (f->out_len == 65) out_flush(f);
        }
    } else {
        netsio_hub_send(f->hub, NETSIO_DATA_BYTE, &b, 1);
    }
}

static void command_edge(fsb_t *f, bool low, double t) {
    if (low) {
        out_flush(f);                           /* a short data frame goes as it is */
        f->write_left = 5;
        netsio_hub_send(f->hub, NETSIO_COMMAND_ON, NULL, 0);
        return;
    }
    out_flush(f);                               /* a short command frame goes as it is */
    uint8_t ack;
    uint16_t ws;
    f->write_left = 0;
    if (netsio_hub_sync(f->hub, NETSIO_COMMAND_OFF_SYNC, NULL, 0, SYNC_TIMEOUT_MS, &ack, &ws)) {
        ack_after(f, ack, t);
        f->write_left = ws;
    }
}

/* ---- the UART ---- */

static void uart_rx(fsb_t *f, uint8_t level, bool cmd_low, double t) {
    if (!f->rx_busy) {
        if (f->rx_prev && !level) {
            f->rx_busy = true;
            f->rx_bit = 0;
            f->rx_shift = 0;
            f->rx_next = t + 1.5 * f->bit_ps;
        }
    } else {
        while (f->rx_busy && t >= f->rx_next) {
            if (f->rx_bit < 8) f->rx_shift |= (unsigned)level << f->rx_bit;
            else {
                /* a byte with a low stop bit is still put in the FIFO, its frame error flagged
                 * (ESP-IDF's UART driver hands it to the firmware like any other) */
                f->rx_busy = false;
                if (!level) f->framing_errors++;
                got_byte(f, (uint8_t)f->rx_shift, cmd_low, t);
            }
            f->rx_bit++;
            f->rx_next += f->bit_ps;
        }
    }
    f->rx_prev = level;
}

static void tx_byte(fsb_t *f, uint8_t b, double t) {
    f->tx_frame = ((unsigned)b << 1) | 0x200u;  /* start, eight data bits, stop */
    f->tx_bit = 0;
    f->tx_busy = true;
    f->tx_level = 0;
    f->tx_next = t + f->bit_ps;
}

/* One message from the firmware, in the order it came. */
static void take_message(fsb_t *f, const netsio_msg_t *m, double t) {
    switch (m->id) {
    case NETSIO_DATA_BYTE:
    case NETSIO_DATA_BLOCK:
        memcpy(f->tx_buf, m->arg, m->len);
        f->tx_len = m->len;
        f->tx_pos = 0;
        break;
    /* PROCEED ON/OFF carry IO22's level, not "asserted": the firmware's set_proceed(level) sends
     * ON for a high pin (NetSIO::setProceed), and it holds the pin high with nothing to say
     * (set_proceed(!hasUpdate)), as on the board, where U3 then lets the line float up. */
    case NETSIO_PROCEED_ON: f->proceed_level = 1; break;
    case NETSIO_PROCEED_OFF: f->proceed_level = 0; break;
    case NETSIO_INTERRUPT_ON: f->int_level = 0; break;
    case NETSIO_INTERRUPT_OFF: f->int_level = 1; break;
    case NETSIO_SPEED_CHANGE:
        if (m->len >= 4) {
            uint32_t baud = m->arg[0] | m->arg[1] << 8 | m->arg[2] << 16 | (uint32_t)m->arg[3] << 24;
            if (baud) {
                /* the ESP32's UART runs both ways at the rate its firmware sets; what the computer
                 * sends at another rate is garbled by the UART itself, so the firmware is told
                 * its peer is at its own rate and does not garble it again */
                f->bit_ps = 1e12 / (double)baud;
                netsio_hub_send(f->hub, NETSIO_SPEED_CHANGE, m->arg, 4);
            }
        }
        break;
    case NETSIO_BUS_IDLE:
        if (m->len >= 2) f->tx_hold = t + (double)(m->arg[0] | m->arg[1] << 8) * 1e9;
        break;
    default:
        break;
    }
}

static void uart_tx(fsb_t *f, bool cmd_low, double t) {
    while (f->tx_busy && t >= f->tx_next) {
        f->tx_bit++;
        if (f->tx_bit >= 10) { f->tx_busy = false; f->tx_level = 1; break; }
        f->tx_level = (uint8_t)((f->tx_frame >> f->tx_bit) & 1u);
        f->tx_next += f->bit_ps;
    }
    if (f->tx_busy) return;
    if (f->ack_due) {
        if (t >= f->ack_at) { f->ack_due = false; tx_byte(f, f->ack_byte, t); }
        return;
    }
    if (t < f->tx_hold) return;
    for (;;) {
        if (f->tx_pos < f->tx_len) {
            if (cmd_low) { f->tx_len = f->tx_pos = 0; continue; }   /* "Byte to computer while command is asserted" */
            tx_byte(f, f->tx_buf[f->tx_pos++], t);
            return;
        }
        if (!netsio_hub_waiting(f->hub)) return;
        netsio_msg_t m;
        if (!netsio_hub_pop(f->hub, &m)) return;
        take_message(f, &m, t);
        if (t < f->tx_hold) return;
    }
}

/* ---- the block ---- */

static void fs_settle(block_t *b) {
    fsb_t *f = self(b);
    if (take_inputs(f)) fs_rebuild(f);
    net_sim_settle(&f->sim);
    give_outputs(f);
}

static ps_t fs_step(block_t *b) {
    fsb_t *f = self(b);
    net_sim_t *s = &f->sim;
    if (take_inputs(f)) fs_rebuild(f);
    net_sim_settle(s);
    if ((++f->steps & 0xFFFF) == 0) fw_check(f);
    if (f->running) {
        sim_part_t *pe = &s->parts[f->p_esp];
        double t = (double)b->now;
        uint8_t cmd = pin_in(s, pe, 5) != 0, data = pin_in(s, pe, 9) != 0, mtr = pin_in(s, pe, 4) == 1;
        uint8_t was_tx = f->tx_level, was_proc = f->proceed_level, was_int = f->int_level;
        if (mtr != f->mtr_prev) {
            f->mtr_prev = mtr;
            netsio_hub_send(f->hub, mtr ? NETSIO_MOTOR_ON : NETSIO_MOTOR_OFF, NULL, 0);
        }
        if (cmd != f->cmd_prev) {
            f->cmd_prev = cmd;
            command_edge(f, !cmd, t);
        }
        uart_rx(f, data, !cmd, t);
        uart_tx(f, !cmd, t);
        if (f->tx_level != was_tx || f->proceed_level != was_proc || f->int_level != was_int) {
            net_sim_mark_dirty(s, f->p_esp);
            net_sim_settle(s);
        }
    }
    give_outputs(f);
    s->cycle++;
    return b->now + FN_STEP_PS;
}

static void fs_plugged(block_t *b, port_t *p) { (void)p; fs_settle(b); }

static void fs_power(block_t *b, bool on) {
    fsb_t *f = self(b);
    if (f->usb == on) return;
    f->usb = on;
    net_sim_mark_dirty(&f->sim, f->p_usb);
    fs_rebuild(f);
    give_outputs(f);
}

static const char *fs_set(block_t *b, const char *key, const char *value) {
    fsb_t *f = self(b);
    char *dst = !strcmp(key, "program") ? f->program : !strcmp(key, "sd") ? f->sd :
                !strcmp(key, "config") ? f->config : NULL;
    if (!dst) return "no such parameter (program, sd, config)";
    if (!value) value = "";
    if (value[0] && value[0] != '/') {          /* the firmware runs in its own folder */
        char *abs = realpath(value, NULL);
        if (!abs) return "no such file or folder";
        snprintf(dst, PATH_MAX, "%s", abs);
        free(abs);
    } else snprintf(dst, PATH_MAX, "%s", value);
    return NULL;
}

static block_t *fs_create(void) {
    fsb_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->log = malloc(LOG_MAX);
    if (!f->log || !port_init_wires(&f->sio, &f->blk, "SIO", SIO_FAMILY, SIO_PINS)) { free(f->log); free(f); return NULL; }
    pthread_mutex_init(&f->log_mu, NULL);
    f->log_fd = -1;
    f->blk.cls = &FUJINET_STOCK_BLOCK;
    f->blk.self = f;
    snprintf(f->blk.name, sizeof f->blk.name, "FujiNet (stock)");
    f->sio.parts = &f->plug_parts;
    f->blk.ports = &f->sio;
    f->blk.nports = 1;

    const char *dflt = getenv("FUJIBENCH_FUJINET_PC");
    if (dflt) fs_set(&f->blk, "program", dflt);
    const char *tmp = getenv("TMPDIR");
    snprintf(f->dir, sizeof f->dir, "%s/fujibench-fnpc-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    if (!mkdtemp(f->dir)) f->dir[0] = 0;
    f->hub = netsio_hub_open();
    if (!f->hub) log_line(f, "cannot open the NetSIO hub's socket");
    else if (getenv("FUJIBENCH_NETSIO_LOG") && f->dir[0]) {   /* every NetSIO datagram, for study */
        char path[PATH_MAX + 16];
        snprintf(path, sizeof path, "%s/netsio.log", f->dir);
        f->netsio_log = fopen(path, "w");
        netsio_hub_trace(f->hub, f->netsio_log);
    }

    net_sim_desc_t desc = { .rail_of = rail_of, .kind_of = kind_of, .cycles_per_us = FN_CPU_HZ / 1e6 };
    net_sim_t *s = &f->sim;
    net_sim_init(s, &bd_fujinet, &desc);
    for (int i = 0; i < s->nparts; i++) s->parts[i].user = f;
    static const struct { const char *ref; const ic_type_t *type; } parts[] = {
        { "FN_U1", &IC_ESP32_STOCK }, { "FN_U3", &IC_74LS07 }, { "FN_U4", &IC_74LS07 }, { "FN_U5", &IC_XC6220 },
        { "FN_Q3", &IC_NFET }, { "FN_Q2", &IC_PFET }, { "FN_D7", &IC_STOCK_DIODE }, { "FN_D8", &IC_STOCK_DIODE },
        { "FN_J1", &IC_STOCK_PLUG }, { "FN_J2", &IC_STOCK_USB },
    };
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        int idx = net_sim_find_part(s, parts[i].ref);
        if (idx >= 0) ic_bind_type(s, idx, parts[i].type);
    }
    f->p_esp = net_sim_find_part(s, "FN_U1");
    f->p_plug = net_sim_find_part(s, "FN_J1");
    f->p_usb = net_sim_find_part(s, "FN_J2");
    for (int i = 0; i < s->nparts; i++) {
        sim_part_t *p = &s->parts[i];
        if (p->kind != PART_RESISTOR || p->npins != 2) continue;
        int p1 = p->first_pin, p2 = p1 + 1, n1 = s->pins[p1].net, n2 = s->pins[p2].net;
        if (n1 >= 0 && s->nets[n1].rail == RAIL_GND) passive_configure(s, i, PASSIVE_PULLDOWN, p2, p1);
        else if (n2 >= 0 && s->nets[n2].rail == RAIL_GND) passive_configure(s, i, PASSIVE_PULLDOWN, p1, p2);
    }
    for (int pin = 0; pin <= SIO_PINS; pin++) f->plug_drv[pin] = DRV_Z;
    f->plug_drv[SIO_READY] = DRV_PULLDN;
    esp_reset(f);
    fs_rebuild(f);
    give_outputs(f);
    return &f->blk;
}

static void fs_destroy(block_t *b) {
    fsb_t *f = self(b);
    fw_stop(f);
    netsio_hub_close(f->hub);
    if (f->netsio_log) fclose(f->netsio_log);
    net_sim_free(&f->sim);
    port_free(&f->sio);
    pthread_mutex_destroy(&f->log_mu);
    free(f->log);
    free(f);
}

static const board_data_t *fs_board(block_t *b) { (void)b; return &bd_fujinet; }
static net_sim_t *fs_sim(block_t *b) { return &self(b)->sim; }
static const char *fs_board_file(block_t *b) { (void)b; return "hardware/fujinet/fujinet.kicad_pcb"; }

const block_class_t FUJINET_STOCK_BLOCK = {
    .type = "fujinet-stock", .title = "FujiNet (stock firmware)",
    .create = fs_create, .destroy = fs_destroy,
    .power = fs_power, .step = fs_step, .settle = fs_settle, .plugged = fs_plugged,
    .board = fs_board, .sim = fs_sim, .board_file = fs_board_file, .set = fs_set,
};

bool fujinet_stock_usb_power(const block_t *b) { return self(b)->usb; }
bool fujinet_stock_running(const block_t *b) { return self(b)->running; }
bool fujinet_stock_connected(const block_t *b) { return self(b)->hub && netsio_hub_connected(self(b)->hub); }
long fujinet_stock_pid(const block_t *b) { return (long)self(b)->pid; }
const char *fujinet_stock_dir(const block_t *b) { return self(b)->dir; }

size_t fujinet_stock_log(const block_t *b, char *out, size_t max) {
    fsb_t *f = self(b);
    if (!max) return 0;
    fw_check(f);
    pthread_mutex_lock(&f->log_mu);
    size_t n = f->log_len < max - 1 ? f->log_len : max - 1;
    memcpy(out, f->log + f->log_len - n, n);
    out[n] = 0;
    pthread_mutex_unlock(&f->log_mu);
    return n;
}

const char *fujinet_stock_status(const block_t *b) {
    fsb_t *f = self(b);
    fw_check(f);
    netsio_stats_t st = f->hub ? netsio_hub_stats(f->hub) : (netsio_stats_t){ 0 };
    snprintf(f->status, sizeof f->status,
             "%s%s; NetSIO %llu out, %llu in, %llu syncs (%llu unanswered); %u UART framing errors",
             !f->running ? "no supply" : f->pid > 0 ? "firmware running" : "firmware not running",
             fujinet_stock_connected(b) ? ", connected" : "",
             (unsigned long long)st.to_device, (unsigned long long)st.from_device,
             (unsigned long long)st.syncs, (unsigned long long)st.sync_timeouts, f->framing_errors);
    return f->status;
}
