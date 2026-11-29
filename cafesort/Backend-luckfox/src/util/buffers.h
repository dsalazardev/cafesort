#ifndef CAFESORT_BUFFERS_H
#define CAFESORT_BUFFERS_H

#include <stddef.h>

#define CAFESORT_INPUT_W 640
#define CAFESORT_INPUT_H 640
#define CAFESORT_INPUT_C 3
#define CAFESORT_JPEG_MAX (512u * 1024u)
#define CAFESORT_RGB_BYTES ((size_t)CAFESORT_INPUT_W * CAFESORT_INPUT_H * CAFESORT_INPUT_C)
#define CAFESORT_MAX_DETECTIONS 32

extern const size_t cafesort_rgb_bytes;

#endif
