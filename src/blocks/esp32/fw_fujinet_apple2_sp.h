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
 * DIB) as the firmware does. The disks do all of their commands. NETWORK takes the network
 * unit's commands (OPEN, CLOSE, STATUS 'S', READ, WRITE, SET UNIT) for the TCP protocol, over
 * the bench's host sockets; the protocols it does not have here (HTTP, TNFS, FTP and the rest)
 * fail at OPEN as an unknown scheme does. THE_FUJI takes its STATUS and CONTROL commands
 * (fw_fujinet_apple2_fuji.h). The other devices' own commands (CPM, FN_CLOCK, PRINTER, MODEM)
 * are not in this model yet; until they are, those answer BADCMD, as a device the firmware gives
 * no handler does. */
#ifndef BLOCKS_ESP32_FW_FUJINET_APPLE2_SP_H
#define BLOCKS_ESP32_FW_FUJINET_APPLE2_SP_H

#include <stdbool.h>
#include <stdint.h>

#include "fw_fujinet_apple2_media.h"
#include "fw_fujinet_apple2_fuji.h"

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
    fa2_src_t   src;                    /* where the mounted image came from */
    bool        is_config_device;       /* the boot disk THE_FUJI put in */
} sp_disk_t;

typedef struct {
    int     kind;                       /* SPD_* */
    int     index;                      /* the disk number, or the network unit */
    bool    participates;               /* takes a bus ID at INIT */
    uint8_t bus_id;                     /* 0: none yet */
} sp_dev_t;

#define SP_CHAIN 21
#define SP_NETWORKS 8

/* NDevice with NetworkProtocolTCP behind it: the bench's host sockets (fn_netio.h) are the
 * FujiNet's WiFi */
typedef struct {
    bool     open;                      /* a protocol is open (_protocol/_parser) */
    int      sock, listen;              /* netio handles, -1 none */
    uint8_t  error;                     /* NDEV_STATUS */
    uint8_t  translation;
    bool     was_write;
    uint8_t  rx[4096];                  /* receiveBuffer */
    int      rx_len;
} sp_net_t;

typedef struct {
    const char *sd;                     /* the SD folder (the firmware's own copy of the path) */
    sp_disk_t  disks[SP_DISKS];
    sp_dev_t   chain[SP_CHAIN];
    int        nchain;
    /* systemBus's transaction: CONTROL's reply waits for the STATUS that follows */
    sp_net_t   net[SP_NETWORKS];
    int        default_network_unit;    /* NET_SET_UNIT; 1 at start */
    uint8_t    response[SP_MAX_REPLY];
    uint16_t   response_len;
    char       last[120];               /* the last command, for the status line */
    fa2_fuji_t fuji;                    /* THE_FUJI */
    uint8_t    diskii_seen;             /* d2_enable_seen: the Disk II drives seen enabled */
    bool       restart;                 /* FUJI_RESET asked the ESP32 to restart */
} sp_bus_t;

/* sd and flash: the SD card's and the flash file system's folders */
void sp_bus_init(sp_bus_t *s, const char *sd, const char *flash);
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

/* iwmDisk::mount of an image from wherever it is (name is for the status line); NULL or why not */
const char *sp_disk_attach(sp_bus_t *s, int n, const fa2_src_t *src, const char *name, bool writable);
/* iwmDisk::unmount */
void sp_disk_unmount(sp_bus_t *s, int n);
/* a reply from a device: the status and the data */
void sp_reply(sp_reply_t *r, const sp_dev_t *dev, uint8_t err, const void *data, int len);
/* virtualDevice::iwm_return_badcmd */
void sp_badcmd(const sp_dev_t *dev, uint8_t command, sp_reply_t *r);

/* THE_FUJI (fw_fujinet_apple2_fuji.c): iwmFuji::setup (hosts from fnconfig.ini, the boot disk),
 * its STATUS and CONTROL commands, and the slot the "disk n" parameter's image is shown in */
void sp_fuji_setup(sp_bus_t *s);
void sp_fuji_free(sp_bus_t *s);
void sp_fuji_command(sp_bus_t *s, const sp_dev_t *dev, const uint8_t *frame, const uint8_t *data, int ndata,
                     sp_reply_t *r);
void sp_fuji_note_mount(sp_bus_t *s, int slot, const char *name, bool writable);

/* iwm_sp_ll::decode_data_packet: the bytes a received packet carries; returns their count */
int sp_decode_data_packet(const uint8_t *input, uint8_t *out, int max);

#endif
