/* fd1771.h - Western Digital FD1771 floppy disk controller.
 *
 * The model works in the controller's own domain: register values and disk bytes are the
 * true values. The 1771's DAL bus is inverted, so the board glue complements every byte
 * that crosses between the CPU and this model.
 *
 * Timing is counted in controller clocks (1 MHz on the 810). The drive mechanism hands the
 * controller one byte cell each time a byte passes under the head (every 64 us at 125 kbit/s
 * FM); a cell carries the byte and a flag for an address mark (missing clock pulses).
 *
 * The 810 straps TEST, HLT, XTDS, FCLK, RDY, WF, TR00 and DINT to +5: the head is always
 * loaded, the drive is always ready, and TR00 never asserts, so Restore runs 255 steps and
 * ends with a seek error. The 810 steps its head itself; the 1771's step outputs are unused. */
#ifndef FD1771_H
#define FD1771_H

#include <stdint.h>
#include <stdbool.h>

#define FD_CELL_MARK 0x100   /* byte written with missing clocks (address mark) */
#define FD_CELL_NONE 0x200   /* nothing readable under the head */

/* Status bits */
#define FDS_BUSY      0x01
#define FDS_DRQ       0x02   /* type II/III; type I: index */
#define FDS_INDEX     0x02
#define FDS_LOST      0x04   /* type II/III; type I: track 0 */
#define FDS_TRACK0    0x04
#define FDS_CRC       0x08
#define FDS_RNF       0x10   /* type II/III; type I: seek error */
#define FDS_SEEK      0x10
#define FDS_HEAD      0x20   /* type I: head loaded; read: record type bit 0; write: write fault */
#define FDS_RECTYPE   0x60
#define FDS_WPROT     0x40
#define FDS_NOTREADY  0x80

typedef struct {
    uint8_t  status, command, track, sector, data;
    bool     drq, intrq;
    bool     wg;             /* write gate output */

    /* Command engine */
    int      op;             /* current operation (internal enum) */
    int      phase;          /* step within the operation */
    int32_t  wait;           /* controller clocks to wait before the next phase */
    int      steps_left;
    int      step_dir;       /* +1 in, -1 out */
    int      index_count;    /* index pulses seen since the operation started */
    bool     ip_prev;        /* previous IP level (true = index active) */
    int      byte_count;
    int      field_len;
    uint16_t crc;
    uint8_t  idfield[6];
    int      id_pos;
    bool     type1_status;   /* status register shows type I bits */
    uint8_t  irq_conditions; /* force interrupt conditions I0-I3 */

    /* Activity, for the disk view */
    int      active_sector;  /* sector being read or written, 0 if none */
    int      active_track;
    bool     active_write;
} fd1771_t;

void     fd1771_reset(fd1771_t *f);
uint8_t  fd1771_read(fd1771_t *f, int reg);
void     fd1771_write(fd1771_t *f, int reg, uint8_t val);
/* One controller clock. `index` is true while the IP input is active (low). `wprot` is
 * true while WPRT is active (disk write protected). */
void     fd1771_clock(fd1771_t *f, bool index, bool wprot);
/* A byte cell passes under the head. Returns the cell to write when the write gate is on,
 * or -1 to leave the media unchanged. */
int      fd1771_byte(fd1771_t *f, uint16_t cell, bool wprot);

uint16_t fd_crc16(uint16_t crc, uint8_t byte);   /* CCITT, as the 1771 computes it */

#endif
