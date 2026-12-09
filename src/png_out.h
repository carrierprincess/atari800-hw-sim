/* png_out.h - standalone uncompressed-deflate PNG writer. */
#ifndef PNG_OUT_H
#define PNG_OUT_H

#include <stdint.h>
#include <stdbool.h>

bool png_write_rgba(const char *path, const uint32_t *pixels, int w, int h);

#endif
