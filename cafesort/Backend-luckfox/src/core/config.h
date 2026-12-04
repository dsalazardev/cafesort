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
    /* Por servo (0 = usar servo_open_us/servo_closed_us). Montados en espejo:
     * "abierto" (desvio) puede ser menor que "cerrado" (reposo/FAULT). */
    int servo_maduro_open_us;
    int servo_maduro_closed_us;
    int servo_negro_open_us;
    int servo_negro_closed_us;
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
    /* Disparo de la decision: 0 = IR (normal), 1 = camara (banco/demo). */
    int trigger_camera;
    int camera_trigger_frames;   /* frames nuevos seguidos con deteccion */
    double camera_trigger_score; /* score minimo */
    int camera_trigger_rearm_ms; /* re-disparo si el objeto sigue visible */
    int camera_trigger_delay_ms; /* deteccion -> compuerta */
    /* Viaje camara -> cada compuerta (0 = usar camera_trigger_delay_ms). */
    int gate_negro_delay_ms;
    int gate_maduro_delay_ms;
    /* "negro" exige score >= negro_min_score (0 = sin regla); por debajo se
     * cuenta como negro_low_class (0 = maduro, -1 = se ignora). */
    double negro_min_score;
    int negro_low_class;
    /* Modo de banda: 0 = continua, 1 = para y clasifica (stop_go). */
    int stop_go;
    int stop_settle_ms;       /* espera tras parar antes de votar */
    int stop_classify_frames; /* frames nuevos con la banda quieta */
    int stop_max_ms;          /* tope de la inspeccion */
    /* FW-06 telemetria (solo `run`). */
    int telemetry_enabled;
    char telemetry_host[16];
    uint16_t telemetry_port;
    int telemetry_period_ms;
    int telemetry_queue;
} cafesort_config_t;

void cafesort_config_defaults(cafesort_config_t *cfg);
/* Pulso efectivo de un servo (0 = maduro, 1 = negro); open=1 desvio. */
int cafesort_config_servo_us(const cafesort_config_t *cfg, int servo,
                             int open);
/* 0 = ok (missing file uses defaults), -1 = invalid file/value. */
int cafesort_config_load(const char *path, cafesort_config_t *cfg,
                         char *error, size_t error_size);

#endif
