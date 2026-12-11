/* fw_fujinet_apple2_sp.h - the SmartPort devices of the FujiNet firmware for the Apple II: the
 * daisy chain the host numbers with INIT, and what each device does with a command.
 *
 * From the FujiNet project (FujiNetWIFI/fujinet-firmware/lib/bus/iwm/iwm.cpp, IWMBusIDMap.cpp,
 * FujiIWMPacket.cpp, lib/bus/DaisyChain.cpp, lib/device/iwm/disk.cpp, iwmFuji.cpp, iwmNetwork.cpp,
 * iwmClock.cpp, cpm.cpp, printer.cpp, modem.cpp, commit a1e3812), translated to C.
 *
 * The chain is the one iwmFuji::setup and main.cpp build, front to back: the eight disks
 * (FUJINET_DISK_0 to _7), CPM, FN_CLOCK, NETWORK (the first of eight; only it takes a bus ID),
 * THE_FUJI, PRINTER and MODEM. Every device answers STATUS 0 (device status) and STATUS 3 (its
 * DIB) as the firmware does. The disks do all of their commands. The other devices' own
 * commands are not in this model yet; until they are, those answer BADCMD, as a device the
 * firmware gives no handler does. */
#ifndef BLOCKS_ESP32_FW_FUJINET_APPLE2_SP_H
#define BLOCKS_ESP32_FW_FUJINET_APPLE2_SP_H

#include <stdbool.h>
#include <stdint.h>

#include "fw_fujinet_apple2_media.h"

#define SP_DISKS        8
#define SP_MAX_REPLY    1024

/* SP_ERR */
enum {
    SP_ERR_NOERROR = 0x00, SP_ERR_BADCMD = 0x01, SP_ERR_BUSERR = 0x06, SP_ERR_BADCTL = 0x21,
    SP_ERR_BADCTLPARM = 0x22, SP_ERR_IOERROR = 0x27, SP_ERR_NODRIVE = 0x28, SP_ERR_NOWRITE = 0x2b,
    SP_ERR_BADBLOCK = 0x2d, SP_ERR_DISKSW = 0x2e, SP_ERR_OFFLINE = 0x2f, SP_ERR_ENDOFCHAIN = 0xff,
};
/* spCommandID_t */
enum {
    SP_CMD_STATUS = 0x00, SP_CMD_READBLOCK = 0x01, SP_CMD_WRITEBLOCK = 0x02, SP_CMD_FORMAT = 0x03,
    SP_CMD_CONTROL = 0x04, SP_CMD_INIT = 0x05, SP_CMD_OPEN = 0x06, SP_CMD_CLOSE = 0x07,
    SP_CMD_READ = 0x08, SP_CMD_WRITE = 0x09,
};
#define PACKET_TYPE_STATUS 0x81

/* What systemBus::iwm_send_packet is asked to send: none, or one packet. */
typedef struct {
    bool     send;
    uint8_t  source, type, status;
    uint16_t len;
    uint8_t  data[SP_MAX_REPLY];
} sp_reply_t;

typedef struct {
    a2m_file_t  file;
    a2m_block_t media;
    bool        mounted, device_active, readonly, switched;
    uint8_t     prevtype;
    char        name[256];              /* what the "disk n" parameter names */
    bool        writable;               /* "disk n mode" w */
} sp_disk_t;

typedef struct {
    int     kind;                       /* SPD_* */
    int     index;                      /* the disk number, or the network unit */
    bool    participates;               /* takes a bus ID at INIT */
    uint8_t bus_id;                     /* 0: none yet */
} sp_dev_t;

#define SP_CHAIN 21

typedef struct {
    const char *sd;                     /* the SD folder (the firmware's own copy of the path) */
    sp_disk_t  disks[SP_DISKS];
    sp_dev_t   chain[SP_CHAIN];
    int        nchain;
    /* systemBus's transaction: CONTROL's reply waits for the STATUS that follows */
    uint8_t    response[SP_MAX_REPLY];
    uint16_t   response_len;
    char       last[120];               /* the last command, for the status line */
} sp_bus_t;

void sp_bus_init(sp_bus_t *s, const char *sd);
void sp_bus_free(sp_bus_t *s);

/* The disks: "disk 1".."disk 8" name a file in the SD folder; mode "r" or "w". Returns NULL or
 * why it did not mount. */
const char *sp_disk_mount(sp_bus_t *s, int n, const char *name, bool writable);

/* resetAllBusIDs: the bus RESET phases */
void sp_reset(sp_bus_t *s);
/* deviceWithBusID: true if a device has that bus ID */
bool sp_has_device(const sp_bus_t *s, uint8_t dest);
/* handle_init: the first device with no bus ID takes `dest` and answers */
void sp_handle_init(sp_bus_t *s, uint8_t dest, sp_reply_t *r);
/* remapDeviceAddress and iwm_process: `cmd` is the command packet as received (the
 * command_packet bytes from PBEGIN on, at index 5), `data` the data packet after it for the
 * commands that carry one (NULL otherwise). */
void sp_process(sp_bus_t *s, const uint8_t *cmd, const uint8_t *data, sp_reply_t *r);

/* iwm_sp_ll::decode_data_packet: the bytes a received packet carries; returns their count */
int sp_decode_data_packet(const uint8_t *input, uint8_t *out, int max);

#endif
