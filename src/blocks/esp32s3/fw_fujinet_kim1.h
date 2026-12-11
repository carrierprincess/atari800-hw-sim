/* fw_fujinet_kim1.h - the FujiNet for the KIM-1's firmware, as the ESP32-S3 module runs it.
 *
 * This is our own firmware (there is no upstream FujiNet port for the KIM-1); the model is its
 * specification: the teletype and the cassette.
 *
 * Pins:
 *   IO17  TTY TXD, to the keyboard loop's optocoupler (high: LED on, loop closed, a mark)
 *   IO18  TTY RXD, from the printer loop's optocoupler (high: current in the loop, a mark)
 *   IO6   TAPE RX, the record comparator's output (the KIM-1's AUDIO OUT HIGH squared up)
 *   IO7   TAPE TX, into the play divider (the KIM-1's AUDIO IN)
 *
 * The line is the KIM-1 monitor's: 8 data bits, LSB first, two stop bits (the monitor reads a
 * character until the middle of its first stop bit and needs the second to get back to its start
 * bit wait), at "baud" (default 2400; the monitor measures the rate from the RUBOUT typed after
 * RS, so any rate it can count works). The FujiNet is the teletype:
 *
 *   - After power-up it types RUBOUT every half second until the monitor's "KIM" prompt comes
 *     back, so the console comes up by itself when RS is pressed.
 *   - The console: what the bench page types (parameter "type") goes out a character at a time;
 *     after a character the monitor answers by printing (space, CR, LF, ".", "G", "Q", RUBOUT),
 *     the next waits until the printer line has been quiet for three character times, as the
 *     monitor reads nothing while it prints. Everything on the printer line, the monitor's
 *     hardware echo included, is the printout (esp32s3 inspection: fnkim_printout).
 *   - Loading (parameter "load", a file name in the SD folder "sd", or tnfs://host/path): it
 *     types RUBOUT and waits for "KIM", types "L", and sends the paper tape. A file that starts
 *     with ";" is a paper tape in the monitor's format (User Manual appendix F) and is sent as
 *     it is; any other file is a program with its load address in its first two bytes (low
 *     byte first) and is punched into that format first (fnkim_tape_encode). The reader stops at
 *     the end record's checksum, where the monitor stops reading and prints XOFF and "KIM".
 *     Then, when "go" was given (hex address), it types the address, a space and "G".
 *
 * The cassette, in the monitor's audio tape format (User Manual Appendix E; the monitor's DUMP
 * at 1800 and LOAD at 1873):
 *   - "play" ("name [id]", a file in the SD folder or tnfs://host/path): a program file (its load
 *     address in its first two bytes, low byte first) is sent on IO7 as the monitor's DUMP sends
 *     it: 100 SYN, "*", the ID (hex, default 01), the start address, the data as hex pairs, "/",
 *     the checksum, two EOT; each bit a run of 3700 Hz then 2400 Hz half cycles, 138 and 207 us
 *     long as the monitor's ONE and ZRO make them (a 1: ONE, ZRO, ZRO; a 0: ONE, ONE, ZRO), the
 *     bits of each character LSB first. Start the KIM-1's LOAD first: the tape plays at once.
 *   - "record" ("name"): what comes in on IO6 is decoded (fnkim_cass_feed) until the checksum
 *     of one record; the record is written to that file in the SD folder as a program file (its
 *     start address, then its data). Status "recorded name: ID ii, ssss-eeee" (eeee the address
 *     after the last byte, as the monitor's EAL/EAH take it) or "record name: checksum error".
 *
 * Status (fnkim_status): what it is doing, and how the last load ended ("loaded", "checksum
 * error" when the monitor printed ERR, "no answer" when no prompt came within a second of the
 * RUBOUT). */
#ifndef BLOCKS_ESP32S3_FW_FUJINET_KIM1_H
#define BLOCKS_ESP32S3_FW_FUJINET_KIM1_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp32s3.h"

#define FNKIM_GPIO_TXD 17
#define FNKIM_GPIO_RXD 18
#define FNKIM_GPIO_TAPE_RX 6
#define FNKIM_GPIO_TAPE_TX 7

extern const esp32s3_fw_t FW_FUJINET_KIM1;

/* Punches a program into the monitor's paper tape format: records of up to 24 bytes, each
 * ";" + count + address + data + 16 bit checksum + CR LF + six NULs, then the end record
 * ";00" + record count + its checksum + CR LF. Returns a malloc'd buffer, its length in *n. */
uint8_t *fnkim_tape_encode(uint16_t addr, const uint8_t *data, size_t len, size_t *n);

/* The monitor's tape, as half cycles in microseconds, starting from low: see "play" above.
 * Returns a malloc'd array, its length in *n. */
#define FNKIM_ONE_US 138
#define FNKIM_ZRO_US 207
uint16_t *fnkim_cass_encode(uint8_t id, uint16_t start, const uint8_t *data, size_t len, size_t *n);

/* The tape decoder "record" runs, fed each change of the squared-up line with its time. */
enum { FNKIM_DEC_PENDING, FNKIM_DEC_OK, FNKIM_DEC_CHECKSUM, FNKIM_DEC_BAD };
typedef struct {
    bool     have_edge;
    uint64_t last_ps;
    double   short_us, long_us;             /* the bit so far: time in 3700 Hz and 2400 Hz half cycles */
    int      phase;                         /* hunting for SYN, SYNs, then the record's fields */
    uint8_t  window;                        /* the last eight bits, while hunting */
    uint8_t  ch;
    int      nbits, nhex;
    uint8_t  hex;
    int      field;                         /* bytes of the record so far: ID, SAL, SAH, data... */
    uint8_t  id;
    uint16_t start, sum, check;
    uint32_t len;
    int      result;
    uint8_t  data[65536];
} fnkim_cass_dec_t;
void fnkim_cass_reset(fnkim_cass_dec_t *d);
void fnkim_cass_feed(fnkim_cass_dec_t *d, uint64_t t_ps);

/* Inspection: the printout so far (all of it, NULs included), and the status line. */
const char *fnkim_printout(const void *fw, size_t *len);
const char *fnkim_status(const void *fw);
/* The bytes the FujiNet has typed so far (the tape included). */
const uint8_t *fnkim_typed(const void *fw, size_t *len);

#endif
