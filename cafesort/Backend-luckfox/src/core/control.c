#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "core/control.h"

#include "core/motor.h"
#include "core/sensors.h"
#include "hal/buzzer.h"
#include "hal/ir.h"
#include "hal/leds.h"
#include "hal/pwm.h"
#include "util/log.h"
#include "util/time_util.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CONTROL_STACK_BYTES (128u * 1024u)
#define CONTROL_PRIORITY 25
#define CONTROL_TICK_NS 500000LL
#define CONTROL_FSM_DIVIDER 40
#define TRACE_LINE_MAX 256

typedef enum {
    CTRL_IDLE = 0,
    CTRL_WAIT_FRAME,
    CTRL_ARMED,
    CTRL_AT_IR,
    CTRL_DECIDED,
    CTRL_ACTUATING,
    CTRL_CLEARING,
    CTRL_FAULT
} control_state_t;

struct cafesort_control {
    cafesort_config_t cfg;
    cafesort_latest_t *latest;
    char inject_class[CAFESORT_CLASS_NAME_MAX];
    int inject;

    cafesort_motor_t motor;
    cafesort_pwm_t pwm;
    cafesort_leds_t leds;
    cafesort_buzzer_t buzzer;
    cafesort_ir_t ir;
    cafesort_sensors_t sensors;
    int sensors_started;

    pthread_t thread;
    int thread_started;
    volatile int stop;

    control_state_t state;
    uint64_t state_since_ns;
    uint64_t started_ns;
    uint64_t last_frame_ns;
    uint64_t last_ir_active_ns;
    uint64_t ir_active_since_ns;
    uint64_t decision_ns;
    uint64_t due_ns;
    uint64_t actuation_ns;
    uint64_t clear_ns;
    uint64_t ir_ns;
    uint64_t last_step_check_ns;
    uint64_t last_step_count;
    uint64_t fault_since_ns;
    uint64_t conflict_times_ns[3];
    int conflict_count;

    int first_frame_seen;
    int pending_valid;
    char pending_class[CAFESORT_CLASS_NAME_MAX];
    float pending_score;
    uint64_t pending_frame_id;
    int gate; /* 0 = none, 1 = rechazo, 2 = maduro */
    int faulted;
    int fault_hold_logged;
    uint64_t buzzer_off_ns;

    uint64_t stale_frame;
    uint64_t no_detection;
    uint64_t gate_conflict;
    uint64_t motor_stall;
    uint64_t grains;
    uint64_t trace_rows;

    int trace_fd;
};

static void sleep_until_ns(uint64_t deadline_ns)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(deadline_ns / 1000000000ULL);
    ts.tv_nsec = (long)(deadline_ns % 1000000000ULL);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
        /* Reintentar. */
    }
}

static uint64_t delay_ns(const cafesort_config_t *cfg)
{
    double seconds;
    if (cfg->belt_speed_m_s <= 0.0) {
        return 0;
    }
    seconds = (cfg->ir_to_gate_cm / 100.0) / cfg->belt_speed_m_s -
              (double)cfg->reaction_ms / 1000.0;
    if (seconds < 0.0) {
        seconds = 0.0;
    }
    return (uint64_t)(seconds * 1e9);
}

static double nominal_steps_s(const cafesort_config_t *cfg)
{
    if (cfg->pulley_mm_rev <= 0.0) {
        return 0.0;
    }
    return (double)cfg->steps_per_rev *
           (cfg->belt_speed_m_s * 1000.0 / cfg->pulley_mm_rev);
}

static const char *result_for(const char *class_name)
{
    if (class_name == NULL) return "paso";
    if (strcmp(class_name, "maduro") == 0) return "maduro";
    if (strcmp(class_name, "negro") == 0) return "rechazo";
    return "paso";
}

static void trace_row(cafesort_control_t *control, const char *weight_text)
{
    char line[TRACE_LINE_MAX];
    int length;

    if (control->trace_fd < 0 || !control->pending_valid) {
        return;
    }
    length = snprintf(
        line, sizeof(line), "%llu,%s,%.4f,%s,%.1f,%s,%d\n",
        (unsigned long long)control->pending_frame_id,
        control->pending_class[0] ? control->pending_class : "none",
        (double)control->pending_score, weight_text,
        (double)(cafesort_now_ns() - control->decision_ns) / 1e6,
        result_for(control->pending_class), control->inject ? 1 : 0);
    if (length > 0 && (size_t)length < sizeof(line)) {
        ssize_t written = write(control->trace_fd, line, (size_t)length);
        if (written == (ssize_t)length) {
            control->trace_rows++;
        }
    }
}

