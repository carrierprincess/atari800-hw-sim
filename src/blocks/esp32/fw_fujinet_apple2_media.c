/* fw_fujinet_apple2_media.c - the FujiNet firmware's Apple II disk images: see
 * fw_fujinet_apple2_media.h.
 *
 * From the FujiNet project (FujiNetWIFI/fujinet-firmware/lib/media/disk/Apple2MG.cpp,
 * WOZImage.cpp, GCRTranslator.cpp, AppleGCRCodec.cpp, commit a1e3812), translated to C.
 * The Disk II encoding in AppleGCRCodec comes from dsk2woz (https://github.com/TomHarte/dsk2woz):
 *
 * MIT License
 *
 * Copyright (c) 2018 Thomas Harte
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this software
 * and associated documentation files (the "Software"), to deal in the Software without
 * restriction, including without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies or
 * substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING
 * BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 * NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
 * DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#include "fw_fujinet_apple2_media.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ------------------------------------------------------------------------ */
/* Apple2MG                                                                  */
/* ------------------------------------------------------------------------ */

/* The two DOS 3.3 logical sectors that hold each ProDOS block of a track. */
static const uint8_t PRODOS_TO_DOS[8][2] = {
    {0, 14}, {13, 12}, {11, 10}, {9, 8}, {7, 6}, {5, 4}, {3, 2}, {1, 15},
};

#define APPLE2_TRACK_SIZE   (16 * A2M_SECTOR_SIZE)
#define APPLE2_140K         (35 * APPLE2_TRACK_SIZE)
#define APPLE2_160K         (40 * APPLE2_TRACK_SIZE)
#define DOS_CATALOG_TRACK   17
#define APPLE2_400K         (400 * 1024)
#define APPLE2_800K         (800 * 1024)
#define APPLE2_ZONE_CYLINDERS 16
#define APPLE2_VOLUME_HEADER_BLOCK 2

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

static bool has_ext(const char *name, const char *const *exts) {
    size_t n = strlen(name);
    for (; *exts; exts++) {
        size_t e = strlen(*exts);
        if (n >= e && !strcasecmp(name + n - e, *exts)) return true;
    }
    return false;
}

uint32_t a2m_block_count(const a2m_block_t *m) { return m->data_size / A2M_BLOCK_SIZE; }

static void set_geometry(a2m_block_t *m) {
    static const int tracks[] = { 35, 36, 40 };
    for (int i = 0; i < 3; i++) {
        if (m->data_size == (uint32_t)tracks[i] * APPLE2_TRACK_SIZE) {
            m->cylinders = tracks[i];
            m->sides = 1;
            m->sector_size = A2M_SECTOR_SIZE;
            return;
        }
    }
    if (m->data_size == APPLE2_400K || m->data_size == APPLE2_800K) {
        m->cylinders = 5 * APPLE2_ZONE_CYLINDERS;
        m->sides = m->data_size == APPLE2_800K ? 2 : 1;
        m->sector_size = A2M_BLOCK_SIZE;
    }
}

static uint32_t piece_offset(const a2m_block_t *m, uint32_t block, int piece) {
    if (m->order == A2M_ORDER_PRODOS) return m->data_offset + block * A2M_BLOCK_SIZE;
    uint32_t track = block / 8;
    return m->data_offset + track * APPLE2_TRACK_SIZE + PRODOS_TO_DOS[block % 8][piece] * A2M_SECTOR_SIZE;
}

static bool has_prodos_volume_header_at(const a2m_file_t *f, uint32_t offset, uint32_t size) {
    if ((size_t)offset + 0x2B > f->size) return false;
    const uint8_t *h = f->data + offset;
    return le16(h) == 0 && h[4] >> 4 == 0xF && le16(h + 0x29) == size / A2M_BLOCK_SIZE;
}

/* A DOS 3.3 catalog runs down track 17, each sector naming the one below it, so where those
 * links are found shows the order of the file. */
