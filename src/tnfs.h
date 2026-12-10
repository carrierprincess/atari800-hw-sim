/* tnfs.h - TNFS client over UDP (port 16384), as the FujiNet firmware's lib/TNFSlib uses it:
 * protocol 1.2 MOUNT, OPENDIRX/READDIRX listings, STAT, OPEN/READ/WRITE/LSEEK/CLOSE.
 * Calls block; each request is retried up to 8 times with a 2 s reply timeout.
 * The browser build has no UDP and goes through the site's read-only relay instead. */
#ifndef TNFS_H
#define TNFS_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define TNFS_OK       0x00
#define TNFS_ENOENT   0x02
#define TNFS_EIO      0x03
#define TNFS_EOF      0x21
#define TNFS_ENET     0xFE   /* no reply / socket error (local code) */

typedef struct fn_tnfs fn_tnfs_t;

typedef struct {
    char     name[256];
    uint32_t size, mtime;
    bool     is_dir;
} tnfs_entry_t;

/* Mount the server's root. Returns NULL and fills err on failure. */
fn_tnfs_t *tnfs_mount(const char *host, char *err, int errlen);
void       tnfs_umount(fn_tnfs_t *t);

/* List a directory (server-sorted, directories first). pattern may be "" for all files.
 * Returns the entry count or -1; *out is malloc'd. */
int tnfs_list(fn_tnfs_t *t, const char *path, const char *pattern, tnfs_entry_t **out);

/* Read a whole file into a malloc'd buffer (at most max bytes). Returns 0 or a TNFS code. */
int tnfs_read_file(fn_tnfs_t *t, const char *path, size_t max, uint8_t **data, size_t *len);

/* False in the browser build, whose relay is read-only. */
bool tnfs_writable(void);

/* Open for read/write and keep the handle (for sector write-through). Returns fd or -1. */
int tnfs_open_rw(fn_tnfs_t *t, const char *path);
int tnfs_pwrite(fn_tnfs_t *t, int fd, uint32_t off, const uint8_t *buf, int len);
void tnfs_close(fn_tnfs_t *t, int fd);

/* Create a file of the given bytes (NEW_DISK). Fails if it exists. Returns 0 or a TNFS code. */
int tnfs_create_file(fn_tnfs_t *t, const char *path, const uint8_t *buf, size_t len);

#endif
