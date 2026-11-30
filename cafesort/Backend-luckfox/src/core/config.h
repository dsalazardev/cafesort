#ifndef CAFESORT_CONFIG_H
#define CAFESORT_CONFIG_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint16_t port;
    double belt_speed_m_s;
    double grain_spacing_cm;
    double ir_to_gate_cm;
    int reaction_ms;
    int frame_max_age_ms;
    double cell_offset_cm;
    double weight_ema_tau_s;
    int hx711_rate_sps;
    int steps_per_rev;
    double pulley_mm_rev;
    int accel_steps_s2;
    int servo_open_us;
    int servo_closed_us;
    int gate_dwell_ms;
    int watchdog_ms;
    int fault_hold_max_s;
    int sensor_period_ms;
    int dht_period_ms;
    int pin_step;
    int pin_dir;
    int pin_ir;
    int pin_hx711_dt;
    int pin_hx711_sck;
    int pin_dht22;
    int pin_servo_maduro;
    int pin_servo_negro;
    int pin_led_verde;
    int pin_led_amarillo;
    int pin_led_rojo;
    int pin_buzzer;
} cafesort_config_t;

void cafesort_config_defaults(cafesort_config_t *cfg);
/* 0 = ok (missing file uses defaults), -1 = invalid file/value. */
int cafesort_config_load(const char *path, cafesort_config_t *cfg,
                         char *error, size_t error_size);

#endif