static void set_neutral(cafesort_control_t *control)
{
    (void)cafesort_pwm_set_pulse(&control->pwm, CAFESORT_PWM_MADURO, 1500);
    (void)cafesort_pwm_set_pulse(&control->pwm, CAFESORT_PWM_NEGRO, 1500);
    control->gate = 0;
}

static void buzzer_pulse(cafesort_control_t *control, uint64_t now, int ms)
{
    (void)cafesort_buzzer_set(&control->buzzer, 1);
    control->buzzer_off_ns = now + (uint64_t)ms * 1000000ULL;
}

static void control_fault(cafesort_control_t *control, const char *reason)
{
    if (control->faulted) {
        return;
    }
    control->faulted = 1;
    control->state = CTRL_FAULT;
    control->state_since_ns = cafesort_now_ns();
    control->fault_since_ns = control->state_since_ns;
    cafesort_motor_estop(&control->motor);
    set_neutral(control);
    (void)cafesort_leds_all_off(&control->leds);
    (void)cafesort_leds_set(&control->leds, CAFESORT_LED_ROJO, 1);
    buzzer_pulse(control, control->state_since_ns, 5000);
    log_error("control: FAULT (%s)", reason == NULL ? "unknown" : reason);
}

static void apply_decision(cafesort_control_t *control)
{
    if (!control->pending_valid) {
        return;
    }
    if (strcmp(control->pending_class, "maduro") == 0) {
        (void)cafesort_pwm_set_pulse(&control->pwm, CAFESORT_PWM_MADURO,
                                     control->cfg.servo_open_us);
        control->gate = 2;
    } else if (strcmp(control->pending_class, "negro") == 0) {
        (void)cafesort_pwm_set_pulse(&control->pwm, CAFESORT_PWM_NEGRO,
                                     control->cfg.servo_open_us);
        control->gate = 1;
    } else {
        control->gate = 0;
    }
    (void)cafesort_leds_apply_class(&control->leds, control->pending_class);
    (void)cafesort_buzzer_set(&control->buzzer,
                              strcmp(control->pending_class, "negro") == 0);
}

static void close_gate(cafesort_control_t *control)
{
    if (control->gate == 1) {
        (void)cafesort_pwm_set_pulse(&control->pwm, CAFESORT_PWM_NEGRO,
                                     control->cfg.servo_closed_us);
    } else if (control->gate == 2) {
        (void)cafesort_pwm_set_pulse(&control->pwm, CAFESORT_PWM_MADURO,
                                     control->cfg.servo_closed_us);
    }
    control->gate = 0;
}

static void note_conflict(cafesort_control_t *control, uint64_t now)
{
    int kept = 0;

    control->gate_conflict++;
    for (int i = 0; i < control->conflict_count; i++) {
        if (now - control->conflict_times_ns[i] <= 30000000000ULL) {
            control->conflict_times_ns[kept++] = control->conflict_times_ns[i];
        }
    }
    control->conflict_count = kept;
    if (control->conflict_count < 3) {
        control->conflict_times_ns[control->conflict_count++] = now;
    }
    if (control->conflict_count >= 3) {
        control_fault(control, "gate_conflict 3/30s");
    }
}

static void check_motor_watchdog(cafesort_control_t *control, uint64_t now)
{
    if (now - control->last_step_check_ns <
        (uint64_t)control->cfg.watchdog_ms * 1000000ULL) {
        return;
    }
    {
        uint64_t steps = cafesort_motor_steps(&control->motor);
        if (cafesort_motor_running(&control->motor) &&
            steps == control->last_step_count) {
            control->motor_stall++;
            control_fault(control, "motor_stall");
            return;
        }
        control->last_step_count = steps;
        control->last_step_check_ns = now;
    }
}

