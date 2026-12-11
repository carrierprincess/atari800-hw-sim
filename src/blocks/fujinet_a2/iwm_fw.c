/* iwm_fw.c - the FujiNet firmware on the Apple II disk port: see iwm_fw.h. */
#include "iwm_fw.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* From power to the firmware serving the port. The real time depends on the module's start-up
 * and its settings; this is a round figure. */
#define BOOT_NS             1.0e9
#define SERVICE_DELAY_NS    1.0e6       /* fnSystem.delay(1) in serviceDiskII() */
#define NS_PER_BIT_TIME     125
#define WOZ1_BIT_TIME       32
#define WOZ1_TRACK_LEN      6646
#define BLANK_TRACK_LEN     6400

enum { EN_OFF, EN_OFF2ON, EN_ON, EN_ON2OFF };
enum { PEND_NONE, PEND_START, PEND_STOP };

void fa_fw_init(fa_fw_t *fw) {
    memset(fw, 0, sizeof *fw);
    memset(fw->tmap, 0xFF, sizeof fw->tmap);
    fw->readonly = true;
    snprintf(fw->status, sizeof fw->status, "no disk");
}

void fa_fw_unmount(fa_fw_t *fw) {
    for (int i = 0; i < FA_MAX_TRACKS; i++) {
        if (!fw->image) free(fw->trk[i].data);
        fw->trk[i].data = NULL;
        fw->trk[i].bits = fw->trk[i].bytes = 0;
    }
    free(fw->image);
    fw->image = NULL;
    memset(fw->tmap, 0xFF, sizeof fw->tmap);
    fw->device_active = false;
    fw->track_buffer = NULL;
    snprintf(fw->status, sizeof fw->status, "no disk");
}

void fa_fw_free(fa_fw_t *fw) { fa_fw_unmount(fw); }

/* ------------------------------------------------------------------------ */
/* Media (lib/media/apple)                                                   */
/* ------------------------------------------------------------------------ */

static size_t write_byte(uint8_t *buffer, size_t position, int value) {
    size_t shift = position & 7, at = position >> 3;
    buffer[at] |= (uint8_t)(value >> shift);
    if (shift) buffer[at + 1] |= (uint8_t)(value << (8 - shift));
    return position + 8;
}
static size_t write_4_and_4(uint8_t *buffer, size_t position, int value) {
    position = write_byte(buffer, position, (value >> 1) | 0xAA);
    return write_byte(buffer, position, value | 0xAA);
}
/* A sync byte: eight ones and two cells left empty. */
static size_t write_sync(uint8_t *buffer, size_t position) { return write_byte(buffer, position, 0xFF) + 2; }

static void encode_6_and_2(uint8_t *dest, const uint8_t *src) {
    static const uint8_t map[64] = {
        0x96,0x97,0x9A,0x9B,0x9D,0x9E,0x9F,0xA6, 0xA7,0xAB,0xAC,0xAD,0xAE,0xAF,0xB2,0xB3,
        0xB4,0xB5,0xB6,0xB7,0xB9,0xBA,0xBB,0xBC, 0xBD,0xBE,0xBF,0xCB,0xCD,0xCE,0xCF,0xD3,
        0xD6,0xD7,0xD9,0xDA,0xDB,0xDC,0xDD,0xDE, 0xDF,0xE5,0xE6,0xE7,0xE9,0xEA,0xEB,0xEC,
        0xED,0xEE,0xEF,0xF2,0xF3,0xF4,0xF5,0xF6, 0xF7,0xF9,0xFA,0xFB,0xFC,0xFD,0xFE,0xFF };
    static const uint8_t rev[4] = { 0, 2, 1, 3 };
    for (int c = 0; c < 84; c++)
        dest[c] = (uint8_t)(rev[src[c] & 3] | rev[src[c + 86] & 3] << 2 | rev[src[c + 172] & 3] << 4);
    dest[84] = (uint8_t)(rev[src[84] & 3] | rev[src[170] & 3] << 2);
    dest[85] = (uint8_t)(rev[src[85] & 3] | rev[src[171] & 3] << 2);
    for (int c = 0; c < 256; c++) dest[86 + c] = src[c] >> 2;
    dest[342] = dest[341];
    for (int at = 341; at >= 1; at--) dest[at] ^= dest[at - 1];
    for (int c = 0; c < 343; c++) dest[c] = map[dest[c]];
}

