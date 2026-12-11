/* mcp73831.h - the Microchip MCP73831-2 single-cell Li-ion charger (SOT-23-5) as a block.
 *
 *   1 STAT   2 VSS   3 VBAT   4 VDD   5 PROG
 *
 * From the data sheet (DS20001984, sections 4 and 5): while VDD is held up by a supply the
 * charger holds VBAT up (constant current, then 4.2 V constant voltage for the -2 version). STAT
 * is a tri-state output: low while a cell on VBAT is charging, let go when the charger is shut
 * down (no VDD) or no cell is there. A cell is there when something other than the charger holds
 * VBAT up. The charge level, and so the "complete" state (STAT high), and the current set by the
 * resistor on PROG, are not modeled. */
#ifndef BLOCKS_MCP73831_H
#define BLOCKS_MCP73831_H

#include "graph/block.h"

extern const block_class_t MCP73831_BLOCK;
extern const char MCP73831_PIN_LIST[];
block_t *mcp73831_create(void);

#endif
