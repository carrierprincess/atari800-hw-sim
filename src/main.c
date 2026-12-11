/* main.c - fujibench entry point (graphical workbench & headless test runner).
 *
 * Usage:
 *   ./fujibench [cart.rom | cart.car | prog.xex] [--nobasic] [--fault SPEC]...
 *
 *   ./fujibench --headless FRAMES [--shot out.png] [--text] [--nets]
 *                     [--nobasic] [--fault SPEC]... [--at FRAME:SPEC]... [file]
 *
 * Environment:
 *   A800HW_TYPE=$'PRINT 2+2\n'   type text on the Atari 800 keyboard after boot
 *   A800HW_PASTE=$'10 PRINT 1\n'  paste text as the window's paste does: each key waits for the computer
 *   A800HW_COPY=1                 print what the window's copy-screen would put on the clipboard
 *   A800HW_OS_ROM=file            a 10K OS image for the 800 in place of the built-in one
 *   A800HW_TYPE_AT=1400           frame to start typing at (default: just after boot)
 *                                 a '~' in the typed text waits 60 frames before the next key,
 *                                 '^x' types CTRL+x (^- and ^= are the cursor keys)
 *   A800HW_WAV=out.wav            record the audio of a headless run (44.1 kHz mono)
 *   A800HW_DUMP_RAM=ram.bin       after a headless run in fast mode, write the 48K RAM image
 *   A800HW_JOY=1:UF                 hold a joystick: port 1-4, then U D L R F (up down left right fire)
 *   A800HW_POWER=FN_                print the power state of every part whose ref starts with FN_
 *   A800HW_FN_TRACE=1             log every SIO command frame the FujiNet sees
 *   A800HW_FUJINET_SD=DIR         folder the FujiNet serves as its SD host
 *   A800HW_CPU_TRACE=path:start_frame:frames   one text line per instruction in those frames
 *   A800HW_CART_TRACE=1           log every access the cartridge sees on its control page ($D5xx)
 *   A800HW_PIN_SLICE=2000         run the first N cycles of every frame at pin level, as the UI does
 *   A800HW_DISPLAYS=ntsc,pal:mon  the sets on the window's bench and each one's cable: rf (default), mon, none,
 *                                 or off (cabled, mains switch off); "none" for no sets
 *   A800HW_TV_PLACE=X,Y,W         put the first set at X,Y on the bench, W wide (mm from the computer board's origin)
 *   A800HW_TV_FULL=1              start with the first set's picture filling the window (F11 or Esc leaves)
 *   A800HW_LAYOUT=none            ignore and do not save the bench layout ($XDG_CONFIG_HOME/fujibench/bench-layout)
 *   A800HW_PALETTE=0|1            the Devices window closed or open, whatever the layout file says
 *   --tv-shot OUT.png [--tv ntsc|pal] [--tv-monitor] [--tv-cable rf|monitor|none] [--tv-off]
 *                                 headless: a television block cabled to the computer; its picture at the end.
 *                                 --tv-cable moves the cable without moving the set's input selector
 *   --save-disk PATH              after a headless run, save D1:'s diskette to PATH
 *   POWER:cycle (as an --at spec) switches the computer off and on
 *   DRIVE_CODE:1 (as --fault or --at) sets the 810's rear drive-code switches (0 = D1:)
 *
 * Fault SPEC examples:
 *   A302:removed      S1_Z512.14:gnd    S2_Z505:removed    A401.20:open
 *   Z105:removed      R403:open         X101:open          CARD_RAM2:removed
 *   CARD_RAM3:removed RESET:pressed     OPTION:pressed */

#include "app_icon.h"
#include "sokol_headers.h"
#include "atari800.h"
#include "paste.h"
#include "cartridge.h"
#include "bench_cart.h"
#include "bench_fujinet.h"
#include "png_out.h"
#include "tv.h"
#include "vidout.h"
#include "bench_monitor.h"
#include "bench_joystick.h"
#include "blocks/joystick/joystick.h"
#include "ui.h"
#include "machine.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static struct {
    const char *file;
    bool nobasic;
    bool fuji_basic;
    bool m800;
    bool xl;
    bool xe;
    const char *shot;
    const char *screenshot;
    const char *theme;
    bool no_live;
    int  headless_frames;
    bool vbxe;
    const char *vbxe_shot;
    bool pal;
    const char *tv_shot;        /* PNG of what the TV set shows at the end of a headless run */
    int  tv_std;                /* -1: the set that matches the machine */
    bool tv_monitor;            /* use the monitor jack, not RF */
    const char *tv_cable;       /* where the set's cable is: "rf", "monitor" or "none"; NULL: the jack that suits its input */
    bool tv_off;                /* the set's mains switch is off */
    int  ui_frames;
    const char *faults[64];
    int  nfaults;
    int  fault_after;
    struct { int frame; const char *spec; } at[64];
    int  nat;
    const char *scope;
    const char *inspect;
    const char *pin[6];
    int fast;               /* -1 default, 0 off, 1 on */
    const char *rom810;
    const char *hex[4];
    int nhex;
    bool disk_view;
    int simple_drive;
    const char *machine;        /* a computer from the catalog (machine.h) instead of an Atari */
    int no_flux;
    int drive;              /* -1 default, 0 removed, 1 attached */
    bool fujinet;           /* plug the FujiNet into the SIO port */
    const char *fujinet_sd; /* folder served as the FujiNet's SD host */
    const char *save_disk;
    int npin;
    bool view_set;
    float vx, vy, vzoom;
    bool browse;
    bool text, nets, regs;
} args = { .ui_frames = 60, .fast = -1, .drive = -1, .tv_std = -1 };

static atari800_t *board;

static void apply_initial_faults(void) {
    for (int i = 0; i < args.nfaults; i++)
        if (!atari800_apply_fault_spec(board, args.faults[i]))
            fprintf(stderr, "bad fault spec: %s\n", args.faults[i]);
}

