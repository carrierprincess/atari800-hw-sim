/* From the FujiNet project (FujiNetWIFI/fujinet-firmware, lib/media/rom/Atari2600Mapper.cpp, commit d2d6729).
 * Translated from C++ to C for the ESP32-S3 firmware model, with Atari2600Mapper.h's comment,
 * as one header its one user includes (as vcsmap.h is for the cartridge's firmware).
 *
 * a2600_mapper() - the board a plain 2600 image was made for, read off its code as MAME's
 * identify_cart_type() and detect_super_chip() read it, by the name Stella and a .cfg give it
 * ("E0", "F8SC", ...). NULL for a size MAME can only guess at.
 *
 * Ported from MAME's src/devices/bus/vcs/vcs_slot.cpp, which carries this notice:
 *
 * Copyright (c) Fabio Priuli, Cowering
 *
 * Redistribution and use in source and binary forms, with or without modification, are
 * permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list of
 *    conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this list of
 *    conditions and the following disclaimer in the documentation and/or other materials
 *    provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may be used
 *    to endorse or promote products derived from this software without specific prior
 *    written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS
 * OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
 * COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR
 * TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. */
#ifndef BLOCKS_ESP32S3_A2600_MAPPER_H
#define BLOCKS_ESP32S3_A2600_MAPPER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

/* MAME's scans stop one place short of the last a signature could start at; so do these. */
static size_t count_of(const uint8_t *image, size_t size, const uint8_t *sig, size_t len) {
    size_t found = 0;
    for (size_t pos = 0; pos + len < size; pos++)
        if (!memcmp(image + pos, sig, len)) found++;
    return found;
}

static bool has_any(const uint8_t *image, size_t size, const uint8_t *sigs, size_t len, size_t count) {
    for (size_t i = 0; i < count; i++)
        if (count_of(image, size, sigs + i * len, len) > 0) return true;
    return false;
}
#define HAS_ANY(sigs) has_any(image, size, &sigs[0][0], sizeof sigs[0], sizeof sigs / sizeof sigs[0])

static bool sized(size_t size, size_t a, size_t b) { return size == a || size == b; }

static const uint8_t SIG_DC[1][3] = { { 0x8d, 0xf0, 0xff } };
static const uint8_t SIG_3E[1][3] = { { 0x84, 0x3e, 0x9d } };
static const uint8_t SIG_FE[4][5] = {
    { 0x20, 0x00, 0xd0, 0xc6, 0xc5 }, { 0x20, 0xc3, 0xf8, 0xa5, 0x82 },
    { 0xd0, 0xfb, 0x20, 0x73, 0xfe }, { 0x20, 0x00, 0xf0, 0x84, 0xd6 },
};
static const uint8_t SIG_SS[1][5] = { { 0xbd, 0xe5, 0xff, 0x95, 0x81 } };
static const uint8_t SIG_E0[6][3] = {
    { 0x8d, 0xe0, 0x1f }, { 0x8d, 0xe0, 0x5f }, { 0x8d, 0xe9, 0xff },
    { 0xad, 0xe9, 0xff }, { 0xad, 0xed, 0xff }, { 0xad, 0xf3, 0xbf },
};
static const uint8_t SIG_CV[2][3] = { { 0x9d, 0xff, 0xf3 }, { 0x99, 0x00, 0xf4 } };
static const uint8_t SIG_FV[1][3] = { { 0x2c, 0xd0, 0xff } };
static const uint8_t SIG_JVP[2][4] = { { 0x2c, 0xc0, 0xef, 0x60 }, { 0x8d, 0xa0, 0x0f, 0xf0 } };
static const uint8_t SIG_UA[1][3] = { { 0x8d, 0x40, 0x02 } };
static const uint8_t SIG_3F_8K_A[4] = { 0xa9, 0x01, 0x85, 0x3f };
static const uint8_t SIG_3F_8K_B[4] = { 0xa9, 0x02, 0x85, 0x3f };
static const uint8_t SIG_3F_32K[4] = { 0xa9, 0x0e, 0x85, 0x3f };
static const uint8_t SIG_E7[2][3] = { { 0xad, 0xe5, 0xff }, { 0x8d, 0xe7, 0xff } };
static const uint8_t SNOW_WHITE_VECTOR[4] = { 0x10, 0xd0, 0xff, 0xff };
static const uint8_t SIG_SUPER_CHIP[2][5] = {
    { 0xa2, 0x7f, 0x9d, 0x00, 0xf0 },   /* Dig Dug */
    { 0xae, 0xf6, 0xff, 0x4c, 0x00 },   /* Off the Wall */
};