static bool has_dos_catalog_in(const a2m_file_t *f, int order) {
    static const int sectors[] = { 14, 13 };
    for (int i = 0; i < 2; i++) {
        int sector = sectors[i];
        int slot = order == A2M_ORDER_DOS ? sector : 15 - sector;
        size_t at = (size_t)DOS_CATALOG_TRACK * APPLE2_TRACK_SIZE + (size_t)slot * A2M_SECTOR_SIZE;
        if (at + 3 > f->size) return false;
        if (f->data[at + 1] != DOS_CATALOG_TRACK || f->data[at + 2] != sector - 1) return false;
    }
    return true;
}

static bool detect_order(const a2m_file_t *f, uint32_t size, int *order) {
    if (size < APPLE2_140K) return false;
    if (size > APPLE2_160K) { *order = A2M_ORDER_PRODOS; return true; }
    if (has_prodos_volume_header_at(f, APPLE2_VOLUME_HEADER_BLOCK * A2M_BLOCK_SIZE, size)) {
        *order = A2M_ORDER_PRODOS; return true;
    }
    if (has_prodos_volume_header_at(f, PRODOS_TO_DOS[APPLE2_VOLUME_HEADER_BLOCK][0] * A2M_SECTOR_SIZE, size)) {
        *order = A2M_ORDER_DOS; return true;
    }
    if (has_dos_catalog_in(f, A2M_ORDER_DOS)) { *order = A2M_ORDER_DOS; return true; }
    if (has_dos_catalog_in(f, A2M_ORDER_PRODOS)) { *order = A2M_ORDER_PRODOS; return true; }
    static const char *const dos_ext[] = { ".do", ".dsk", NULL };
    *order = has_ext(f->name, dos_ext) ? A2M_ORDER_DOS : A2M_ORDER_PRODOS;
    return true;
}

bool a2m_block_attach(a2m_block_t *m, a2m_file_t *f) {
    memset(m, 0, sizeof *m);
    m->file = f;
    bool is_2mg = f->size >= 64 && !memcmp(f->data, "2IMG", 4);
    if (is_2mg) {
        const uint8_t *h = f->data;
        m->data_offset = 64;
        m->data_size = (uint32_t)(f->size - 64);
        if (!memcmp(h + 48, "HI", 2) && le16(h + 50) > 0) {
            m->high_score_first = le16(h + 50);
            m->high_score_last = le16(h + 52) == 0 ? m->high_score_first : le16(h + 52);
        }
        m->order = A2M_ORDER_PRODOS;
    } else {
        static const char *const ext[] = { ".dsk", ".do", ".po", ".hdv", NULL };
        if (!has_ext(f->name, ext)) return false;
        m->data_size = (uint32_t)f->size;
        if (!detect_order(f, m->data_size, &m->order)) return false;
    }
    set_geometry(m);
    /* DOS order only describes whole 5.25" disks. */
    if (m->order == A2M_ORDER_DOS && m->sector_size != A2M_SECTOR_SIZE) return false;
    return true;
}

bool a2m_block_read(const a2m_block_t *m, uint32_t block, uint8_t out[A2M_BLOCK_SIZE]) {
    if (block >= a2m_block_count(m)) return false;
    for (int piece = 0; piece < (m->order == A2M_ORDER_PRODOS ? 1 : 2); piece++) {
        size_t len = m->order == A2M_ORDER_PRODOS ? A2M_BLOCK_SIZE : A2M_SECTOR_SIZE;
        size_t at = piece_offset(m, block, piece);
        if (at + len > m->file->size) return false;
        memcpy(out + piece * A2M_SECTOR_SIZE, m->file->data + at, len);
    }
    return true;
}

bool a2m_block_write(a2m_block_t *m, uint32_t block, const uint8_t in[A2M_BLOCK_SIZE]) {
    if (block >= a2m_block_count(m)) return false;
    bool high_score = m->high_score_first > 0 && block >= m->high_score_first && block <= m->high_score_last;
    if (m->file->read_only && !high_score) return false;
    for (int piece = 0; piece < (m->order == A2M_ORDER_PRODOS ? 1 : 2); piece++) {
        size_t len = m->order == A2M_ORDER_PRODOS ? A2M_BLOCK_SIZE : A2M_SECTOR_SIZE;
        size_t at = piece_offset(m, block, piece);
        if (at + len > m->file->size) return false;
        memcpy(m->file->data + at, in + piece * A2M_SECTOR_SIZE, len);
        a2m_file_t *f = m->file;
        if (!f->dirty || at < f->dirty_lo) f->dirty_lo = at;
        if (!f->dirty || at + len > f->dirty_hi) f->dirty_hi = at + len;
        f->dirty = true;
    }
    return true;
}

