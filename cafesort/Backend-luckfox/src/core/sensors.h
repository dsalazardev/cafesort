#ifndef CAFESORT_SENSORS_H
#define CAFESORT_SENSORS_H

#include "core/config.h"
#include "hal/dht.h"
#include "hal/hx711.h"

#include <pthread.h>
#include <stdint.h>

#define CAFESORT_HX_SAMPLES 256

typedef struct {
    uint64_t timestamp_ns;
    int32_t raw;
} cafesort_hx_sample_t;

typedef struct {
    cafesort_config_t cfg;
    cafesort_hx711_t hx;
    cafesort_dht_t dht;
    cafesort_hx_sample_t samples[CAFESORT_HX_SAMPLES];
    int sample_head;
    int sample_count;
    pthread_mutex_t lock;
    pthread_t thread;
    int stop;
    int thread_started;
    int hx_ready;
    int dht_ready;
    uint64_t hx_fail;
    uint64_t dht_fail;
    double temperature_c;
    double humidity;
    int environment_valid;
} cafesort_sensors_t;

int cafesort_sensors_start(cafesort_sensors_t *sensors,
                           const cafesort_config_t *cfg);
void cafesort_sensors_stop(cafesort_sensors_t *sensors);
int cafesort_sensors_test(void);
double cafesort_sensors_weight_for(cafesort_sensors_t *sensors,
                                   uint64_t ir_ns,
                                   const cafesort_config_t *cfg);
void cafesort_sensors_environment(cafesort_sensors_t *sensors,
                                  double *temperature_c, double *humidity,
                                  int *valid);
/* Estadistica de las ultimas n muestras HX711 (n<=64), sin malloc:
 * mediana, minimo y maximo en counts crudos. Devuelve cuantas uso. */
int cafesort_sensors_hx_stats(cafesort_sensors_t *sensors, int n,
                              int32_t *median, int32_t *minimum,
                              int32_t *maximum);
void cafesort_sensors_failures(cafesort_sensors_t *sensors,
                               uint64_t *hx_fail, uint64_t *dht_fail);

#endif
