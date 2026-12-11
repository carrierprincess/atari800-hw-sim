/* fw_fujinet_apple2.c - the FujiNet firmware for the Apple II: see fw_fujinet_apple2.h.
 *
 * From the FujiNet project (FujiNetWIFI/fujinet-firmware/lib/bus/iwm/iwm.cpp, iwm_ll.cpp,
 * lib/device/iwm/disk2.cpp, lib/hardware/fnSystem.cpp, lib/hardware/led.cpp, commit a1e3812),
 * translated to C. The interrupt handlers and the service loop run on the module's pins as the
 * block steps it; where the firmware waits (fnSystem.delay) the model waits out the same time. */
#include "fw_fujinet_apple2.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fw_fujinet_apple2_media.h"

#define PS_PER_NS       1000ull
#define PS_PER_MS       1000000000ull
#define STEP_PS         250000ull       /* the model's loop pass: well inside a 4 us bit cell */
/* From power-up to the firmware serving the bus. The real time depends on the SD card and the
 * WiFi settings; one second is the figure this model takes. */
#define START_PS        (1000 * PS_PER_MS)
#define NS_PER_BIT_TIME 125
#define BLANK_TRACK_LEN 6400
#define TRACK_LEN       6646            /* the internal track buffer (iwm_ll.h TRACK_LEN) */
#define DISK2_QUARTER_TRACKS 160
#define MAX_DISK2       2
#define MAX_FILE        (34u << 20)     /* a 32 MB hard disk image and its 2MG header */

enum {                                  /* the module's pins (a2_rev0.h, common.h) */
    SP_PHI0 = 32, SP_PHI1 = 33, SP_PHI2 = 34, SP_PHI3 = 35, SP_WRPROT = 27, SP_WRDATA = 22,
    SP_WREQ = 26, SP_DRIVE1 = 36, SP_DRIVE2 = 21, SP_EN35 = 39, SP_HDSEL = 13, SP_RDDATA = 14,
    SP_RD_BUFFER = 4, PIN_BUF_EN = 25, PIN_LED_BUS = 12, PIN_LED_WIFI = 2,
    SP_ACK = SP_WRPROT, SP_REQ = SP_PHI0,
};

enum { EN_OFF, EN_OFF2ON, EN_ON, EN_ON2OFF };           /* iwm_enable_state_t */
enum { PULL_NONE, PULL_UP, PULL_DOWN };

/* iwmDisk2 */
typedef struct {
    a2m_file_t   file;
    flux_media_t media;
    bool         device_active;
    bool         readonly;
    int          track_pos, old_pos;
    uint8_t      oldphases;
    char         name[256];             /* what the "disk2 n" parameter names */
} disk2_t;

typedef struct {
    char    sd[512];
    disk2_t d2[MAX_DISK2];

    /* the module */
    ps_t    now, start_at;
    bool    started;
    bool    hasbuffer, no3state;
    uint8_t pull[ESP32S3_NGPIO];        /* each input's own pull */
    drive_t out[ESP32S3_NGPIO];

    /* the bus (systemBus, iwm_ll) */
    uint8_t phases;                     /* _phases, as the phase interrupt last read them */
    int     isrctr;
    int     old_enable_state;
    int     current_disk2;
    bool    en35_host;
    ps_t    delay_until;                /* fnSystem.delay(1) in progress */
    int     after_delay;                /* the service step that follows it */

    /* iwm_diskii_ll */
    bool    rmt_started;
    bool    output_enabled;
    bool    ack_out;                    /* ACK is an output (driven low); otherwise its pull-up */
    bool    rd_level;
    bool    bus_led;
    uint8_t track_buffer[TRACK_LEN];
    uint32_t track_location, track_numbits;
    int     track_bit_period;           /* ns */
    ps_t    cell_start;                 /* when the cell being played began */
    bool    cell_bit;
    uint8_t window;
    int     mc_byte, mc_bit;

    char    status[200];
} fw_t;

/* ------------------------------------------------------------------------ */
/* The pins                                                                  */
/* ------------------------------------------------------------------------ */

static const drive_t *g_in;             /* the pads as this pass sees them */

/* A pin as the chip reads it: what the board drives, or its own pull where the board drives
 * nothing. A board pull is stronger than the chip's own (10K against about 45K). */
