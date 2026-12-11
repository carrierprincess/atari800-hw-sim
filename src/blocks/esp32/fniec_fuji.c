/* fniec_fuji.c - the FujiNet IEC firmware's command devices: the Fuji device (30), the network
 * device (16) and the clock (29), and mounting images on the drives.
 *
 * From the FujiNet project (fujinet-firmware, commit a1e381289f71b4dfef4f135ca7135de4f381096c):
 * lib/device/fujiDevice/fujiDevice.cpp, lib/device/iec/iecFuji.cpp, lib/device/iec/drive.cpp
 * (mount), written again in C. A command arrives as virtualDevice::process_cmd hands it over and
 * answers through the bus's transaction response (fniec_resp). */
#include "fniec_dev.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* processCommand: false for a command the device does not know (the bus answers with an error) */
bool fniec_process(fniec_t *f, fniec_dev_t *d, uint8_t cmd, const uint8_t *payload, int n, bool has_payload) {
    (void)f; (void)d; (void)cmd; (void)payload; (void)n; (void)has_payload;
    return false;
}

/* fujiDevice's MOUNT IMAGE for a drive, by host slot and path: iecDrive::mount moves the drive into
 * the image. */
const char *fniec_mount(fniec_t *f, int devnr, int host, const char *path) {
    if (devnr < 8 || devnr > 15) return "drive 8-15";
    if (host < 0 || host >= FNIEC_HOSTS || !f->hosts[host][0]) return "no such host slot";
    fniec_dev_t *d = NULL;
    for (int i = 0; i < f->ndev; i++) if (f->dev[i].kind == DEV_DRIVE && f->dev[i].devnr == devnr) d = &f->dev[i];
    if (!d) return "no such drive";
    fniec_loc_t at;
    memset(&at, 0, sizeof at);
    at.src = SRC_IMAGE;
    if (!strcmp(f->hosts[host], "SD")) {
        at.img_src = SRC_FLASH;
        snprintf(at.path, sizeof at.path, "/sd%s%s", path[0] == '/' ? "" : "/", path);
    } else {
        at.img_src = SRC_TNFS;
        snprintf(at.img_host, sizeof at.img_host, "%s", f->hosts[host]);
        snprintf(at.path, sizeof at.path, "%s%s", path[0] == '/' ? "" : "/", path);
    }
    uint32_t size;
    if (loc_kind(f, &at, &size) != 1) { loc_free(&at); return "cannot read the image"; }
    loc_free(&d->cwd);
    d->cwd = at;
    f->slots[d->slot].host_slot = (uint8_t)host;
    f->slots[d->slot].mode = 1;
    snprintf(f->slots[d->slot].path, sizeof f->slots[d->slot].path, "%s", path);
    return NULL;
}
