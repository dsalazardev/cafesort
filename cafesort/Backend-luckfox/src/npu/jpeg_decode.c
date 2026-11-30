#include "npu/jpeg_decode.h"
#include "util/buffers.h"
#include "util/log.h"

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define JPEG_ARENA_BYTES (4u * 1024u * 1024u)

typedef struct {
    size_t size;
    size_t pad;
} arena_header_t;

static _Alignas(16) uint8_t g_arena[JPEG_ARENA_BYTES];
static size_t g_arena_used;
static size_t g_arena_peak;

static size_t align_up(size_t size)
{
    return (size + 15u) & ~(size_t)15u;
}

static void *arena_alloc(size_t size)
{
    arena_header_t *header;
    size_t total;
    size_t aligned;

    if (size == 0) {
        size = 1;
    }
    total = sizeof(*header) + size;
    aligned = align_up(total);
    if (aligned < total || aligned > JPEG_ARENA_BYTES ||
        g_arena_used > JPEG_ARENA_BYTES - aligned) {
        return NULL;
    }
    header = (arena_header_t *)(void *)(g_arena + g_arena_used);
    header->size = size;
    g_arena_used += aligned;
    if (g_arena_used > g_arena_peak) {
        g_arena_peak = g_arena_used;
    }
    return (void *)(g_arena + g_arena_used - aligned + sizeof(*header));
}

static void *arena_realloc(void *ptr, size_t size) __attribute__((unused));

static void *arena_realloc(void *ptr, size_t size)
{
    arena_header_t *header;
    void *next;
    size_t copy_size;

    if (ptr == NULL) {
        return arena_alloc(size);
    }
    header = (arena_header_t *)(void *)((uint8_t *)ptr - sizeof(*header));
    next = arena_alloc(size);
    if (next == NULL) {
        return NULL;
    }
    copy_size = header->size < size ? header->size : size;
    memcpy(next, ptr, copy_size);
    return next;
}

static void arena_free(void *ptr)
{
    (void)ptr;
}

static void arena_reset(void)
{
    g_arena_used = 0;
}

#define STBI_MALLOC(sz) arena_alloc(sz)
#define STBI_REALLOC(p, newsz) arena_realloc((p), (newsz))
#define STBI_FREE(p) arena_free(p)
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_JPEG
#define STBI_NO_THREAD_LOCALS
#include "stb_image.h"

size_t jpeg_decode_arena_peak(void)
{
    return g_arena_peak;
}

void jpeg_decode_arena_reset_stats(void)
{
    g_arena_peak = g_arena_used;
}

int jpeg_decode_rgb(const uint8_t *jpeg, size_t jpeg_len,
                    uint8_t *out, size_t out_cap)
{
    int w = 0;
    int h = 0;
    int channels = 0;
    int result = -1;
    unsigned char *decoded = NULL;

    if (jpeg == NULL || out == NULL || jpeg_len == 0 ||
        jpeg_len > (size_t)INT_MAX || out_cap < CAFESORT_RGB_BYTES) {
        log_error("jpeg: parametros invalidos o buffer insuficiente");
        return -1;
    }

    decoded = stbi_load_from_memory(jpeg, (int)jpeg_len, &w, &h, &channels, 3);
    if (decoded == NULL) {
        log_error("jpeg: stb_image no pudo decodificar: %s", stbi_failure_reason());
        goto out;
    }
    if (w != CAFESORT_INPUT_W || h != CAFESORT_INPUT_H || channels != 3) {
        log_error("jpeg: se esperaba 640x640 RGB, se obtuvo %dx%d/%d canales",
                  w, h, channels);
        goto out;
    }

    memcpy(out, decoded, CAFESORT_RGB_BYTES);
    result = 0;

out:
    if (decoded != NULL) {
        stbi_image_free(decoded);
    }
    arena_reset();
    return result;
}