/* ------------------------------------------------------------------------ */
/* AppleGCRCodec (Disk II)                                                   */
/* ------------------------------------------------------------------------ */

static const uint8_t GCR_6AND2[64] = {
    0x96, 0x97, 0x9a, 0x9b, 0x9d, 0x9e, 0x9f, 0xa6, 0xa7, 0xab, 0xac, 0xad, 0xae, 0xaf, 0xb2, 0xb3,
    0xb4, 0xb5, 0xb6, 0xb7, 0xb9, 0xba, 0xbb, 0xbc, 0xbd, 0xbe, 0xbf, 0xcb, 0xcd, 0xce, 0xcf, 0xd3,
    0xd6, 0xd7, 0xd9, 0xda, 0xdb, 0xdc, 0xdd, 0xde, 0xdf, 0xe5, 0xe6, 0xe7, 0xe9, 0xea, 0xeb, 0xec,
    0xed, 0xee, 0xef, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff,
};
static const uint8_t ADDRESS_MARK[3] = { 0xd5, 0xaa, 0x96 };
static const uint8_t DATA_MARK[3] = { 0xd5, 0xaa, 0xad };
static const uint8_t DISK2_EPILOGUE[3] = { 0xde, 0xaa, 0xeb };
static const uint8_t BIT_REVERSE[4] = { 0, 2, 1, 3 };
#define DISK2_VOLUME    254
#define DISK2_LEAD_SYNC 16
#define DISK2_GAP2_SYNC 7
#define DISK2_GAP3_SYNC 16
#define DISK2_ENCODED_SECTOR 343

/* Writes whole bytes at any bit position into a zeroed buffer; a byte past the end is counted
 * but not stored. */
typedef struct { uint8_t *buf; size_t cap; uint32_t pos; } bit_writer_t;

static void bw_byte(bit_writer_t *w, uint8_t v) {
    size_t index = w->pos / 8;
    unsigned shift = w->pos % 8;
    if (index < w->cap) w->buf[index] |= (uint8_t)(v >> shift);
    if (shift && index + 1 < w->cap) w->buf[index + 1] |= (uint8_t)(v << (8 - shift));
    w->pos += 8;
}
static void bw_bytes(bit_writer_t *w, const uint8_t *v, size_t n) { while (n--) bw_byte(w, *v++); }
/* A sync byte is eight ones and two zeros, so the drive finds byte edges. */
static void bw_sync(bit_writer_t *w, int count) { while (count-- > 0) { bw_byte(w, 0xff); w->pos += 2; } }
static void bw_4and4(bit_writer_t *w, uint8_t v) { bw_byte(w, (uint8_t)((v >> 1) | 0xaa)); bw_byte(w, (uint8_t)(v | 0xaa)); }

static void encode_disk2_sector(uint8_t *dest, const uint8_t *sector) {
    for (int idx = 0; idx < 84; idx++)
        dest[idx] = (uint8_t)(BIT_REVERSE[sector[idx] & 3] | BIT_REVERSE[sector[idx + 86] & 3] << 2 |
                              BIT_REVERSE[sector[idx + 172] & 3] << 4);
    dest[84] = (uint8_t)(BIT_REVERSE[sector[84] & 3] | BIT_REVERSE[sector[170] & 3] << 2);
    dest[85] = (uint8_t)(BIT_REVERSE[sector[85] & 3] | BIT_REVERSE[sector[171] & 3] << 2);
    for (int idx = 0; idx < 256; idx++) dest[86 + idx] = sector[idx] >> 2;
    dest[342] = dest[341];
    for (int idx = 341; idx > 0; idx--) dest[idx] ^= dest[idx - 1];
    for (int idx = 0; idx < DISK2_ENCODED_SECTOR; idx++) dest[idx] = GCR_6AND2[dest[idx]];
}

