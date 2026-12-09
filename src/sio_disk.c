/* sio_disk.c - Atari 810 Floppy Disk Drive (D1:) over physical SIO serial lines. */
#include "sio_disk.h"
#include "atari800_roms.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* 19,200 baud bit time on NTSC Atari 800 = 1,789,772.5 / 19,040.1 = 94 PHI2 cycles/bit. */
#define SIO_BIT_CYCLES      94
#define SIO_ACK_DELAY       1800    /* ~1.0 ms after command frame /COMMAND rises */
#define SIO_COMPLETE_DELAY  2600    /* ~1.45 ms 'A' -> 'C' disk read turnaround */

enum {
    SIO_IDLE = 0,
    SIO_RX_CMD,         /* /COMMAND is LOW: capturing 5-byte command frame */
    SIO_WAIT_CMD_HIGH,  /* Got 5 command bytes; waiting for /COMMAND to rise to 1 */
    SIO_TX_REPLY,       /* Transmitting ACK + Complete + Data + Checksum */
    SIO_WAIT_WR_ACK,    /* Transmitting ACK for Write/Put sector, then switch to RX_DATA */
    SIO_RX_WR_DATA,     /* Receiving 128/256 sector bytes + checksum from Atari */
};

static const char *atr_basename(const char *path) {
    const char *s1 = strrchr(path, '/');
    const char *s2 = strrchr(path, '\\');
    const char *s = s1 > s2 ? s1 : s2;
    return s ? s + 1 : path;
}

static uint8_t sio_checksum(const uint8_t *buf, int len) {
    uint32_t sum = 0;
    for (int i = 0; i < len; i++) {
        sum += buf[i];
        sum = (sum & 0xFFu) + (sum >> 8);
    }
    return (uint8_t)sum;
}

void sio_disk_init(sio_disk_t *d) {
    memset(d, 0, sizeof(*d));
    sio_disk_reset_comms(d);
    d->use_chip = true;
    sio_disk_use_rom(d, rom_drive810_fw, (int)sizeof(rom_drive810_fw));
    snprintf(d->rom_name, sizeof(d->rom_name), "built-in");
}

void sio_disk_free(sio_disk_t *d) {
    free(d->data);
    free(d->chip);
    memset(d, 0, sizeof(*d));
    d->tx_level = 1;
}

void sio_disk_reset_comms(sio_disk_t *d) {
    d->rx_prev   = 1;
    d->rx_bits   = 0;
    d->tx_level  = 1;
    d->tx_delay  = 0;
    d->tx_bits   = 0;
    d->tx_len    = 0;
    d->tx_pos    = 0;
    d->tx_gap_pos = -1;
    d->state     = SIO_IDLE;
    d->cmd_prev  = 1;
    d->cmd_len   = 0;
    d->busy_led  = 0;
}

/* The 810 reads single density only; anything else runs on the protocol model. */
static bool image_fits_810(const sio_disk_t *d) {
    return d->sec_size == 128 && d->num_sectors <= D810_TRACKS * D810_SPT;
}

/* Decide which drive answers the bus and put the diskette in it. */
static void chip_mount(sio_disk_t *d) {
    d->chip_active = d->use_chip && d->chip && d->chip->rom_loaded && (!d->mounted || image_fits_810(d));
    if (!d->chip) return;
    if (d->chip_active && d->mounted) drive810_insert(d->chip, d->data, d->num_sectors, d->write_prot);
    else drive810_eject(d->chip);
}

bool sio_disk_present(const sio_disk_t *d) {
    return d->attached && (d->chip_active || d->mounted);
}

void sio_disk_sync(sio_disk_t *d) {
    if (d->chip_active && d->mounted && d->chip->dirty) {
        drive810_extract(d->chip, d->data, d->num_sectors);
        d->chip->dirty = false;
    }
}

void sio_disk_use_rom(sio_disk_t *d, const uint8_t *rom, int len) {
    sio_disk_sync(d);
    if (!d->chip) { d->chip = calloc(1, sizeof(*d->chip)); drive810_init(d->chip); }
    drive810_use_rom(d->chip, rom, len);
    sio_disk_drive_power_on(d);
}

void sio_disk_drive_power_on(sio_disk_t *d) {
    if (!d->chip) return;
    sio_disk_sync(d);
    /* The drive has its own power switch and is on before the computer: power it up here
     * and let its firmware settle (4 s covers either firmware's power-up homing). The
     * firmware reads the drive-code switches now. */
    drive810_reset(d->chip);
    for (long i = 0; i < (long)(4.0 * D810_CPU_HZ); i++) drive810_clock(d->chip, 1, 1);
    chip_mount(d);
}