static bool pin(const fw_t *f, int gpio) {
    drive_t d = g_in[gpio];
    if (DRV_STRENGTH(d) > S_Z) return DRV_LEVEL(d) != 0;
    return f->pull[gpio] == PULL_UP;
}

static void drive_pin(fw_t *f, int gpio, drive_t d) { f->out[gpio] = d; }

static void put_outputs(fw_t *f) {
    /* WRPROT/ACK: an output held low, or an input with its pull-up */
    f->out[SP_ACK] = f->ack_out ? DRV_LO : DRV_PULLUP;
    f->pull[SP_ACK] = PULL_UP;
    if (f->no3state) f->out[SP_RDDATA] = f->output_enabled ? DRV_BIT(f->rd_level) : DRV_Z;
    else {
        f->out[SP_RDDATA] = DRV_BIT(f->rd_level);
        f->out[SP_RD_BUFFER] = DRV_BIT(!f->output_enabled);   /* low opens the tri-state buffer */
    }
    f->out[PIN_LED_BUS] = DRV_BIT(f->bus_led);                /* FujiApple's bus LED: high is on */
    f->out[PIN_LED_WIFI] = DRV_HI;                            /* off: no network yet */
}

/* ------------------------------------------------------------------------ */
/* Disk II media and head (disk2.cpp)                                        */
/* ------------------------------------------------------------------------ */

static const int8_t phase2seq[16] = { -1, 0, 2, 1, 4, -1, 3, -1, 6, 7, -1, -1, 5, -1, -1, -1 };
static const int8_t seq2steps[8] = { 0, 1, 2, 3, 0, -3, -2, -1 };

static void d2_unmount(disk2_t *d) {
    flux_free(&d->media);
    free(d->file.data);
    memset(&d->file, 0, sizeof d->file);
    d->device_active = false;
    d->readonly = true;
}

/* iwm_active_drive: only with /EN3.5 high on a host that has shown it has one */
static int active_drive(const fw_t *f) {
    int drive = 0;
    if (!f->en35_host || pin(f, SP_EN35)) {
        if (!(drive |= pin(f, SP_DRIVE1) ? 0 : 1)) drive |= pin(f, SP_DRIVE2) ? 0 : 2;
    }
    return drive;
}

static disk2_t *active_disk2(fw_t *f) {
    int d = active_drive(f);
    return d ? &f->d2[d - 1] : NULL;
}

static bool move_head(fw_t *f, disk2_t *d) {
    int delta = 0;
    uint8_t newphases = f->phases;
    if (phase2seq[newphases] != -1) {
        int idx = (phase2seq[newphases] - phase2seq[d->oldphases] + 8) % 8;
        delta = seq2steps[idx];
        d->old_pos = d->track_pos;
        d->track_pos += delta;
        if (d->track_pos < 0) d->track_pos = 0;
        else if (d->track_pos > DISK2_QUARTER_TRACKS - 1) d->track_pos = DISK2_QUARTER_TRACKS - 1;
        d->oldphases = newphases;
    }
    return delta != 0;
}

/* iwm_diskii_ll::copy_track: the track into the internal buffer; the play position carries over
 * in proportion to the new track's length. */
static void ll_copy_track(fw_t *f, const uint8_t *track, size_t tracklen, uint32_t trackbits, int bitperiod) {
    if (tracklen > TRACK_LEN) tracklen = TRACK_LEN;
    if (track && trackbits) memcpy(f->track_buffer, track, tracklen);
    else memset(f->track_buffer, 0, tracklen);
    if (!trackbits) return;
    f->track_location = f->track_numbits ? (uint32_t)((uint64_t)f->track_location * trackbits / f->track_numbits) : 0;
    f->track_numbits = trackbits;
    f->track_bit_period = bitperiod;
}

static void change_track(fw_t *f, disk2_t *d, int indicator) {
    if (!d->device_active) return;
    if (d->old_pos == d->track_pos && indicator) return;
    const flux_track_t *t = flux_track(&d->media, d->track_pos);
    if (flux_track(&d->media, d->old_pos) == t && indicator) return;
    int period = NS_PER_BIT_TIME * d->media.bit_timing;
    if (t) ll_copy_track(f, t->bits, (t->bit_count + 7) / 8, t->bit_count, period);
    else ll_copy_track(f, NULL, BLANK_TRACK_LEN, BLANK_TRACK_LEN * 8, period);   /* a fake 51,200 bits */
}

