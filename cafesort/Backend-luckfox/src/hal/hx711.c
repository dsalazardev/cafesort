#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "hal/hx711.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int64_t now_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void sleep_us(long us)
{
    struct timespec ts;
    ts.tv_sec = us / 1000000;
    ts.tv_nsec = (us % 1000000) * 1000;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
        /* Reintentar. */
    }
}

static void busy_wait_us(long us)
{
    struct timespec start;
    struct timespec now;
    int64_t deadline;

    if (us <= 0) {
        return;
    }
    clock_gettime(CLOCK_MONOTONIC, &start);
    deadline = (int64_t)start.tv_sec * 1000000000LL + start.tv_nsec +
               (int64_t)us * 1000LL;
    do {
        clock_gettime(CLOCK_MONOTONIC, &now);
    } while ((int64_t)now.tv_sec * 1000000000LL + now.tv_nsec < deadline);
}

int cafesort_hx711_open(cafesort_hx711_t *hx, int dt_pin, int sck_pin)
{
    if (hx == NULL || dt_pin == sck_pin) {
        return -1;
    }
    memset(hx, 0, sizeof(*hx));
    if (cafesort_gpio_open(&hx->dt, dt_pin, 0) != CAFESORT_GPIO_OK) {
        return -1;
    }
    if (cafesort_gpio_open(&hx->sck, sck_pin, 1) != CAFESORT_GPIO_OK) {
        cafesort_gpio_close(&hx->dt);
        return -1;
    }
    (void)cafesort_gpio_write(&hx->sck, 0);
    hx->ready = 1;
    return 0;
}

int cafesort_hx711_read_raw(cafesort_hx711_t *hx, int32_t *raw)
{
    uint32_t value = 0;
    int64_t deadline;

    if (hx == NULL || !hx->ready || raw == NULL) {
        return -1;
    }
    deadline = now_ns() + 2000000000LL;
    for (;;) {
        int dt = cafesort_gpio_read(&hx->dt);
        if (dt < 0) {
            return -1;
        }
        if (dt == 0) {
            break;
        }
        if (now_ns() >= deadline) {
            return -1;
        }
        sleep_us(1000);
    }
    for (int i = 0; i < 24; i++) {
        (void)cafesort_gpio_write(&hx->sck, 1);
        busy_wait_us(1);
        int bit = cafesort_gpio_read(&hx->dt);
        (void)cafesort_gpio_write(&hx->sck, 0);
        if (bit < 0) {
            return -1;
        }
        value = (value << 1) | (uint32_t)bit;
        busy_wait_us(1);
    }
    (void)cafesort_gpio_write(&hx->sck, 1);
    busy_wait_us(1);
    (void)cafesort_gpio_write(&hx->sck, 0);
    if (value & 0x800000U) {
        value |= 0xFF000000U;
    }
    *raw = (int32_t)value;
    return 0;
}

static int compare_int32(const void *a, const void *b)
{
    int32_t x = *(const int32_t *)a;
    int32_t y = *(const int32_t *)b;
    return (x > y) - (x < y);
}

double cafesort_hx711_read_median(cafesort_hx711_t *hx, int samples)
{
    int32_t values[64];
    int count = 0;
    int attempts = 0;

    if (samples > 64) {
        samples = 64;
    }
    while (count < samples && attempts < samples * 5) {
        int32_t raw;
        attempts++;
        if (cafesort_hx711_read_raw(hx, &raw) == 0) {
            if (raw == -1 || raw == 0x7FFFFF) {
                continue;
            }
            values[count++] = raw;
        }
        sleep_us(120000);
    }
    if (count == 0) {
        return NAN;
    }
    qsort(values, (size_t)count, sizeof(values[0]), compare_int32);
    if (count % 2 == 1) {
        return (double)values[count / 2];
    }
    return ((double)values[count / 2 - 1] + (double)values[count / 2]) / 2.0;
}

int cafesort_hx711_load_cal(cafesort_hx711_t *hx, const char *path)
{
    FILE *file;
    long offset;
    double scale;

    if (hx == NULL || path == NULL) {
        return -1;
    }
    file = fopen(path, "r");
    if (file == NULL) {
        return -1;
    }
    if (fscanf(file, "%ld %lf", &offset, &scale) != 2 || scale == 0.0) {
        fclose(file);
        return -1;
    }
    fclose(file);
    hx->offset = (int32_t)offset;
    hx->scale_counts_per_g = scale;
    hx->calibrated = 1;
    return 0;
}

int cafesort_hx711_save_cal(cafesort_hx711_t *hx, const char *path)
{
    FILE *file;

    if (hx == NULL || path == NULL) {
        return -1;
    }
    file = fopen(path, "w");
    if (file == NULL) {
        return -1;
    }
    fprintf(file, "%ld %.9f\n", (long)hx->offset, hx->scale_counts_per_g);
    fclose(file);
    return 0;
}

int cafesort_hx711_tare(cafesort_hx711_t *hx, const char *path)
{
    double median;

    if (hx == NULL || !hx->ready) {
        return -1;
    }
    median = cafesort_hx711_read_median(hx, 15);
    if (isnan(median)) {
        return -1;
    }
    hx->offset = (int32_t)llround(median);
    if (path != NULL) {
        (void)cafesort_hx711_save_cal(hx, path);
    }
    return 0;
}

int cafesort_hx711_calibrate(cafesort_hx711_t *hx, double grams,
                             const char *path)
{
    double median;

    if (hx == NULL || !hx->ready || grams <= 0.0) {
        return -1;
    }
    median = cafesort_hx711_read_median(hx, 15);
    if (isnan(median)) {
        return -1;
    }
    hx->scale_counts_per_g = (median - (double)hx->offset) / grams;
    if (hx->scale_counts_per_g == 0.0) {
        return -1;
    }
    hx->calibrated = 1;
    if (path != NULL) {
        (void)cafesort_hx711_save_cal(hx, path);
    }
    return 0;
}

double cafesort_hx711_weight(cafesort_hx711_t *hx, int32_t raw)
{
    if (hx == NULL || !hx->ready || !hx->calibrated ||
        hx->scale_counts_per_g == 0.0) {
        return NAN;
    }
    return ((double)raw - (double)hx->offset) / hx->scale_counts_per_g;
}

void cafesort_hx711_close(cafesort_hx711_t *hx)
{
    if (hx == NULL) {
        return;
    }
    cafesort_gpio_close(&hx->dt);
    cafesort_gpio_close(&hx->sck);
    memset(hx, 0, sizeof(*hx));
}