/* One track of a sector image as the bits on the disk (serialise_track): sixteen sync bytes,
 * then each sector's address field, seven sync bytes, its data field and sixteen sync bytes. */
static void serialise_track(fa_track_t *t, const uint8_t *src, int track, bool prodos) {
    uint8_t *d = t->data;
    size_t pos = 0;
    for (int c = 0; c < 16; c++) pos = write_sync(d, pos);
    for (int sector = 0; sector < 16; sector++) {
        pos = write_byte(d, pos, 0xD5); pos = write_byte(d, pos, 0xAA); pos = write_byte(d, pos, 0x96);
        pos = write_4_and_4(d, pos, 254);
        pos = write_4_and_4(d, pos, track);
        pos = write_4_and_4(d, pos, sector);
        pos = write_4_and_4(d, pos, 254 ^ track ^ sector);
        pos = write_byte(d, pos, 0xDE); pos = write_byte(d, pos, 0xAA); pos = write_byte(d, pos, 0xEB);
        for (int c = 0; c < 7; c++) pos = write_sync(d, pos);
        pos = write_byte(d, pos, 0xD5); pos = write_byte(d, pos, 0xAA); pos = write_byte(d, pos, 0xAD);
        int logical = sector == 15 ? 15 : (sector * (prodos ? 8 : 7)) % 15;
        uint8_t contents[343];
        encode_6_and_2(contents, src + logical * 256);
        for (int c = 0; c < 343; c++) pos = write_byte(d, pos, contents[c]);
        pos = write_byte(d, pos, 0xDE); pos = write_byte(d, pos, 0xAA); pos = write_byte(d, pos, 0xEB);
        for (int c = 0; c < 16; c++) pos = write_sync(d, pos);
    }
    t->bytes = (uint32_t)((pos + 7) >> 3);
    t->bits = (uint32_t)pos;
}

static bool mount_sectors(fa_fw_t *fw, const uint8_t *dsk, int tracks, bool prodos) {
    fw->optimal_bit_timing = WOZ1_BIT_TIME;
    for (int c = 0; c < tracks; c++) {
        int q = c << 2;                 /* the track is also found a quarter track either side */
        if (c > 0) fw->tmap[q - 1] = (uint8_t)c;
        fw->tmap[q] = fw->tmap[q + 1] = (uint8_t)c;
        if (!(fw->trk[c].data = calloc(1, WOZ1_TRACK_LEN + 2))) return false;
        serialise_track(&fw->trk[c], dsk + c * 4096, c, prodos);
    }
    return true;
}

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

/* WOZ 1 and 2, read at the fixed places the firmware reads them: the track map at 88, the
 * track records at 256. */
