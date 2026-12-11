/* fniec_dev.h - the inside of the FujiNet IEC firmware (fw_fujinet_iec.c): its state, the devices
 * it attaches to the bus and the file systems its drives read. Only the firmware's own files
 * include this.
 *
 * From the FujiNet project (fujinet-firmware, commit a1e381289f71b4dfef4f135ca7135de4f381096c):
 * lib/bus/iec/IECDevice.h, IECFileDevice.h, virtualDevice.h, lib/device/iec/drive.h and
 * lib/device/fujiDevice/fujiDevice.h, written again in C. */
#ifndef BLOCKS_ESP32_FNIEC_DEV_H
#define BLOCKS_ESP32_FNIEC_DEV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "fw_fujinet_iec.h"
#include "tnfs.h"

typedef struct fniec fniec_t;

/* A coroutine's place and its wait */
typedef struct {
    int      lc;
    ps_t     until;
    int      i;
    uint8_t  byte;
    bool     eoi, verify;
    const char *why;                    /* a failed wait, for the log */
} co_t;

/* ---- where a drive's files are (Meatloaf's MFile, reduced to what is used) ---- */

/* SRC_FLASH is the module's own file name space: the flash, with the SD card at /sd as the
 * ESP-IDF VFS mounts it. */
enum { SRC_FLASH, SRC_TNFS, SRC_IMAGE };

typedef struct {
    char     name[256];                 /* UTF-8, as the file system has it */
    uint32_t size;
    uint32_t mtime;                     /* modified, seconds since 1970 (0: none known) */
    bool     dir;
    uint8_t  cbm_type;                  /* in a disk image: the directory entry's type byte */
    uint16_t blocks;                    /* in a disk image: the directory entry's block count */
    uint8_t  ts[2];                     /* in a disk image: first track and sector */
} fniec_ent_t;

/* A location: a folder of a file system, or a disk image's inside. */
typedef struct {
    int      src;
    char     host[128];                 /* TNFS: the server */
    char     path[512];                 /* "/" based, within the source; SRC_IMAGE: the image's own path */
    char     inner[64];                 /* SRC_IMAGE: a file inside the image (UTF-8), "" for the image */
    int      img_src;                   /* SRC_IMAGE: where the image file is */
    char     img_host[128];
    uint8_t *img;                       /* SRC_IMAGE: the whole image */
    size_t   img_len;
    bool     img_owned;                 /* freed with the location */
} fniec_loc_t;

/* ---- devices on the bus ---- */

enum { DEV_DRIVE, DEV_NETWORK, DEV_CLOCK, DEV_FUJI, DEV_PRINTER };
enum { DS_IDLE, DS_ACTIVE, DS_LISTEN, DS_TALK };          /* virtualDevice's device_state_t */

/* A drive's open channel (iecChannelHandler): what it reads is made whole at OPEN. */
typedef struct {
    bool     open, writing;
    uint8_t *data;
    size_t   len, ptr, cap;
    char     wpath[512];                /* writing: where the file goes at CLOSE */
    fniec_loc_t wloc;
} fniec_chan_t;

typedef struct fniec_dev {
    int      kind;
    uint8_t  devnr;
    bool     active;
    /* IECFileDevice */
    uint8_t  channel;                   /* 0xFF none */
    int      cmd;
    bool     opening, eoi;
    int16_t  rbuf_len[16];              /* -128: OPEN failed on the channel */
    uint8_t  rbuf[16][2];
    uint8_t  wbuf[256];
    int      wbuf_len;
    char     sbuf[256];
    int      sbuf_len, sbuf_ptr;
    /* iecDrive */
    uint8_t  st_code, st_trk;
    fniec_chan_t chans[16];
    int      nopen;
    fniec_loc_t cwd;
    int      slot;                      /* its Fuji disk slot, 0-7 */
    bool     mounted;                   /* an image is mounted in its slot (iecDrive::mount) */
    /* virtualDevice */
    int      state;
    uint8_t  payload[1024];
    int      npayload;
    bool     have_packet;
    uint8_t  pkt_cmd;
} fniec_dev_t;

#define FNIEC_NDEV   12
#define FNIEC_HOSTS  8
#define FNIEC_SLOTS  8

typedef struct {
    uint8_t host_slot;                  /* 0xFF empty */
    uint8_t mode;
    char    path[256];
} fniec_slot_t;