static void report_contentions(void) {
    net_sim_t *s = &board->sim;
    int count = 0;
    for (int i = 0; i < s->nnets; i++) {
        if (!board->st_fight[i]) continue;
        printf("contention on net %s (%u steps)\n", s->nets[i].name, board->st_fight[i]);
        count++;
    }
    if (!count) printf("contentions: none\n");
}

/* A800HW_LA="J204.7,J204.5,J204.3": probe those pins on the logic analyzer, trigger on the first
 * one falling, and print what the record decodes to at the end (SIO command frames on the
 * second channel, byte count on the third). */
static void la_headless_setup(const char *spec) {
    char buf[256];
    snprintf(buf, sizeof(buf), "%s", spec);
    for (char *t = strtok(buf, ","); t; t = strtok(NULL, ",")) {
        char *dot = strchr(t, '.');
        if (!dot) continue;
        *dot = 0;
        int part = net_sim_find_part(&board->sim, t);
        int pin = part >= 0 ? part_pin(&board->sim.parts[part], atoi(dot + 1)) : -1;
        if (pin < 0 || logic_add_pin(board, pin) < 0) fprintf(stderr, "LA: no pin %s.%s\n", t, dot + 1);
    }
    board->la.trig_kind = LT_FALL;
    board->la.trig_ch = 0;
    logic_start(&board->la, LA_ARMED, board->sim.cycle);
}

static void la_headless_report(void) {
    logic_t *la = &board->la;
    static const char *st[] = { "off", "running", "armed", "triggered", "done" };
    printf("LA: %s, %llu samples, sources", st[la->state], (unsigned long long)la->wr);
    for (int c = 0; c < la->nch; c++) printf(" %d", la->src[c]);
    printf("\n");
    if (la->state < LA_TRIGGERED || la->nch < 3) return;
    static logic_byte_t out[4096], in[4096];
    uint64_t first = logic_first(la);
    int nout = logic_uart(la, 1, first, la->wr, 94.0, out, 4096);
    int nin = logic_uart(la, 2, first, la->wr, 94.0, in, 4096);
    printf("LA: trigger at +%llu, %d bytes out, %d bytes in\n",
           (unsigned long long)(la->trig_at - first), nout, nin);
    for (int i = 0; i + 4 < nout; ) {
        uint32_t ci = logic_ix(out[i].start);
        if ((la->lev[ci] & 1) || (la->unk[ci] & 1)) { i++; continue; }   /* not under COMMAND low */
        uint8_t f[5];
        for (int k = 0; k < 5; k++) f[k] = out[i + k].value;
        unsigned ck = 0;
        for (int k = 0; k < 4; k++) { ck += f[k]; ck = (ck & 0xFF) + (ck >> 8); }
        char name[96];
        logic_sio_frame_name(f, name, sizeof(name));
        printf("LA: command %s [%s]\n", name, ck == f[4] ? "checksum ok" : "BAD checksum");
        i += 5;
    }
    unsigned nsync = 0, ndma = 0, nwr = 0, nfast = 0;
    for (uint64_t i = first; i < la->wr; i++) {
        la_bus_t b = la->bus[logic_ix(i)];
        nsync += !!(b.flags & LB_SYNC); ndma += !!(b.flags & LB_DMA);
        nwr += !(b.flags & LB_READ); nfast += !!(b.flags & LB_FAST);
    }
    printf("LA: bus cycles: %u opcode fetches, %u DMA, %u writes, %u on the fast path\n", nsync, ndma, nwr, nfast);
    int dump = getenv("A800HW_LA_DUMP") ? atoi(getenv("A800HW_LA_DUMP")) : 0;
    for (int i = 0; i < dump && first + (uint64_t)i < la->wr; i++) {
        la_bus_t b = la->bus[logic_ix(first + (uint64_t)i)];
        printf("LA: %6d %04X %02X %c%s%s\n", i, b.addr, b.data, (b.flags & LB_READ) ? 'R' : 'W',
               (b.flags & LB_DMA) ? " DMA" : "", (b.flags & LB_SYNC) ? " SYNC" : "");
    }
    printf("LA: first bytes in:");
    for (int i = 0; i < nin && i < 6; i++) printf(" %02X%s", in[i].value, in[i].framing_ok ? "" : "!");
    printf("\n");
}