static void d2_mount(fw_t *f, int n) {
    disk2_t *d = &f->d2[n];
    d2_unmount(d);
    if (!d->name[0]) return;
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", f->sd, d->name);
    FILE *fp = f->sd[0] ? fopen(path, "rb") : NULL;
    if (!fp) { snprintf(f->status, sizeof f->status, "Disk II %d: cannot open %s", n + 1, d->name); return; }
    uint8_t *buf = malloc(MAX_FILE);
    size_t len = buf ? fread(buf, 1, MAX_FILE, fp) : 0;
    fclose(fp);
    if (!buf) return;
    d->file.data = buf;
    d->file.size = len;
    d->file.read_only = true;
    memcpy(d->file.name, d->name, sizeof d->file.name);
    if (!flux_open(&d->media, &d->file)) {
        d2_unmount(d);
        snprintf(f->status, sizeof f->status, "Disk II %d: unsupported media %s", n + 1, d->name);
        return;
    }
    d->device_active = true;
    d->readonly = true;
    change_track(f, d, 0);
    snprintf(f->status, sizeof f->status, "Disk II %d: %s (%s, read only)", n + 1, d->name,
             d->media.is_woz ? "WOZ" : "sector image");
}

/* ------------------------------------------------------------------------ */
/* The read stream (iwm_ll.cpp: start, stop, encode_rmt_bitstream)           */
/* ------------------------------------------------------------------------ */

/* The next cell's bit, as the RMT encoder takes it: after three empty cells the MC3470 makes
 * bits up, from a fixed table with about three ones in ten. */
static bool next_bit(fw_t *f) {
    static const uint8_t MC3470[32] = {
        0x50, 0xB3, 0x42, 0x00, 0xAD, 0x02, 0x68, 0x46, 0x01, 0x90, 0x08, 0x38, 0x08, 0x25, 0x84, 0x08,
        0x88, 0x62, 0xA8, 0x68, 0x90, 0x24, 0x0B, 0x32, 0xE0, 0x41, 0x8A, 0x00, 0xC1, 0x88, 0x88, 0x00 };
    bool outbit = false;
    if (f->track_numbits) {
        outbit = (f->track_buffer[(f->track_location / 8) % TRACK_LEN] & (0x80 >> (f->track_location % 8))) != 0;
        f->track_location = (f->track_location + 1) % f->track_numbits;
    }
    f->window = (uint8_t)((f->window << 1 | outbit) & 0x0F);
    if (f->window) return (f->window & 0x02) != 0;
    f->mc_bit = (f->mc_bit + 1) % 8;
    if (!f->mc_bit) f->mc_byte = (f->mc_byte + 1) % 32;
    return (MC3470[f->mc_byte] & (0x01 << f->mc_bit)) != 0;
}

static void play(fw_t *f) {
    ps_t period = (ps_t)(f->track_bit_period > 0 ? f->track_bit_period : NS_PER_BIT_TIME * 32) * PS_PER_NS;
    while (f->now >= f->cell_start + period) {
        f->cell_start += period;
        f->cell_bit = next_bit(f);
    }
    f->rd_level = f->cell_bit && f->now - f->cell_start >= period * 3 / 4;
}

static void ll_start(fw_t *f, bool write_protect) {
    f->ack_out = !write_protect;        /* iwm_ack_set: high for protected; iwm_ack_clr: low */
    if (!f->rmt_started) {
        f->output_enabled = true;
        f->rmt_started = true;
        f->cell_start = f->now;
        f->cell_bit = false;
        f->rd_level = false;
    }
    f->bus_led = true;
}

static void ll_stop(fw_t *f) {
    f->rmt_started = false;
    f->rd_level = false;
    f->output_enabled = false;
    f->bus_led = false;
}

/* set_output_to_low: RDDATA held low, which a buffered board needs to get a IIc to look on */
static void ll_set_output_to_low(fw_t *f) {
    if (f->hasbuffer) { f->rd_level = false; f->output_enabled = true; }
}

/* ------------------------------------------------------------------------ */
/* The phase interrupt and the service loop (iwm_ll.cpp, iwm.cpp)            */
/* ------------------------------------------------------------------------ */

