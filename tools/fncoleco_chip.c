/* fncoleco_chip.c - writes a FujiNet-ColecoVision flash image into a W25Q16JV chip block and puts
 * the chip in the collection as a record.
 *
 *   fncoleco_chip FLASH.bin FOLDER LABEL ORIGIN_JSON      (writes FOLDER/<id>.chip)
 *
 * The flash image is the layout blocks/rp2350/rp2350.h documents, as
 * tools/fncoleco_firmware_data.sh assembles it from the owner's firmware checkout. The record is
 * seated into a new W25Q16JV block and read back before it is written. Built and run by that
 * script; nothing it writes goes into the repository. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/w25q16/w25q16.h"
#include "chips/chip_record.h"

int main(int argc, char **argv) {
    if (argc != 5) { fprintf(stderr, "usage: %s FLASH.bin FOLDER LABEL ORIGIN_JSON\n", argv[0]); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    uint8_t *img = malloc(W25Q16_SIZE);
    if (!img) return 1;
    memset(img, 0xFF, W25Q16_SIZE);             /* what is not written reads erased */
    size_t n = fread(img, 1, W25Q16_SIZE, f);
    bool more = fgetc(f) != EOF;
    fclose(f);
    if (more) { fprintf(stderr, "fncoleco_chip: more than the W25Q16JV's 2 MB\n"); return 1; }
    size_t len = 0;
    uint8_t *rec = chip_record_make(NULL, "W25Q16JV", argv[3], argv[4], img, W25Q16_SIZE, NULL, 0, 0, false, &len);
    chip_record_t c;
    if (!rec || !chip_record_parse(rec, len, &c)) { fprintf(stderr, "fncoleco_chip: no record\n"); return 1; }
    char id[40];
    snprintf(id, sizeof id, "w25q16jv-%.12s", c.sha256);
    free(rec);
    rec = chip_record_make(id, "W25Q16JV", argv[3], argv[4], img, W25Q16_SIZE, NULL, 0, 0, false, &len);
    block_t *chip = w25q16_create();
    const char *why = chip ? w25q16_seat_record(chip, rec, len) : "out of memory";
    if (why || memcmp(w25q16_contents(chip), img, W25Q16_SIZE)) {
        fprintf(stderr, "fncoleco_chip: the record does not read back: %s\n", why ? why : "contents differ");
        return 1;
    }
    char path[4096];
    snprintf(path, sizeof path, "%s/%s.chip", argv[2], id);
    f = fopen(path, "wb");
    if (!f || fwrite(rec, 1, len, f) != len || fclose(f)) { perror(path); return 1; }
    printf("fncoleco_chip: W25Q16JV %s, %zu bytes of flash used, record %s\n", id, n, path);
    chip->cls->destroy(chip);
    free(rec);
    free(img);
    return 0;
}
