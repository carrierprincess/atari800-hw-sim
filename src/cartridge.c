/* cartridge.c - Atari 800 cartridge (.rom / .car) and executable (.xex) inspection & loading. */
#include "cartridge.h"
#include "sio_disk.h"
#include "atari800_roms.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *base_name(const char *path) {
    const char *s1 = strrchr(path, '/');
    const char *s2 = strrchr(path, '\\');
    const char *s = s1 > s2 ? s1 : s2;
    return s ? s + 1 : path;
}

static bool has_ext(const char *path, const char *ext) {
    const char *dot = strrchr(path, '.');
    return dot && !strcasecmp(dot, ext);
}

const char *atari_file_inspect(const char *path, char *info, int info_len, bool *bad) {
    *bad = false;
    info[0] = 0;

    if (has_ext(path, ".atr"))
        return sio_disk_inspect_atr(path, info, info_len, bad);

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
        if (type == 1 && payload == 8192)
            snprintf(info, (size_t)info_len, "Standard 8K Left Cartridge ($A000-$BFFF)");
        else if (type == 2 && payload == 16384)
            snprintf(info, (size_t)info_len, "Standard 16K Cartridge ($8000-$BFFF)");
        else if (type == 21 && payload == 8192)
            snprintf(info, (size_t)info_len, "Right Slot 8K Cartridge ($8000-$9FFF)");
        else {
            *bad = true;
            snprintf(info, (size_t)info_len, "unsupported .car mapper type %u (%ld bytes)", type, payload);
        }
        return "cartridge";
    }

    if (sz == 8192) {
        snprintf(info, (size_t)info_len, "8K ROM Cartridge ($A000-$BFFF)");
    } else if (sz == 16384) {
        snprintf(info, (size_t)info_len, "16K ROM Cartridge ($8000-$BFFF)");
    } else {
        *bad = true;
        snprintf(info, (size_t)info_len, "unsupported ROM size (%ld bytes; expected 8K or 16K)", sz);
    }
    return "cartridge";
}

bool atari_cart_load(atari_cart_t *c, const char *path, bool right_slot, char *msg, int msglen) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(msg, (size_t)msglen, "cannot open %s", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);

    uint8_t hdr[16] = {0};
    bool is_car = false;
    uint32_t car_type = 0;
    if (sz >= 16 && fread(hdr, 1, 16, f) == 16 && !memcmp(hdr, "CART", 4)) {
        is_car = true;
        car_type = ((uint32_t)hdr[4] << 24) | ((uint32_t)hdr[5] << 16) |
                   ((uint32_t)hdr[6] << 8)  | (uint32_t)hdr[7];
        sz -= 16;
    } else {
        fseek(f, 0, SEEK_SET);
    }

    if (is_car && car_type != 1 && car_type != 2 && car_type != 21) {
        fclose(f);
        snprintf(msg, (size_t)msglen, "unsupported .car type %u", car_type);
        return false;
    }
    if (sz != 8192 && sz != 16384) {
        fclose(f);
        snprintf(msg, (size_t)msglen, "bad cartridge size (%ld bytes; need 8K or 16K)", sz);
        return false;
    }

    memset(c->rom, 0xFF, sizeof(c->rom));
    if (fread(c->rom, 1, (size_t)sz, f) != (size_t)sz) {
        fclose(f);
        snprintf(msg, (size_t)msglen, "read error on %s", path);
        return false;
    }
    fclose(f);

    if (is_car && car_type == 21) right_slot = true;
    if (sz == 16384) {
        c->kind = CART_LEFT_16K;
    } else if (right_slot) {
        c->kind = CART_RIGHT_8K;
    } else {
        /* Place 8K Left ROM in upper half (offset 0x2000) so $A000-$BFFF -> offset & 0x3FFF */
        memmove(c->rom + 0x2000, c->rom, 0x2000);
        c->kind = CART_LEFT_8K;
    }
    snprintf(c->name, sizeof(c->name), "%s", base_name(path));
    snprintf(msg, (size_t)msglen, "Inserted %s (%s)", c->name,
             c->kind == CART_LEFT_16K ? "16K Left J109" :
             c->kind == CART_RIGHT_8K ? "8K Right J108" : "8K Left J109");
    return true;
}

void atari_cart_load_builtin_basic(atari_cart_t *c) {
    memset(c->rom, 0xFF, sizeof(c->rom));
    memcpy(c->rom + 0x2000, rom_altirra_basic, 0x2000);
    c->kind = CART_LEFT_8K;
    snprintf(c->name, sizeof(c->name), "Altirra BASIC 1.58 (8K)");
}

void atari_cart_load_fuji_basic(atari_cart_t *c) {
    memcpy(c->rom, rom_fuji_basic, 0x4000);
    c->kind = CART_LEFT_16K;
    snprintf(c->name, sizeof(c->name), "Fuji BASIC, %s", rom_fuji_basic_version);
}

void atari_cart_clear(atari_cart_t *c) {
    memset(c, 0, sizeof(*c));
}
