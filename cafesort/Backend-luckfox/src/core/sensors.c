#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "core/sensors.h"

#include "util/log.h"
#include "util/time_util.h"

#include <errno.h>
#include <math.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define SENSOR_STACK_BYTES (128u * 1024u)
#define SENSOR_PRIORITY 5
#define HX_CAL_PATH "/root/project/hx711_cal.txt"

static void sleep_ms_local(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
        /* Reintentar. */
    }
}

static void sleep_until_ns(uint64_t deadline_ns)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(deadline_ns / 1000000000ULL);
    ts.tv_nsec = (long)(deadline_ns % 1000000000ULL);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
        /* Reintentar. */
    }
}

static void store_sample(cafesort_sensors_t *sensors, uint64_t now,
                         int32_t raw)
{
    pthread_mutex_lock(&sensors->lock);
    sensors->samples[sensors->sample_head].timestamp_ns = now;
    sensors->samples[sensors->sample_head].raw = raw;
    sensors->sample_head = (sensors->sample_head + 1) % CAFESORT_HX_SAMPLES;
    if (sensors->sample_count < CAFESORT_HX_SAMPLES) {
        sensors->sample_count++;
    }
    pthread_mutex_unlock(&sensors->lock);
}

static void *sensors_thread(void *arg)
{
    cafesort_sensors_t *sensors = arg;
    uint64_t next_hx = cafesort_now_ns();
    uint64_t next_dht = next_hx;

    while (!sensors->stop) {
        uint64_t now = cafesort_now_ns();

        if (sensors->hx_ready && now >= next_hx) {
            int32_t raw;
            if (cafesort_hx711_read_raw(&sensors->hx, &raw) == 0) {
                store_sample(sensors, now, raw);
            } else {
                pthread_mutex_lock(&sensors->lock);
                sensors->hx_fail++;
                pthread_mutex_unlock(&sensors->lock);
            }
            next_hx += (uint64_t)sensors->cfg.sensor_period_ms * 1000000ULL;
            if (next_hx <= now) {
                next_hx = now + (uint64_t)sensors->cfg.sensor_period_ms * 1000000ULL;
            }
        }

        if (sensors->dht_ready && now >= next_dht) {
            double temperature = 0.0;
            double humidity = 0.0;
            if (cafesort_dht_read(&sensors->dht, &temperature, &humidity) == 0) {
                pthread_mutex_lock(&sensors->lock);
                sensors->temperature_c = temperature;
                sensors->humidity = humidity;
                sensors->environment_valid = 1;
                pthread_mutex_unlock(&sensors->lock);
            } else {
                pthread_mutex_lock(&sensors->lock);
                sensors->dht_fail++;
                pthread_mutex_unlock(&sensors->lock);
            }
            next_dht = now + (uint64_t)sensors->cfg.dht_period_ms * 1000000ULL;
        }

        now = cafesort_now_ns();
        uint64_t next = next_hx < next_dht ? next_hx : next_dht;
        if (next > now) {
            sleep_until_ns(next);
        } else {
            struct timespec ts = {0, 1000000L};
            nanosleep(&ts, NULL);
        }
    }
    return NULL;
}

int cafesort_sensors_start(cafesort_sensors_t *sensors,
                           const cafesort_config_t *cfg)
{
    pthread_attr_t attr;
    struct sched_param sp;
    int rc;

    if (sensors == NULL || cfg == NULL) {
        return -1;
    }
    memset(sensors, 0, sizeof(*sensors));
    sensors->cfg = *cfg;
    pthread_mutex_init(&sensors->lock, NULL);

    sensors->hx_ready = cafesort_hx711_open(&sensors->hx, cfg->pin_hx711_dt,
                                            cfg->pin_hx711_sck) == 0;
    if (sensors->hx_ready) {
        (void)cafesort_hx711_load_cal(&sensors->hx, HX_CAL_PATH);
    } else {
        log_error("sensors: HX711 no disponible");
    }
    sensors->dht_ready = cafesort_dht_open(&sensors->dht, cfg->pin_dht22) == 0;
    if (!sensors->dht_ready) {
        log_error("sensors: DHT no disponible");
    }

    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, SENSOR_STACK_BYTES);
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = SENSOR_PRIORITY;
    pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
    pthread_attr_setschedparam(&attr, &sp);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    rc = pthread_create(&sensors->thread, &attr, sensors_thread, sensors);
    if (rc != 0) {
        pthread_attr_destroy(&attr);
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, SENSOR_STACK_BYTES);
        rc = pthread_create(&sensors->thread, &attr, sensors_thread, sensors);
    }
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        cafesort_sensors_stop(sensors);
        return -1;
    }
    sensors->thread_started = 1;
    return 0;
}

void cafesort_sensors_stop(cafesort_sensors_t *sensors)
{
    if (sensors == NULL) {
        return;
    }
    sensors->stop = 1;
    if (sensors->thread_started) {
        pthread_join(sensors->thread, NULL);
        sensors->thread_started = 0;
    }
    if (sensors->hx_ready) {
        cafesort_hx711_close(&sensors->hx);
        sensors->hx_ready = 0;
    }
    if (sensors->dht_ready) {
        cafesort_dht_close(&sensors->dht);
        sensors->dht_ready = 0;
    }
    pthread_mutex_destroy(&sensors->lock);
}