#define SNOW_WHITE_VECTOR_AT 0x1ffc
#define SUPER_CHIP_BANK      0x1000
#define SUPER_CHIP_RAM       0x100
#define RESET_VECTOR_AT      0x0ffc     /* in the first 4K bank */
#define AR_LOAD              0x2100     /* a Supercharger load: 8K + its header */

/* detect_mode*(), detect_*_mode3F() and detect_snowhite(), in identify_cart_type()'s order. */
static const char *from_code(const uint8_t *image, size_t size) {
    if (size == 0x10000 && HAS_ANY(SIG_DC)) return "F0";
    if (sized(size, 0x800, 0x1000) && HAS_ANY(SIG_3E)) return "3E";
    if (size == 0x2000 && HAS_ANY(SIG_FE)) return "FE";
    if (sized(size, 0x800, 0x1000) && HAS_ANY(SIG_SS)) return "AR";
    if (size == 0x2000 && HAS_ANY(SIG_E0)) return "E0";
    if (sized(size, 0x800, 0x1000) && HAS_ANY(SIG_CV)) return "CV";
    if (size == 0x2000 && HAS_ANY(SIG_FV)) return "FV";
    if (sized(size, 0x2000, 0x4000) && HAS_ANY(SIG_JVP)) return "JVP";
    if (size == 0x2000 && HAS_ANY(SIG_UA)) return "UA";
    /* both, as one alone is in a 3E game too */
    if (size == 0x2000 && count_of(image, size, SIG_3F_8K_A, 4) > 0 && count_of(image, size, SIG_3F_8K_B, 4) > 0)
        return "3F";
    if (size >= 0x8000 && count_of(image, size, SIG_3F_32K, 4) > 1) return "3F";
    if (sized(size, 0x2000, 0x4000) && HAS_ANY(SIG_E7)) return "E7";
    /* Stella's, not MAME's: a 12K E7 game exists, which by size alone would be FA */
    if (size == 0x3000 && HAS_ANY(SIG_E7)) return "E7";
    if (size == 0x2000 && !memcmp(image + SNOW_WHITE_VECTOR_AT, SNOW_WHITE_VECTOR, 4)) return "F8SW";
    return NULL;
}

/* identify_cart_type()'s fallback, and Stella's Supercharger tapes, which MAME loads otherwise. */
static const char *from_size(size_t size) {
    if (size && size % AR_LOAD == 0) return "AR";
    switch (size) {
    case 0x800:   return "2K";
    case 0x1000:  return "4K";
    case 0x2000:  return "F8";
    case 0x28ff:
    case 0x2900:  return "DPC";
    case 0x3000:  return "FA";
    case 0x4000:  return "F6";
    case 0x8000:  return "F4";
    case 0x10000: return "32IN1";
    case 0x80000: return "3F";
    default:      return NULL;
    }
}

/* detect_super_chip(): two 16K games by signature, else every 4K bank opening with the same
 * 256 bytes, the RAM window the ROM can't use, and a reset vector past them. */
static bool has_super_chip(const uint8_t *image, size_t size) {
    if (size == 0x4000 && HAS_ANY(SIG_SUPER_CHIP)) return true;
    for (size_t bank = SUPER_CHIP_BANK; bank < size; bank += SUPER_CHIP_BANK)
        if (memcmp(image, image + bank, SUPER_CHIP_RAM)) return false;
    unsigned reset = image[RESET_VECTOR_AT] | (unsigned)image[RESET_VECTOR_AT + 1] << 8;
    return (reset & 0x0fff) >= SUPER_CHIP_RAM;
}

static const char *a2600_mapper(const uint8_t *image, size_t size) {
    const char *board = from_code(image, size);
    if (!board) board = from_size(size);
    if (!board) return NULL;
    /* MAME fits the RAM to an 8K, 16K or 32K image; only F8, F6 and F4 boards map it. */
    if ((size == 0x2000 || size == 0x4000 || size == 0x8000) && has_super_chip(image, size)) {
        if (!strcmp(board, "F8")) return "F8SC";
        if (!strcmp(board, "F6")) return "F6SC";
        if (!strcmp(board, "F4")) return "F4SC";
    }
    return board;
}

#endif
