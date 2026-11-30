#ifndef CAFESORT_HX711_H
#define CAFESORT_HX711_H

#include "hal/gpio.h"

#include <stdint.h>

typedef struct {
    cafesort_gpio_t dt;
    cafesort_gpio_t sck;
    int32_t offset;
    double scale_counts_per_g;
    int calibrated;
    int ready;
} cafesort_hx711_t;

int cafesort_hx711_open(cafesort_hx711_t *hx, int dt_pin, int sck_pin);
int cafesort_hx711_read_raw(cafesort_hx711_t *hx, int32_t *raw);
double cafesort_hx711_read_median(cafesort_hx711_t *hx, int samples);
int cafesort_hx711_load_cal(cafesort_hx711_t *hx, const char *path);
int cafesort_hx711_save_cal(cafesort_hx711_t *hx, const char *path);
int cafesort_hx711_tare(cafesort_hx711_t *hx, const char *path);
int cafesort_hx711_calibrate(cafesort_hx711_t *hx, double grams,
                             const char *path);
double cafesort_hx711_weight(cafesort_hx711_t *hx, int32_t raw);
void cafesort_hx711_close(cafesort_hx711_t *hx);

#endif
