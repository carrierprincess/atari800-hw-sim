/* cartridge.c - Atari 800 cartridge (.rom / .car) and executable (.xex) inspection & loading. */
#include "cartridge.h"
#include "blocks/cart/cart.h"
#include "atari800_roms.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static bool has_ext(const char *path, const char *ext) {
    const char *dot = strrchr(path, '.');
    return dot && !strcasecmp(dot, ext);
}

/* An .atr diskette image: what it holds, or why it is no good. */
static const char *inspect_atr(const char *path, char *info, int info_len, bool *bad) {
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

const char *atari_file_inspect(const char *path, char *info, int info_len, bool *bad) {
    *bad = false;
    info[0] = 0;

    if (has_ext(path, ".atr"))
        return inspect_atr(path, info, info_len, bad);

    bool is_xex = has_ext(path, ".xex") || has_ext(path, ".com") ||
                  has_ext(path, ".obx") || has_ext(path, ".exe");
    bool is_rom = has_ext(path, ".rom") || has_ext(path, ".car") ||
                  has_ext(path, ".bin");
    if (!is_xex && !is_rom) return NULL;

    FILE *f = fopen(path, "rb");
    if (!f) {
        *bad = true;
        snprintf(info, (size_t)info_len, "cannot open file");
        return is_xex ? "program" : "cartridge";
    }
    uint8_t hdr[16] = {0};
    size_t n = fread(hdr, 1, sizeof(hdr), f);
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fclose(f);

    if (is_xex || (n >= 6 && hdr[0] == 0xFF && hdr[1] == 0xFF)) {
        if (n < 6 || hdr[0] != 0xFF || hdr[1] != 0xFF) {
            *bad = true;
            snprintf(info, (size_t)info_len, "missing $FFFF Atari DOS binary header");
        } else {
            uint16_t s = (uint16_t)hdr[2] | ((uint16_t)hdr[3] << 8);
            uint16_t e = (uint16_t)hdr[4] | ((uint16_t)hdr[5] << 8);
            snprintf(info, (size_t)info_len, "Atari binary load ($%04X-$%04X, %ld bytes)", s, e, sz);
        }
        return "program";
    }

    if (n >= 16 && !memcmp(hdr, "CART", 4)) {
        uint32_t type = ((uint32_t)hdr[4] << 24) | ((uint32_t)hdr[5] << 16) |
                        ((uint32_t)hdr[6] << 8)  | (uint32_t)hdr[7];
        long payload = sz - 16;
        /* the cartridge block's list says what the bench takes */
        cart_map_type_t map = payload > 0 ? cart_car_type(type, (size_t)payload) : CART_MAP_NONE;
        if (map == CART_MAP_NONE) {
            *bad = true;
            snprintf(info, (size_t)info_len, "unsupported .car mapper type %u (%ld bytes)", type, payload);
        } else if (type == 1)
            snprintf(info, (size_t)info_len, "Standard 8K Left Cartridge ($A000-$BFFF)");
        else if (type == 2)
            snprintf(info, (size_t)info_len, "Standard 16K Cartridge ($8000-$BFFF)");
        else if (type == 21)
            snprintf(info, (size_t)info_len, "Right Slot 8K Cartridge ($8000-$9FFF)");
        else
            snprintf(info, (size_t)info_len, "%s cartridge (.car type %u, %ldK)", cart_mapper_name(map), type, payload / 1024);
        return "cartridge";
    }

    if (sz == 8192) {
        snprintf(info, (size_t)info_len, "8K ROM Cartridge ($A000-$BFFF)");
    } else if (sz == 16384) {
        snprintf(info, (size_t)info_len, "16K ROM Cartridge ($8000-$BFFF)");
    } else {
        *bad = true;
        snprintf(info, (size_t)info_len, "unsupported ROM size (%ld bytes; expected 8K or 16K): "
                 "a larger cartridge needs a .car header that names its board", sz);
    }
    return "cartridge";
}