uint32_t gcr_encode_disk2_track(uint8_t *dest, const uint8_t *sectors, uint8_t track) {
    bit_writer_t w = { dest, DISK2_TRACK_BYTES, 0 };
    bw_sync(&w, DISK2_LEAD_SYNC);
    for (uint8_t sector = 0; sector < 16; sector++) {
        bw_bytes(&w, ADDRESS_MARK, 3);
        bw_4and4(&w, DISK2_VOLUME);
        bw_4and4(&w, track);
        bw_4and4(&w, sector);
        bw_4and4(&w, (uint8_t)(DISK2_VOLUME ^ track ^ sector));
        bw_bytes(&w, DISK2_EPILOGUE, 3);
        bw_sync(&w, DISK2_GAP2_SYNC);
        bw_bytes(&w, DATA_MARK, 3);
        uint8_t encoded[DISK2_ENCODED_SECTOR];
        encode_disk2_sector(encoded, &sectors[sector * A2M_SECTOR_SIZE]);
        bw_bytes(&w, encoded, sizeof encoded);
        bw_bytes(&w, DISK2_EPILOGUE, 3);
        bw_sync(&w, DISK2_GAP3_SYNC);
    }
    return w.pos;
}

/* ------------------------------------------------------------------------ */
/* FluxMedia, WOZImage, GCRTranslator                                        */
/* ------------------------------------------------------------------------ */

void flux_init(flux_media_t *m) {
    memset(m, 0, sizeof *m);
    memset(m->track_map, FLUX_NO_TRACK, sizeof m->track_map);
    m->bit_timing = 32;                 /* 4 us, the 5.25" disk's nominal rate */
}

void flux_free(flux_media_t *m) {
    for (int i = 0; i < FLUX_MAX_TRACKS; i++) free(m->tracks[i].bits);
    flux_init(m);
}

const flux_track_t *flux_track(const flux_media_t *m, int quarter_track) {
    if (quarter_track < 0 || quarter_track >= FLUX_MAX_TRACKS || m->track_map[quarter_track] == FLUX_NO_TRACK)
        return NULL;
    const flux_track_t *t = &m->tracks[m->track_map[quarter_track]];
    return t->bits ? t : NULL;
}

static bool allocate_track(flux_media_t *m, int index, uint32_t byte_count) {
    m->tracks[index].bits = calloc(1, byte_count);
    if (!m->tracks[index].bits) return false;
    m->tracks[index].byte_count = byte_count;
    return true;
}

#define WOZ_TRACK_BYTES 6646
#define WOZ_BLOCK_SIZE 512
#define WOZ2_BIT_TIMING_OFFSET 59
#define WOZ_TMAP_OFFSET 88
#define WOZ_TRKS_OFFSET 256
#define WOZ1_RECORD_SIZE 6656

static bool load_bits(flux_media_t *m, const a2m_file_t *f, int index, uint32_t offset, uint32_t bytes, uint32_t bits) {
    if (!bytes || !bits) return true;   /* a blank track */
    if ((size_t)offset + bytes > f->size || !allocate_track(m, index, bytes)) return false;
    m->tracks[index].bit_count = bits;
    memcpy(m->tracks[index].bits, f->data + offset, bytes);
    return true;
}

static bool woz_attach(flux_media_t *m, const a2m_file_t *f) {
    static const uint8_t BINARY_CHECK[4] = { 0xff, 0x0a, 0x0d, 0x0a };
    if (f->size < WOZ_TRKS_OFFSET || memcmp(f->data, "WOZ", 3) || memcmp(f->data + 4, BINARY_CHECK, 4) ||
        (f->data[3] != '1' && f->data[3] != '2'))
        return false;
    bool v1 = f->data[3] == '1';
    if (!v1) m->bit_timing = f->data[WOZ2_BIT_TIMING_OFFSET];
    memcpy(m->track_map, f->data + WOZ_TMAP_OFFSET, FLUX_MAX_TRACKS);
    /* Only tracks the map names can ever be under the head. */
    for (int q = 0; q < FLUX_MAX_TRACKS; q++) {
        uint8_t index = m->track_map[q];
        if (index == FLUX_NO_TRACK) continue;
        if (index >= FLUX_MAX_TRACKS) return false;
        if (m->tracks[index].bits) continue;
        if (v1) {
            uint32_t record = WOZ_TRKS_OFFSET + index * WOZ1_RECORD_SIZE;
            if ((size_t)record + WOZ_TRACK_BYTES + 4 > f->size) return false;
            uint32_t used = le16(f->data + record + WOZ_TRACK_BYTES), bits = le16(f->data + record + WOZ_TRACK_BYTES + 2);
            if (!bits || used > WOZ_TRACK_BYTES || bits > used * 8) return false;
            if (!load_bits(m, f, index, record, used, bits)) return false;
        } else {
            const uint8_t *e = f->data + WOZ_TRKS_OFFSET + index * 8;
            uint32_t start = le16(e), blocks = le16(e + 2), bits = le32(e + 4);
            if (!blocks || bits > WOZ_TRACK_BYTES * 8) return false;
            if (!load_bits(m, f, index, start * WOZ_BLOCK_SIZE, (bits + 7) / 8, bits)) return false;
        }
    }
    /* A 5.25" WOZ numbers four tracks to each cylinder. */
    for (int number = FLUX_MAX_TRACKS; number > 0 && !m->cylinders; number--)
        if (m->track_map[number - 1] != FLUX_NO_TRACK) m->cylinders = (number - 1) / 4 + 1;
    m->is_woz = true;
    return true;
}