struct fniec {
    /* the pins, for the pass in progress */
    ps_t           now;
    const drive_t *in;
    drive_t       *out;
    bool           last[ESP32S3_NGPIO];
    bool           begun;
    /* IECBusHandler */
    uint8_t        flags, primary, secondary;
    fniec_dev_t   *cur;
    bool           atn_start_pending;
    ps_t           atn_start, tx_start;
    int            tx_duration;
    int            num;
    co_t           co_task, co_rxa, co_rx, co_tx;
    /* devices */
    fniec_dev_t    dev[FNIEC_NDEV];
    int            ndev;
    /* systemBus's transaction response (one for the whole bus, as the firmware has it) */
    uint8_t       *resp;
    size_t         resp_len, resp_cap;
    /* the Fuji device's state */
    char           hosts[FNIEC_HOSTS][32];
    char           host_param[FNIEC_HOSTS][32];   /* the "host N" parameters, over fnconfig.ini */
    bool           host_set[FNIEC_HOSTS];
    fn_tnfs_t     *tnfs[FNIEC_HOSTS];
    fniec_slot_t   slots[FNIEC_SLOTS];
    fniec_ent_t   *dir;
    int            ndir, dir_pos;
    bool           dir_open;
    int            dir_host;
    char           dir_path[256];
    /* the network device (NDevice): one connection, as device 16 is one NDevice */
    int            net_kind;            /* 0 none, 1 TCP, 2 HTTP GET */
    int            net_sock;
    uint8_t       *net_body;
    size_t         net_len, net_pos;
    uint8_t        net_err;
    /* the build: its pin map and whether it is the owner's fork */
    int            pin_atn, pin_clk, pin_data, pin_srq, pin_reset, pin_led;
    bool           led_high, fork;
    /* parameters */
    char           flash[512], sd[512];
    /* TNFS servers reached by URL (Meatloaf's tnfs://), kept open */
    char           url_host[4][128];
    fn_tnfs_t     *url_tnfs[4];
    /* outputs for inspection */
    uint8_t       *print;
    size_t         nprint, cprint;
    char          *log;
    size_t         nlog, clog;
    char           status[200];
};

/* fw_fujinet_iec.c */
/* fniec_dev.c: the devices */
void         fniec_setup(fniec_t *f);
void         fniec_vfs_teardown(fniec_t *f);
void         fniec_resp(fniec_t *f, bool err, const void *data, size_t len);
void         fniec_teardown(fniec_t *f);
void         fniec_power_on(fniec_t *f);
const char  *fniec_set(fniec_t *f, const char *key, const char *value);
bool         fniec_led(const fniec_t *f);
void         fniec_logf(fniec_t *f, const char *fmt, ...);
fniec_dev_t *dev_find(fniec_t *f, int devnr);
void         dev_talk(fniec_t *f, fniec_dev_t *d, uint8_t secondary);
void         dev_listen(fniec_t *f, fniec_dev_t *d, uint8_t secondary);
void         dev_untalk(fniec_t *f, fniec_dev_t *d);
void         dev_unlisten(fniec_t *f, fniec_dev_t *d);
int          dev_can_write(fniec_t *f, fniec_dev_t *d);
int          dev_can_read(fniec_t *f, fniec_dev_t *d);
void         dev_write(fniec_t *f, fniec_dev_t *d, uint8_t data, bool eoi);
uint8_t      dev_read(fniec_t *f, fniec_dev_t *d);
void         dev_task(fniec_t *f, fniec_dev_t *d);
void         dev_reset(fniec_t *f, fniec_dev_t *d);
/* fniec_net.c: the network device's commands */
bool         fniec_net_process(fniec_t *f, uint8_t cmd, const uint8_t *payload, int n, bool has_payload);
void         fniec_net_close(fniec_t *f);

/* fniec_vfs.c: the file systems */
void  loc_free(fniec_loc_t *l);
void  loc_copy(fniec_loc_t *dst, const fniec_loc_t *src);
void  loc_root(fniec_loc_t *l);
/* MFile::cd(): where name leads from l; false when it leads nowhere a file system handles */
bool  loc_cd(fniec_t *f, const fniec_loc_t *l, const char *name, fniec_loc_t *out);
/* what is at l: 1 a directory (or a disk image, which lists as one), 0 a file, -1 nothing */
int   loc_kind(fniec_t *f, fniec_loc_t *l, uint32_t *size);
/* the entries of a directory or an image, in the file system's order; -1 when it cannot be read */
int   loc_list(fniec_t *f, const fniec_loc_t *l, fniec_ent_t **out);
/* a file's bytes; false when it cannot be read */
bool  loc_read(fniec_t *f, const fniec_loc_t *l, uint8_t **data, size_t *len);
bool  loc_write(fniec_t *f, const fniec_loc_t *l, const uint8_t *data, size_t len);
/* For the listing: the header name (a disk image's), the info lines, the footer's free space. */
bool  loc_header(const fniec_loc_t *l, char *name, size_t n);
uint32_t loc_blocks_free(const fniec_loc_t *l);
uint64_t loc_bytes_free(fniec_t *f, const fniec_loc_t *l);
void  loc_url(const fniec_loc_t *l, char *host, size_t nh, char *path, size_t np, char *image, size_t ni);
fn_tnfs_t *fniec_tnfs(fniec_t *f, const char *host);

/* PETSCII and UTF-8 (lib/utils/U8Char.cpp) */
size_t petscii_to_utf8(const uint8_t *in, size_t n, char *out, size_t outsz);
size_t utf8_to_petscii(const char *in, uint8_t *out, size_t outsz);

#endif