static int run_headless(void) {
    char msg[256];
    const char *autoload_xex = NULL;
    if (args.file) {
        char info[128];
        bool bad = false;
        const char *kind = atari_file_inspect(args.file, info, sizeof(info), &bad);
        /* A file that cannot be loaded ends the run: carrying on would test something else. */
        if (!kind || bad) {
            fprintf(stderr, "%s: %s\n", args.file, info[0] ? info : "not a kind of file the bench loads");
            atari800_destroy(board);
            return 1;
        }
        if (!strcmp(kind, "cartridge") || !strcmp(kind, "disk")) {
            if (!atari800_load_file(board, args.file, false, msg, sizeof(msg))) {
                fprintf(stderr, "%s: %s\n", args.file, msg);
                atari800_destroy(board);
                return 1;
            }
            if (args.drive >= 0) bench_set_drive_attached(board, args.drive);
        } else {
            autoload_xex = args.file;
        }
    }

    if (!args.fault_after) apply_initial_faults();

    if (getenv("A800HW_JOY")) {
        const char *j = getenv("A800HW_JOY");
        int port = j[0] - '1';
        uint8_t bits = 0;
        for (const char *c = j + 1; *c; c++)
            bits |= *c == 'U' ? JOY_UP : *c == 'D' ? JOY_DOWN : *c == 'L' ? JOY_LEFT : *c == 'R' ? JOY_RIGHT :
                    *c == 'F' ? JOY_FIRE : 0;
        if (port < 0 || port > 3 || j[1] != ':') fprintf(stderr, "bad A800HW_JOY: %s\n", j);
        else if (!bench_joystick_in(board, port)) fprintf(stderr, "A800HW_JOY: no stick in CTRL %d\n", port + 1);
        else joystick_set(bench_joystick_in(board, port), bits);
    }
    if (getenv("A800HW_LA")) la_headless_setup(getenv("A800HW_LA"));

    clock_t t0 = clock();
    const char *type_str = getenv("A800HW_TYPE");
    int type_idx = 0, next_key_frame = 0;
    int held_key = AKEY_NONE;
    bool held_ctrl = false;
    bool held_shift = false;
    int ready_frame = (int)(ATARI_READY_CYCLES / ATARI_CYCLES_PER_FRAME);
    if (board->xl) ready_frame = board->xe ? 210 : 280;   /* the XL OS reaches Ready later: ~200 (130XE), ~270 (800XL) */
    if (getenv("A800HW_PIN_SLICE")) board->pin_slice = atoi(getenv("A800HW_PIN_SLICE"));
    FILE *wav = getenv("A800HW_WAV") ? fopen(getenv("A800HW_WAV"), "wb") : NULL;
    uint32_t wav_n = 0;
    if (wav) { uint8_t hdr[44] = {0}; fwrite(hdr, 1, 44, wav); }
    int type_from = getenv("A800HW_TYPE_AT") ? atoi(getenv("A800HW_TYPE_AT")) : ready_frame + 5;

    paste_t hl_paste = {0};
    bool hl_paste_done = false;
    /* The headless set is the bench's own: a television block with a cable to one of the
     * computer's video jacks. */
    block_t *hl_set = NULL;
    tv_t *hl_tv = NULL;
    if (args.tv_shot) {
        bool pal = atari800_pal_fitted(board);
        hl_set = bench_monitor_add(args.tv_std >= 0 ? args.tv_std : (pal ? TV_STD_PAL : TV_STD_NTSC));
        hl_tv = monitor_tv(hl_set);
        hl_tv->channel_hz = vidlink_carrier_hz(pal);    /* the set is tuned to the computer's channel */
        if (args.tv_monitor) hl_tv->input = TV_IN_MONITOR;
        int cable = args.tv_monitor ? VCABLE_MONITOR : VCABLE_RF;
        if (args.tv_cable) cable = !strcmp(args.tv_cable, "none") ? VCABLE_NONE : !strcmp(args.tv_cable, "rf") ? VCABLE_RF : VCABLE_MONITOR;
        bench_monitor_set_cable(hl_set, board, cable);
        if (args.tv_off) hl_set->cls->power(hl_set, false);
    }
    int vbxe_pull_at = getenv("A800HW_VBXE_PULL_AT") ? atoi(getenv("A800HW_VBXE_PULL_AT")) : -1;
    for (int f = 0; f < args.headless_frames; f++) {
        if (f == vbxe_pull_at) {            /* pull the VBXE with the power off, as the toolbar button does */
            atari800_set_vbxe_fitted(board, false);
            atari800_power_on(board);
        }
        if (args.fault_after && f == args.fault_after)
            apply_initial_faults();

        for (int i = 0; i < args.nat; i++) {
            if (args.at[i].frame != f) continue;
            if (!strcmp(args.at[i].spec, "repair"))
                atari800_clear_faults(board);
            else if (!atari800_apply_fault_spec(board, args.at[i].spec))
                fprintf(stderr, "bad fault spec: %s\n", args.at[i].spec);
        }

        if (autoload_xex && f == ready_frame) {
            if (atari800_load_file(board, autoload_xex, true, msg, sizeof(msg)))
                printf("%s\n", msg);
            else {
                fprintf(stderr, "%s: %s\n", autoload_xex, msg);
                atari800_destroy(board);
                return 1;
            }
            if (args.drive >= 0) bench_set_drive_attached(board, args.drive);
        }

        /* Type characters from A800HW_TYPE cleanly through the physical CD4051 matrix:
         * POKEY's 2-scan debounce needs ~2-3 scanframes pressed and ~3 scanframes released. */
        if (type_str && f >= type_from) {
            if (held_key != AKEY_NONE && f >= next_key_frame) {
                atari800_key_up(board, held_key);
                if (held_shift) atari800_key_up(board, AKEY_LSHIFT);
                if (held_ctrl) atari800_key_up(board, AKEY_CTRL);
                held_key = AKEY_NONE;
                held_shift = held_ctrl = false;
                next_key_frame = f + 3;
            } else if (held_key == AKEY_NONE && type_str[type_idx] == '~' && f >= next_key_frame) {
                type_idx++;
                next_key_frame = f + 60;
            } else if (held_key == AKEY_NONE && type_str[type_idx] && f >= next_key_frame) {
                int ak = AKEY_NONE;
                bool sh = false, ctl = false;
                if (type_str[type_idx] == '^' && type_str[type_idx + 1]) { ctl = true; type_idx++; }
                atari800_host_char((unsigned char)type_str[type_idx++], &ak, &sh);
                if (ak != AKEY_NONE) {
                    if (ctl) atari800_key_down(board, AKEY_CTRL);
                    held_ctrl = ctl;
                    if (sh) atari800_key_down(board, AKEY_LSHIFT);
                    atari800_key_down(board, ak);
                    held_key = ak;
                    held_shift = sh;
                    next_key_frame = f + 3;
                }
            }
        }

        if (getenv("A800HW_PASTE")) {
            if (f == type_from) paste_begin(&hl_paste, board, getenv("A800HW_PASTE"));
            for (int part = 0; part < 8; part++) {      /* stepped as often as the window does */
                paste_step(&hl_paste, board);
                atari800_run(board, atari800_frame_cycles(board) / 8);
            }
            if (f >= type_from && !paste_busy(&hl_paste) && !hl_paste_done) {
                hl_paste_done = true;
                printf("paste: finished at frame %d, %d skipped\n", f, hl_paste.skipped);
            }
        } else
        atari800_run(board, atari800_frame_cycles(board));
        bench_fujinet_idle();
        if (hl_set && !monitor_run(hl_set, 0, 0))       /* nothing on the selected input: it scans noise */
            monitor_run_dead(hl_set, (double)atari800_frame_cycles(board) / atari800_cpu_hz(board));
        if (wav) {
            uint32_t wr = board->audio_wr;
            for (uint32_t rd = board->audio_rd; rd != wr; rd++, wav_n++) {
                float v = board->audio_ring[rd & (AUDIO_RING_SIZE - 1)] * 32767.0f;
                int16_t smp = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
                fwrite(&smp, 2, 1, wav);
            }
            board->audio_rd = wr;
        }
    }
    if (getenv("A800HW_PASTE") && paste_busy(&hl_paste)) printf("paste: NOT finished, %zu characters left\n", paste_left(&hl_paste));
    if (getenv("A800HW_COPY")) {
        char *t = atari_screen_text(board);
        printf("copy:\n%s", t ? t : "(not a text screen)\n");
        free(t);
    }
    if (getenv("A800HW_LA")) la_headless_report();
    if (wav) {
        uint32_t data = wav_n * 2, rate = 44100, brate = 88200, fmt = 16, riff = 36 + data;
        uint16_t pcm = 1, ch = 1, align = 2, bits = 16;
        fseek(wav, 0, SEEK_SET);
        fwrite("RIFF", 1, 4, wav); fwrite(&riff, 4, 1, wav); fwrite("WAVEfmt ", 1, 8, wav);
        fwrite(&fmt, 4, 1, wav); fwrite(&pcm, 2, 1, wav); fwrite(&ch, 2, 1, wav);
        fwrite(&rate, 4, 1, wav); fwrite(&brate, 4, 1, wav); fwrite(&align, 2, 1, wav);
        fwrite(&bits, 2, 1, wav); fwrite("data", 1, 4, wav); fwrite(&data, 4, 1, wav);
        fclose(wav);
    }

    double elapsed = (double)(clock() - t0) / CLOCKS_PER_SEC;
    double emu_sec = (double)board->sim.cycle / ATARI_CPU_HZ;
    if (args.regs) {
        char rbuf[128];
        atari800_cpu_regs(board, rbuf, sizeof(rbuf));
        printf("CPU: %s  %s  (%.1f%% realtime)\n",
               atari800_cpu_status(board), rbuf, elapsed > 0 ? (emu_sec / elapsed * 100.0) : 0.0);
        for (int c = 0; c < 2; c++) {
            int pa, pb;
            if (!atari800_sio_cable_ends(board, c, &pa, &pb)) continue;
            const sio_cable_t *cb = atari800_sio_cable(board, c);
            printf("SIO cable %d: %s -> %s, %.1f m, DATA IN RC %.2f us, %u noise glitches\n", c,
                   board->sim.parts[pa].ref, board->sim.parts[pb].ref, cb->cfg.length_m,
                   cb->a_rise[SIO_DATA_IN] < 1.0f ? -1e6 / ATARI_CPU_HZ / log(1.0 - cb->a_rise[SIO_DATA_IN]) : 0.0,
                   cb->glitches);
        }
        if (board->disk1.chip && board->disk1.chip_active) {
            drive810_t *dc = board->disk1.chip;
            if (dc->flux_on)
                printf("810 flux: %u read pulses, %u lost, %u address marks, pulses %.2f us off center, half cell %.3f us at the last mark\n",
                       dc->fx.pulses, dc->fx.dropped, dc->fx.marks, drive810_flux_jitter(dc), dc->fx.period_locked);
            else
                printf("810 flux: off (the controller is handed whole bytes)\n");
        }
    }
    if (args.nets) report_contentions();
    if (getenv("A800HW_POWER")) {          /* power state of every part whose ref starts with the value */
        const char *pre = getenv("A800HW_POWER");
        for (int i = 0; i < board->sim.nparts; i++) {
            const sim_part_t *p = &board->sim.parts[i];
            if (strncmp(p->ref, pre, strlen(pre))) continue;
            printf("power %-8s %s%s\n", p->ref, p->dead ? "DEAD " : "ok   ",
                   p->power == PWR_NO_VCC ? "(no VCC)" : p->power == PWR_NO_GND ? "(no GND)" :
                   p->power == PWR_OFF ? "(off)" : "");
        }
    }
    if (args.text) atari800_print_text(board);
    /* A800HW_DUMP="0080:12,0700:40": RAM as hex, one line per range. An address in brackets is
     * followed as a pointer ("[0088]-[008C]" dumps from where $88/$89 point to where $8C/$8D point). */
    if (getenv("A800HW_DUMP")) {
        for (const char *q = getenv("A800HW_DUMP"); *q; ) {
            unsigned v[2] = { 0, 0 };
            bool ind[2] = { false, false }, len = false;
            for (int k = 0; k < 2; k++) {
                if (*q == '[') { ind[k] = true; q++; }
                v[k] = (unsigned)strtoul(q, (char **)&q, 16);
                if (*q == ']') q++;
                if (ind[k]) v[k] = atari800_dram_peek(board, (uint16_t)v[k]) | (unsigned)atari800_dram_peek(board, (uint16_t)(v[k] + 1)) << 8;
                if (k == 0) { if (*q == ':') len = true; else if (*q != '-') break; q++; }
            }
            unsigned end = len ? v[0] + v[1] : v[1];
            printf("dump %04X:", v[0]);
            for (unsigned ad = v[0]; ad < end && ad < 0x10000 && ad < v[0] + 4096; ad++) printf(" %02X", atari800_dram_peek(board, (uint16_t)ad));
            printf("\n");
            while (*q && *q != ',') q++;
            if (*q == ',') q++;
        }
    }
    if (args.save_disk) {
        bool ok = sio_disk_save_atr(&board->disk1, args.save_disk, msg, sizeof(msg));
        fprintf(ok ? stdout : stderr, "%s\n", msg);
    }
    if (getenv("A800HW_DUMP_RAM") && board->fram) {
        FILE *fp = fopen(getenv("A800HW_DUMP_RAM"), "wb");
        if (fp) { fwrite(board->fram, 1, 0xC000, fp); fclose(fp); }
    }
    if (hl_tv) {
        printf("TV (%s set, %s): horizontal %s %.3f kHz, vertical %s %.2f Hz, color %s, burst %.1f IRE\n",
               hl_tv->standard == TV_STD_PAL ? "PAL" : "NTSC", hl_tv->input == TV_IN_RF ? "RF" : "monitor",
               hl_tv->h_locked ? "locked" : "NOT locked", hl_tv->h_freq / 1000.0f,
               hl_tv->v_locked ? "locked" : "ROLLING", hl_tv->v_freq, hl_tv->color_on ? "on" : "killed", hl_tv->burst_ire);
        if (!png_write_rgba(args.tv_shot, monitor_image(hl_set), TV_W, monitor_rows(hl_set)))
            fprintf(stderr, "failed writing %s\n", args.tv_shot);
    }
    if (args.vbxe_shot && atari800_vbxe_frame(board)) {
        const uint32_t *src = atari800_vbxe_frame(board);
        uint32_t *px = malloc(ATARI800_VBXE_W * ATARI800_VBXE_H * sizeof(uint32_t));
        memcpy(px, src, ATARI800_VBXE_W * ATARI800_VBXE_H * sizeof(uint32_t));
        if (!png_write_rgba(args.vbxe_shot, px, ATARI800_VBXE_W, ATARI800_VBXE_H))
            fprintf(stderr, "failed writing %s\n", args.vbxe_shot);
        free(px);
    }
    if (args.shot) {
        uint32_t *px = malloc(GTIA_SCREEN_W * GTIA_SCREEN_H * sizeof(uint32_t));
        atari800_monitor(board, px);
        if (!png_write_rgba(args.shot, px, GTIA_SCREEN_W, GTIA_SCREEN_H))
            fprintf(stderr, "failed writing %s\n", args.shot);
        free(px);
    }
    atari800_destroy(board);
    return 0;
}