static bool mount_woz(fa_fw_t *fw, size_t len, char *msg, int msglen) {
    const uint8_t *f = fw->image;
    bool v2 = f[3] == '2';
    if (len < 256 + 160 * 8) { snprintf(msg, (size_t)msglen, "WOZ image is too short"); return false; }
    fw->optimal_bit_timing = WOZ1_BIT_TIME;
    if (v2 && f[20] >= 2 && f[59]) fw->optimal_bit_timing = f[59];
    memcpy(fw->tmap, f + 88, FA_MAX_TRACKS);
    int found = 0;
    for (int i = 0; i < FA_MAX_TRACKS; i++) {
        uint32_t start, bytes, bits;
        if (v2) {
            const uint8_t *e = f + 256 + i * 8;
            start = le16(e) * 512u;
            bytes = le16(e + 2) * 512u;
            bits = le32(e + 4);
        } else {
            start = 256u + (uint32_t)i * 6656u;
            if ((size_t)start + 6656 > len) continue;
            bytes = le16(f + start + 6646);
            bits = le16(f + start + 6648);
            if (bytes > WOZ1_TRACK_LEN) continue;
        }
        if (!bits || !bytes || bits > bytes * 8 || (size_t)start + bytes > len) continue;
        fw->trk[i].data = fw->image + start;
        fw->trk[i].bytes = (bits + 7) / 8;
        fw->trk[i].bits = bits;
        found++;
    }
    /* a map entry with no track behind it is an empty track */
    for (int q = 0; q < FA_MAX_TRACKS; q++)
        if (fw->tmap[q] != 0xFF && (fw->tmap[q] >= FA_MAX_TRACKS || !fw->trk[fw->tmap[q]].bits)) fw->tmap[q] = 0xFF;
    if (!found) { snprintf(msg, (size_t)msglen, "WOZ image holds no tracks"); return false; }
    return true;
}

static void change_track(fa_fw_t *fw, int indicator);

bool fa_fw_mount(fa_fw_t *fw, const uint8_t *data, size_t len, const char *name, char *msg, int msglen) {
    fa_fw_unmount(fw);
    bool ok;
    const char *kind;
    size_t n = strlen(name);
    if (len >= 12 && !memcmp(data, "WOZ", 3) && (data[3] == '1' || data[3] == '2')) {
        if (!(fw->image = malloc(len))) { snprintf(msg, (size_t)msglen, "out of memory"); return false; }
        memcpy(fw->image, data, len);
        ok = mount_woz(fw, len, msg, msglen);
        kind = "WOZ";
    } else if (len == 35 * 4096 || len == 36 * 4096 || len == 40 * 4096) {
        bool prodos = n > 3 && (!strcmp(name + n - 3, ".po") || !strcmp(name + n - 3, ".PO"));
        ok = mount_sectors(fw, data, (int)(len / 4096), prodos);
        if (!ok) snprintf(msg, (size_t)msglen, "out of memory");
        kind = prodos ? "sectors in ProDOS order" : "sectors in DOS 3.3 order";
    } else {
        snprintf(msg, (size_t)msglen, "%s: not a WOZ image or a 16 sector disk image (%zu bytes)", name, len);
        return false;
    }
    if (!ok) { fa_fw_unmount(fw); return false; }
    fw->device_active = true;
    fw->readonly = true;
    change_track(fw, 0);
    snprintf(fw->status, sizeof fw->status, "Disk II: %s (%s, read only)", name, kind);
    snprintf(msg, (size_t)msglen, "FujiNet %s", fw->status);
    return true;
}

/* ------------------------------------------------------------------------ */
/* The head (lib/device/iwm/disk2.cpp)                                       */
/* ------------------------------------------------------------------------ */

static const int8_t phase2seq[16] = { -1, 0, 2, 1, 4, -1, 3, -1, 6, 7, -1, -1, 5, -1, -1, -1 };
static const int8_t seq2steps[8] = { 0, 1, 2, 3, 0, -3, -2, -1 };

static bool move_head(fa_fw_t *fw) {
    int delta = 0;
    uint8_t newphases = fw->phases;
    if (phase2seq[newphases] != -1) {
        int idx = (phase2seq[newphases] - phase2seq[fw->oldphases] + 8) % 8;
        delta = seq2steps[idx];
        fw->old_pos = fw->track_pos;
        fw->track_pos += delta;
        if (fw->track_pos < 0) fw->track_pos = 0;
        else if (fw->track_pos > FA_MAX_TRACKS - 1) fw->track_pos = FA_MAX_TRACKS - 1;
        fw->oldphases = newphases;
    }
    return delta != 0;
}