bool sio_disk_load_rom(sio_disk_t *d, const char *path, char *msg, int msglen) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(msg, (size_t)msglen, "810 ROM: cannot open %s", path); return false; }
    uint8_t buf[2048];
    size_t n = fread(buf, 1, sizeof(buf), f);
    int extra = fgetc(f);
    fclose(f);
    if (n != sizeof(buf) || extra != EOF) {
        snprintf(msg, (size_t)msglen, "810 ROM: %s is not a 2K image", path);
        return false;
    }
    sio_disk_use_rom(d, buf, (int)sizeof(buf));
    snprintf(d->rom_name, sizeof(d->rom_name), "%s", atr_basename(path));
    snprintf(msg, (size_t)msglen, "810 ROM loaded from %s", path);
    return true;
}

void sio_disk_set_chip(sio_disk_t *d, bool on) {
    sio_disk_sync(d);
    d->use_chip = on;
    sio_disk_reset_comms(d);
    chip_mount(d);
}

void sio_disk_set_attached(sio_disk_t *d, bool on) {
    d->attached = on;
    if (on) d->stay_off = false;
    sio_disk_reset_comms(d);
}

void sio_disk_power_on(sio_disk_t *d) {
    /* Power-cycling the computer does not reset the drive: it is separately powered. */
    sio_disk_reset_comms(d);
}

void sio_disk_eject(sio_disk_t *d) {
    free(d->data);
    d->data = NULL;
    d->data_len = 0;
    d->mounted = false;
    d->name[0] = 0;
    d->path[0] = 0;
    d->last_sector = 0;
    d->last_cmd = 0;
    sio_disk_reset_comms(d);
    chip_mount(d);
}

const char *sio_disk_inspect_atr(const char *path, char *info, int info_len, bool *bad) {
    const char *dot = strrchr(path, '.');
    if (!dot || strcasecmp(dot, ".atr") != 0) return NULL;
    *bad = false;
    info[0] = 0;

    FILE *f = fopen(path, "rb");
    if (!f) {
        *bad = true;
        snprintf(info, (size_t)info_len, "cannot open .atr disk image");
        return "disk";
    }
    uint8_t hdr[16] = {0};
    size_t n = fread(hdr, 1, 16, f);
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fclose(f);

    if (n < 16 || hdr[0] != 0x96 || hdr[1] != 0x02) {
        *bad = true;
        snprintf(info, (size_t)info_len, "invalid ATR magic (expected $0296 NICKATARI)");
        return "disk";
    }
    int sec_sz = (int)hdr[4] | ((int)hdr[5] << 8);
    if (sec_sz != 128 && sec_sz != 256) {
        *bad = true;
        snprintf(info, (size_t)info_len, "unsupported ATR sector size %d", sec_sz);
        return "disk";
    }
    long payload = sz - 16;
    int nsec = (sec_sz == 128) ? (int)(payload / 128)
                               : (payload <= 384 ? (int)(payload / 128) : 3 + (int)((payload - 384) / 256));
    snprintf(info, (size_t)info_len, "Atari 810/1050 Disk (%d sectors, %dB/sec, %ld KB)",
             nsec, sec_sz, payload / 1024);
    return "disk";
}

bool sio_disk_save_atr(sio_disk_t *d, const char *path, char *msg, int msglen) {
    if (!d->mounted || !d->data) { snprintf(msg, (size_t)msglen, "no diskette in D1:"); return false; }
    sio_disk_sync(d);
    uint8_t hdr[16] = { 0x96, 0x02 };
    size_t paras = d->data_len / 16;
    hdr[2] = (uint8_t)paras;
    hdr[3] = (uint8_t)(paras >> 8);
    hdr[4] = (uint8_t)d->sec_size;
    hdr[5] = (uint8_t)(d->sec_size >> 8);
    hdr[6] = (uint8_t)(paras >> 16);
    hdr[15] = d->write_prot ? 1 : 0;
    FILE *f = fopen(path, "wb");
    if (!f) { snprintf(msg, (size_t)msglen, "cannot write %s", path); return false; }
    bool ok = fwrite(hdr, 1, 16, f) == 16 && fwrite(d->data, 1, d->data_len, f) == d->data_len;
    ok = (fclose(f) == 0) && ok;
    snprintf(msg, (size_t)msglen, ok ? "D1: saved to %s" : "write error saving %s", path);
    return ok;
}

