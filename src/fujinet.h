/* fujinet.h - FujiNet (FN32ROV 1.7.1) on the Atari SIO bus.
 *
 * The board's buffers, regulator and power switch are on the bench netlist; the ESP32-WROVER
 * module is this behavioral model of the FujiNet firmware's Atari SIO side, following
 * FujiNetWIFI/fujinet-firmware (lib/bus/sio, lib/device/sio, lib/device/fujiDevice): the Fuji
 * device ($70), the eight disk slots ($31-$38) and the CONFIG boot disk. Hosts are TNFS servers
 * reached over UDP, or a local folder for the host named "SD". The network devices N1-N8
 * (lib/device/NDevice) speak TCP, TELNET and HTTP(S) GET through the host's sockets, and N1
 * drives PROCEED. The clock, printer and modem are not modeled and stay silent. */
#ifndef FUJINET_H
#define FUJINET_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define FN_HOSTS        8
#define FN_SLOTS        8
#define FN_HOSTNAME_LEN 32
#define FN_SLOTFILE_LEN 36
#define FN_PATH_LEN     256

/* What a slot is set to hold (fujiDisk): kept by CONFIG, mounted by MOUNT_IMAGE / MOUNT_ALL. */
typedef struct {
    uint8_t host_slot;               /* 0xFF = empty */
    uint8_t mode;                    /* 1 = read, 2 = read/write */
    char    path[FN_PATH_LEN];
} fn_slot_t;

/* What a drive is answering with (sioDisk + its media). */
typedef struct {
    uint8_t *data;                   /* the whole image, ATR header included */
    size_t   len;
    int      sec_size;
    int      num_sectors;
    uint8_t  mode;                   /* access mode it was opened with */
    bool     is_config;              /* the CONFIG boot image */
    bool     active;                 /* device_active */
    int      status_wait;            /* STATUS frames still ignored on the boot disk */
    int      host;                   /* host it came from, -1 for the built-in image */
    char     path[FN_PATH_LEN];
    int      tnfs_fd;                /* open handle for write-through, -1 if none */
} fn_media_t;

typedef struct {
    char     name[256];
    uint32_t size, mtime;
    uint8_t  is_dir;
} fn_dirent_t;

struct fn_tnfs;

enum { FN_PROTO_NONE, FN_PROTO_TCP, FN_PROTO_TELNET, FN_PROTO_HTTP, FN_PROTO_FAILED };

/* One network unit (NDevice + its protocol). */
typedef struct {
    int      proto;                  /* FN_PROTO_*; FAILED = the error parser after a bad OPEN */
    uint8_t  err;                    /* protocol error, sticky until a good read or write */
    uint8_t  trans;                  /* translation of the open channel (0-3) */
    uint8_t  trans_override;         /* 'T': ORed into the next OPEN */
    uint8_t  timer_rate;             /* 'Z': PROCEED window, ms */
    uint8_t  eol[8];                 /* 'L': native EOL for translation */
    int      eol_len;
    bool     close_failed;
    int      sock, listen_sock;      /* fn_netio handles, -1 if none */
    bool     server;
    uint8_t *rx;                     /* receiveBuffer: translated bytes not yet read */
    int      rx_len, rx_cap;
    uint8_t *body;                   /* HTTP: the whole response body */
    size_t   body_len, body_pos;
    /* Telnet */
    char     ttype[32];
    int      cols, rows;
    int      tn_state;
    uint8_t  tn_cmd, tn_opt;
    uint8_t  tn_sb[64];
    int      tn_sb_len;
    uint8_t  tn_him[256 / 8], tn_us[256 / 8];   /* options agreed on, each way */
    uint64_t read_ack;               /* cycle of the last STATUS (PROCEED timing) */
    char     prefix[FN_PATH_LEN];
    char     url[FN_PATH_LEN];
} fn_net_t;

typedef struct {
    bool     attached;               /* on the SIO cable (the J204 <-> FN_J1 harness is made) */

    /* SIO UART at 19,200 baud */
    uint8_t  tx_level;
    int      tx_delay, tx_bits, tx_timer, tx_pos, tx_len;
    uint16_t tx_shift;
    uint8_t  tx_buf[1200];
    uint16_t tx_pre[1200];           /* idle cycles before each byte */
    uint8_t  rx_prev;
    int      rx_bits, rx_timer;
    uint16_t rx_shift;
    uint8_t  cmd_prev;
    int      state, after_tx;
    uint8_t  cmd_buf[5];
    int      cmd_len;
    uint8_t  rx_buf[1200];
    int      rx_expected, rx_len;
    int      wait;                   /* cycles left in a timed wait */

    /* Commands that touch the network run on a worker thread, so the computer keeps running (and
     * drawing) while the ESP waits on the network. The module ACKs on time by itself and sends
     * COMPLETE when the work is done. Calls from the UI that arrive meanwhile are queued. */
    int      job;                    /* 0 none, 1 running, 2 done (set by the worker) */
    uint8_t  job_kind;               /* 1 command frame, 2 data frame */
    bool     ack_sent;
    int      ack_wait, ack_pre, ack_bits, ack_timer;
    uint16_t ack_shift;
    int      npend;
    struct { int op, slot; char path[256]; uint8_t *data; size_t len; } pend[4];

    /* Firmware state */
    char        hosts[FN_HOSTS][FN_HOSTNAME_LEN];
    char        prefix[FN_HOSTS][FN_PATH_LEN];
    bool        host_mounted[FN_HOSTS];
    struct fn_tnfs *tnfs[FN_HOSTS];
    fn_slot_t   slots[FN_SLOTS];
    fn_media_t  media[FN_SLOTS];
    bool        boot_config;
    uint8_t     boot_mode;

    /* Open directory */
    int          dir_host;
    fn_dirent_t *dir;
    int          dir_count, dir_pos;
    bool         dir_open;

    /* Network devices N1-N8 */
    fn_net_t    net[8];
    uint64_t    cycles;              /* PHI2 cycles since power-on (the ESP's clock) */
    uint8_t     proceed_level;       /* IO22: 0 = PROCEED asserted */

    /* App key opened with $DC (AppKeyMixin) */
    bool        appkey_open;
    uint16_t    appkey_creator;
    uint8_t     appkey_app, appkey_key, appkey_mode;
    int         appkey_wlen;

    /* Telemetry for the UI */
    uint8_t  last_dev, last_cmd;
    int      busy_led;
    char     status[200];
    char     sd_root[1024];          /* folder served as the "SD" host ("" = no card) */
} fujinet_t;

void fujinet_init(fujinet_t *f);
void fujinet_free(fujinet_t *f);
/* ESP32 power-on: default hosts, empty slots, the CONFIG image on D1. */
void fujinet_power_on(fujinet_t *f);
/* Plug onto the SIO bus or take it off. */
void fujinet_set_attached(fujinet_t *f, bool on);
/* Boot a fetched image (ATR or XEX) from a slot instead of CONFIG; takes ownership of data. */
bool fujinet_boot_image(fujinet_t *f, int slot, const char *path, uint8_t *data, size_t len);
/* Advance one PHI2 cycle from the module's COMMAND and DATA OUT inputs; true when tx_level changes. */
bool fujinet_phi2_tick(fujinet_t *f, int cmd_pin, int data_out_pin);
/* While unplugged (no ticks): collect a finished network request and run the queued calls. */
void fujinet_poll(fujinet_t *f);

#endif
