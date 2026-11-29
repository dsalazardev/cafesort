#include "npu/jpeg_decode.h"
#include "util/buffers.h"
#include "util/log.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_JPEG
#define STBI_NO_THREAD_LOCALS
#include "stb_image.h"

int jpeg_decode_rgb(const uint8_t *jpeg, size_t jpeg_len,
                    uint8_t *out, size_t out_cap)
{
    int w = 0;
    int h = 0;
    int channels = 0;
    unsigned char *decoded;

    if (jpeg == NULL || out == NULL || jpeg_len == 0 ||
        jpeg_len > (size_t)INT_MAX || out_cap < CAFESORT_RGB_BYTES) {
        log_error("jpeg: parametros invalidos o buffer insuficiente");
        return -1;
    }

    decoded = stbi_load_from_memory(jpeg, (int)jpeg_len, &w, &h, &channels, 3);
    if (decoded == NULL) {
        log_error("jpeg: stb_image no pudo decodificar: %s", stbi_failure_reason());
        return -1;
    }

    if (w != CAFESORT_INPUT_W || h != CAFESORT_INPUT_H || channels != 3) {
        log_error("jpeg: se esperaba 640x640 RGB, se obtuvo %dx%d/%d canales",
                  w, h, channels);
        stbi_image_free(decoded);
        return -1;
    }

    memcpy(out, decoded, CAFESORT_RGB_BYTES);
    stbi_image_free(decoded);
    return 0;
}
