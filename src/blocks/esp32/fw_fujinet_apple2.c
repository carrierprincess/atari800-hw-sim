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
#include "fw_fujinet_apple2_sp.h"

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
/* The write capture (iwm_ll.cpp, iwm_ll.h): the SPI receiver samples WRDATA without a break at
 * APB_CLK_FREQ / 40 into a ring of D2W_MAXBUF cells, eight samples to a 4 us cell. */
#define SPIRX_HZ        2000000u
#define SPIRX_PS        (1000000000000ull / SPIRX_HZ)
#define CELL_US         4
#define SAMPLES_PER_CELL (CELL_US * SPIRX_HZ / 1000000u)
#define D2W_CHUNK_SIZE  128
#define D2W_MAXBUF      (TRACK_LEN * SAMPLES_PER_CELL * 1 / 16)          /* D2W_MAXSECTORS 1 */
#define D2W_BUFLEN      (((D2W_MAXBUF * SAMPLES_PER_CELL + 7) / 8 + D2W_CHUNK_SIZE - 1) / D2W_CHUNK_SIZE * D2W_CHUNK_SIZE)

enum {                                  /* the module's pins (a2_rev0.h, common.h) */
    SP_PHI0 = 32, SP_PHI1 = 33, SP_PHI2 = 34, SP_PHI3 = 35, SP_WRPROT = 27, SP_WRDATA = 22,
    SP_WREQ = 26, SP_DRIVE1 = 36, SP_DRIVE2 = 21, SP_EN35 = 39, SP_HDSEL = 13, SP_RDDATA = 14,
    SP_RD_BUFFER = 4, PIN_BUF_EN = 25, PIN_LED_BUS = 12, PIN_LED_WIFI = 2,
    SP_ACK = SP_WRPROT, SP_REQ = SP_PHI0,
};

enum { EN_OFF, EN_OFF2ON, EN_ON, EN_ON2OFF };           /* iwm_enable_state_t */

/* SmartPort (iwm_ll.h) */
#define COMMAND_PACKET_LEN 27
#define BLOCK_PACKET_LEN   604
#define SPI_SP_LEN         6000
#define SPTX_PS            1000000ull       /* the sending SPI clocks out at 1 MHz */
enum { SP_STANDBY, SP_COMMAND, SP_RXDATA };              /* sp_cmd_state_t */
enum { ISR_NONE, ISR_RX, ISR_WAIT_REQ_FALL };
enum { SV_IDLE, SV_RESET_WAIT, SV_REQ_FALL, SV_TX_REQ_RISE, SV_TX_SEND, SV_TX_REQ_FALL, SV_TX_REQ_FALL2 };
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
    bool         writable;              /* the "disk2 n mode" parameter: "w" mounts read/write */
    fa2_src_t    src;                   /* where the mounted image came from */
} disk2_t;

