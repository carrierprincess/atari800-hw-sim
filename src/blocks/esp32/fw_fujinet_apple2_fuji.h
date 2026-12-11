/* fw_fujinet_apple2_fuji.h - THE_FUJI, the FujiNet firmware's own SmartPort device on the Apple
 * II: its host slots, its ten disk slots (eight SmartPort disks, then the two Disk II drives),
 * directory listings, mounting images from a host, and the boot disk.
 *
 * From the FujiNet project (FujiNetWIFI/fujinet-firmware/lib/device/fujiDevice/fujiDevice.cpp,
 * lib/device/iwm/iwmFuji.cpp, lib/fuji/fujiHost.cpp, fujiDisk.cpp, lib/FileSystem/fnDirCache.cpp,
 * fnFsSD.cpp, lib/config/fnc_load.cpp, lib/media/apple/mediaType.cpp, commit a1e3812),
 * translated to C.
 *
 * The SD card is the module's "sd" folder and the flash file system its "flash" folder. Hosts
 * come from fnconfig.ini ([HostN] name=), read from the SD card if it has one and from the flash
 * otherwise, as fnConfig::load does; a host named SD is the SD card, any other name a TNFS
 * server reached through the bench's host network (tnfs.h). The WiFi is the bench's host network:
 * always enabled and connected. */
#ifndef BLOCKS_ESP32_FW_FUJINET_APPLE2_FUJI_H
#define BLOCKS_ESP32_FW_FUJINET_APPLE2_FUJI_H

#include <stdbool.h>
#include <stdint.h>

#include "tnfs.h"

#define FA2_HOSTS           8           /* MAX_HOSTS */
#define FA2_SLOTS           10          /* MAX_A2DISK_DEVICES: MAX_SPDISK_DEVICES + MAX_DISK2_DEVICES */
#define FA2_SP_SLOTS        8
#define FA2_HOSTNAME_LEN    32          /* MAX_HOSTNAME_LEN */
#define FA2_FILENAME_LEN    256         /* MAX_FILENAME_LEN */
#define FA2_PREFIX_LEN      256         /* MAX_HOST_PREFIX_LEN */
#define FA2_NO_HOST         0xFF        /* INVALID_HOST_SLOT */

enum { FA2_SRC_NONE, FA2_SRC_SD, FA2_SRC_FLASH, FA2_SRC_TNFS };

/* Where an image is: a file on the SD card or the flash, or on a TNFS server. */
typedef struct {
    int         kind;                   /* FA2_SRC_* */
    char        root[512];              /* the SD card's or the flash's folder */
    fn_tnfs_t  *tnfs;                   /* the host's TNFS mount */
    char        path[FA2_FILENAME_LEN + FA2_PREFIX_LEN];
} fa2_src_t;

/* The whole file, read into a malloc'd buffer of at most max bytes; NULL or why not. */
const char *fa2_src_load(const fa2_src_t *s, size_t max, uint8_t **data, size_t *len);
/* Put bytes [off, off + len) of the file back where it came from. */
bool fa2_src_write(const fa2_src_t *s, const uint8_t *data, size_t off, size_t len);

/* fujiHost */
typedef struct {
    char       name[FA2_HOSTNAME_LEN];
    char       prefix[FA2_PREFIX_LEN];
    fn_tnfs_t *tnfs;                    /* a TNFS server's mount */
    bool       local;                   /* HOSTTYPE_LOCAL: the SD card */
    bool       mounted;                 /* fujiDevice::hostMounted */
} fa2_host_t;

/* fujiDisk */
typedef struct {
    uint8_t host_slot;
    uint8_t access_mode;
    char    filename[FA2_FILENAME_LEN];
} fa2_slot_t;

typedef struct {
    char     name[256];
    bool     is_dir;
    uint32_t size;
    int64_t  mtime;
} fa2_dirent_t;

/* The Disk II drives belong to the firmware's iwmDisk2 code: THE_FUJI mounts and unmounts them
 * through these. */
typedef struct {
    void       *ctx;
    const char *(*mount)(void *ctx, int drive, const fa2_src_t *src, bool writable);
    void        (*unmount)(void *ctx, int drive);
    bool        (*mounted)(void *ctx, int drive);
} fa2_disk2_ops_t;

typedef struct {
    const char     *sd, *flash;         /* the module's folders (the firmware's own copies) */
    fa2_host_t      hosts[FA2_HOSTS];
    fa2_slot_t      slots[FA2_SLOTS];
    char            devicename[64];     /* [General] devicename, the network host name */
    bool            boot_config;
    int             open_dir_host;      /* _current_open_directory_slot, -1 none */
    fa2_dirent_t   *dir;
    int             ndir, dir_pos;
    fa2_disk2_ops_t disk2;
} fa2_fuji_t;

#endif