bool sio_disk_load_atr(sio_disk_t *d, const char *path, char *msg, int msglen) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(msg, (size_t)msglen, "cannot open %s", path);
        return false;
    }
    uint8_t hdr[16] = {0};
    if (fread(hdr, 1, 16, f) != 16 || hdr[0] != 0x96 || hdr[1] != 0x02) {
        fclose(f);
        snprintf(msg, (size_t)msglen, "not a valid .ATR disk image (%s)", path);
        return false;
    }
    int sec_sz = (int)hdr[4] | ((int)hdr[5] << 8);
    if (sec_sz != 128 && sec_sz != 256) {
        fclose(f);
        snprintf(msg, (size_t)msglen, "unsupported .ATR sector size %d", sec_sz);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long total = ftell(f);
    long payload = total - 16;
    if (payload < 128 || payload > 16 * 1024 * 1024) {
        fclose(f);
        snprintf(msg, (size_t)msglen, "invalid .ATR payload size (%ld bytes)", payload);
        return false;
    }
    fseek(f, 16, SEEK_SET);

    uint8_t *buf = calloc(1, (size_t)payload + 512);
    if (fread(buf, 1, (size_t)payload, f) != (size_t)payload) {
        free(buf);
        fclose(f);
        snprintf(msg, (size_t)msglen, "read error loading %s", path);
        return false;
    }
    fclose(f);

    free(d->data);
    d->data = buf;
    d->data_len = (size_t)payload;
    d->sec_size = sec_sz;
    d->write_prot = (hdr[15] & 0x01) != 0;
    if (sec_sz == 128)
        d->num_sectors = (int)(payload / 128);
    else
        d->num_sectors = (payload <= 384) ? (int)(payload / 128) : (3 + (int)((payload - 384) / 256));
    if (d->num_sectors < 1) d->num_sectors = 1;

    d->mounted = true;
    snprintf(d->name, sizeof(d->name), "%s", atr_basename(path));
    snprintf(d->path, sizeof(d->path), "%s", path);
    sio_disk_reset_comms(d);
    if (!d->stay_off) d->attached = true;   /* a diskette goes into a drive on the cable */
    chip_mount(d);
    snprintf(msg, (size_t)msglen, "Mounted D1: %s (%d sectors, %dB/sec)%s",
             d->name, d->num_sectors, d->sec_size,
             d->chip_active ? "" : (d->use_chip ? " - not single density: an 810 cannot read it, "
                                                  "answered by the protocol model" : " on the protocol model"));
    return true;
}

static size_t sector_offset_and_len(const sio_disk_t *d, int sec, int *out_len) {
    if (sec <= 3 || d->sec_size == 128) {
        *out_len = 128;
        return (size_t)(sec - 1) * 128u;
    }
    *out_len = 256;
    /* In standard DD ATR images, boot sectors 1..3 are 128 bytes (384 bytes total),
     * unless the creator padded sectors 1..3 to 256 bytes (768 bytes total). */
    bool padded_boot = ((d->data_len % 256u) == 0);
    if (padded_boot)
        return (size_t)(sec - 1) * 256u;
    return 384u + (size_t)(sec - 4) * 256u;
}

static void queue_tx(sio_disk_t *d, int initial_delay, int gap_pos, int next_state) {
    d->tx_pos     = 0;
    d->tx_bits    = 0;
    d->tx_delay   = initial_delay;
    d->tx_gap_pos = gap_pos;
    d->state      = next_state;
}

