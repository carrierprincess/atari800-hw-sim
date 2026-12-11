/* mos251715.h - the 251715-01 address logic of the short C64 board: see mos251715.c. */
#ifndef BLOCKS_MOS251715_H
#define BLOCKS_MOS251715_H

#include <stdint.h>
#include "graph/block.h"

extern const block_class_t MOS251715_BLOCK;
extern const char MOS251715_PIN_LIST[];
block_t *mos251715_create(void);

/* The 906114 PLA's sixteen inputs, by the bit they take in mos251715_pla's argument (the PLA's
 * own input numbering I0-I15), and its eight outputs as pin levels. */
enum {
    PLA_CAS = 0, PLA_LORAM, PLA_HIRAM, PLA_CHAREN, PLA_VA14, PLA_A15, PLA_A14, PLA_A13, PLA_A12,
    PLA_BA, PLA_AEC, PLA_RW, PLA_EXROM, PLA_GAME, PLA_VA13, PLA_VA12,
};
enum {
    PLA_F_CASRAM = 1, PLA_F_BASIC = 2, PLA_F_KERNAL = 4, PLA_F_CHAROM = 8, PLA_F_GRW = 16,
    PLA_F_IO = 32, PLA_F_ROMH = 64, PLA_F_ROML = 128,
};
uint8_t mos251715_pla(unsigned inputs);

#endif