/* The play position carries over to the new track in proportion to its length. */
static void copy_track(fa_fw_t *fw, const uint8_t *track, uint32_t trackbits, int bitperiod) {
    fw->track_buffer = track;
    if (!trackbits) return;
    fw->track_location = fw->track_numbits
        ? (uint32_t)((uint64_t)fw->track_location * trackbits / fw->track_numbits) : 0;
    fw->track_numbits = trackbits;
    fw->track_bit_period = bitperiod;
}

static void change_track(fa_fw_t *fw, int indicator) {
    if (!fw->device_active) return;
    if (fw->old_pos == fw->track_pos && indicator) return;
    if (fw->tmap[fw->old_pos] == fw->tmap[fw->track_pos] && indicator) return;
    int period = NS_PER_BIT_TIME * fw->optimal_bit_timing;
    uint8_t ti = fw->tmap[fw->track_pos];
    if (ti != 0xFF) copy_track(fw, fw->trk[ti].data, fw->trk[ti].bits, period);
    else copy_track(fw, NULL, BLANK_TRACK_LEN * 8, period);
}

/* ------------------------------------------------------------------------ */
/* The bit stream (iwm_ll.cpp, encode_rmt_bitstream)                         */
/* ------------------------------------------------------------------------ */

/* The next cell's bit. After three empty cells the drive's read amplifier makes bits up; the
 * firmware takes them from a fixed table, about three ones in ten. */
static bool next_bit(fa_fw_t *fw) {
    static const uint8_t made_up[32] = {
        0x50,0xB3,0x42,0x00,0xAD,0x02,0x68,0x46, 0x01,0x90,0x08,0x38,0x08,0x25,0x84,0x08,
        0x88,0x62,0xA8,0x68,0x90,0x24,0x0B,0x32, 0xE0,0x41,0x8A,0x00,0xC1,0x88,0x88,0x00 };
    bool bit = false;
    if (fw->track_numbits) {
        if (fw->track_buffer) bit = (fw->track_buffer[fw->track_location / 8] & (0x80 >> (fw->track_location % 8))) != 0;
        fw->track_location = (fw->track_location + 1) % fw->track_numbits;
    }
    fw->window = (uint8_t)((fw->window << 1 | bit) & 0x0F);
    if (fw->window) return (fw->window & 2) != 0;
    fw->mc_bit = (fw->mc_bit + 1) % 8;
    if (!fw->mc_bit) fw->mc_byte = (fw->mc_byte + 1) % 32;
    return (made_up[fw->mc_byte] >> fw->mc_bit) & 1;
}

/* A cell is low for three quarters of its time and then carries its bit for the last quarter. */
static void play(fa_fw_t *fw, double dt_ns) {
    double period = fw->track_bit_period > 0 ? fw->track_bit_period : NS_PER_BIT_TIME * WOZ1_BIT_TIME;
    fw->cell_ns += dt_ns;
    while (fw->cell_ns >= period) {
        fw->cell_ns -= period;
        fw->cell_bit = next_bit(fw);
    }
    fw->rd_level = fw->cell_bit && fw->cell_ns >= period * 0.75;
}

/* ------------------------------------------------------------------------ */
/* The service loop (iwm.cpp)                                                */
/* ------------------------------------------------------------------------ */

/* Which Disk II drive the computer has enabled: /DRIVE1 first, then /DRIVE2. /EN3.5 only
 * counts on a host that has shown itself to be a SmartPort one, which this model never sees. */
static int active_drive(const fa_pins_in_t *in) {
    if (!in->drive1_n) return 1;
    return in->drive2_n ? 0 : 2;
}

