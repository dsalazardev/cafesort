#ifndef CAFESORT_JPEG_DECODE_H
#define CAFESORT_JPEG_DECODE_H

#include <stddef.h>
#include <stdint.h>

/* Decode a JPEG into RGB 640x640; out must hold 640*640*3 bytes. */
int jpeg_decode_rgb(const uint8_t *jpeg, size_t jpeg_len,
                    uint8_t *out, size_t out_cap);

#endif