/* ------------------------------------------------------------------------ */
/* Graphical Sokol Lifecycle                                                 */
/* ------------------------------------------------------------------------ */

static int ui_frame_cnt;
static bool at_done[64];

static struct nk_font_atlas custom_atlas;
static sg_image custom_font_img;
static sg_view  custom_font_view;
static sg_sampler custom_font_smp;
static snk_image_t custom_font_snk;
static void *custom_ttf_data;

static void setup_ui_font(void) {
    static const char *const font_paths[] = {
        "/assets/JetBrainsMono-Medium.ttf",
        "web/assets/JetBrainsMono-Medium.ttf",
        "/usr/share/fonts/TTF/JetBrainsMono-Medium.ttf",
        "/usr/share/fonts/TTF/JetBrainsMono-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
        "/usr/share/fonts/noto/NotoSansMono-Medium.ttf",
        "/usr/share/fonts/noto/NotoSansMono-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
        "/System/Library/Fonts/SFNSMono.ttf",
        "/System/Library/Fonts/Menlo.ttc",
        NULL
    };

    FILE *f = NULL;
    for (int i = 0; font_paths[i]; i++) {
        f = fopen(font_paths[i], "rb");
        if (f) break;
    }
    if (!f) return; /* keep sokol_nuklear's built-in fallback font */

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 16 * 1024 * 1024) { fclose(f); return; }

    custom_ttf_data = malloc((size_t)sz);
    if (!custom_ttf_data || fread(custom_ttf_data, 1, (size_t)sz, f) != (size_t)sz) {
        free(custom_ttf_data);
        custom_ttf_data = NULL;
        fclose(f);
        return;
    }
    fclose(f);

    float dpi = sapp_dpi_scale();
    if (dpi < 1.0f) dpi = 1.0f;
    float bake_px = roundf(14.0f * dpi);
    nk_font_atlas_init_default(&custom_atlas);
    nk_font_atlas_begin(&custom_atlas);
    struct nk_font_config cfg = nk_font_config(bake_px);
    cfg.oversample_h = 3;
    cfg.oversample_v = 2;
    struct nk_font *font = nk_font_atlas_add_from_memory(&custom_atlas, custom_ttf_data, (nk_size)sz, bake_px, &cfg);
    int w = 0, h = 0;
    const void *pixels = nk_font_atlas_bake(&custom_atlas, &w, &h, NK_FONT_ATLAS_RGBA32);
    if (!pixels || w <= 0 || h <= 0 || !font) {
        nk_font_atlas_clear(&custom_atlas);
        free(custom_ttf_data);
        custom_ttf_data = NULL;
        return;
    }

    custom_font_smp = sg_make_sampler(&(sg_sampler_desc){
        .min_filter = SG_FILTER_LINEAR,
        .mag_filter = SG_FILTER_LINEAR,
        .wrap_u = SG_WRAP_CLAMP_TO_EDGE,
        .wrap_v = SG_WRAP_CLAMP_TO_EDGE,
    });
    custom_font_img = sg_make_image(&(sg_image_desc){
        .width = w,
        .height = h,
        .pixel_format = SG_PIXELFORMAT_RGBA8,
        .data.mip_levels[0] = {
            .ptr = pixels,
            .size = (size_t)(w * h) * sizeof(uint32_t),
        },
    });
    custom_font_view = sg_make_view(&(sg_view_desc){ .texture.image = custom_font_img });
    custom_font_snk  = snk_make_image(&(snk_image_desc_t){
        .texture_view = custom_font_view,
        .sampler = custom_font_smp,
    });
    struct nk_draw_null_texture null_tex;
    nk_font_atlas_end(&custom_atlas, snk_nkhandle(custom_font_snk), &null_tex);
    nk_font_atlas_cleanup(&custom_atlas);
    font->handle.height /= dpi;

    struct nk_context *ctx = snk_new_frame();
    nk_style_set_font(ctx, &font->handle);
    nk_style_hide_cursor(ctx);
}

