/* fujinet.h - FujiNet (FN32ROV 1.7.1) on the Atari SIO bus.
 *
 * The board's buffers, regulator and power switch are on the bench netlist; the ESP32-WROVER
 * module is this behavioral model of the FujiNet firmware's Atari SIO side, following
 * FujiNetWIFI/fujinet-firmware (lib/bus/sio, lib/device/sio, lib/device/fujiDevice): the Fuji
 * device ($70), the eight disk slots ($31-$38) and the CONFIG boot disk. Hosts are TNFS servers
 * reached over UDP, or a local folder for the host named "SD". Network devices N1-N8, the clock,
 * printer and modem are not modeled and stay silent. */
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
/* Advance one PHI2 cycle from the module's COMMAND and DATA OUT inputs; true when tx_level changes. */
bool fujinet_phi2_tick(fujinet_t *f, int cmd_pin, int data_out_pin);

#endif