/* Where a track's ProDOS blocks keep each sector, in the order the sectors pass the head,
 * counted in 256 byte halves of a block. */
static const uint8_t PRODOS_HALF[16] = { 0, 8, 1, 9, 2, 10, 3, 11, 4, 12, 5, 13, 6, 14, 7, 15 };

static bool encode_track(flux_media_t *m, int cylinder) {
    uint8_t halves[16 * A2M_SECTOR_SIZE], sectors[16 * A2M_SECTOR_SIZE];
    for (int index = 0; index < 8; index++)
        if (!a2m_block_read(&m->backing, (uint32_t)(cylinder * 8 + index), halves + index * A2M_BLOCK_SIZE)) return false;
    for (int sector = 0; sector < 16; sector++)
        memcpy(sectors + sector * A2M_SECTOR_SIZE, halves + PRODOS_HALF[sector] * A2M_SECTOR_SIZE, A2M_SECTOR_SIZE);
    flux_track_t *t = &m->tracks[cylinder];
    memset(t->bits, 0, t->byte_count);
    t->bit_count = gcr_encode_disk2_track(t->bits, sectors, (uint8_t)cylinder);
    return true;
}

static bool gcr_translate(flux_media_t *m, a2m_file_t *f) {
    if (!a2m_block_attach(&m->backing, f)) return false;
    /* fitsDisk2: 16 sectors of 256 bytes a track, two to each block */
    a2m_block_t *b = &m->backing;
    if (b->sides != 1 || b->cylinders == 0 || b->cylinders * 4 > FLUX_MAX_TRACKS ||
        a2m_block_count(b) != (uint32_t)b->cylinders * 8 || b->sector_size != A2M_SECTOR_SIZE)
        return false;
    for (int cylinder = 0; cylinder < b->cylinders; cylinder++) {
        if (!allocate_track(m, cylinder, DISK2_TRACK_BYTES) || !encode_track(m, cylinder)) return false;
        /* A Disk II head steps four track numbers to a cylinder, and reads the cylinder from one
         * step either side. */
        int number = cylinder * 4;
        if (cylinder > 0) m->track_map[number - 1] = (uint8_t)cylinder;
        m->track_map[number] = m->track_map[number + 1] = (uint8_t)cylinder;
    }
    m->cylinders = b->cylinders;
    return true;
}

/* AppleGCRCodec's write decoding: the track encode_disk2_track lays out is sync, then for each
 * sector an address field, sync, a data field and sync; a sync byte is ten bits. */
#define DISK2_SYNC_BITS     10
#define DISK2_ADDRESS_FIELD (3 + 4 * 2 + 3)
#define DISK2_DATA_FIELD    (3 + DISK2_ENCODED_SECTOR + 3)
#define DISK2_LEAD_BITS     (DISK2_LEAD_SYNC * DISK2_SYNC_BITS)
#define DISK2_SLOT_BITS     (DISK2_ADDRESS_FIELD * 8 + DISK2_GAP2_SYNC * DISK2_SYNC_BITS + \
                             DISK2_DATA_FIELD * 8 + DISK2_GAP3_SYNC * DISK2_SYNC_BITS)

