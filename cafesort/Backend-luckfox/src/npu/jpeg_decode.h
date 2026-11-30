#ifndef CAFESORT_JPEG_DECODE_H
#define CAFESORT_JPEG_DECODE_H

#include <stddef.h>
#include <stdint.h>

/* Decode a JPEG into RGB 640x640; out must hold 640*640*3 bytes. */
int jpeg_decode_rgb(const uint8_t *jpeg, size_t jpeg_len,
                    uint8_t *out, size_t out_cap);

/* Peak and current use of the static stb_image arena. */
size_t jpeg_decode_arena_peak(void);
void jpeg_decode_arena_reset_stats(void);

#endif
