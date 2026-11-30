#include "npu/jpeg_decode.h"
#include "util/buffers.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

static uint8_t g_jpeg[CAFESORT_JPEG_MAX];
static uint8_t g_rgb[CAFESORT_RGB_BYTES];

static double now_ms(void)
{
#ifdef _WIN32
    LARGE_INTEGER freq;
    LARGE_INTEGER counter;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart * 1000.0 / (double)freq.QuadPart;
#else
    return 0.0;
#endif
}

static int read_file(const char *path, uint8_t *buf, size_t cap, size_t *size)
{
    FILE *f;
    long len;
    if (path == NULL || buf == NULL || size == NULL) return -1;
    f = fopen(path, "rb");
    if (f == NULL) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    len = ftell(f);
    if (len <= 0 || (size_t)len > cap || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return -1;
    }
    if (fread(buf, 1, (size_t)len, f) != (size_t)len) {
        fclose(f);
        return -1;
    }
    fclose(f);
    *size = (size_t)len;
    return 0;
}

int test_jpeg(const char *valid_path, const char *wrong_path)
{
    size_t len = 0;
    double t0;
    double t1;
    double ms;
    uint8_t corrupt[64];

    if (valid_path == NULL || wrong_path == NULL) {
        fprintf(stderr, "test_jpeg: faltan rutas de fixture\n");
        return 1;
    }

    if (read_file(valid_path, g_jpeg, sizeof(g_jpeg), &len) != 0) {
        fprintf(stderr, "test_jpeg: no pude leer fixture\n");
        return 1;
    }
    t0 = now_ms();
    if (jpeg_decode_rgb(g_jpeg, len, g_rgb, sizeof(g_rgb)) != 0) {
        fprintf(stderr, "test_jpeg: fixture valido fallo\n");
        return 1;
    }
    t1 = now_ms();
    ms = t1 - t0;
    printf("test_jpeg: 640x640 RGB OK, decode_cpu_ms=%.2f\n", ms);

    jpeg_decode_arena_reset_stats();
    for (int i = 0; i < 1000; i++) {
        if (jpeg_decode_rgb(g_jpeg, len, g_rgb, sizeof(g_rgb)) != 0) {
            fprintf(stderr, "test_jpeg: decode %d del lazo fallo\n", i);
            return 1;
        }
    }
    {
        size_t peak = jpeg_decode_arena_peak();
        if (peak == 0 || peak > (4u * 1024u * 1024u)) {
            fprintf(stderr, "test_jpeg: arena peak fuera de rango: %zu\n", peak);
            return 1;
        }
        printf("test_jpeg: 1000 decodes, arena_peak=%zu B\n", peak);
    }

    memset(corrupt, 0xFF, sizeof(corrupt));
    if (jpeg_decode_rgb(corrupt, sizeof(corrupt), g_rgb, sizeof(g_rgb)) == 0) {
        fprintf(stderr, "test_jpeg: JPEG corrupto no fue rechazado\n");
        return 1;
    }

    if (read_file(wrong_path, g_jpeg, sizeof(g_jpeg), &len) != 0) {
        fprintf(stderr, "test_jpeg: no pude leer fixture de tamano incorrecto\n");
        return 1;
    }
    if (jpeg_decode_rgb(g_jpeg, len, g_rgb, sizeof(g_rgb)) == 0) {
        fprintf(stderr, "test_jpeg: JPEG 320x320 no fue rechazado\n");
        return 1;
    }

    printf("test_jpeg: corrupto y tamano incorrecto rechazados\n");
    return 0;
}