static void fsm_tick(cafesort_control_t *control, uint64_t now)
{
    uint64_t frame_id = 0;
    uint64_t recv_ns = 0;
    char class_name[CAFESORT_CLASS_NAME_MAX] = "";
    float score = 0.0f;
    int has_frame = 0;
    int has_detection = 0;
    cafesort_ir_event_t ir_event;
    int ir_polled;

    if (control->latest != NULL) {
        cafesort_latest_get(control->latest, &frame_id, &recv_ns, class_name,
                            sizeof(class_name), &score, &has_frame,
                            &has_detection);
    }
    if (control->inject) {
        has_frame = 1;
        has_detection = 1;
        recv_ns = now;
        frame_id = 0;
        snprintf(class_name, sizeof(class_name), "%s", control->inject_class);
        score = 1.0f;
    }
    if (has_frame) {
        if (!control->first_frame_seen || recv_ns > control->last_frame_ns) {
            control->last_frame_ns = recv_ns > now ? now : recv_ns;
        }
        control->first_frame_seen = 1;
    }

    if (control->state == CTRL_IDLE || control->state == CTRL_WAIT_FRAME) {
        if (!has_frame) {
            if (now - control->started_ns > 10000000000ULL) {
                control_fault(control, "sin frame inicial >10s");
            }
            return;
        }
        control->last_frame_ns = now;
        cafesort_motor_set_direction(&control->motor, 1);
        cafesort_motor_start(&control->motor, nominal_steps_s(&control->cfg),
                             (double)control->cfg.accel_steps_s2);
        control->last_step_check_ns = now;
        control->last_step_count = cafesort_motor_steps(&control->motor);
        control->state = CTRL_ARMED;
        control->state_since_ns = now;
        return;
    }

    if (!control->inject && control->first_frame_seen &&
        now - control->last_frame_ns >
            (uint64_t)control->cfg.watchdog_ms * 1000000ULL) {
        control_fault(control, "sin frame >500ms");
        return;
    }

    if (control->state == CTRL_FAULT) {
        if (control->buzzer_off_ns != 0 &&
            now >= control->buzzer_off_ns) {
            (void)cafesort_buzzer_set(&control->buzzer, 0);
            control->buzzer_off_ns = 0;
        }
        if (!control->fault_hold_logged &&
            now - control->fault_since_ns >
                (uint64_t)control->cfg.fault_hold_max_s * 1000000000ULL) {
            control->fault_hold_logged = 1;
            log_error("control: FAULT_HOLD; requiere corte manual de VMOT");
            buzzer_pulse(control, now, 5000);
        }
        return;
    }

    check_motor_watchdog(control, now);
    if (control->faulted) {
        return;
    }

    ir_polled = 0;
    if (control->inject) {
        if (control->ir_active_since_ns != 0 &&
            now - control->last_ir_active_ns > 200000000ULL) {
            control->ir_active_since_ns = 0;
        }
        if (control->state == CTRL_ARMED &&
            (control->last_ir_active_ns == 0 ||
             now - control->last_ir_active_ns >= 2000000000ULL)) {
            ir_event.timestamp_ns = now;
            ir_event.active = 1;
            ir_polled = 1;
            control->last_ir_active_ns = now;
        }
    } else {
        ir_polled = cafesort_ir_poll(&control->ir, now, &ir_event);
    }
    if (ir_polled < 0) {
        control_fault(control, "IR lectura");
        return;
    }
    if (ir_polled > 0) {
        control->last_ir_active_ns = now;
        if (ir_event.active) {
            if (control->ir_active_since_ns == 0) {
                control->ir_active_since_ns = now;
            }
            if (control->state == CTRL_ARMED) {
                if (has_detection &&
                    now - recv_ns <=
                        (uint64_t)control->cfg.frame_max_age_ms * 1000000ULL) {
                    control->pending_valid = 1;
                    snprintf(control->pending_class,
                             sizeof(control->pending_class), "%s", class_name);
                    control->pending_score = score;
                    control->pending_frame_id = frame_id;
                    control->decision_ns = now;
                    control->ir_ns = ir_event.timestamp_ns != 0
                                         ? ir_event.timestamp_ns
                                         : now;
                    control->due_ns = now + delay_ns(&control->cfg);
                    control->state = CTRL_DECIDED;
                    control->state_since_ns = now;
                    control->grains++;
                } else {
                    if (has_frame) {
                        control->stale_frame++;
                    } else {
                        control->no_detection++;
                    }
                    control->pending_valid = 0;
                    control->state = CTRL_CLEARING;
                    control->clear_ns = now;
                    control->state_since_ns = now;
                }
            } else if (control->state == CTRL_DECIDED ||
                       control->state == CTRL_ACTUATING ||
                       control->state == CTRL_CLEARING) {
                note_conflict(control, now);
            }
        } else {
            control->ir_active_since_ns = 0;
        }
    }

    if (control->ir_active_since_ns != 0 &&
        now - control->ir_active_since_ns > 2000000000ULL) {
        control_fault(control, "IR activo >2s");
        return;
    }

    if (control->state == CTRL_DECIDED) {
        if (now >= control->due_ns) {
            apply_decision(control);
            control->actuation_ns = now;
            control->state = CTRL_ACTUATING;
            control->state_since_ns = now;
        }
        return;
    }

    if (control->state == CTRL_ACTUATING) {
        if (now - control->actuation_ns >=
            (uint64_t)control->cfg.gate_dwell_ms * 1000000ULL) {
            close_gate(control);
            {
                double weight = cafesort_sensors_weight_for(
                    &control->sensors, control->ir_ns, &control->cfg);
                char weight_text[32];
                if (isnan(weight)) {
                    snprintf(weight_text, sizeof(weight_text), "null");
                } else {
                    snprintf(weight_text, sizeof(weight_text), "%.2f", weight);
                }
                trace_row(control, weight_text);
            }
            control->pending_valid = 0;
            control->state = CTRL_CLEARING;
            control->clear_ns = now;
            control->state_since_ns = now;
        }
        return;
    }

    if (control->state == CTRL_CLEARING) {
        if (now - control->clear_ns >= 200000000ULL &&
            (control->ir_active_since_ns == 0 ||
             now - control->clear_ns >= 500000000ULL)) {
            (void)cafesort_buzzer_set(&control->buzzer, 0);
            control->state = CTRL_ARMED;
            control->state_since_ns = now;
        }
        return;
    }
}