static void execute_sio_command(sio_disk_t *d) {
    uint8_t dev = d->cmd_buf[0];
    uint8_t cmd = d->cmd_buf[1];
    int     sec = (int)d->cmd_buf[2] | ((int)d->cmd_buf[3] << 8);
    uint8_t chk = d->cmd_buf[4];

    /* Respond ONLY to Disk Drive 1 ($31) when a disk is mounted. */
    if (!d->mounted || dev != 0x31) {
        d->state = SIO_IDLE;
        return;
    }
    if (sio_checksum(d->cmd_buf, 4) != chk) {
        d->tx_buf[0] = 'N';
        d->tx_len = 1;
        queue_tx(d, SIO_ACK_DELAY, -1, SIO_TX_REPLY);
        return;
    }

    d->last_cmd = cmd;
    d->busy_led = 220000; /* ~120 ms drive LED pulse */

    switch (cmd) {
    case 'S': { /* Status (4 bytes + checksum) */
        uint8_t st[4];
        st[0] = (uint8_t)((d->sec_size == 256 ? 0x20 : 0x00) |
                          (d->num_sectors > 720 && d->sec_size == 128 ? 0x80 : 0x00) |
                          (d->write_prot ? 0x08 : 0x00));
        st[1] = 0xFF; /* FDC hardware status OK */
        st[2] = 0xE0; /* format timeout */
        st[3] = 0x00;
        d->tx_buf[0] = 'A';
        d->tx_buf[1] = 'C';
        memcpy(&d->tx_buf[2], st, 4);
        d->tx_buf[6] = sio_checksum(st, 4);
        d->tx_len = 7;
        queue_tx(d, SIO_ACK_DELAY, 1, SIO_TX_REPLY);
        break;
    }
    case 'R': { /* Read Sector */
        if (sec < 1 || sec > d->num_sectors) {
            d->tx_buf[0] = 'N';
            d->tx_len = 1;
            queue_tx(d, SIO_ACK_DELAY, -1, SIO_TX_REPLY);
            break;
        }
        d->last_sector = sec;
        int slen = 128;
        size_t off = sector_offset_and_len(d, sec, &slen);
        d->tx_buf[0] = 'A';
        d->tx_buf[1] = 'C';
        memset(&d->tx_buf[2], 0, (size_t)slen);
        if (off < d->data_len) {
            size_t avail = d->data_len - off;
            if (avail > (size_t)slen) avail = (size_t)slen;
            memcpy(&d->tx_buf[2], d->data + off, avail);
        }
        d->tx_buf[2 + slen] = sio_checksum(&d->tx_buf[2], slen);
        d->tx_len = 3 + slen;
        queue_tx(d, SIO_ACK_DELAY, 1, SIO_TX_REPLY);
        break;
    }
    case 'W':
    case 'P': { /* Write / Put Sector */
        if (sec < 1 || sec > d->num_sectors || d->write_prot) {
            d->tx_buf[0] = 'N';
            d->tx_len = 1;
            queue_tx(d, SIO_ACK_DELAY, -1, SIO_TX_REPLY);
            break;
        }
        d->last_sector = sec;
        int slen = 128;
        sector_offset_and_len(d, sec, &slen);
        d->wr_sector   = sec;
        d->wr_expected = slen + 1; /* payload + checksum */
        d->wr_len      = 0;
        d->tx_buf[0]   = 'A';
        d->tx_len      = 1;
        queue_tx(d, SIO_ACK_DELAY, -1, SIO_WAIT_WR_ACK);
        break;
    }
    default:
        d->tx_buf[0] = 'N';
        d->tx_len = 1;
        queue_tx(d, SIO_ACK_DELAY, -1, SIO_TX_REPLY);
        break;
    }
}