double cafesort_sensors_weight_for(cafesort_sensors_t *sensors,
                                   uint64_t ir_ns,
                                   const cafesort_config_t *cfg)
{
    double t_cell_s;
    uint64_t start;
    uint64_t end;
    int32_t minimum = 0;
    int32_t maximum = 0;
    int found = 0;

    if (sensors == NULL || cfg == NULL || !sensors->hx_ready ||
        !sensors->hx.calibrated || cfg->belt_speed_m_s <= 0.0) {
        return NAN;
    }
    t_cell_s = (cfg->cell_offset_cm / 100.0) / cfg->belt_speed_m_s;
    start = ir_ns + (uint64_t)((t_cell_s - 0.100) * 1e9);
    end = ir_ns + (uint64_t)((t_cell_s + 0.400) * 1e9);
    if (end > cafesort_now_ns()) {
        return NAN;
    }
    pthread_mutex_lock(&sensors->lock);
    for (int i = 0; i < sensors->sample_count; i++) {
        int index = (sensors->sample_head - 1 - i + CAFESORT_HX_SAMPLES) %
                    CAFESORT_HX_SAMPLES;
        uint64_t ts = sensors->samples[index].timestamp_ns;
        int32_t raw = sensors->samples[index].raw;
        if (ts < start || ts > end) {
            continue;
        }
        if (!found) {
            minimum = raw;
            maximum = raw;
            found = 1;
        } else {
            if (raw < minimum) minimum = raw;
            if (raw > maximum) maximum = raw;
        }
    }
    pthread_mutex_unlock(&sensors->lock);
    if (!found) {
        return NAN;
    }
    return ((double)maximum - (double)minimum) /
           sensors->hx.scale_counts_per_g;
}

int cafesort_sensors_test(void)
{
    cafesort_config_t cfg;
    cafesort_hx711_t hx;
    cafesort_dht_t dht;
    int hx_ready;
    int dht_ready;

    cafesort_config_defaults(&cfg);
    {
        char error[128];
        (void)cafesort_config_load("/root/project/cafesort.conf", &cfg, error,
                                   sizeof(error));
    }
    hx_ready = cafesort_hx711_open(&hx, cfg.pin_hx711_dt, cfg.pin_hx711_sck) == 0;
    if (hx_ready) {
        (void)cafesort_hx711_load_cal(&hx, HX_CAL_PATH);
        for (int i = 0; i < 5; i++) {
            int32_t raw;
            if (cafesort_hx711_read_raw(&hx, &raw) == 0) {
                double weight = cafesort_hx711_weight(&hx, raw);
                printf("HX711 raw=%ld weight_g=%s\n", (long)raw,
                       isnan(weight) ? "null" : "cal");
            } else {
                printf("HX711 raw=timeout\n");
            }
            sleep_ms_local(120);
        }
        printf("HX711 median=%.0f calibrated=%d\n",
               cafesort_hx711_read_median(&hx, 5), hx.calibrated);
    } else {
        printf("HX711 no disponible\n");
    }

    dht_ready = cafesort_dht_open(&dht, cfg.pin_dht22) == 0;
    if (dht_ready) {
        for (int i = 0; i < 3; i++) {
            double temperature = 0.0;
            double humidity = 0.0;
            if (cafesort_dht_read(&dht, &temperature, &humidity) == 0) {
                printf("DHT temp_c=%.1f humidity=%.1f\n", temperature, humidity);
            } else {
                printf("DHT read=timeout/checksum\n");
            }
            sleep_ms_local(2000);
        }
    } else {
        printf("DHT no disponible\n");
    }

    if (hx_ready) cafesort_hx711_close(&hx);
    if (dht_ready) cafesort_dht_close(&dht);
    return (hx_ready || dht_ready) ? 0 : 1;
}

void cafesort_sensors_environment(cafesort_sensors_t *sensors,
                                  double *temperature_c, double *humidity,
                                  int *valid)
{
    if (sensors == NULL) {
        return;
    }
    pthread_mutex_lock(&sensors->lock);
    if (temperature_c != NULL) *temperature_c = sensors->temperature_c;
    if (humidity != NULL) *humidity = sensors->humidity;
    if (valid != NULL) *valid = sensors->environment_valid;
    pthread_mutex_unlock(&sensors->lock);
}

int cafesort_sensors_hx_stats(cafesort_sensors_t *sensors, int n,
                              int32_t *median, int32_t *minimum,
                              int32_t *maximum)
{
    int32_t values[64];
    int count = 0;

    if (sensors == NULL || n <= 0) {
        return 0;
    }
    if (n > 64) {
        n = 64;
    }
    pthread_mutex_lock(&sensors->lock);
    for (int i = 0; i < sensors->sample_count && count < n; i++) {
        int index = (sensors->sample_head - 1 - i + CAFESORT_HX_SAMPLES) %
                    CAFESORT_HX_SAMPLES;
        values[count++] = sensors->samples[index].raw;
    }
    pthread_mutex_unlock(&sensors->lock);
    if (count == 0) {
        return 0;
    }
    for (int i = 1; i < count; i++) {
        int32_t key = values[i];
        int j = i - 1;
        while (j >= 0 && values[j] > key) {
            values[j + 1] = values[j];
            j--;
        }
        values[j + 1] = key;
    }
    if (median != NULL) *median = values[count / 2];
    if (minimum != NULL) *minimum = values[0];
    if (maximum != NULL) *maximum = values[count - 1];
    return count;
}

void cafesort_sensors_failures(cafesort_sensors_t *sensors,
                               uint64_t *hx_fail, uint64_t *dht_fail)
{
    if (sensors == NULL) {
        return;
    }
    pthread_mutex_lock(&sensors->lock);
    if (hx_fail != NULL) *hx_fail = sensors->hx_fail;
    if (dht_fail != NULL) *dht_fail = sensors->dht_fail;
    pthread_mutex_unlock(&sensors->lock);
}