static void *control_thread(void *arg)
{
    cafesort_control_t *control = arg;
    uint64_t next = cafesort_now_ns();
    uint64_t last = next;
    int fsm_counter = 0;

    while (!control->stop) {
        uint64_t now;
        double dt;

        sleep_until_ns(next);
        now = cafesort_now_ns();
        dt = (double)(now - last) / 1e9;
        if (dt < 0.0 || dt > 0.01) {
            dt = CONTROL_TICK_NS / 1e9;
        }
        last = now;
        cafesort_motor_tick(&control->motor, dt);
        if (++fsm_counter >= CONTROL_FSM_DIVIDER) {
            fsm_counter = 0;
            fsm_tick(control, now);
        }
        next += CONTROL_TICK_NS;
        if (next < now) {
            next = now + CONTROL_TICK_NS;
        }
    }

    cafesort_motor_estop(&control->motor);
    set_neutral(control);
    (void)cafesort_leds_all_off(&control->leds);
    (void)cafesort_buzzer_set(&control->buzzer, 0);
    return NULL;
}

int cafesort_control_start(cafesort_control_t **out,
                           const cafesort_config_t *cfg,
                           cafesort_latest_t *latest,
                           const char *inject_class,
                           const char *trace_path)
{
    cafesort_control_t *control;
    pthread_attr_t attr;
    struct sched_param sp;
    int rc;

    if (out == NULL || cfg == NULL) {
        return -1;
    }
    *out = NULL;
    control = calloc(1, sizeof(*control));
    if (control == NULL) {
        return -1;
    }
    control->cfg = *cfg;
    control->latest = latest;
    control->inject = inject_class != NULL && *inject_class != '\0';
    if (control->inject) {
        snprintf(control->inject_class, sizeof(control->inject_class), "%s",
                 inject_class);
    }
    control->state = CTRL_IDLE;
    control->started_ns = cafesort_now_ns();
    control->trace_fd = -1;

    if (cafesort_motor_open(&control->motor, cfg->pin_step, cfg->pin_dir) != 0) {
        log_error("control: motor no disponible");
        free(control);
        return -1;
    }
    if (cafesort_pwm_start(&control->pwm, cfg->pin_servo_maduro,
                           cfg->pin_servo_negro) != 0) {
        log_error("control: PWM no disponible");
        cafesort_motor_close(&control->motor);
        free(control);
        return -1;
    }
    if (cafesort_leds_open(&control->leds, cfg->pin_led_verde,
                           cfg->pin_led_amarillo, cfg->pin_led_rojo) != 0) {
        log_error("control: LEDs no disponibles");
        cafesort_pwm_stop(&control->pwm);
        cafesort_motor_close(&control->motor);
        free(control);
        return -1;
    }
    if (cafesort_buzzer_open(&control->buzzer, cfg->pin_buzzer) != 0) {
        log_error("control: buzzer no disponible");
        cafesort_leds_close(&control->leds);
        cafesort_pwm_stop(&control->pwm);
        cafesort_motor_close(&control->motor);
        free(control);
        return -1;
    }
    if (cafesort_ir_open(&control->ir, cfg->pin_ir, 1) != 0) {
        log_error("control: IR no disponible");
        cafesort_buzzer_close(&control->buzzer);
        cafesort_leds_close(&control->leds);
        cafesort_pwm_stop(&control->pwm);
        cafesort_motor_close(&control->motor);
        free(control);
        return -1;
    }
    if (cafesort_sensors_start(&control->sensors, cfg) == 0) {
        control->sensors_started = 1;
    } else {
        log_error("control: sensores no disponibles; sigo solo con control");
    }

    (void)mkdir("/root/project/logs", 0755);
    control->trace_fd = open(trace_path != NULL ? trace_path
                                                : "/root/project/logs/trace.csv",
                             O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (control->trace_fd >= 0) {
        static const char header[] =
            "frame_id,class,score,weight_g,decision_ms,result,synthetic\n";
        ssize_t written = write(control->trace_fd, header, sizeof(header) - 1);
        if (written != (ssize_t)(sizeof(header) - 1)) {
            log_error("control: no pude escribir cabecera de traza");
        }
    } else {
        log_error("control: no pude abrir la traza");
    }

    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, CONTROL_STACK_BYTES);
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = CONTROL_PRIORITY;
    pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
    pthread_attr_setschedparam(&attr, &sp);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    rc = pthread_create(&control->thread, &attr, control_thread, control);
    if (rc != 0) {
        pthread_attr_destroy(&attr);
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, CONTROL_STACK_BYTES);
        rc = pthread_create(&control->thread, &attr, control_thread, control);
    }
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        log_error("control: no pude crear el hilo");
        if (control->trace_fd >= 0) close(control->trace_fd);
        if (control->sensors_started) cafesort_sensors_stop(&control->sensors);
        cafesort_ir_close(&control->ir);
        cafesort_buzzer_close(&control->buzzer);
        cafesort_leds_close(&control->leds);
        cafesort_pwm_stop(&control->pwm);
        cafesort_motor_close(&control->motor);
        free(control);
        return -1;
    }
    control->thread_started = 1;
    *out = control;
    return 0;
}

void cafesort_control_request_stop(cafesort_control_t *control)
{
    if (control != NULL) {
        control->stop = 1;
    }
}

int cafesort_control_stop_requested(const cafesort_control_t *control)
{
    return control != NULL && control->stop;
}

void cafesort_control_stop(cafesort_control_t *control)
{
    if (control == NULL) {
        return;
    }
    control->stop = 1;
    if (control->thread_started) {
        pthread_join(control->thread, NULL);
        control->thread_started = 0;
    }
    if (control->sensors_started) {
        cafesort_sensors_stop(&control->sensors);
        control->sensors_started = 0;
    }
    if (control->trace_fd >= 0) {
        close(control->trace_fd);
        control->trace_fd = -1;
    }
    cafesort_ir_close(&control->ir);
    cafesort_buzzer_close(&control->buzzer);
    cafesort_leds_close(&control->leds);
    cafesort_pwm_stop(&control->pwm);
    cafesort_motor_close(&control->motor);
    free(control);
}