static void app_init(void) {
    stm_setup();
    sg_setup(&(sg_desc){
        .environment = sglue_environment(),
        .logger.func = slog_func
    });
    snk_setup(&(snk_desc_t){
        .dpi_scale = sapp_dpi_scale(),
        .sample_count = sapp_sample_count(),
        .max_vertices = 524288,
        .enable_set_mouse_cursor = true,
        .logger.func = slog_func
    });
    setup_ui_font();

    const char *autoload_xex = NULL;
    if (args.file) {
        char info[128], msg[256];
        bool bad = false;
        const char *kind = atari_file_inspect(args.file, info, sizeof(info), &bad);
        if (kind && !bad && !strcmp(kind, "cartridge")) {
            if (!atari800_load_file(board, args.file, false, msg, sizeof(msg))) {
                fprintf(stderr, "%s: %s\n", args.file, msg);
                if (args.screenshot) exit(1);       /* the picture would be of something else */
            }
        } else
            autoload_xex = args.file;
    }
    if (!args.fault_after) apply_initial_faults();

#ifdef __EMSCRIPTEN__
    /* The web page has no command line: start the bundled demo. */
    if (!args.file) autoload_xex = "carts/fuji_demo.xex";
#endif

    ui_init(board, autoload_xex, args.scope);
    /* A plain start (nothing named on the command line) opens on the start card. */
    ui_show_start(!args.file && !args.fujinet && !args.inspect && !args.browse && !args.disk_view);
    if (args.inspect)  ui_inspect(args.inspect);
    for (int i = 0; i < args.nhex; i++) ui_hex(args.hex[i]);
    if (args.disk_view) ui_disk_view();
    for (int i = 0; i < args.npin; i++) ui_pin_card(args.pin[i]);
    if (args.browse)   ui_browse();
    if (args.view_set) ui_view(args.vx, args.vy, args.vzoom);
    if (args.theme && !ui_board_theme(args.theme)) fprintf(stderr, "no board color theme named %s\n", args.theme);
    if (args.no_live) ui_live_nets(false);
}

