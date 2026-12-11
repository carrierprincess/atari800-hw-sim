/* fn2600_chip.c - flashes an RP2354A chip block with a FujiNet 2600 flash image and writes the
 * chip as a collection record.
 *
 *   fn2600_chip FLASH.bin FOLDER LABEL ORIGIN_JSON      (writes FOLDER/<id>.chip)
 *
 * The flash image is the layout rp2354a_fn2600.h documents, as tools/fn2600_firmware_data.sh
 * assembles it from the owner's firmware checkout. The chip is flashed through the block's own
 * path (a debug probe's write over SWD) and checked to start from it, then saved as a record of
 * part RP2354A. Built and run by that script; nothing it writes goes into the repository. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blocks/rp2354a_fn2600/rp2354a_fn2600.h"
#include "chips/chip_record.h"

int main(int argc, char **argv) {
    if (argc != 5) { fprintf(stderr, "usage: %s FLASH.bin FOLDER LABEL ORIGIN_JSON\n", argv[0]); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    uint8_t *img = malloc(RPF_FLASH_SIZE + 1);
    size_t n = img ? fread(img, 1, RPF_FLASH_SIZE + 1, f) : 0;
    fclose(f);
    block_t *chip = rp2354a_fn2600_create();
    const char *why = chip ? rp2354a_fn2600_program(chip, img, n) : "out of memory";
    if (why) { fprintf(stderr, "fn2600_chip: %s\n", why); return 1; }
    size_t len = 0;
    uint8_t *rec = rp2354a_fn2600_record(chip, argv[3], argv[4], &len);
    chip_record_t c;
    if (!rec || !chip_record_parse(rec, len, &c)) { fprintf(stderr, "fn2600_chip: no record\n"); return 1; }
    /* the id: the part and the start of the contents' hash */
    char id[40];
    snprintf(id, sizeof id, "rp2354a-%.12s", c.sha256);
    free(rec);
    rec = chip_record_make(id, "RP2354A", argv[3], argv[4], rp2354a_fn2600_flash(chip), RPF_FLASH_SIZE, NULL, 0, 0,
                           false, &len);
    char msg[200] = "";
    block_t *back = rp2354a_fn2600_from_record(rec, len, msg, sizeof msg);
    if (!back || memcmp(rp2354a_fn2600_flash(back), rp2354a_fn2600_flash(chip), RPF_FLASH_SIZE)) {
        fprintf(stderr, "fn2600_chip: the record does not read back: %s\n", msg);
        return 1;
    }
    char path[4096];
    snprintf(path, sizeof path, "%s/%s.chip", argv[2], id);
    f = fopen(path, "wb");
    if (!f || fwrite(rec, 1, len, f) != len || fclose(f)) { perror(path); return 1; }
    printf("fn2600_chip: RP2354A %s, %zu bytes of flash used, record %s\n", id, n, path);
    back->cls->destroy(back);
    chip->cls->destroy(chip);
    free(rec);
    free(img);
    return 0;
}
