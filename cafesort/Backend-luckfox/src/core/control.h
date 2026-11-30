#ifndef CAFESORT_CONTROL_H
#define CAFESORT_CONTROL_H

#include "core/config.h"
#include "core/latest.h"

#include <stdint.h>

typedef struct cafesort_control cafesort_control_t;

typedef enum {
    CAFESORT_CTRL_IDLE = 0,
    CAFESORT_CTRL_WAIT_FRAME,
    CAFESORT_CTRL_ARMED,
    CAFESORT_CTRL_AT_IR,
    CAFESORT_CTRL_DECIDED,
    CAFESORT_CTRL_ACTUATING,
    CAFESORT_CTRL_CLEARING,
    CAFESORT_CTRL_FAULT
} cafesort_control_state_t;

/* Inyeccion de fallos para pruebas en banco (C8). Nunca se activa sola. */
typedef enum {
    CAFESORT_FAULT_INJECT_NONE = 0,
    CAFESORT_FAULT_INJECT_STALL, /* el motor deja de emitir STEP tras 3 s */
    CAFESORT_FAULT_INJECT_SERVO, /* servo_open_us fuera de rango (2500) */
    CAFESORT_FAULT_INJECT_STALE  /* los frames envejecen 400 ms artificiales */
} cafesort_fault_inject_t;

typedef struct {
    /* 1: no crea hilo; el llamador maneja el reloj (tests host). */
    int no_thread;
    /* 1: no arranca HX711/DHT (tests host). */
    int no_sensors;
    /* >0: IR sintetico cada N ms con frames reales (soak y banco). */
    int synthetic_ir_ms;
    cafesort_fault_inject_t fault_inject;
    /* FW-06: cola de eventos (NULL = sin telemetria). No es dueno. */
    struct cafesort_telemetry_s *telemetry;
} cafesort_control_opts_t;

typedef struct {
    cafesort_control_state_t state;
    int faulted;
    int fault_hold;
    int gate; /* 0 = ninguna, 1 = rechazo, 2 = maduro */
    int pulse_maduro_us;
    int pulse_negro_us;
    uint64_t motor_steps;
    uint64_t stale_frame;
    uint64_t no_detection;
    uint64_t gate_conflict;
    uint64_t motor_stall;
    uint64_t grains;
    uint64_t trace_rows;
    char fault_reason[48];
} cafesort_control_snapshot_t;

int cafesort_fault_inject_parse(const char *text, cafesort_fault_inject_t *out);

int cafesort_control_start(cafesort_control_t **control,
                           const cafesort_config_t *cfg,
                           cafesort_latest_t *latest,
                           const char *inject_class,
                           const char *trace_path);
int cafesort_control_start_ex(cafesort_control_t **control,
                              const cafesort_config_t *cfg,
                              cafesort_latest_t *latest,
                              const char *inject_class,
                              const char *trace_path,
                              const cafesort_control_opts_t *opts,
                              uint64_t now_ns);
/* Tick de motor (2 kHz) y tick de FSM (50 Hz) con reloj del llamador. */
void cafesort_control_motor_tick(cafesort_control_t *control, double dt_s);
void cafesort_control_fsm_tick(cafesort_control_t *control, uint64_t now_ns);
void cafesort_control_snapshot(const cafesort_control_t *control,
                               cafesort_control_snapshot_t *snapshot);
/* Lectura ambiental/fallos de sensores para la telemetria (otro hilo). */
void cafesort_control_environment(cafesort_control_t *control,
                                  double *temp_c, double *humidity,
                                  int *valid, uint64_t *hx_fail,
                                  uint64_t *dht_fail);
void cafesort_control_request_stop(cafesort_control_t *control);
int cafesort_control_stop_requested(const cafesort_control_t *control);
void cafesort_control_stop(cafesort_control_t *control);

#endif