static void app_frame(void) {
    int ef = ui_emulated_frame();
    for (int i = 0; i < args.nat; i++) {
        if (!at_done[i] && ef >= args.at[i].frame) {
            ui_apply_fault(args.at[i].spec);
            at_done[i] = true;
        }
    }
    ui_frame();
    ui_frame_cnt++;
    if (args.screenshot && ef >= args.ui_frames && ui_frame_cnt >= 10) {
        ui_save_screenshot(args.screenshot);
        sapp_request_quit();
    }
}

static void app_cleanup(void) {
    ui_shutdown();
    snk_shutdown();
    sg_shutdown();
    atari800_destroy(board);
}

static void usage(const char *prog) {
    printf("Usage: %s [options] [cart.rom | cart.car | prog.xex]\n"
           "  --headless FRAMES     run without a window for FRAMES NTSC video frames\n"
           "  --nobasic             boot with Left Cartridge slot empty (Atari Memo Pad)\n"
           "  --fuji-basic          boot with the Fuji BASIC cartridge in the left slot\n"
           "  --800                 bench the Atari 800 board instead of the 800XL\n"
           "  --xl                  bench the Atari 800XL board (the default)\n"
           "  --xe                  bench the Atari 130XE board (128K) instead of the 800XL\n"
           "  --text                print 40x24 screen text read optically from GTIA pixels\n"
           "  --shot FILE.png       save 384x240 NTSC monitor output to PNG\n"
           "  --regs                print 6502B status, registers, and simulation speed\n"
           "  --nets                report any nets that experienced bus contention\n"
           "  --fault SPEC          inject fault at power-on (repeatable)\n"
           "  --fault-after N       delay --fault injections until frame N\n"
           "  --at N:SPEC           inject fault or 'repair' at frame N\n"
           "  --scope REF.PIN       attach oscilloscope to REF.PIN (e.g. A302.9)\n"
           "  --inspect REF         open datasheet IC inspector on REF (graphical)\n"
           "  --pin REF             pin a live state card to chip REF (repeatable)\n"
           "  --fast / --no-fast    run chips directly while nothing is faulted (default on)\n"
           "  --810-rom FILE        run the 810 drive on this 2K firmware instead of the built-in one\n"
           "  --disk-view           open the 810 disk view (sector map, FM pulses, sector bytes)\n"
           "  --hex PART            open a live hex editor on a chip (e.g. A401, S1_Z505, or\n"
           "                        810ROM / 810RAM / 810RIOT for the drive); up to 4\n"
           "  --simple-drive        answer the disk protocol directly instead of running the 810's chips\n"
           "  --no-flux             hand the 810's controller whole bytes instead of reading magnetic flux\n"
           "  --drive / --no-drive  plug an empty 810 into the SIO cable / leave it off (a disk image plugs it in)\n"
           "  --fujinet             plug a FujiNet into the SIO port (it boots CONFIG on D1)\n"
           "  --fujinet-sd DIR      folder the FujiNet serves as its SD host\n"
           "  --view X,Y,ZOOM       center board camera at X,Y mm and zoom factor\n"
           "  --screenshot OUT.png  save full UI window screenshot after --frames N\n"
           "  --frames N            UI frames before --screenshot (default 60)\n"
           "  --theme NAME          board colors: \"Fujibench Dark\", \"Classic\", \"Fuji Green\", ...\n"
           "  --no-live             color copper by the theme, not by live net state\n", prog);
}

/* Run a computer from the catalog without a window: the same options as the Atari path where
 * they apply (--headless N, --text, --regs, A800HW_TYPE, A800HW_TYPE_AT). */