typedef struct {
    char    sd[512];
    char    flash[512];                 /* the flash file system's folder */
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

    /* the Disk II write capture */
    bool    d2w_started, d2w_writing, wreq_level;
    uint8_t d2w_buffer[D2W_BUFLEN];
    size_t  d2w_samples;                /* samples taken since the receiver began (cspi_current_pos * 8) */
    ps_t    next_sample;
    size_t  d2w_position;               /* in bytes */
    uint32_t d2w_begin;
    unsigned writes, write_errors;

    /* SmartPort: the devices, and the bus as iwm_ll and systemBus run it */
    sp_bus_t sp;
    int     sp_mode;
    uint8_t command_packet[COMMAND_PACKET_LEN + 1];
    uint8_t packet_buffer[BLOCK_PACKET_LEN + 1];
    int     isr_state;
    uint8_t *rx_dest;
    int     rx_len;
    uint8_t rx_buf[SPI_SP_LEN];
    size_t  rx_samples, rx_limit, rx_quiet;
    bool    rx_last;
    ps_t    rx_next, isr_deadline;
    bool    dec_prev;                   /* iwm_decode_byte's static prev_level */
    bool    dec_starved;                /* the decoder reached the samples not taken yet */
    bool    rx_dec_prev;                /* dec_prev when the packet's capture began */
    int     rx_error;                   /* read_packet_decode's result for the packet */
    int     sv_state, sv_after;
    ps_t    sv_deadline;
    sp_reply_t reply;
    int     tx_retry;
    uint8_t tx_bits[SPI_SP_LEN];
    int     tx_nbits, tx_pos;
    ps_t    tx_next;
    unsigned sp_cmd_errors, sp_data_errors, sp_req_timeouts, sp_packets, sp_send_errors;
    bool    sp_disk_writable[SP_DISKS];
    char    sp_disk_name[SP_DISKS][256];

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

/* iwmDisk2::mount of an image from wherever it is; NULL or why not */
static const char *d2_attach(fw_t *f, int n, const fa2_src_t *src, bool writable) {
    disk2_t *d = &f->d2[n];
    d2_unmount(d);
    uint8_t *buf;
    size_t len;
    const char *why = fa2_src_load(src, MAX_FILE, &buf, &len);
    if (why) return why;
    d->file.data = buf;
    d->file.size = len;
    d->file.read_only = !writable;
    {                                   /* the name's end, for its extension */
        size_t l = strlen(src->path), keep = l < sizeof d->file.name ? l : sizeof d->file.name - 1;
        memcpy(d->file.name, src->path + l - keep, keep);
        d->file.name[keep] = 0;
    }
    d->src = *src;
    if (!flux_open(&d->media, &d->file)) { d2_unmount(d); return "unsupported media"; }
    d->device_active = true;
    d->readonly = d->file.read_only;
    change_track(f, d, 0);
    return NULL;
}

/* the "disk2 n" parameter: an image in the SD folder */
static void d2_mount(fw_t *f, int n) {
    disk2_t *d = &f->d2[n];
    sp_fuji_note_mount(&f->sp, SP_DISKS + n, d->name, d->writable);
    d2_unmount(d);
    if (!d->name[0]) return;
    fa2_src_t src;
    memset(&src, 0, sizeof src);
    src.kind = FA2_SRC_SD;
    snprintf(src.root, sizeof src.root, "%s", f->sd);
    snprintf(src.path, sizeof src.path, "%s", d->name);
    const char *why = d2_attach(f, n, &src, d->writable);
    if (why) { snprintf(f->status, sizeof f->status, "Disk II %d: %s: %s", n + 1, d->name, why); return; }
    snprintf(f->status, sizeof f->status, "Disk II %d: %s (%s, %s)", n + 1, d->name,
             d->media.is_woz ? "WOZ" : "sector image", d->readonly ? "read only" : "read/write");
}

/* THE_FUJI's hold on the Disk II drives (fujiDevice's get_disk_dev for slots 9 and 10) */
static const char *ops_d2_mount(void *ctx, int n, const fa2_src_t *src, bool writable) {
    return n >= 0 && n < MAX_DISK2 ? d2_attach(ctx, n, src, writable) : "no drive";
}
static void ops_d2_unmount(void *ctx, int n) { if (n >= 0 && n < MAX_DISK2) d2_unmount(&((fw_t *)ctx)->d2[n]); }
static bool ops_d2_mounted(void *ctx, int n) { return n >= 0 && n < MAX_DISK2 && ((fw_t *)ctx)->d2[n].file.data; }

static void bus_init(fw_t *f) {
    sp_bus_init(&f->sp, f->sd, f->flash);
    f->sp.fuji.disk2 = (fa2_disk2_ops_t){ f, ops_d2_mount, ops_d2_unmount, ops_d2_mounted };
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
    if (!write_protect && !f->d2w_started) {
        /* the WREQ interrupt goes on, and the receiver samples from now on */
        f->d2w_started = true;
        f->d2w_samples = 0;
        f->next_sample = f->now;
        f->wreq_level = pin(f, SP_WREQ);
    }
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
/* Disk II writes (iwm_ll.cpp diskii_write_handler, iwm.cpp serviceDiskIIWrite) */
/* ------------------------------------------------------------------------ */

/* the file on the SD card takes what was written, as fnio's fwrite puts it there */
static bool d2_write_back(fw_t *f, disk2_t *d) {
    (void)f;
    bool ok = fa2_src_write(&d->src, d->file.data, 0, d->file.size);
    if (ok) d->file.dirty = false;
    return ok;
}

static size_t cspi_current_pos(const fw_t *f) { return (f->d2w_samples / 8) % D2W_BUFLEN; }

/* the receiver's DMA: one sample of WRDATA every receiver clock */
static void d2w_sample(fw_t *f) {
    while (f->now >= f->next_sample) {
        size_t bit = f->d2w_samples % (D2W_BUFLEN * 8);
        uint8_t mask = (uint8_t)(0x80 >> (bit % 8));
        if (pin(f, SP_WRDATA)) f->d2w_buffer[bit / 8] |= mask;
        else f->d2w_buffer[bit / 8] &= (uint8_t)~mask;
        f->d2w_samples++;
        f->next_sample += SPIRX_PS;
    }
}

/* iwm_ll::iwm_decode_bits: an edge anywhere in a cell is a 1, and resyncs to half way through */
static uint32_t decode_bits(const uint8_t *src, size_t src_size, int timeout_us, uint8_t *dest, size_t dest_size) {
    const int samples_per_cell = SAMPLES_PER_CELL, half_samples = samples_per_cell / 2;
    const int timeout_samples = (int)(SPIRX_HZ / 1000000u) * timeout_us;
    size_t offset = 0;
    uint32_t bit_count = 0;
    int quiet = 0;
    bool prev_level = true;
    memset(dest, 0, dest_size);
    while (offset / 8 < src_size && bit_count < dest_size * 8 && quiet < timeout_samples) {
        bool bit = false;
        for (int idx = 0; idx < samples_per_cell && offset / 8 < src_size; idx++) {
            bool current_level = ((src[offset / 8] << (offset % 8)) & 0x80) != 0;
            offset++;
            if (prev_level != current_level) { bit = true; idx = half_samples; }
            prev_level = current_level;
        }
        quiet = bit ? 0 : quiet + samples_per_cell;
        if (bit) dest[bit_count / 8] |= (uint8_t)(0x80 >> (bit_count % 8));
        bit_count++;
    }
    return bit_count;
}

/* serviceDiskIIWrite, run straight from the WREQ interrupt: the model has no queue to fill */
static void d2_take_write(fw_t *f, uint32_t track_end) {
    disk2_t *d = active_disk2(f);
    size_t buflen = D2W_BUFLEN;
    /* rewind to make sure of the sync bytes */
    size_t position = (f->d2w_position + buflen - D2W_CHUNK_SIZE * 2) % buflen;
    size_t length = (cspi_current_pos(f) + buflen - position) % buflen;
    if (!d || !length) return;
    uint8_t *item = malloc(length), *decoded = malloc(length);
    if (!item || !decoded) { free(item); free(decoded); return; }
    for (size_t i = 0; i < length; i++) item[i] = f->d2w_buffer[(position + i) % buflen];
    uint32_t bitlen = (track_end + f->track_numbits - f->d2w_begin) % (f->track_numbits ? f->track_numbits : 1);
    if (bitlen) {
        uint32_t bits = decode_bits(item, length, D2W_CHUNK_SIZE * 2 * 8, decoded, length);
        if (flux_write_bits(&d->media, d->track_pos, f->d2w_begin, decoded, bits)) {
            f->writes++;
            if (!d2_write_back(f, d)) f->write_errors++;
            change_track(f, d, 0);
        } else {
            f->write_errors++;
        }
    }
    free(item);
    free(decoded);
}

static void wreq_isr(fw_t *f) {
    bool capture = !pin(f, SP_WREQ);
    if (capture) {
        f->d2w_begin = f->track_location;
        f->d2w_position = cspi_current_pos(f);
        f->d2w_writing = true;
    } else if (f->d2w_writing) {
        d2_take_write(f, f->track_location);
        f->d2w_writing = false;
    }
}

/* ------------------------------------------------------------------------ */
/* SmartPort packets (iwm_ll.cpp: iwm_read_packet_spi, encode_packet, iwm_send_packet_spi) */
/* ------------------------------------------------------------------------ */

static uint8_t sp_phases(const fw_t *f) { return f->phases; }
static bool req(const fw_t *f) { return pin(f, SP_REQ); }

/* iwm_ll::iwm_decode_byte, over the samples taken so far. The SPI transfer's buffer ends at
 * src_bits; past the samples taken so far (f->rx_samples, when that is less) the bits have not
 * arrived yet, and the decoder stops there with f->dec_starved set, as the firmware's decoder
 * would be waiting for them. */
static bool decode_bit_at(fw_t *f, const uint8_t *src, size_t src_bits, size_t offset, bool *level) {
    if (offset >= src_bits) return false;
    if (offset >= f->rx_samples) { f->dec_starved = true; return false; }
    *level = ((src[offset / 8] << (offset % 8)) & 0x80) != 0;
    return true;
}

static uint8_t decode_byte(fw_t *f, const uint8_t *src, size_t src_bits, int timeout_us, size_t *bit_offset, bool *more_avail) {
    const int samples_per_cell = SAMPLES_PER_CELL, half_samples = samples_per_cell / 2;
    size_t offset = *bit_offset;
    int timeout_ctr = (int)(SPIRX_HZ / 1000000u) * timeout_us;
    uint8_t byte = 0;
    bool bit, current_level;
    *more_avail = true;
    for (int numbits = 8; numbits; numbits--) {
        int idx;
        for (idx = 0, bit = false; idx < samples_per_cell; idx++) {
            if (!decode_bit_at(f, src, src_bits, offset, &current_level)) { numbits = 1; *more_avail = false; break; }
            offset++;
            if (f->dec_prev != current_level) { bit = true; idx = half_samples; }
            f->dec_prev = current_level;
        }
        byte = (uint8_t)(byte << 1 | bit);
    }
    for (; timeout_ctr; timeout_ctr--) {
        if (!decode_bit_at(f, src, src_bits, offset, &current_level)) { *more_avail = false; break; }
        offset++;
        if (f->dec_prev != current_level) break;
    }
    if (!timeout_ctr) *more_avail = false;
    *bit_offset = offset;
    return byte;
}

/* iwm_read_packet_spi's decoding and its on-the-fly checksum: 0 good, 2 checksum error */
static int read_packet_decode(fw_t *f, uint8_t *buffer, int packet_len) {
    f->dec_starved = false;
    uint8_t checksum = 0, numodd = 0, numgrps = 0, oddbits = 0, evenbits = 0;
    int grpstart = 14, group = 0, idx = 0;
    size_t ctr = 0, size = f->rx_limit;
    bool more_data = true, have_data = true, synced = false;
    do {
        if (idx > 6 && idx < 12) checksum ^= buffer[idx - 1];
        else if (idx == 12) { numodd = buffer[idx - 1] & 0x7f; checksum ^= buffer[idx - 1]; }
        else if (idx == 13) { numgrps = buffer[idx - 1] & 0x7f; checksum ^= buffer[idx - 1]; }
        else if (numodd != 0 && idx == 14 + numodd) {
            for (int i = 0; i < numodd; i++)
                checksum ^= (uint8_t)(((buffer[idx - 1 - numodd] << (i + 1)) & 0x80) | (buffer[idx - numodd + i] & 0x7f));
            grpstart = 14 + numodd + 1;
        } else if (numgrps != 0 && group < numgrps && idx == grpstart + group * 8 + 7) {
            for (int k = 1; k <= 7; k++)
                checksum ^= (uint8_t)(((buffer[idx - 8] << k) & 0x80) | (buffer[idx - 8 + k] & 0x7f));
            group++;
        } else if (idx == 14 + numodd + (numodd != 0) + numgrps * 8 + 1) {
            evenbits = buffer[idx - 2] & 0x55;
            oddbits = (uint8_t)((buffer[idx - 1] & 0x55) << 1);
        }
        uint8_t rxbyte = decode_byte(f, f->rx_buf, size, 19, &ctr, &more_data);
        if (rxbyte == 0xc3 && !synced) { synced = true; idx = 5; }
        buffer[idx++] = rxbyte;
        if (idx > packet_len || !more_data) have_data = false;
    } while (have_data);
    if (checksum == (oddbits | evenbits)) return 0;
    if (numodd + numgrps * 7 > 0xff && numodd + numgrps * 7 < 0x200) return 0;   /* Liron, IIc rom0 bug workaround */
    return 2;
}

/* The receiver: the packet's bits on WRDATA at 2 MHz from REQ, in the firmware's SPI transfer
 * (at most the transfer's length), with iwm_decode_byte working through them as they come. The
 * decoder ends the packet itself, after 19 us with no edge following a byte; whenever the line
 * has been that quiet, the decoder is run over what has come so far, and the packet is in once
 * it ends without wanting samples still to come. */
static void rx_start(fw_t *f, uint8_t *dest, int len) {
    f->rx_dest = dest;
    f->rx_len = len;
    f->rx_samples = f->rx_quiet = 0;
    memset(f->rx_buf, 0, sizeof f->rx_buf);
    f->rx_limit = (size_t)len * 11 / 10 * 8 * SAMPLES_PER_CELL;
    if (f->rx_limit > SPI_SP_LEN * 8) f->rx_limit = SPI_SP_LEN * 8;
    f->rx_last = pin(f, SP_WRDATA);
    f->rx_next = f->now;
    f->rx_dec_prev = f->dec_prev;
    f->isr_state = ISR_RX;
}

/* true once the packet is in, f->rx_error then holding read_packet_decode's result */
static bool rx_sample(fw_t *f) {
    while (f->now >= f->rx_next) {
        bool level = pin(f, SP_WRDATA);
        size_t bit = f->rx_samples;
        uint8_t mask = (uint8_t)(0x80 >> (bit % 8));
        if (level) f->rx_buf[bit / 8] |= mask; else f->rx_buf[bit / 8] &= (uint8_t)~mask;
        f->rx_samples++;
        if (level != f->rx_last) f->rx_quiet = 0; else f->rx_quiet++;
        f->rx_last = level;
        f->rx_next += SPIRX_PS;
        if (f->rx_samples >= f->rx_limit || f->rx_quiet >= 19 * SPIRX_HZ / 1000000u) {
            f->dec_prev = f->rx_dec_prev;
            f->rx_error = read_packet_decode(f, f->rx_dest, f->rx_len);
            if (!f->dec_starved || f->rx_samples >= f->rx_limit) return true;
        }
    }
    return false;
}

/* the phase interrupt's SmartPort part, once the packet is in */
static void isr_packet_in(fw_t *f) {
    int error = f->rx_error;
    f->isr_state = ISR_NONE;
    if (f->sp_mode == SP_STANDBY) {
        uint8_t c = f->command_packet[14] & 0x0f;
        if (!error) {
            f->sp_packets++;
            if (c == SP_CMD_INIT) { f->ack_out = true; f->sp_mode = SP_COMMAND; }
            else if (sp_has_device(&f->sp, f->command_packet[6])) {
                f->ack_out = true;
                if (c == SP_CMD_WRITEBLOCK || c == SP_CMD_CONTROL || c == SP_CMD_WRITE) {
                    f->isr_state = ISR_WAIT_REQ_FALL;
                    f->isr_deadline = f->now + 550 * PS_PER_NS * 1000;
                } else f->sp_mode = SP_COMMAND;
            }
        } else if (error == 2) f->sp_cmd_errors++;
    } else if (f->sp_mode == SP_RXDATA) {
        if (!error) { f->ack_out = true; f->sp_mode = SP_COMMAND; }
        else if (error == 2) {
            f->sp_data_errors++;
            if (f->command_packet[14] == 0x84 && f->command_packet[19] == 0x80) { f->ack_out = true; f->sp_mode = SP_COMMAND; }
        }
    }
}

static void isr_run(fw_t *f) {
    if (f->isr_state == ISR_RX) {
        if (rx_sample(f)) isr_packet_in(f);
    } else if (f->isr_state == ISR_WAIT_REQ_FALL) {
        if (!req(f)) {
            memset(f->packet_buffer, 0, sizeof f->packet_buffer);
            f->ack_out = false;             /* iwm_ack_set */
            f->sp_mode = SP_RXDATA;
            f->isr_state = ISR_NONE;
        } else if (f->now >= f->isr_deadline) { f->sp_req_timeouts++; f->isr_state = ISR_NONE; }
    }
}

/* iwm_sp_ll::encode_packet and encode_spi_packet: the reply as 1 MHz SPI bits, a 4 us cell to
 * each bit, a one being a pulse in the cell's second microsecond */
static void encode_reply(fw_t *f, const sp_reply_t *r) {
    uint8_t *pb = f->packet_buffer;
    memset(pb, 0, sizeof f->packet_buffer);
    uint8_t checksum = 0;
    int numgrps = 0, numodds = 0, num = r->len;
    const uint8_t *data = r->data;
    if (num) {
        for (int i = 0; i < num; i++) checksum ^= data[i];
        numgrps = num / 7;
        numodds = num % 7;
        for (int g = numgrps - 1; g >= 0; g--) {
            const uint8_t *gb = data + numodds + g * 7;
            uint8_t grpmsb = 0;
            for (int b = 0; b < 7; b++) grpmsb |= (uint8_t)((gb[b] >> (b + 1)) & (0x80 >> (b + 1)));
            int grpstart = 13 + numodds + (numodds != 0) + 1;
            pb[grpstart + g * 8] = grpmsb | 0x80;
            for (int b = 0; b < 7; b++) pb[grpstart + 1 + g * 8 + b] = gb[b] | 0x80;
        }
        if (numodds) {
            pb[14] = 0x80;
            for (int i = 0; i < numodds; i++) { pb[14] |= (uint8_t)((data[i] & 0x80) >> (1 + i)); pb[15 + i] = data[i] | 0x80; }
        }
    }
    static const uint8_t head[6] = { 0xff, 0x3f, 0xcf, 0xf3, 0xfc, 0xff };
    memcpy(pb, head, 6);
    pb[6] = 0xc3; pb[7] = 0x80; pb[8] = r->source; pb[9] = r->type; pb[10] = 0x80;
    pb[11] = r->status | 0x80; pb[12] = (uint8_t)(numodds | 0x80); pb[13] = (uint8_t)(numgrps | 0x80);
    for (int i = 7; i < 14; i++) checksum ^= pb[i];
    int last = 14 + numodds + (numodds != 0) + numgrps * 8;
    pb[last++] = checksum | 0xaa;
    pb[last++] = (uint8_t)((checksum >> 1) | 0xaa);
    pb[last++] = 0xc8;
    pb[last] = 0x00;
    /* encode_spi_packet: four SPI bytes to a packet byte, the last SPI byte not sent */
    memset(f->tx_bits, 0, sizeof f->tx_bits);
    int j = 0;
    for (int i = 0; pb[i]; i++) {
        uint8_t mask = 0x80;
        for (int k = 0; k < 4; k++) {
            if (pb[i] & mask) f->tx_bits[j] |= 0x40;
            mask >>= 1;
            if (pb[i] & mask) f->tx_bits[j] |= 0x04;
            mask >>= 1;
            j++;
        }
    }
    f->tx_nbits = (j - 1) * 8;
}

/* ------------------------------------------------------------------------ */
/* The SmartPort service (iwm.cpp: serviceSmartPort, handle_init, iwm_process, iwm_send_packet) */
/* ------------------------------------------------------------------------ */

static void sv_finish(fw_t *f) {
    f->sp_mode = SP_STANDBY;
    memset(f->command_packet, 0, sizeof f->command_packet);
    f->ack_out = false;                 /* iwm_ack_deassert: hi-z */
    f->bus_led = false;
    f->sv_state = SV_IDLE;
}

static void sv_send_try(fw_t *f) {
    /* iwm_send_packet_spi: ACK high says ready, then wait for REQ */
    f->ack_out = false;
    f->sv_state = SV_TX_REQ_RISE;
    f->sv_deadline = f->now + 30 * PS_PER_MS;
}

static void sv_reply(fw_t *f) {
    if (!f->reply.send) { sv_finish(f); return; }
    encode_reply(f, &f->reply);
    f->tx_retry = 5;
    sv_send_try(f);
}

static void sv_send_failed(fw_t *f) {
    f->sp_send_errors++;
    if (--f->tx_retry > 0) sv_send_try(f);
    else sv_finish(f);
}

/* Returns true while SmartPort has the bus (serviceSmartPort's return) */
static bool service_sp(fw_t *f) {
    switch (f->sv_state) {
    case SV_RESET_WAIT:
        if (sp_phases(f) == 0x05) return true;
        f->en35_host = pin(f, SP_EN35);
        f->sv_state = SV_IDLE;
        return true;
    case SV_REQ_FALL:
        if (!req(f)) {
            f->bus_led = true;
            if (f->sv_after == SP_CMD_INIT) sp_handle_init(&f->sp, f->command_packet[6], &f->reply);
            else sp_process(&f->sp, f->command_packet, f->sp_mode == SP_COMMAND ? f->packet_buffer : NULL, &f->reply);
            sv_reply(f);
        } else if (f->now >= f->sv_deadline) {
            f->sp_req_timeouts++;
            if (f->sv_after == SP_CMD_INIT) f->sv_state = SV_IDLE;     /* return true: try again */
            else { f->ack_out = false; f->sv_state = SV_IDLE; }
        }
        return true;
    case SV_TX_REQ_RISE:
        if (req(f)) {
            f->output_enabled = true;       /* enable_output */
            f->tx_pos = 0;
            f->tx_next = f->now;
            f->sv_state = SV_TX_SEND;
        } else if (f->now >= f->sv_deadline) sv_send_failed(f);
        return true;
    case SV_TX_SEND:
        while (f->now >= f->tx_next && f->tx_pos < f->tx_nbits) {
            f->rd_level = (f->tx_bits[f->tx_pos / 8] >> (7 - f->tx_pos % 8)) & 1;
            f->tx_pos++;
            f->tx_next += SPTX_PS;
        }
        if (f->tx_pos >= f->tx_nbits && f->now >= f->tx_next) {
            f->rd_level = false;
            f->output_enabled = false;      /* disable_output */
            f->ack_out = true;              /* iwm_ack_clr */
            f->sv_state = SV_TX_REQ_FALL;
            f->sv_deadline = f->now + 500 * PS_PER_NS * 1000;
        }
        return true;
    case SV_TX_REQ_FALL:
        if (!req(f)) { sv_finish(f); return true; }
        if (f->now >= f->sv_deadline) { f->sv_state = SV_TX_REQ_FALL2; f->sv_deadline = f->now + 10 * PS_PER_MS; }
        return true;
    case SV_TX_REQ_FALL2:
        if (!req(f) || f->now >= f->sv_deadline) sv_send_failed(f);
        return true;
    default:
        break;
    }
    uint8_t ph = sp_phases(f);
    if (ph == 0x05) {                   /* reset */
        sp_reset(&f->sp);
        f->sv_state = SV_RESET_WAIT;
        return true;
    }
    if (ph != 0x0A && ph != 0x0B) return false;
    /* enable: the floppy is forced off, which softSP needs */
    if (f->old_enable_state != EN_OFF) { f->old_enable_state = EN_OFF; ll_stop(f); }
    if (f->sp_mode != SP_COMMAND) return true;
    f->sv_after = (f->command_packet[14] & 0x7f) == 0x05 ? SP_CMD_INIT : -1;
    if (f->sv_after != SP_CMD_INIT && !sp_has_device(&f->sp, f->command_packet[6])) { sv_finish(f); return true; }
    f->sv_state = SV_REQ_FALL;
    f->sv_deadline = f->now + 5 * PS_PER_MS;
    return true;
}

/* ------------------------------------------------------------------------ */
/* The phase interrupt and the service loop (iwm_ll.cpp, iwm.cpp)            */
/* ------------------------------------------------------------------------ */

static void phi_isr(fw_t *f, uint8_t changed) {
    f->phases = (uint8_t)((pin(f, SP_PHI0) ? 1 : 0) | (pin(f, SP_PHI1) ? 2 : 0) | (pin(f, SP_PHI2) ? 4 : 0) |
                          (pin(f, SP_PHI3) ? 8 : 0));
    if (f->phases == 0x0B) {            /* REQ with the bus enabled: a packet follows */
        if (f->sp_mode == SP_STANDBY) rx_start(f, f->command_packet, COMMAND_PACKET_LEN);
        else if (f->sp_mode == SP_RXDATA) rx_start(f, f->packet_buffer, BLOCK_PACKET_LEN);
        return;
    }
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

/* a SmartPort disk: iwmDisk::mount from the SD folder */
static void sp_mount(fw_t *f, int n) {
    const char *why = sp_disk_mount(&f->sp, n, f->sp_disk_name[n], f->sp_disk_writable[n]);
    if (why) snprintf(f->status, sizeof f->status, "disk %d: %s: %s", n + 1, f->sp_disk_name[n], why);
    else if (f->sp_disk_name[n][0])
        snprintf(f->status, sizeof f->status, "disk %d: %s (%u blocks, %s)", n + 1, f->sp_disk_name[n],
                 a2m_block_count(&f->sp.disks[n].media), f->sp.disks[n].readonly ? "read only" : "read/write");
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
    /* iwmFuji::setup: the hosts and the boot disk; then the images the parameters name */
    sp_fuji_setup(&f->sp);
    for (int n = 0; n < MAX_DISK2; n++) if (f->d2[n].name[0]) d2_mount(f, n);
    for (int n = 0; n < SP_DISKS; n++) if (f->sp_disk_name[n][0]) sp_mount(f, n);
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
    bus_init(f);
    return f;
}

static void fw_destroy(void *p) {
    fw_t *f = p;
    for (int n = 0; n < MAX_DISK2; n++) d2_unmount(&f->d2[n]);
    sp_bus_free(&f->sp);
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
    f->d2w_started = f->d2w_writing = false;
    f->d2w_samples = 0;
    f->writes = f->write_errors = 0;
    sp_bus_free(&f->sp);
    bus_init(f);
    f->sp_mode = SP_STANDBY;
    f->isr_state = ISR_NONE;
    f->sv_state = SV_IDLE;
    f->dec_prev = true;
    memset(f->command_packet, 0, sizeof f->command_packet);
    f->sp_cmd_errors = f->sp_data_errors = f->sp_req_timeouts = f->sp_packets = f->sp_send_errors = 0;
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
    bool sending = f->sv_state == SV_TX_SEND;   /* interrupts are off while a packet goes out */
    if (f->isr_state != ISR_NONE) {
        isr_run(f);
        put_outputs(f);
        memcpy(out, f->out, sizeof f->out);
        return;
    }
    if (phases != f->phases && !sending) phi_isr(f, phases ^ f->phases);
    if (f->isr_state != ISR_NONE) {
        isr_run(f);
        put_outputs(f);
        memcpy(out, f->out, sizeof f->out);
        return;
    }
    if (f->d2w_started) {
        d2w_sample(f);
        bool wreq = pin(f, SP_WREQ);
        if (wreq != f->wreq_level) { f->wreq_level = wreq; wreq_isr(f); }
    }
    if (!service_sp(f)) service_disk2(f);
    if (f->sp.restart) {                /* FUJI_RESET: fnSystem.reboot() */
        fw_boot(f, now, usb);
        memcpy(out, f->out, sizeof f->out);
        return;
    }
    if (f->rmt_started) play(f);
    put_outputs(f);
    memcpy(out, f->out, sizeof f->out);
}

static const char *fw_set(void *p, const char *key, const char *value) {
    fw_t *f = p;
    if (!strcmp(key, "sd")) { snprintf(f->sd, sizeof f->sd, "%s", value); return NULL; }
    if (!strcmp(key, "flash")) { snprintf(f->flash, sizeof f->flash, "%s", value); return NULL; }
    if (!strcmp(key, "disk2 1 mode") || !strcmp(key, "disk2 2 mode")) {
        int n = key[6] - '1';
        if (strcmp(value, "r") && strcmp(value, "w")) return "mode is r or w";
        f->d2[n].writable = value[0] == 'w';
        if (f->started) d2_mount(f, n);
        return NULL;
    }
    int unit = 0, used = 0;
    if (sscanf(key, "disk %d%n", &unit, &used) == 1 && unit >= 1 && unit <= SP_DISKS) {
        int n = unit - 1;
        if (!key[used]) {
            snprintf(f->sp_disk_name[n], sizeof f->sp_disk_name[n], "%s", value);
            if (f->started) sp_mount(f, n);
            return NULL;
        }
        if (!strcmp(key + used, " mode")) {
            if (strcmp(value, "r") && strcmp(value, "w")) return "mode is r or w";
            f->sp_disk_writable[n] = value[0] == 'w';
            if (f->started) sp_mount(f, n);
            return NULL;
        }
    }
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
unsigned fa2_sp_packets(const void *fw, unsigned *errors) {
    const fw_t *f = fw;
    if (errors) *errors = f->sp_cmd_errors + f->sp_data_errors + f->sp_req_timeouts + f->sp_send_errors;
    return f->sp_packets;
}
const char *fa2_sp_last(const void *fw) { return ((const fw_t *)fw)->sp.last; }
unsigned fa2_disk2_writes(const void *fw, unsigned *errors) {
    if (errors) *errors = ((const fw_t *)fw)->write_errors;
    return ((const fw_t *)fw)->writes;
}

const esp32s3_fw_t FW_FUJINET_APPLE2 = {
    .name = "fujinet-apple2", .step_ps = STEP_PS, .usb = false,
    .create = fw_create, .destroy = fw_destroy, .boot = fw_boot, .run = fw_run, .set = fw_set, .status = fw_status,
};
