/* esp32.h - the FujiNet (FN32ROV 1.7.1) on the Atari SIO bus.
 *
 * The board's buffers, regulator and power switch are in the block's own net simulation
 * (fujinet.c); the ESP32-WROVER module is this behavioral model of the FujiNet firmware's Atari SIO side, following
 * FujiNetWIFI/fujinet-firmware (lib/bus/sio, lib/device/sio, lib/device/fujiDevice): the Fuji
 * device ($70), the eight disk slots ($31-$38) and the CONFIG boot disk. Hosts are TNFS servers
 * reached over UDP, or a local folder for the host named "SD". The network devices N1-N8
 * (lib/device/NDevice) speak TCP, TELNET and HTTP(S) GET through the host's sockets, and N1
 * drives PROCEED. NetStream (Fuji command $F0, lib/device/sio/netstream.cpp) pipes the serial
 * lines to a TCP socket while MOTOR is asserted. The clock, printer and modem are not modeled
 * and stay silent. */
#ifndef FUJINET_H
#define FUJINET_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <pthread.h>
#include "a850.h"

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
    bool     attached;               /* the SIO plug is in a jack */

    /* SIO UART (19,200 baud or the high speed: see bit_cycles) */
    uint8_t  tx_level;
    int      tx_delay, tx_bits, tx_timer, tx_pos, tx_len;
    uint16_t tx_shift;
    uint8_t  tx_buf[1400];           /* room for the 850 handler's 1,281 bytes and the framing */
    uint16_t tx_pre[1400];           /* idle cycles before each byte */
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

    /* Each module has its own worker thread (two FujiNets on one bench must not share one). */
    pthread_t       job_thread;
    pthread_mutex_t job_mx;
    pthread_cond_t  job_cv;
    bool            job_thread_up, job_queued, job_quit;

    uint32_t frame_errors;   /* bytes received with a low stop bit (kept, as the UART does) */

    /* SIO speed (sio.cpp): the UART runs at 19,200 baud or at the high speed the HSIO index
     * gives; $3F on a disk or network unit answers the index and then switches, and every second
     * command frame with a bad checksum switches too, which is how the computer and the FujiNet
     * find each other again after one of them changes speed. */
    int      hsio_config;    /* the hsioindex setting in the module's flash: -1 (off) or 0..10, 16 */
    int      hsio_index;     /* in use: -1 or an index */
    int      baud_high;      /* the high speed's baud rate (19,200 with HSIO off) */
    bool     high_speed;     /* the UART is at baud_high */
    int      bit_cycles;     /* the UART's bit time, in Atari machine cycles */
    int      bad_frames;     /* command frames with a bad checksum (never reset on the ESP32) */
    bool     toggle_after_tx;/* switch speed once the reply has gone out */
    bool     apetime;        /* the enable_apetime setting: the clock answers as device $45 */
    char     timezone[64];   /* the general timezone setting (POSIX TZ; empty means UTC) */
    char     alt_timezone[64];

    /* The 850 interface, R: (lib/device/sio/modem.cpp): its polls and the R: handler upload.
     * The relocator and handler are files in the module's flash (850relocator.bin,
     * 850handler.bin, Altirra's code as FujiNet ships it); flash_dir is that flash. */
    char     flash_dir[512];
    bool     modem_enabled;  /* the modem_enabled setting (on by default) */
    bool     config_enabled; /* the config_enabled setting: off, D1 has no CONFIG disk (on by default) */
    a850_t   a850;           /* the 850 protocol (src/a850.c) with FujiNet's quirks; R1: is the modem */
    bool     auto_answer;

    /* The modem behind R: (modem.cpp): AT command mode, a TCP client or one listening socket,
     * telnet, and concurrent mode ('X'), where the SIO UART carries the serial stream at the
     * modem's rate until COMMAND is asserted again. */
    struct {
        bool     active;             /* modemActive: concurrent mode */
        bool     cmd_mode, cmd_atascii, cmd_output, numeric, echo, crx, use_telnet, do_echo;
        bool     answered, answer_hack;
        char     cmd[260];
        int      cmd_len;
        char     term[16];           /* telnet terminal type */
        int      client, listen_h;   /* netio handles, -1 for none */
        int      rx_left;            /* bytes fnTcpClient kept after stop() (it clears them on the next call) */
        int      listen_port;
        int      plus_count;
        uint64_t plus_time, answer_timer, last_ring;   /* in machine cycles; 0 = none */
        int      ring_count;
        uint32_t answer_delay_ms;    /* modem_connect_delay_ms (2000) */
        /* telnet (libtelnet with modem.cpp's option table) */
        int      tn_state;
        uint8_t  tn_verb, tn_sb[64];
        int      tn_sb_len;
        uint8_t  tn_us[32], tn_him[32];   /* option bits: enabled here / there */
        /* the UART in concurrent mode */
        uint8_t  in[512];            /* computer -> modem, waiting for the service loop */
        int      in_len;
        uint8_t  out[4096];          /* modem -> computer */
        int      out_head, out_tail, out_count;
        int      rx_bits, rx_timer, tx_bits, tx_timer;
        uint16_t rx_shift, tx_shift;
        uint8_t  rx_prev;
        uint64_t next_service;
        /* a dial in progress on its own thread (the ESP's loop is blocked meanwhile) */
        int      dial_state;         /* 0 none, 1 dialing, 2 done */
        int      dial_handle;
        char     dial_host[256];
        int      dial_port;
        bool     dial_get;           /* ATGET: send the HTTP request once connected */
        char     dial_path[256];
        /* the phonebook kept in the module's flash */
        struct { char num[13], host[128], port[8]; } pb[16];
        /* when an SIO 'W' carries the command, output that ignores cmd_output goes out here */
        uint8_t  side[64];
        int      side_len;
        bool     in_write;
        bool     go_active;          /* 'X': concurrent mode once the reply is out */
        uint64_t stall_until;        /* the ESP's loop sits in a delay (the 5551234 dial) */
        pthread_t dial_thread;
    } mdm;
    /* NetStream (sioNetStream): the serial lines piped to a socket while MOTOR is asserted */
    struct {
        bool     active;             /* netstreamActive */
        bool     arm;                /* enabled; active once the COMPLETE has gone out */
        bool     tcp, reg;           /* flags bit 0 (TCP), bit 1 (REGISTER) */
        char     host[64];
        int      port, baud, bit_cycles;
        int      sock;               /* fn_netio handle, -1 if none */
        /* computer -> network: bytes batched, flushed 3 ms after the first */
        uint8_t  out[2048];
        int      out_len;
        uint64_t out_start;
        /* network -> computer: lossless ring, paced out at the stream baud */
        uint8_t  ring[2048];
        int      head, tail, count;
        uint64_t next_poll;
        /* the stream's own UART on DATA OUT / DATA IN */
        int      rx_bits, rx_timer;
        uint16_t rx_shift;
        uint8_t  rx_prev;
        int      tx_bits, tx_timer;
        uint16_t tx_shift;
        uint64_t bytes_out, bytes_in;
    } ns;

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
/* The hsioindex setting (-1 for off, 0..10 or 16); takes effect at the next power-on, as the
 * firmware reads it at boot. False for an index the firmware refuses. */
bool fujinet_set_hsio_config(fujinet_t *f, int index);
/* Plug onto the SIO bus or take it off. */
void fujinet_set_attached(fujinet_t *f, bool on);
/* Boot a fetched image (ATR or XEX) from a slot instead of CONFIG; takes ownership of data. */
bool fujinet_boot_image(fujinet_t *f, int slot, const char *path, uint8_t *data, size_t len);
/* Advance one PHI2 cycle from the module's COMMAND, DATA OUT and MOTOR (IO36) inputs; true when
 * tx_level changes. */
bool fujinet_phi2_tick(fujinet_t *f, int cmd_pin, int data_out_pin, int motor_pin);
/* While unplugged (no ticks): collect a finished network request and run the queued calls. */
void fujinet_poll(fujinet_t *f);

#endif