static int motor_state(fa_fw_t *fw, const fa_pins_in_t *in) {
    if ((fw->phases & 8) && (fw->phases & 2)) return EN_OFF;        /* the SmartPort bus is enabled */
    bool on = active_drive(in) != 0;
    switch (fw->enable_state) {
    case EN_OFF:    fw->enable_state = on ? EN_OFF2ON : EN_OFF; break;
    case EN_OFF2ON: fw->enable_state = on ? EN_ON : EN_ON2OFF; break;
    case EN_ON:     fw->enable_state = on ? EN_ON : EN_ON2OFF; break;
    default:        fw->enable_state = on ? EN_OFF2ON : EN_OFF; break;
    }
    return fw->enable_state;
}

static void start(fa_fw_t *fw) {
    fw->ack_low = !fw->readonly;        /* WR PROTECT: left high for a read-only disk */
    if (!fw->rmt_started) {
        fw->rd_out = true;
        fw->rmt_started = true;
        fw->cell_ns = 0;
        fw->cell_bit = false;
    }
    fw->bus_led = true;
}

static void stop(fa_fw_t *fw) {
    fw->rmt_started = false;
    fw->rd_out = false;
    fw->rd_level = false;
    fw->ack_low = false;
    fw->bus_led = false;
}

void fa_fw_power_on(fa_fw_t *fw) {
    fw->buf_en = fw->rd_out = fw->rd_level = fw->ack_low = fw->bus_led = false;
    fw->boot_ns = BOOT_NS;
    fw->phases = fw->oldphases = 0;
    fw->track_pos = 80;                 /* iwmDisk2 starts with the head at quarter track 80 */
    fw->old_pos = 0;
    fw->isrctr = 0;
    fw->enable_state = EN_OFF;
    fw->pending = PEND_NONE;
    fw->delay_ns = 0;
    fw->rmt_started = false;
    fw->window = 0;
    fw->track_location = fw->track_numbits = 0;
    change_track(fw, 0);
}

bool fa_fw_step(fa_fw_t *fw, double dt_ns, const fa_pins_in_t *in) {
    bool buf_en = fw->buf_en, rd_out = fw->rd_out, rd_level = fw->rd_level, ack_low = fw->ack_low;
    if (fw->boot_ns > 0) {
        fw->boot_ns -= dt_ns;
        if (fw->boot_ns > 0) return false;
        fw->buf_en = true;              /* the level shifters join the module to the port */
        fw->phases = 0;
        return true;
    }

    /* an edge on a phase line (phi_isr_handler) */
    if (in->phases != fw->phases) {
        uint8_t edge = in->phases ^ fw->phases;
        fw->phases = in->phases;
        if (fw->phases == 0x0B) {
            /* PH0, PH1 and PH3: a SmartPort command packet would follow. Not modeled. */
        } else if (active_drive(in) && !((edge & 2) && fw->phases == 0x08) && move_head(fw)) {
            fw->isrctr++;
            change_track(fw, fw->isrctr);
        }
    }

    if (fw->rmt_started) play(fw, dt_ns);

    if (fw->delay_ns > 0) {
        fw->delay_ns -= dt_ns;
    } else if (fw->pending == PEND_START) {
        fw->pending = PEND_NONE;
        if (motor_state(fw, in) == EN_ON) { change_track(fw, 0); start(fw); }
    } else if (fw->pending == PEND_STOP) {
        fw->pending = PEND_NONE;
        stop(fw);
    } else {
        switch (motor_state(fw, in)) {
        case EN_OFF2ON:
            if (fw->device_active) { fw->pending = PEND_START; fw->delay_ns = SERVICE_DELAY_NS; }
            else { fw->rd_out = true; fw->rd_level = false; }       /* no disk: RD DATA held low */
            break;
        case EN_ON2OFF:
            fw->pending = PEND_STOP;
            fw->delay_ns = SERVICE_DELAY_NS;
            break;
        default: break;
        }
    }
    return buf_en != fw->buf_en || rd_out != fw->rd_out || rd_level != fw->rd_level || ack_low != fw->ack_low;
}