bool sio_disk_phi2_tick(sio_disk_t *d, int cmd_pin, int data_out_pin) {
    if (d->chip_active) {
        bool changed = drive810_phi2_tick(d->chip, cmd_pin ? 1 : 0, data_out_pin ? 1 : 0);
        d->tx_level = d->chip->sio_data_in;
        d->busy_led = d->chip->motor_on ? 1 : 0;
        if (d->chip->fdc.active_sector) {
            d->last_sector = d->chip->fdc.active_track * D810_SPT + d->chip->fdc.active_sector;
        }
        return changed;
    }
    uint8_t prev_tx = d->tx_level;
    int cmd = cmd_pin ? 1 : 0;
    int rx  = data_out_pin ? 1 : 0;

    if (d->busy_led > 0) d->busy_led--;

    /* 1. Monitor /COMMAND (PIA CB2 -> J204 pin 7): falling edge starts a new 5-byte command frame. */
    if (d->cmd_prev && !cmd) {
        d->state     = SIO_RX_CMD;
        d->cmd_len   = 0;
        d->tx_bits   = 0;
        d->tx_len    = 0;
        d->tx_level  = 1;
    } else if (!d->cmd_prev && cmd) {
        if (d->state == SIO_WAIT_CMD_HIGH) {
            execute_sio_command(d);
        } else if (d->state == SIO_RX_CMD) {
            /* Aborted / short command frame */
            d->state = SIO_IDLE;
        }
    }
    d->cmd_prev = (uint8_t)cmd;

    /* 2. 19,200-baud 8N1 UART Receiver on SIO_DATA_OUT (POKEY SOD -> J204 pin 5) */
    bool got_byte = false;
    uint8_t rx_byte = 0;
    if (d->rx_bits == 0) {
        if (d->rx_prev && !rx) {
            d->rx_bits  = 10;
            d->rx_timer = SIO_BIT_CYCLES / 2;
            d->rx_shift = 0;
        }
    } else if (--d->rx_timer <= 0) {
        if (d->rx_bits == 10) {
            if (rx) d->rx_bits = 0; /* false start glitch */
            else { d->rx_bits = 9; d->rx_timer = SIO_BIT_CYCLES; }
        } else if (d->rx_bits > 1) {
            int bit_idx = 9 - d->rx_bits;
            if (rx) d->rx_shift |= (uint16_t)(1u << bit_idx);
            d->rx_bits--;
            d->rx_timer = SIO_BIT_CYCLES;
        } else {
            d->rx_bits = 0;
            if (rx) { /* valid stop bit */
                got_byte = true;
                rx_byte = (uint8_t)(d->rx_shift & 0xFFu);
            }
        }
    }
    d->rx_prev = (uint8_t)rx;

    if (got_byte) {
        if (d->state == SIO_RX_CMD) {
            if (d->cmd_len < 5) {
                d->cmd_buf[d->cmd_len++] = rx_byte;
                if (d->cmd_len == 5)
                    d->state = cmd ? SIO_IDLE : SIO_WAIT_CMD_HIGH;
            }
        } else if (d->state == SIO_RX_WR_DATA) {
            if (d->wr_len < d->wr_expected) {
                d->wr_buf[d->wr_len++] = rx_byte;
                if (d->wr_len == d->wr_expected) {
                    int slen = d->wr_expected - 1;
                    uint8_t csum = sio_checksum(d->wr_buf, slen);
                    if (csum != d->wr_buf[slen]) {
                        d->tx_buf[0] = 'N';
                        d->tx_len = 1;
                        queue_tx(d, SIO_ACK_DELAY, -1, SIO_TX_REPLY);
                    } else {
                        int actual_len = 128;
                        size_t off = sector_offset_and_len(d, d->wr_sector, &actual_len);
                        if (off + (size_t)actual_len <= d->data_len)
                            memcpy(d->data + off, d->wr_buf, (size_t)actual_len);
                        d->tx_buf[0] = 'A';
                        d->tx_buf[1] = 'C';
                        d->tx_len = 2;
                        queue_tx(d, SIO_ACK_DELAY, 1, SIO_TX_REPLY);
                    }
                }
            }
        }
    }

    /* 3. 19,200-baud 8N1 UART Transmitter on SIO_DATA_IN (U_D1 pin 4 -> J204 pin 3 -> POKEY SID.) */
    if (d->state == SIO_TX_REPLY || d->state == SIO_WAIT_WR_ACK) {
        if (d->tx_delay > 0) {
            d->tx_delay--;
            d->tx_level = 1;
        } else if (d->tx_bits > 0) {
            if (--d->tx_timer <= 0) {
                d->tx_timer = SIO_BIT_CYCLES;
                d->tx_level = (uint8_t)(d->tx_shift & 1u);
                d->tx_shift >>= 1;
                if (--d->tx_bits == 0) {
                    d->tx_level = 1;
                    if (d->tx_pos < d->tx_len) {
                        /* Inter-byte gap: extra 1.45ms disk turnaround before 'C', or 2 bit-times between data bytes */
                        d->tx_delay = (d->tx_pos == d->tx_gap_pos) ? SIO_COMPLETE_DELAY : (SIO_BIT_CYCLES * 2);
                    } else {
                        d->state = (d->state == SIO_WAIT_WR_ACK) ? SIO_RX_WR_DATA : SIO_IDLE;
                    }
                }
            }
        } else if (d->tx_pos < d->tx_len) {
            uint8_t b = d->tx_buf[d->tx_pos++];
            uint16_t frame = (uint16_t)(((uint16_t)b << 1) | 0x0200u);
            d->tx_level = 0; /* start bit (0) */
            d->tx_shift = frame >> 1;
            d->tx_bits  = 10;
            d->tx_timer = SIO_BIT_CYCLES;
        }
    }

    return d->tx_level != prev_tx;
}