static void phi_isr(fw_t *f, uint8_t changed) {
    f->phases = (uint8_t)((pin(f, SP_PHI0) ? 1 : 0) | (pin(f, SP_PHI1) ? 2 : 0) | (pin(f, SP_PHI2) ? 4 : 0) |
                          (pin(f, SP_PHI3) ? 8 : 0));
    if (f->phases == 0x0B) return;      /* a SmartPort command packet follows: not in this model yet */
    /* the softSP edge case: PH1 falling while PH3 is still high does not step the head */
    disk2_t *d = active_disk2(f);
    if (d && !((changed & 2) && f->phases == 0x08) && move_head(f, d)) {
        f->isrctr++;
        change_track(f, d, f->isrctr);
    }
}

static int motor_state(fw_t *f) {
    uint8_t phases = f->phases;
    int newstate = active_drive(f);
    if ((phases & 8) && (phases & 2)) return EN_OFF;       /* the SmartPort bus is enabled */
    switch (f->old_enable_state) {
    case EN_OFF:    f->old_enable_state = newstate ? EN_OFF2ON : EN_OFF; break;
    case EN_OFF2ON: f->old_enable_state = newstate ? EN_ON : EN_ON2OFF; break;
    case EN_ON:     f->old_enable_state = newstate ? EN_ON : EN_ON2OFF; break;
    default:        f->old_enable_state = newstate ? EN_OFF2ON : EN_OFF; break;
    }
    return f->old_enable_state;
}

enum { AFTER_NONE, AFTER_OFF2ON, AFTER_ON2OFF };

static void service_disk2(fw_t *f) {
    if (f->delay_until) {               /* inside fnSystem.delay(1) */
        if (f->now < f->delay_until) return;
        f->delay_until = 0;
        if (f->after_delay == AFTER_OFF2ON) {
            if (motor_state(f) == EN_ON) {
                f->current_disk2 = active_drive(f);
                disk2_t *d = active_disk2(f);
                if (d) { change_track(f, d, 0); ll_start(f, d->readonly); }
            }
        } else if (f->after_delay == AFTER_ON2OFF) {
            ll_stop(f);
            f->ack_out = false;         /* iwm_ack_deassert */
        }
        f->after_delay = AFTER_NONE;
        return;
    }
    switch (motor_state(f)) {
    case EN_OFF2ON: {
        disk2_t *d = active_disk2(f);
        if (d && d->device_active) { f->delay_until = f->now + PS_PER_MS; f->after_delay = AFTER_OFF2ON; }
        else ll_set_output_to_low(f);
        break;
    }
    case EN_ON:
        if (f->current_disk2 != active_drive(f)) {
            f->current_disk2 = active_drive(f);
            disk2_t *d = active_disk2(f);
            if (d && d->device_active) { change_track(f, d, 0); ll_start(f, d->readonly); }
        }
        break;
    case EN_ON2OFF:
        f->delay_until = f->now + PS_PER_MS;
        f->after_delay = AFTER_ON2OFF;
        break;
    default:
        break;
    }
}

/* fnSystem::check_hardware_ver, the FujiApple part: IO25 read with the chip's pull-up and then
 * its pull-down; low both times is a Rev1 whose buffers IO25 opens. */
static void check_hardware(fw_t *f) {
    f->pull[PIN_BUF_EN] = PULL_UP;
    bool up = pin(f, PIN_BUF_EN);
    f->pull[PIN_BUF_EN] = PULL_DOWN;
    bool down = pin(f, PIN_BUF_EN);
    if (up == down && !up) {
        f->hasbuffer = f->no3state = true;
        drive_pin(f, PIN_BUF_EN, DRV_HI);
    } else {
        f->hasbuffer = f->no3state = false;
    }
}

/* setup_gpio and the LED manager's setup */
static void setup(fw_t *f) {
    check_hardware(f);
    f->pull[SP_WREQ] = PULL_UP;
    f->pull[SP_DRIVE2] = PULL_UP;
    f->pull[SP_ACK] = PULL_UP;
    f->ack_out = false;
    f->output_enabled = false;
    f->rd_level = false;
    f->bus_led = false;
    for (int n = 0; n < MAX_DISK2; n++) d2_mount(f, n);
    f->phases = (uint8_t)((pin(f, SP_PHI0) ? 1 : 0) | (pin(f, SP_PHI1) ? 2 : 0) | (pin(f, SP_PHI2) ? 4 : 0) |
                          (pin(f, SP_PHI3) ? 8 : 0));
    f->started = true;
    if (!f->status[0] || !strncmp(f->status, "starting", 8))
        snprintf(f->status, sizeof f->status, "ready%s", f->hasbuffer ? "" : " (no level shifters found)");
}

