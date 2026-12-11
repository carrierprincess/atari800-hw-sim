/* chip_record.h - a chip off the bench, as the collection keeps it.
 *
 * One blob, the same for every kind of chip:
 *   "FBCHIP1\n" + one line of JSON + "\n" + the contents (size bytes) + the chip's own state
 *   (state_len bytes: cells, wear, damage, as the chip's model saves it; 0 for a chip that has
 *   none beyond its contents, a 6530's mask for one).
 * The JSON:
 *   {"id":"...","part":"27C128","label":"...","origin":[...],"sha256":"<hex of the contents>",
 *    "size":16384,"state_len":524440,"wear":0,"damaged":false}
 * "origin" is the collection's history of the chip (read from, burned from, copied from, when), a
 * JSON array kept as it is. The contents are what the chip reads at 5 V, so a hash says whether
 * two chips hold the same thing. */
#ifndef CHIPS_CHIP_RECORD_H
#define CHIPS_CHIP_RECORD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CHIP_RECORD_MAGIC "FBCHIP1\n"

typedef struct {
    char     id[40];
    char     part[24];
    char     label[128];
    char     sha256[65];
    uint32_t size, state_len, wear;
    bool     damaged;
    const char *origin;         /* into the record: the origin array's text */
    size_t   origin_len;
    const uint8_t *contents;    /* into the record */
    const uint8_t *state;       /* into the record; NULL when state_len is 0 */
} chip_record_t;

/* Builds a record (malloc'd; *len set). origin_json NULL or "" means "[]". */
uint8_t *chip_record_make(const char *id, const char *part, const char *label, const char *origin_json,
                          const uint8_t *contents, uint32_t size, const uint8_t *state, uint32_t state_len,
                          uint32_t wear, bool damaged, size_t *len);
/* Reads a record; false when it is not one, or its hash does not match its contents. */
bool chip_record_parse(const uint8_t *rec, size_t len, chip_record_t *out);
/* The SHA-256 of data, as 64 hex digits. */
void chip_sha256_hex(const uint8_t *data, size_t len, char hex[65]);

#endif