static int decode6and2(uint8_t disk_byte) {
    for (int v = 0; v < 64; v++) if (GCR_6AND2[v] == disk_byte) return v;
    return -1;
}

/* where the first mark with room bytes from its start lies, or count if none does */
static size_t find_disk2_mark(const uint8_t *nibbles, size_t count, const uint8_t *mark, size_t room) {
    for (size_t position = 0; count > room && position <= count - room; position++)
        if (!memcmp(&nibbles[position], mark, 3)) return position;
    return count;
}

/* decodeDisk2Sector: dest holds DISK2_ENCODED_SECTOR; true when the checksum matches */
static bool decode_disk2_sector(uint8_t *dest, const uint8_t *nibbles) {
    for (size_t idx = 0; idx < DISK2_ENCODED_SECTOR; idx++) {
        int value = decode6and2(nibbles[idx]);
        dest[idx] = (uint8_t)(value < 0 ? 0 : value);
    }
    for (size_t idx = 0; idx < DISK2_ENCODED_SECTOR - 2; idx++) dest[idx + 1] ^= dest[idx];
    bool checksum = dest[341] == dest[342];     /* the last value is the stored checksum */
    for (int idx = 85; idx >= 0; idx--) {
        uint8_t low_bits = dest[idx];
        for (int part = 0; part < 3; part++)
            dest[idx + part * 86] = (uint8_t)((dest[idx + (part + 1) * 86] << 2) | BIT_REVERSE[(low_bits >> part * 2) & 3]);
    }
    return checksum;
}

/* latchBytes: the disk bytes a drive's read latch takes from the bits */
static size_t latch_bytes(const uint8_t *bits, uint32_t bit_count, uint8_t *dest, size_t max_count) {
    size_t count = 0;
    uint8_t latch = 0;
    for (uint32_t bit = 0; bit < bit_count && count < max_count; bit++) {
        latch = (uint8_t)(latch << 1 | ((bits[bit / 8] >> (7 - bit % 8)) & 1));
        if (latch & 0x80) { dest[count++] = latch; latch = 0; }
    }
    return count;
}

bool flux_write_bits(flux_media_t *m, int quarter_track, uint32_t start_bit, const uint8_t *bits, uint32_t bit_count) {
    if (m->is_woz || !m->backing.file) return false;            /* FluxMedia's own writeBits refuses */
    if (!flux_track(m, quarter_track)) return false;
    size_t room = bit_count / 8 + 1;
    uint8_t *nibbles = malloc(room);
    if (!nibbles) return false;
    size_t count = latch_bytes(bits, bit_count, nibbles, room);
    size_t start = find_disk2_mark(nibbles, count, DATA_MARK, DISK2_DATA_FIELD);
    size_t end = find_disk2_mark(nibbles, count, DISK2_EPILOGUE, 3);
    if (start == count || end == count || end - start != DISK2_DATA_FIELD - 3 || start_bit < DISK2_LEAD_BITS) {
        free(nibbles);
        return false;
    }
    int sector = (int)((start_bit - DISK2_LEAD_BITS) / DISK2_SLOT_BITS);
    uint8_t decoded[DISK2_ENCODED_SECTOR];
    decode_disk2_sector(decoded, &nibbles[start + 3]);  /* a checksum mismatch is written all the same */
    free(nibbles);
    if (sector < 0 || sector >= 16) return false;
    int cylinder = m->track_map[quarter_track];
    int half = PRODOS_HALF[sector];
    uint32_t number = (uint32_t)(cylinder * 8 + half / 2);
    uint8_t block[A2M_BLOCK_SIZE];
    if (!a2m_block_read(&m->backing, number, block)) return false;
    memcpy(block + half % 2 * A2M_SECTOR_SIZE, decoded, A2M_SECTOR_SIZE);
    if (!a2m_block_write(&m->backing, number, block)) return false;
    return encode_track(m, cylinder);
}

bool flux_open(flux_media_t *m, a2m_file_t *f) {
    flux_free(m);
    if (woz_attach(m, f)) return true;
    flux_free(m);
    if (gcr_translate(m, f)) return true;
    flux_free(m);
    return false;
}