/* ------------------------------------------------------------------------ */
/* The module's firmware interface                                           */
/* ------------------------------------------------------------------------ */

static void *fw_create(void) {
    fw_t *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    for (int n = 0; n < MAX_DISK2; n++) { flux_init(&f->d2[n].media); f->d2[n].readonly = true; }
    return f;
}

static void fw_destroy(void *p) {
    fw_t *f = p;
    for (int n = 0; n < MAX_DISK2; n++) d2_unmount(&f->d2[n]);
    free(f);
}

static void fw_boot(void *p, ps_t now, usb_cdc_end_t *usb) {
    fw_t *f = p;
    (void)usb;
    for (int n = 0; n < MAX_DISK2; n++) {
        d2_unmount(&f->d2[n]);
        f->d2[n].track_pos = 80;        /* iwmDisk2 starts with the head at quarter track 80 */
        f->d2[n].old_pos = 0;
        f->d2[n].oldphases = 0;
    }
    f->now = now;
    f->start_at = now + START_PS;
    f->started = f->hasbuffer = f->no3state = false;
    memset(f->pull, PULL_NONE, sizeof f->pull);
    for (int g = 0; g < ESP32S3_NGPIO; g++) f->out[g] = DRV_Z;
    f->phases = 0;
    f->isrctr = 0;
    f->old_enable_state = EN_OFF;
    f->current_disk2 = 0;
    f->en35_host = false;
    f->delay_until = 0;
    f->after_delay = AFTER_NONE;
    f->rmt_started = f->output_enabled = f->ack_out = f->rd_level = f->bus_led = false;
    memset(f->track_buffer, 0, sizeof f->track_buffer);
    f->track_location = f->track_numbits = 0;
    f->track_bit_period = 0;
    f->window = 0;
    f->mc_byte = f->mc_bit = 0;
    snprintf(f->status, sizeof f->status, "starting");
}

static void fw_run(void *p, ps_t now, const drive_t in[ESP32S3_NGPIO], drive_t out[ESP32S3_NGPIO], usb_cdc_end_t *usb) {
    fw_t *f = p;
    (void)usb;
    g_in = in;
    f->now = now;
    if (!f->started) {
        if (now >= f->start_at) setup(f);
        else { memcpy(out, f->out, sizeof f->out); return; }
        put_outputs(f);
    }
    uint8_t phases = (uint8_t)((pin(f, SP_PHI0) ? 1 : 0) | (pin(f, SP_PHI1) ? 2 : 0) | (pin(f, SP_PHI2) ? 4 : 0) |
                               (pin(f, SP_PHI3) ? 8 : 0));
    if (phases != f->phases) phi_isr(f, phases ^ f->phases);
    service_disk2(f);
    if (f->rmt_started) play(f);
    put_outputs(f);
    memcpy(out, f->out, sizeof f->out);
}

static const char *fw_set(void *p, const char *key, const char *value) {
    fw_t *f = p;
    if (!strcmp(key, "sd")) { snprintf(f->sd, sizeof f->sd, "%s", value); return NULL; }
    if (!strcmp(key, "disk2 1") || !strcmp(key, "disk2 2")) {
        int n = key[6] - '1';
        snprintf(f->d2[n].name, sizeof f->d2[n].name, "%s", value);
        if (f->started) d2_mount(f, n);
        return NULL;
    }
    return "unknown parameter";
}

static const char *fw_status(const void *p) { return ((const fw_t *)p)->status; }

const char *fa2_status(const void *fw) { return fw_status(fw); }
bool fa2_bus_led(const void *fw) { return ((const fw_t *)fw)->bus_led; }
int fa2_quarter_track(const void *fw, int drive) { return drive >= 1 && drive <= MAX_DISK2 ? ((const fw_t *)fw)->d2[drive - 1].track_pos : -1; }
bool fa2_buffered(const void *fw) { return ((const fw_t *)fw)->hasbuffer; }

const esp32s3_fw_t FW_FUJINET_APPLE2 = {
    .name = "fujinet-apple2", .step_ps = STEP_PS, .usb = false,
    .create = fw_create, .destroy = fw_destroy, .boot = fw_boot, .run = fw_run, .set = fw_set, .status = fw_status,
};