static int run_machine_headless(const machine_ops_t *ops) {
    machine_t *m = ops->create();
    if (!m) { fprintf(stderr, "%s %s: out of memory\n", ops->maker, ops->name); return 1; }
    if (args.file) {
        char msg[300];
        if (!ops->load_file(m, args.file, msg, sizeof(msg))) fprintf(stderr, "%s\n", msg);
        else printf("%s\n", msg);
    }
    const char *type_str = getenv("A800HW_TYPE");
    int type_from = getenv("A800HW_TYPE_AT") ? atoi(getenv("A800HW_TYPE_AT")) : 120;
    int type_idx = 0, wait_until = 0;
    clock_t t0 = clock();
    int frames = args.headless_frames > 0 ? args.headless_frames : 300;
    for (int f = 0; f < frames; f++) {
        if (type_str && f >= type_from && f >= wait_until && type_str[type_idx] && ops->keys_idle(m)) {
            if (type_str[type_idx] == '~') wait_until = f + 60;
            else ops->type_char(m, (unsigned char)type_str[type_idx]);
            type_idx++;
        }
        ops->run_frame(m);
    }
    double elapsed = (double)(clock() - t0) / CLOCKS_PER_SEC;
    double emu = (double)frames * ops->frame_cycles(m) / ops->cpu_hz(m);
    if (args.regs) {
        char rbuf[128];
        ops->cpu_regs(m, rbuf, sizeof(rbuf));
        printf("%s %s CPU: %s  (%.1f%% realtime)\n", ops->maker, ops->name, rbuf, elapsed > 0 ? emu / elapsed * 100.0 : 0.0);
        int n;
        const port_desc_t *pt = ops->ports(m, &n);
        printf("Ports:");
        for (int i = 0; i < n; i++) printf(" %s (%s)%s", pt[i].name, port_type_name(pt[i].type), i + 1 < n ? "," : "\n");
    }
    if (args.text) ops->print_text(m);
    if (args.shot) {
        int w, h;
        const uint32_t *px = ops->screen(m, &w, &h);
        if (!png_write_rgba(args.shot, px, w, h)) fprintf(stderr, "cannot write %s\n", args.shot);
    }
    ops->destroy(m);
    return 0;
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { usage(argv[0]); return 0; }
        else if (!strcmp(a, "--nobasic")) args.nobasic = true;
        else if (!strcmp(a, "--fuji-basic")) args.fuji_basic = true;
        else if (!strcmp(a, "--800"))     args.m800 = true;
        else if (!strcmp(a, "--xl"))      args.xl = true;
        else if (!strcmp(a, "--xe"))      args.xe = true;
        else if (!strcmp(a, "--text"))    args.text = true;
        else if (!strcmp(a, "--nets"))    args.nets = true;
        else if (!strcmp(a, "--regs"))    args.regs = true;
        else if (!strcmp(a, "--browse"))  args.browse = true;
        else if (!strcmp(a, "--headless") && i + 1 < argc) args.headless_frames = atoi(argv[++i]);
        else if (!strcmp(a, "--frames")   && i + 1 < argc) args.ui_frames = atoi(argv[++i]);
        else if (!strcmp(a, "--shot")     && i + 1 < argc) args.shot = argv[++i];
        else if (!strcmp(a, "--screenshot") && i + 1 < argc) args.screenshot = argv[++i];
        else if (!strcmp(a, "--scope")    && i + 1 < argc) args.scope = argv[++i];
        else if (!strcmp(a, "--inspect")  && i + 1 < argc) args.inspect = argv[++i];
        else if (!strcmp(a, "--disk-view")) args.disk_view = true;
        else if (!strcmp(a, "--hex") && i + 1 < argc) { if (args.nhex < 4) args.hex[args.nhex++] = argv[i + 1]; i++; }
        else if (!strcmp(a, "--fast"))    args.fast = 1;
        else if (!strcmp(a, "--no-fast")) args.fast = 0;
        else if (!strcmp(a, "--810-rom") && i + 1 < argc) { args.rom810 = argv[i + 1]; i++; }
        else if (!strcmp(a, "--apple2")) args.machine = "apple2plus";
        else if (!strcmp(a, "--machine") && i + 1 < argc) args.machine = argv[++i];
        else if (!strcmp(a, "--simple-drive")) args.simple_drive = 1;
        else if (!strcmp(a, "--no-flux")) args.no_flux = 1;
        else if (!strcmp(a, "--drive")) args.drive = 1;
        else if (!strcmp(a, "--no-drive")) args.drive = 0;
        else if (!strcmp(a, "--fujinet")) args.fujinet = true;
        else if (!strcmp(a, "--vbxe")) args.vbxe = true;
        else if (!strcmp(a, "--pal")) args.pal = true;
        else if (!strcmp(a, "--tv-shot") && i + 1 < argc) args.tv_shot = argv[++i];
        else if (!strcmp(a, "--tv") && i + 1 < argc) args.tv_std = !strcasecmp(argv[++i], "pal") ? TV_STD_PAL : TV_STD_NTSC;
        else if (!strcmp(a, "--tv-monitor")) args.tv_monitor = true;
        else if (!strcmp(a, "--tv-cable") && i + 1 < argc) args.tv_cable = argv[++i];
        else if (!strcmp(a, "--tv-off")) args.tv_off = true;
        else if (!strcmp(a, "--vbxe-shot") && i + 1 < argc) { args.vbxe = true; args.vbxe_shot = argv[++i]; }
        else if (!strcmp(a, "--fujinet-sd") && i + 1 < argc) args.fujinet_sd = argv[++i];
        else if (!strcmp(a, "--save-disk") && i + 1 < argc) args.save_disk = argv[++i];
        else if (!strcmp(a, "--pin") && i + 1 < argc) { if (args.npin < 6) args.pin[args.npin++] = argv[i + 1]; i++; }
        else if (!strcmp(a, "--fault-after") && i + 1 < argc) args.fault_after = atoi(argv[++i]);
        else if (!strcmp(a, "--fault") && i + 1 < argc) {
            if (args.nfaults < 64) args.faults[args.nfaults++] = argv[++i];
        } else if (!strcmp(a, "--at") && i + 1 < argc) {
            const char *v = argv[++i], *c = strchr(v, ':');
            if (c && args.nat < 64) {
                args.at[args.nat].frame = atoi(v);
                args.at[args.nat].spec  = c + 1;
                args.nat++;
            }
        } else if (!strcmp(a, "--theme") && i + 1 < argc) {
            args.theme = argv[++i];
        } else if (!strcmp(a, "--no-live")) {
            args.no_live = true;
        } else if (!strcmp(a, "--view") && i + 1 < argc) {
            if (sscanf(argv[++i], "%f,%f,%f", &args.vx, &args.vy, &args.vzoom) == 3)
                args.view_set = true;
        } else if (a[0] != '-') {
            args.file = a;
        } else {
            fprintf(stderr, "unknown option: %s\n", a);
            return 1;
        }
    }

    bool with_basic = !args.nobasic;
    if (args.file) {
        char info[128];
        bool bad = false;
        const char *kind = atari_file_inspect(args.file, info, sizeof(info), &bad);
        if (kind && !strcmp(kind, "program"))
            with_basic = false;     /* Boot full 48K RAM without BASIC cart for .xex binaries */
    }
    if (args.machine) {
        const machine_ops_t *ops = machine_find(args.machine);
        if (!ops) {
            fprintf(stderr, "no machine called %s; the catalog has:", args.machine);
            for (int i = 0; machine_catalog(i); i++) fprintf(stderr, " %s", machine_catalog(i)->id);
            fprintf(stderr, "\n");
            return 1;
        }
        if (args.headless_frames <= 0)
            fprintf(stderr, "%s %s has no window yet; running it headless\n", ops->maker, ops->name);
        return run_machine_headless(ops);
    }
    board = args.xe ? atari800_create_xe(with_basic) :
            args.m800 && !args.xl ? atari800_create(with_basic) : atari800_create_xl(with_basic);
    /* the default bench, made through the graph: the computer, and a stick in each controller jack */
    graph_add(bench_graph(), &board->blk);
    bench_joysticks_default(board);

    if (args.fuji_basic) bench_cart_push_fuji(board);
    else if (with_basic && !board->xl) bench_cart_push_basic(board);  /* the 800 has no BASIC of its own */
    if (args.nets) board->full_net_stats = true;
    if (args.fast >= 0) board->fast_enabled = args.fast;
    {
        const char *rom810 = args.rom810 ? args.rom810 : getenv("A800HW_810_ROM");
        char msg810[1200];
        if (rom810) {
            if (sio_disk_load_rom(&board->disk1, rom810, msg810, sizeof(msg810))) printf("%s\n", msg810);
            else fprintf(stderr, "%s\n", msg810);
        }
        if (args.simple_drive) sio_disk_set_chip(&board->disk1, false);
        if (args.no_flux) {
            drive810_default_flux(false);
            if (board->disk1.chip) drive810_set_flux(board->disk1.chip, false);
        }
        if (args.drive >= 0) bench_set_drive_attached(board, args.drive);
        if (args.drive == 0) board->disk1.stay_off = true;
        if (args.fujinet_sd) bench_fujinet_set_sd(args.fujinet_sd);
        if (args.fujinet) bench_fujinet_set_attached(board, true);
    }
    if (args.pal) { atari800_set_pal_fitted(board, true); atari800_power_on(board); }
    if (args.vbxe && !atari800_set_vbxe_fitted(board, true))
        fprintf(stderr, "VBXE needs the 130XE (--xe) and a build with the VBXE core (Verilator)\n");
    /* Headless runs go faster than real time, so a network wait would stretch into an SIO timeout:
     * there the FujiNet answers in line (and the run stays repeatable). */
    if (args.headless_frames > 0) {
        if (!getenv("A800HW_FN_ASYNC")) setenv("A800HW_FN_SYNC", "1", 0);   /* ASYNC: as in the window */
        return run_headless();
    }

    /* A file the bench cannot load is said so here too, and it ends a screenshot run as it ends
     * a headless one: the picture would be of a computer that started something else. */
    if (args.file) {
        char info[128];
        bool bad = false;
        const char *kind = atari_file_inspect(args.file, info, sizeof(info), &bad);
        if (!kind || bad) {
            fprintf(stderr, "%s: %s\n", args.file, info[0] ? info : "not a kind of file the bench loads");
            if (args.screenshot) { atari800_destroy(board); return 1; }
        }
    }

    sapp_run(&(sapp_desc){
        .init_cb = app_init,
        .frame_cb = app_frame,
        .cleanup_cb = app_cleanup,
        .event_cb = ui_event,
        .width = 1600,
        .height = 980,
#ifdef __EMSCRIPTEN__
        .sample_count = 4,
        .high_dpi = true,
        .swap_interval = 1,
        .disable_vsync = false,
        .html5 = {
            .canvas_selector = "#canvas",
            .update_document_title = true,
        },
#else
        .sample_count = 4,
        .high_dpi = false,
        .swap_interval = 2,
        .disable_vsync = true,
#endif
        .enable_clipboard = true,
        .clipboard_size = 1 << 18,
        .window_title = "fujibench - Modular Hardware Simulator",
        .icon.images = {
            { .width = 16,  .height = 16,  .pixels = SAPP_RANGE(app_icon_16) },
            { .width = 32,  .height = 32,  .pixels = SAPP_RANGE(app_icon_32) },
            { .width = 64,  .height = 64,  .pixels = SAPP_RANGE(app_icon_64) },
            { .width = 128, .height = 128, .pixels = SAPP_RANGE(app_icon_128) },
        },
        .enable_dragndrop = true,
        .max_dropped_files = 1,
        .max_dropped_file_path_length = 2048,
        .logger.func = slog_func,
    });
    return 0;
}
