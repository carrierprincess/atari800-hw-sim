/* chip_shelf.h - the owner's chip collection as a folder, for the command line and tools.
 *
 * Every chip off the bench is one file, FOLDER/<id>.chip, holding its record (chip_record.h):
 * part, label, origin, contents and the chip's own state. Beside them, FOLDER/index.tsv lists every
 * chip, one line each, rebuilt from the records whenever the shelf changes:
 *   id <TAB> part <TAB> label <TAB> size <TAB> sha256 <TAB> wear <TAB> damaged <TAB> origin
 * The folder is $FUJIBENCH_CHIPS, or ~/.local/share/fujibench/chips. It is the owner's own: vendor
 * ROM contents live there and nowhere else.
 *
 * A chip taken off the shelf is the record as it was put back last; putting it back (by the same
 * id) replaces it with the chip as it is now, wear and all. Two chips with the same contents are
 * still two chips: each has its own id. */
#ifndef CHIPS_CHIP_SHELF_H
#define CHIPS_CHIP_SHELF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The collection's folder (made if missing); NULL with the reason in msg. */
const char *chip_shelf_dir(char *buf, size_t buflen, char *msg, size_t msglen);

/* A new id for a chip of a part with these contents: "<part>-<12 hex of the hash>-<n>", n the
 * first number not on the shelf. */
void     chip_shelf_new_id(const char *dir, const char *part, const char *sha256, char id[40]);

/* Puts a record on the shelf under its own id (replacing a chip with that id), and rebuilds the
 * list. False with the reason when it is not a record. */
bool     chip_shelf_put(const char *dir, const uint8_t *rec, size_t len, char *msg, size_t msglen);

/* Takes a chip's record off the shelf (malloc'd; *len set); NULL when there is none, or the file
 * is not a sound record. */
uint8_t *chip_shelf_take(const char *dir, const char *id, size_t *len, char *msg, size_t msglen);

/* Gives a chip on the shelf a new label. */
bool     chip_shelf_label(const char *dir, const char *id, const char *label, char *msg, size_t msglen);

/* Rebuilds FOLDER/index.tsv from the records; the number of chips, or -1. */
int      chip_shelf_index(const char *dir, char *msg, size_t msglen);

/* origin_json with one more entry at the end (malloc'd): an object built from the pairs given,
 * key, value, ..., NULL, plus "at" (the time now, UTC). */
char    *chip_origin_add(const char *origin_json, size_t origin_len, ...);

#endif
