/* fw_fujinet_apple2_media.h - the Apple II disk images the FujiNet firmware mounts, as its
 * lib/media/disk code reads them: block media (Apple2MG: .2mg, .po, .hdv, .do, .dsk, read as
 * 512 byte ProDOS blocks) and flux media for the Disk II (a WOZ 1 or 2 image as it is, or any
 * 140K to 160K block image encoded as Disk II tracks, as GCRTranslator does).
 *
 * From the FujiNet project (FujiNetWIFI/fujinet-firmware/lib/media/disk/Apple2MG.cpp,
 * WOZImage.cpp, GCRTranslator.cpp, AppleGCRCodec.cpp, FluxMedia.h, commit a1e3812), translated
 * from C++ to C. AppleGCRCodec's Disk II encoding is Thomas Harte's dsk2woz (MIT), as the
 * firmware credits it. */
#ifndef BLOCKS_ESP32_FW_FUJINET_APPLE2_MEDIA_H
#define BLOCKS_ESP32_FW_FUJINET_APPLE2_MEDIA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define A2M_BLOCK_SIZE   512
#define A2M_SECTOR_SIZE  256
#define FLUX_MAX_TRACKS  160
#define FLUX_NO_TRACK    0xFF

enum { A2M_ORDER_PRODOS, A2M_ORDER_DOS };

/* A file on the SD card, held whole in memory (the firmware reads it through fnFile). */
typedef struct {
    uint8_t *data;
    size_t   size;
    char     name[256];
    bool     read_only;
    bool     dirty;                     /* written since it was last put back */
    size_t   dirty_lo, dirty_hi;        /* the bytes written since then: [lo, hi) */
} a2m_file_t;

/* Apple2MG */
typedef struct {
    a2m_file_t *file;
    uint32_t data_offset, data_size;
    int      order;
    int      cylinders, sides;
    uint16_t sector_size;
    uint32_t high_score_first, high_score_last;
} a2m_block_t;

uint32_t a2m_block_count(const a2m_block_t *m);
/* attach(): false if the file is not an Apple II block image the firmware takes. */
bool a2m_block_attach(a2m_block_t *m, a2m_file_t *f);
bool a2m_block_read(const a2m_block_t *m, uint32_t block, uint8_t out[A2M_BLOCK_SIZE]);
bool a2m_block_write(a2m_block_t *m, uint32_t block, const uint8_t in[A2M_BLOCK_SIZE]);

/* FluxMedia: tracks by quarter track number through the track map. */
typedef struct {
    uint8_t *bits;
    uint32_t byte_count, bit_count;
} flux_track_t;

typedef struct {
    uint8_t      track_map[FLUX_MAX_TRACKS];
    flux_track_t tracks[FLUX_MAX_TRACKS];
    int          cylinders;
    uint8_t      bit_timing;            /* in 125 ns units; 32 is 4 us */
    bool         is_woz;
    a2m_block_t  backing;               /* GCRTranslator's block media */
} flux_media_t;

void flux_init(flux_media_t *m);
void flux_free(flux_media_t *m);
const flux_track_t *flux_track(const flux_media_t *m, int quarter_track);
/* iwmDisk2's Formats: a WOZ image, or a block image GCRTranslator can encode. */
bool flux_open(flux_media_t *m, a2m_file_t *f);

/* GCRTranslator::writeBits: bit_count bits the computer wrote, which began start_bit bits into
 * the track at this quarter track, as one sector: the data field is found, decoded and written
 * to the block image under it, and the track encoded again. False for a WOZ image, a read only
 * file, or a write with no whole data field in it. */
bool flux_write_bits(flux_media_t *m, int quarter_track, uint32_t start_bit, const uint8_t *bits, uint32_t bit_count);

/* AppleGCRCodec::encodeDisk2Track: one track of 16 sectors of 256 bytes, in the order they pass
 * the head, as bits into dest (zeroed, 6646 bytes). Returns the bit count. */
#define DISK2_TRACK_BYTES 6646
uint32_t gcr_encode_disk2_track(uint8_t *dest, const uint8_t *sectors, uint8_t track);

#endif
