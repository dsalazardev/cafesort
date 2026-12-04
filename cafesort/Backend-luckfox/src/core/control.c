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
#include "telemetry/telemetry.h"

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
#define DEFAULT_TRACE_DIR "/root/project/logs"
#define DEFAULT_TRACE_PATH DEFAULT_TRACE_DIR "/trace.csv"

#define CTRL_IDLE CAFESORT_CTRL_IDLE
#define CTRL_WAIT_FRAME CAFESORT_CTRL_WAIT_FRAME
#define CTRL_ARMED CAFESORT_CTRL_ARMED
#define CTRL_AT_IR CAFESORT_CTRL_AT_IR
#define CTRL_DECIDED CAFESORT_CTRL_DECIDED
#define CTRL_ACTUATING CAFESORT_CTRL_ACTUATING
#define CTRL_CLEARING CAFESORT_CTRL_CLEARING
#define CTRL_FAULT CAFESORT_CTRL_FAULT

#define SYNTH_IR_HIGH_NS 100000000ULL
#define INJECT_IR_PERIOD_MS 2000
#define STALE_INJECT_NS 400000000ULL
#define STALL_INJECT_AFTER_NS 3000000000ULL
#define FIRST_FRAME_TIMEOUT_NS 5000000000ULL
#define IR_STUCK_NS 2000000000ULL
#define CLEAR_MIN_NS 200000000ULL
#define CLEAR_MAX_NS 500000000ULL
#define CONFLICT_WINDOW_NS 30000000000ULL
#define FAULT_BUZZER_MS 5000
#define CAFESORT_SERVO_HOLD_MS 700

struct cafesort_control {
    cafesort_config_t cfg;
    cafesort_control_opts_t opts;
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

    cafesort_control_state_t state;
    uint64_t now_ns; /* ultimo instante visto por la FSM (reloj inyectable) */
    uint64_t state_since_ns;
    uint64_t started_ns;
    uint64_t motor_started_ns;
    uint64_t last_frame_ns;
    uint64_t last_frame_id;
    int last_frame_id_valid;
    uint64_t ir_active_since_ns;
    uint64_t synth_ir_on_ns;
    uint64_t synth_ir_last_ns;
    /* Disparo por camara. */
    uint64_t cam_last_frame_id;
    int cam_last_frame_valid;
    int cam_consecutive;
    int cam_absent;
    int cam_armed;
    uint64_t cam_last_trigger_ns;
    /* Modo para y clasifica: inspeccion con la banda quieta. */
    int inspecting;
    uint64_t inspect_since_ns;
    uint64_t inspect_last_frame_id;
    int inspect_last_valid;
    int inspect_frames;
    int vote_count[4];
    float vote_best[4];
    uint64_t vote_frame_id[4];
    cafesort_latest_meta_t vote_meta[4];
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

    /* Frame capturado en el flanco IR (ARMED -> AT_IR). */
    int at_ir_has_frame;
    int at_ir_has_detection;
    uint64_t at_ir_frame_id;
    uint64_t at_ir_recv_ns;
    char at_ir_class[CAFESORT_CLASS_NAME_MAX];
    float at_ir_score;
    cafesort_latest_meta_t at_ir_meta;
    int open_us[2]; /* desvio por servo */
    int rest_us[2]; /* reposo/FAULT por servo */

    int pending_valid;
    char pending_class[CAFESORT_CLASS_NAME_MAX];
    float pending_score;
    uint64_t pending_frame_id;
    int gate; /* 0 = none, 1 = rechazo, 2 = maduro */
    int faulted;
    int fault_hold_logged;
    char fault_reason[48];
    uint64_t buzzer_off_ns;

    uint64_t stale_frame;
    uint64_t no_detection;
    uint64_t gate_conflict;
    uint64_t motor_stall;
    uint64_t grains;
    uint64_t trace_rows;

    int trace_fd;
};

int cafesort_fault_inject_parse(const char *text, cafesort_fault_inject_t *out)
{
    if (text == NULL || out == NULL) {
        return -1;
    }
    if (strcmp(text, "none") == 0) {
        *out = CAFESORT_FAULT_INJECT_NONE;
    } else if (strcmp(text, "stall") == 0) {
        *out = CAFESORT_FAULT_INJECT_STALL;
    } else if (strcmp(text, "servo") == 0) {
        *out = CAFESORT_FAULT_INJECT_SERVO;
    } else if (strcmp(text, "stale") == 0) {
        *out = CAFESORT_FAULT_INJECT_STALE;
    } else {
        return -1;
    }
    return 0;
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

static uint64_t ms_ns(int ms)
{
    return ms <= 0 ? 0 : (uint64_t)ms * 1000000ULL;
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

/* Viaje camara -> compuerta de la clase. Cada servo esta a distinta
 * distancia sobre la banda; pinton/verde usan el retardo general. */
static uint64_t camera_delay_ns(const cafesort_config_t *cfg,
                                const char *class_name)
{
    int ms = cfg->camera_trigger_delay_ms;
    if (strcmp(class_name, "negro") == 0 && cfg->gate_negro_delay_ms > 0) {
        ms = cfg->gate_negro_delay_ms;
    } else if (strcmp(class_name, "maduro") == 0 &&
               cfg->gate_maduro_delay_ms > 0) {
        ms = cfg->gate_maduro_delay_ms;
    }
    return ms_ns(ms);
}

static const char *result_for(const char *class_name)
{
    if (class_name == NULL) return "paso";
    if (strcmp(class_name, "maduro") == 0) return "maduro";
    if (strcmp(class_name, "negro") == 0) return "rechazo";
    return "paso";
}

static void set_state(cafesort_control_t *control,
                      cafesort_control_state_t state, uint64_t now)
{
    control->state = state;
    control->state_since_ns = now;
}

/* Una fila por grano. decision_ms = IR -> decision; actuate_ms = IR -> cierre
 * de compuerta (o descarte). Sin malloc: buffer en stack y write(2). */
static void trace_write(cafesort_control_t *control, uint64_t now,
                        uint64_t frame_id, const char *class_name,
                        float score, const char *weight_text,
                        double decision_ms, const char *result,
                        const char *reason)
{
    char line[TRACE_LINE_MAX];
    int length;

    if (control->trace_fd < 0) {
        return;
    }
    length = snprintf(
        line, sizeof(line), "%llu,%s,%.4f,%s,%.1f,%.1f,%s,%s,%d\n",
        (unsigned long long)frame_id,
        (class_name != NULL && class_name[0]) ? class_name : "none",
        (double)score, weight_text, decision_ms,
        (double)(now - control->ir_ns) / 1e6, result, reason,
        (control->inject || control->opts.synthetic_ir_ms > 0) ? 1 : 0);
    if (length > 0 && (size_t)length < sizeof(line)) {
        ssize_t written = write(control->trace_fd, line, (size_t)length);
        if (written == (ssize_t)length) {
            control->trace_rows++;
        }
    }
}

static void set_neutral(cafesort_control_t *control)
{
    /* "Neutro" = reposo de cada compuerta (paleta fuera de la banda). */
    (void)cafesort_pwm_set_pulse(&control->pwm, CAFESORT_PWM_MADURO,
                                 control->rest_us[CAFESORT_PWM_MADURO]);
    (void)cafesort_pwm_set_pulse(&control->pwm, CAFESORT_PWM_NEGRO,
                                 control->rest_us[CAFESORT_PWM_NEGRO]);
    control->gate = 0;
}

static void buzzer_pulse(cafesort_control_t *control, uint64_t now, int ms)
{
    (void)cafesort_buzzer_set(&control->buzzer, 1);
    control->buzzer_off_ns = now + ms_ns(ms);
}

static void control_fault(cafesort_control_t *control, uint64_t now,
                          const char *reason)
{
    if (control->faulted) {
        return;
    }
    control->faulted = 1;
    set_state(control, CTRL_FAULT, now);
    control->fault_since_ns = now;
    snprintf(control->fault_reason, sizeof(control->fault_reason), "%s",
             reason == NULL ? "unknown" : reason);
    /* STEP bajo y DIR sin cambios: estop no toca DIR. EN sigue a GND. */
    cafesort_motor_estop(&control->motor);
    set_neutral(control);
    (void)cafesort_leds_all_off(&control->leds);
    (void)cafesort_leds_set(&control->leds, CAFESORT_LED_ROJO, 1);
    buzzer_pulse(control, now, FAULT_BUZZER_MS);
    log_error("control: FAULT (%s)", control->fault_reason);
}

/* Devuelve 0 si la compuerta se ordeno; -1 si el servo rechazo el pulso. */
static int apply_decision(cafesort_control_t *control)
{
    int rc = 0;

    if (!control->pending_valid) {
        return 0;
    }
    if (strcmp(control->pending_class, "maduro") == 0) {
        rc = cafesort_pwm_set_pulse(&control->pwm, CAFESORT_PWM_MADURO,
                                    control->open_us[CAFESORT_PWM_MADURO]);
        control->gate = 2;
    } else if (strcmp(control->pending_class, "negro") == 0) {
        rc = cafesort_pwm_set_pulse(&control->pwm, CAFESORT_PWM_NEGRO,
                                    control->open_us[CAFESORT_PWM_NEGRO]);
        control->gate = 1;
    } else {
        control->gate = 0;
    }
    (void)cafesort_leds_apply_class(&control->leds, control->pending_class);
    (void)cafesort_buzzer_set(&control->buzzer,
                              strcmp(control->pending_class, "negro") == 0);
    return rc == 0 ? 0 : -1;
}

static int close_gate(cafesort_control_t *control)
{
    int rc = 0;

    if (control->gate == 1) {
        rc = cafesort_pwm_set_pulse(&control->pwm, CAFESORT_PWM_NEGRO,
                                    control->rest_us[CAFESORT_PWM_NEGRO]);
    } else if (control->gate == 2) {
        rc = cafesort_pwm_set_pulse(&control->pwm, CAFESORT_PWM_MADURO,
                                    control->rest_us[CAFESORT_PWM_MADURO]);
    }
    control->gate = 0;
    return rc == 0 ? 0 : -1;
}

static void note_conflict(cafesort_control_t *control, uint64_t now)
{
    int kept = 0;

    control->gate_conflict++;
    for (int i = 0; i < control->conflict_count; i++) {
        if (now - control->conflict_times_ns[i] <= CONFLICT_WINDOW_NS) {
            control->conflict_times_ns[kept++] = control->conflict_times_ns[i];
        }
    }
    control->conflict_count = kept;
    if (control->conflict_count < 3) {
        control->conflict_times_ns[control->conflict_count++] = now;
    }
    log_info("control: gate_conflict total=%llu ventana=%d",
             (unsigned long long)control->gate_conflict,
             control->conflict_count);
    if (control->conflict_count >= 3) {
        control_fault(control, now, "gate_conflict 3/30s");
    }
}

static void check_motor_watchdog(cafesort_control_t *control, uint64_t now)
{
    if (now - control->last_step_check_ns < ms_ns(control->cfg.watchdog_ms)) {
        return;
    }
    {
        uint64_t steps = cafesort_motor_steps(&control->motor);
        if (cafesort_motor_running(&control->motor) &&
            steps == control->last_step_count) {
            control->motor_stall++;
            control_fault(control, now, "motor_stall");
            return;
        }
        control->last_step_count = steps;
        control->last_step_check_ns = now;
    }
}

/* Fuente de IR: real (GPIO) o sintetica (--inject / --synthetic-ir).
 * Devuelve 1 si hubo flanco estable, 0 si no, -1 en error. */
/* Disparo por camara: N frames nuevos seguidos con deteccion >= score.
 * Se re-arma al dejar de ver el objeto 2 frames o tras rearm_ms. Genera el
 * mismo par de eventos activo/inactivo que el IR sintetico. */
static int poll_camera(cafesort_control_t *control, uint64_t now,
                       cafesort_ir_event_t *event, int has_frame,
                       uint64_t frame_id, int has_detection, float score)
{
    if (control->synth_ir_on_ns != 0) {
        if (now - control->synth_ir_on_ns >= SYNTH_IR_HIGH_NS) {
            control->synth_ir_on_ns = 0;
            event->timestamp_ns = now;
            event->active = 0;
            return 1;
        }
        return 0;
    }
    if (has_frame && (!control->cam_last_frame_valid ||
                      frame_id != control->cam_last_frame_id)) {
        control->cam_last_frame_id = frame_id;
        control->cam_last_frame_valid = 1;
        if (has_detection &&
            (double)score >= control->cfg.camera_trigger_score) {
            control->cam_consecutive++;
            control->cam_absent = 0;
        } else {
            control->cam_consecutive = 0;
            if (++control->cam_absent >= 2) {
                control->cam_armed = 1;
            }
        }
    }
    if (!control->cam_armed && control->cam_last_trigger_ns != 0 &&
        now - control->cam_last_trigger_ns >=
            ms_ns(control->cfg.camera_trigger_rearm_ms)) {
        control->cam_armed = 1;
    }
    if (control->state == CTRL_ARMED && control->cam_armed &&
        control->cam_consecutive >= control->cfg.camera_trigger_frames) {
        control->cam_armed = 0;
        control->cam_consecutive = 0;
        control->cam_last_trigger_ns = now;
        control->synth_ir_on_ns = now;
        event->timestamp_ns = now;
        event->active = 1;
        log_info("control: disparo por camara frame_id=%llu score=%.2f",
                 (unsigned long long)frame_id, (double)score);
        return 1;
    }
    return 0;
}

static int poll_ir(cafesort_control_t *control, uint64_t now,
                   cafesort_ir_event_t *event)
{
    uint64_t period_ns;

    if (!control->inject && control->opts.synthetic_ir_ms <= 0) {
        return cafesort_ir_poll(&control->ir, now, event);
    }
    period_ns = ms_ns(control->inject ? INJECT_IR_PERIOD_MS
                                      : control->opts.synthetic_ir_ms);
    if (control->synth_ir_on_ns != 0) {
        if (now - control->synth_ir_on_ns >= SYNTH_IR_HIGH_NS) {
            control->synth_ir_on_ns = 0;
            event->timestamp_ns = now;
            event->active = 0;
            return 1;
        }
        return 0;
    }
    if (control->state == CTRL_ARMED &&
        (control->synth_ir_last_ns == 0 ||
         now - control->synth_ir_last_ns >= period_ns)) {
        control->synth_ir_on_ns = now;
        control->synth_ir_last_ns = now;
        event->timestamp_ns = now;
        event->active = 1;
        return 1;
    }
    return 0;
}

static int class_id_for(const char *name)
{
    static const char *const names[] = {"maduro", "pinton", "verde", "negro"};
    for (int i = 0; i < 4; i++) {
        if (strcmp(name, names[i]) == 0) {
            return i;
        }
    }
    return -1;
}

/* Evento FW-06: copia por valor a la cola estatica; no bloquea ni reserva.
 * Sin clase valida (no_frame/no_detection) no hay evento: solo contador. */
static void telemetry_emit(cafesort_control_t *control, uint64_t now,
                           const char *class_name, float score,
                           uint64_t frame_id, double weight,
                           double decision_ms, const char *result,
                           const char *fault)
{
    cafesort_telemetry_event_t ev;
    int class_id;
    struct timespec wall;

    if (control->opts.telemetry == NULL) {
        return;
    }
    class_id = class_id_for(class_name);
    if (class_id < 0) {
        return;
    }
    memset(&ev, 0, sizeof(ev));
    ev.frame_id = frame_id;
    ev.ts_mono_ns = control->ir_ns;
    if (clock_gettime(CLOCK_REALTIME, &wall) == 0) {
        uint64_t wall_ms = (uint64_t)wall.tv_sec * 1000ULL +
                           (uint64_t)wall.tv_nsec / 1000000ULL;
        uint64_t since_ir_ms = now > control->ir_ns
                                   ? (now - control->ir_ns) / 1000000ULL
                                   : 0;
        ev.ts_ms = wall_ms > since_ir_ms ? wall_ms - since_ir_ms : wall_ms;
    }
    ev.class_id = class_id;
    snprintf(ev.class_name, sizeof(ev.class_name), "%s", class_name);
    ev.score = score;
    if (class_id == control->at_ir_meta.class_id) {
        memcpy(ev.bbox, control->at_ir_meta.bbox, sizeof(ev.bbox));
    }
    ev.has_weight = !isnan(weight);
    ev.weight_g = ev.has_weight ? (float)weight : 0.0f;
    ev.latency_decode_ms = control->at_ir_meta.decode_ms;
    ev.latency_infer_ms = control->at_ir_meta.infer_ms;
    ev.latency_post_ms = control->at_ir_meta.post_ms;
    ev.latency_total_ms = control->at_ir_meta.total_ms;
    ev.decision_ms = (float)decision_ms;
    snprintf(ev.result, sizeof(ev.result), "%s", result);
    snprintf(ev.gate, sizeof(ev.gate), "%s",
             strcmp(result, "maduro") == 0    ? "mg90s"
             : strcmp(result, "rechazo") == 0 ? "sg90"
                                              : "none");
    snprintf(ev.belt_state, sizeof(ev.belt_state), "%s",
             control->faulted ? "fault"
             : cafesort_motor_running(&control->motor) ? "running"
                                                       : "stopped");
    snprintf(ev.fault, sizeof(ev.fault), "%s", fault != NULL ? fault : "");
    ev.synthetic = (control->inject || control->opts.synthetic_ir_ms > 0) ? 1
                                                                          : 0;
    (void)cafesort_telemetry_push(control->opts.telemetry, &ev);
}

static void finish_discard(cafesort_control_t *control, uint64_t now,
                           const char *reason)
{
    trace_write(control, now, control->at_ir_frame_id, control->at_ir_class,
                control->at_ir_score, "null",
                (double)(now - control->ir_ns) / 1e6, "descartado", reason);
    if (strcmp(reason, "stale_frame") == 0 && control->at_ir_has_detection) {
        /* Sin actuacion: result=paso, gate=none, fault=stale_frame. */
        telemetry_emit(control, now, control->at_ir_class, control->at_ir_score,
                       control->at_ir_frame_id, NAN,
                       (double)(now - control->ir_ns) / 1e6, "paso",
                       "stale_frame");
    }
    control->pending_valid = 0;
    control->clear_ns = now;
    set_state(control, CTRL_CLEARING, now);
}

/* stop_go: deteccion con la banda en marcha -> parar y votar la clase. */
static void inspect_start(cafesort_control_t *control, uint64_t now)
{
    control->inspecting = 1;
    control->inspect_since_ns = now;
    control->inspect_last_valid = 0;
    control->inspect_frames = 0;
    for (int c = 0; c < 4; c++) {
        control->vote_count[c] = 0;
        control->vote_best[c] = 0.0f;
        control->vote_frame_id[c] = 0;
    }
    /* El evento de disparo no debe contar como IR sostenido. */
    control->synth_ir_on_ns = 0;
    control->ir_active_since_ns = 0;
    cafesort_motor_stop(&control->motor);
    log_info("control: grano detectado; clasificando con la banda quieta");
}

/* Vota con frames capturados despues de asentarse la banda. Al terminar
 * reanuda la banda y entrega el resultado a AT_IR con ir_ns = ahora: el grano
 * estuvo quieto, asi que su posicion corresponde al instante de reanudar. */
static void inspect_step(cafesort_control_t *control, uint64_t now,
                         int has_frame, uint64_t frame_id, uint64_t recv_ns,
                         int has_detection, const char *class_name,
                         float score)
{
    uint64_t settle_end =
        control->inspect_since_ns + ms_ns(control->cfg.stop_settle_ms);
    int winner = -1;
    int total_votes = 0;

    if (has_frame && now >= settle_end && recv_ns >= settle_end &&
        (!control->inspect_last_valid ||
         frame_id != control->inspect_last_frame_id)) {
        control->inspect_last_frame_id = frame_id;
        control->inspect_last_valid = 1;
        control->inspect_frames++;
        if (has_detection &&
            (double)score >= control->cfg.camera_trigger_score) {
            int c = class_id_for(class_name);
            if (c == 3 && (double)score < control->cfg.negro_min_score) {
                /* Negro con poca confianza: en este banco son maduros. */
                log_info("control: negro score=%.2f < %.2f; se cuenta como %s",
                         (double)score, control->cfg.negro_min_score,
                         control->cfg.negro_low_class == 0 ? "maduro"
                                                           : "nada");
                c = control->cfg.negro_low_class;
            }
            if (c >= 0) {
                control->vote_count[c]++;
                if (score > control->vote_best[c]) {
                    control->vote_best[c] = score;
                }
                control->vote_frame_id[c] = frame_id;
                memset(&control->vote_meta[c], 0, sizeof(control->vote_meta[c]));
                control->vote_meta[c].class_id = c;
                if (control->latest != NULL) {
                    cafesort_latest_get_meta(control->latest,
                                             &control->vote_meta[c]);
                }
            }
        }
    }
    if (control->inspect_frames < control->cfg.stop_classify_frames &&
        now - control->inspect_since_ns < ms_ns(control->cfg.stop_max_ms)) {
        return;
    }

    for (int c = 0; c < 4; c++) {
        total_votes += control->vote_count[c];
        if (control->vote_count[c] == 0) {
            continue;
        }
        if (winner < 0 ||
            control->vote_count[c] > control->vote_count[winner] ||
            (control->vote_count[c] == control->vote_count[winner] &&
             control->vote_best[c] > control->vote_best[winner])) {
            winner = c;
        }
    }

    control->inspecting = 0;
    control->ir_ns = now;
    control->at_ir_has_frame = control->inspect_frames > 0;
    control->at_ir_recv_ns = now;
    memset(&control->at_ir_meta, 0, sizeof(control->at_ir_meta));
    if (winner >= 0) {
        static const char *const names[] = {"maduro", "pinton", "verde",
                                            "negro"};
        control->at_ir_has_detection = 1;
        control->at_ir_frame_id = control->vote_frame_id[winner];
        control->at_ir_score = control->vote_best[winner];
        snprintf(control->at_ir_class, sizeof(control->at_ir_class), "%s",
                 names[winner]);
        control->at_ir_meta = control->vote_meta[winner];
        /* LED de la clase en cuanto se conoce (verde/amarillo/rojo). */
        (void)cafesort_leds_apply_class(&control->leds, names[winner]);
        log_info("control: clasificado con banda quieta clase=%s votos=%d/%d "
                 "frames=%d score=%.2f",
                 names[winner], control->vote_count[winner], total_votes,
                 control->inspect_frames, (double)control->vote_best[winner]);
    } else {
        control->at_ir_has_detection = 0;
        control->at_ir_frame_id = control->inspect_last_frame_id;
        control->at_ir_score = 0.0f;
        control->at_ir_class[0] = '\0';
        control->at_ir_meta.class_id = -1;
        log_info("control: sin deteccion con banda quieta (frames=%d)",
                 control->inspect_frames);
    }

    /* Solo con clase conocida la banda avanza y lleva el grano a su
     * compuerta; sin deteccion se queda quieta esperando. */
    if (winner >= 0) {
        cafesort_motor_start(&control->motor, nominal_steps_s(&control->cfg),
                             (double)control->cfg.accel_steps_s2);
    }
    control->last_step_check_ns = now;
    control->last_step_count = cafesort_motor_steps(&control->motor);
    control->cam_armed = 0;
    control->cam_consecutive = 0;
    control->cam_last_trigger_ns = now;
    set_state(control, CTRL_AT_IR, now);
}

void cafesort_control_fsm_tick(cafesort_control_t *control, uint64_t now)
{
    uint64_t frame_id = 0;
    uint64_t recv_ns = 0;
    char class_name[CAFESORT_CLASS_NAME_MAX] = "";
    float score = 0.0f;
    int has_frame = 0;
    int has_detection = 0;
    cafesort_ir_event_t ir_event;
    int ir_polled;

    if (control == NULL) {
        return;
    }
    control->now_ns = now;
    memset(&ir_event, 0, sizeof(ir_event));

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
    if (has_frame &&
        control->opts.fault_inject == CAFESORT_FAULT_INJECT_STALE) {
        recv_ns = recv_ns > STALE_INJECT_NS ? recv_ns - STALE_INJECT_NS : 0;
    }
    if (has_frame) {
        if (!control->first_frame_seen || !control->last_frame_id_valid ||
            frame_id != control->last_frame_id) {
            control->last_frame_ns = now;
            control->last_frame_id = frame_id;
            control->last_frame_id_valid = 1;
        }
        control->first_frame_seen = 1;
    }

    if (control->state == CTRL_FAULT) {
        if (control->buzzer_off_ns != 0 && now >= control->buzzer_off_ns) {
            (void)cafesort_buzzer_set(&control->buzzer, 0);
            control->buzzer_off_ns = 0;
            log_info("control: FAULT buzzer off");
        }
        if (!control->fault_hold_logged &&
            now - control->fault_since_ns >
                (uint64_t)control->cfg.fault_hold_max_s * 1000000000ULL) {
            control->fault_hold_logged = 1;
            log_error("control: FAULT_HOLD; requiere corte manual de VMOT");
            buzzer_pulse(control, now, FAULT_BUZZER_MS);
        }
        return;
    }

    if (control->state == CTRL_IDLE) {
        /* Los sensores y actuadores ya se comprobaron al abrir. */
        set_state(control, CTRL_WAIT_FRAME, now);
        return;
    }

    if (control->state == CTRL_WAIT_FRAME) {
        if (!has_frame) {
            /* Sin frames el motor no arranca: esperar es seguro. Solo se
             * avisa cada FIRST_FRAME_TIMEOUT_NS; no hay FAULT ni reinicio. */
            if (now - control->state_since_ns > FIRST_FRAME_TIMEOUT_NS) {
                log_info("control: esperando frames de la camara (TCP %u); "
                         "motor detenido",
                         (unsigned)control->cfg.port);
                control->state_since_ns = now;
            }
            return;
        }
        control->last_frame_ns = now;
        cafesort_motor_set_direction(&control->motor, 1);
        if (control->cfg.stop_go) {
            log_info("control: banda quieta esperando grano bajo la camara");
        } else {
            cafesort_motor_start(&control->motor,
                                 nominal_steps_s(&control->cfg),
                                 (double)control->cfg.accel_steps_s2);
            log_info("control: motor start target=%.1f accel=%.1f",
                     nominal_steps_s(&control->cfg),
                     (double)control->cfg.accel_steps_s2);
        }
        control->motor_started_ns = now;
        control->last_step_check_ns = now;
        control->last_step_count = cafesort_motor_steps(&control->motor);
        set_state(control, CTRL_ARMED, now);
        return;
    }

    if (!control->inject &&
        now - control->last_frame_ns > ms_ns(control->cfg.watchdog_ms)) {
        control_fault(control, now, "sin frame >500ms");
        return;
    }

    check_motor_watchdog(control, now);
    if (control->faulted) {
        return;
    }

    if (control->inspecting) {
        inspect_step(control, now, has_frame, frame_id, recv_ns, has_detection,
                     class_name, score);
        return;
    }

    if (control->cfg.trigger_camera && !control->inject &&
        control->opts.synthetic_ir_ms <= 0) {
        ir_polled = poll_camera(control, now, &ir_event, has_frame, frame_id,
                                has_detection, score);
    } else {
        ir_polled = poll_ir(control, now, &ir_event);
    }
    if (ir_polled < 0) {
        control_fault(control, now, "IR lectura");
        return;
    }
    if (ir_polled > 0) {
        if (ir_event.active) {
            if (control->ir_active_since_ns == 0) {
                control->ir_active_since_ns =
                    ir_event.timestamp_ns != 0 ? ir_event.timestamp_ns : now;
            }
            if (control->state == CTRL_ARMED && control->cfg.stop_go) {
                inspect_start(control, now);
                return;
            }
            if (control->state == CTRL_ARMED) {
                /* Flanco IR: se congela el frame mas reciente. */
                control->ir_ns = control->ir_active_since_ns;
                control->at_ir_has_frame = has_frame;
                control->at_ir_has_detection = has_detection;
                control->at_ir_frame_id = frame_id;
                control->at_ir_recv_ns = recv_ns;
                control->at_ir_score = score;
                snprintf(control->at_ir_class, sizeof(control->at_ir_class),
                         "%s", class_name);
                memset(&control->at_ir_meta, 0, sizeof(control->at_ir_meta));
                control->at_ir_meta.class_id = class_id_for(class_name);
                if (control->latest != NULL) {
                    cafesort_latest_get_meta(control->latest,
                                             &control->at_ir_meta);
                }
                log_info("control: IR active frame_id=%llu age_ms=%.1f "
                         "detection=%d class=%s",
                         (unsigned long long)frame_id,
                         has_frame ? (double)(now - recv_ns) / 1e6 : -1.0,
                         has_detection, class_name[0] ? class_name : "none");
                set_state(control, CTRL_AT_IR, now);
                return;
            }
            if (control->state == CTRL_AT_IR ||
                control->state == CTRL_DECIDED ||
                control->state == CTRL_ACTUATING ||
                control->state == CTRL_CLEARING) {
                note_conflict(control, now);
                if (control->faulted) {
                    return;
                }
            }
        } else {
            control->ir_active_since_ns = 0;
        }
    }

    if (control->ir_active_since_ns != 0 &&
        now - control->ir_active_since_ns > IR_STUCK_NS) {
        control_fault(control, now, "IR activo >2s");
        return;
    }

    if (control->state == CTRL_AT_IR) {
        uint64_t age_ns = control->ir_ns >= control->at_ir_recv_ns
                              ? control->ir_ns - control->at_ir_recv_ns
                              : 0;
        if (!control->at_ir_has_frame) {
            control->no_detection++;
            finish_discard(control, now, "no_frame");
        } else if (age_ns > ms_ns(control->cfg.frame_max_age_ms)) {
            control->stale_frame++;
            log_info("control: stale_frame age_ms=%.1f; no se actua",
                     (double)age_ns / 1e6);
            finish_discard(control, now, "stale_frame");
        } else if (!control->at_ir_has_detection) {
            control->no_detection++;
            finish_discard(control, now, "no_detection");
        } else {
            control->pending_valid = 1;
            snprintf(control->pending_class, sizeof(control->pending_class),
                     "%s", control->at_ir_class);
            control->pending_score = control->at_ir_score;
            control->pending_frame_id = control->at_ir_frame_id;
            control->decision_ns = now;
            control->due_ns =
                control->ir_ns +
                (control->cfg.trigger_camera
                     ? camera_delay_ns(&control->cfg, control->at_ir_class)
                     : delay_ns(&control->cfg));
            control->grains++;
            set_state(control, CTRL_DECIDED, now);
        }
        return;
    }

    if (control->state == CTRL_DECIDED) {
        if (now >= control->due_ns) {
            if (apply_decision(control) != 0) {
                control_fault(control, now, "servo fuera de rango");
                return;
            }
            control->actuation_ns = now;
            set_state(control, CTRL_ACTUATING, now);
        }
        return;
    }

    if (control->state == CTRL_ACTUATING) {
        if (now - control->actuation_ns >= ms_ns(control->cfg.gate_dwell_ms)) {
            double weight = NAN;
            char weight_text[32];

            if (close_gate(control) != 0) {
                control_fault(control, now, "servo fuera de rango");
                return;
            }
            if (control->sensors_started) {
                weight = cafesort_sensors_weight_for(
                    &control->sensors, control->ir_ns, &control->cfg);
            }
            if (isnan(weight)) {
                snprintf(weight_text, sizeof(weight_text), "null");
            } else {
                snprintf(weight_text, sizeof(weight_text), "%.2f", weight);
            }
            trace_write(control, now, control->pending_frame_id,
                        control->pending_class, control->pending_score,
                        weight_text,
                        (double)(control->decision_ns - control->ir_ns) / 1e6,
                        result_for(control->pending_class), "ok");
            telemetry_emit(control, now, control->pending_class,
                           control->pending_score, control->pending_frame_id,
                           weight,
                           (double)(control->decision_ns - control->ir_ns) / 1e6,
                           result_for(control->pending_class), NULL);
            control->pending_valid = 0;
            control->clear_ns = now;
            set_state(control, CTRL_CLEARING, now);
        }
        return;
    }

    if (control->state == CTRL_CLEARING) {
        if (now - control->clear_ns >= CLEAR_MIN_NS &&
            (control->ir_active_since_ns == 0 ||
             now - control->clear_ns >= CLEAR_MAX_NS)) {
            (void)cafesort_buzzer_set(&control->buzzer, 0);
            if (control->cfg.stop_go) {
                cafesort_motor_stop(&control->motor);
                log_info("control: grano entregado; banda quieta esperando");
            }
            set_state(control, CTRL_ARMED, now);
        }
        return;
    }
}

void cafesort_control_motor_tick(cafesort_control_t *control, double dt_s)
{
    if (control == NULL || control->faulted) {
        return;
    }
    if (control->opts.fault_inject == CAFESORT_FAULT_INJECT_STALL &&
        control->motor_started_ns != 0 &&
        control->now_ns - control->motor_started_ns > STALL_INJECT_AFTER_NS) {
        return; /* Simula un driver que deja de recibir pasos. */
    }
    cafesort_motor_tick(&control->motor, dt_s);
}

void cafesort_control_environment(cafesort_control_t *control,
                                  double *temp_c, double *humidity,
                                  int *valid, uint64_t *hx_fail,
                                  uint64_t *dht_fail)
{
    if (valid != NULL) *valid = 0;
    if (hx_fail != NULL) *hx_fail = 0;
    if (dht_fail != NULL) *dht_fail = 0;
    if (control == NULL || !control->sensors_started) {
        return;
    }
    cafesort_sensors_environment(&control->sensors, temp_c, humidity, valid);
    cafesort_sensors_failures(&control->sensors, hx_fail, dht_fail);
}

void cafesort_control_snapshot(const cafesort_control_t *control,
                               cafesort_control_snapshot_t *snapshot)
{
    cafesort_control_t *mutable_control = (cafesort_control_t *)control;

    if (control == NULL || snapshot == NULL) {
        return;
    }
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->state = control->state;
    snapshot->faulted = control->faulted;
    snapshot->fault_hold = control->fault_hold_logged;
    snapshot->gate = control->gate;
    snapshot->pulse_maduro_us =
        cafesort_pwm_get_pulse(&mutable_control->pwm, CAFESORT_PWM_MADURO);
    snapshot->pulse_negro_us =
        cafesort_pwm_get_pulse(&mutable_control->pwm, CAFESORT_PWM_NEGRO);
    snapshot->motor_steps = cafesort_motor_steps(&control->motor);
    snapshot->stale_frame = control->stale_frame;
    snapshot->no_detection = control->no_detection;
    snapshot->gate_conflict = control->gate_conflict;
    snapshot->motor_stall = control->motor_stall;
    snapshot->grains = control->grains;
    snapshot->trace_rows = control->trace_rows;
    snprintf(snapshot->fault_reason, sizeof(snapshot->fault_reason), "%s",
             control->fault_reason);
}

static void *control_thread(void *arg)
{
    cafesort_control_t *control = arg;
    uint64_t next = cafesort_now_ns();
    uint64_t last = next;
    uint64_t last_motor_log = next;
    uint64_t last_sensor_log = next;
    uint64_t tick_prev_ns = next;
    uint64_t max_tick_gap_ns = 0;
    uint64_t late_ticks = 0;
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
        if (now - tick_prev_ns > 1000000ULL) {
            late_ticks++;
        }
        if (now - tick_prev_ns > max_tick_gap_ns) {
            max_tick_gap_ns = now - tick_prev_ns;
        }
        tick_prev_ns = now;
        cafesort_control_motor_tick(control, dt);
        if (now - last_motor_log >= 1000000000ULL) {
            log_info("control: timing late_ticks=%llu max_tick_gap_us=%.0f "
                     "step_min_us=%.0f step_max_us=%.0f double_steps=%llu",
                     (unsigned long long)late_ticks,
                     (double)max_tick_gap_ns / 1000.0,
                     (double)control->motor.stats_min_interval_ns / 1000.0,
                     (double)control->motor.stats_max_interval_ns / 1000.0,
                     (unsigned long long)control->motor.stats_double_steps);
            late_ticks = 0;
            max_tick_gap_ns = 0;
            control->motor.stats_min_interval_ns = 0;
            control->motor.stats_max_interval_ns = 0;
            control->motor.stats_double_steps = 0;
            log_info("control: state=%d speed=%.1f target=%.1f steps=%llu "
                     "grains=%llu stale=%llu nodet=%llu conflict=%llu "
                     "stall=%llu",
                     (int)control->state, control->motor.speed_steps_s,
                     control->motor.target_steps_s,
                     (unsigned long long)cafesort_motor_steps(&control->motor),
                     (unsigned long long)control->grains,
                     (unsigned long long)control->stale_frame,
                     (unsigned long long)control->no_detection,
                     (unsigned long long)control->gate_conflict,
                     (unsigned long long)control->motor_stall);
            last_motor_log = now;
            if (control->sensors_started &&
                now - last_sensor_log >= 10000000000ULL) {
                int32_t median = 0;
                int32_t minimum = 0;
                int32_t maximum = 0;
                double temperature = 0.0;
                double humidity = 0.0;
                int env_valid = 0;
                uint64_t hx_fail = 0;
                uint64_t dht_fail = 0;
                int used = cafesort_sensors_hx_stats(&control->sensors, 64,
                                                     &median, &minimum,
                                                     &maximum);
                cafesort_sensors_environment(&control->sensors, &temperature,
                                             &humidity, &env_valid);
                cafesort_sensors_failures(&control->sensors, &hx_fail,
                                          &dht_fail);
                log_info("sensors: hx_n=%d hx_median=%ld hx_pp=%ld "
                         "temp_c=%.1f hum=%.1f env_valid=%d hx_fail=%llu "
                         "dht_fail=%llu",
                         used, (long)median, (long)(maximum - minimum),
                         temperature, humidity, env_valid,
                         (unsigned long long)hx_fail,
                         (unsigned long long)dht_fail);
                last_sensor_log = now;
            }
        }
        if (++fsm_counter >= CONTROL_FSM_DIVIDER) {
            fsm_counter = 0;
            cafesort_control_fsm_tick(control, now);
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

static void release_hw(cafesort_control_t *control)
{
    if (control->trace_fd >= 0) {
        close(control->trace_fd);
        control->trace_fd = -1;
    }
    if (control->sensors_started) {
        cafesort_sensors_stop(&control->sensors);
        control->sensors_started = 0;
    }
    cafesort_ir_close(&control->ir);
    cafesort_buzzer_close(&control->buzzer);
    cafesort_leds_close(&control->leds);
    cafesort_pwm_stop(&control->pwm);
    cafesort_motor_close(&control->motor);
}

int cafesort_control_start(cafesort_control_t **out,
                           const cafesort_config_t *cfg,
                           cafesort_latest_t *latest,
                           const char *inject_class,
                           const char *trace_path)
{
    return cafesort_control_start_ex(out, cfg, latest, inject_class,
                                     trace_path, NULL, cafesort_now_ns());
}

int cafesort_control_start_ex(cafesort_control_t **out,
                              const cafesort_config_t *cfg,
                              cafesort_latest_t *latest,
                              const char *inject_class,
                              const char *trace_path,
                              const cafesort_control_opts_t *opts,
                              uint64_t now_ns)
{
    cafesort_control_t *control;
    pthread_attr_t attr;
    struct sched_param sp;
    int rc;

    if (out == NULL || cfg == NULL) {
        return -1;
    }
    *out = NULL;
    /* Unica reserva: al arrancar, fuera del tick. */
    control = calloc(1, sizeof(*control));
    if (control == NULL) {
        return -1;
    }
    control->cfg = *cfg;
    if (opts != NULL) {
        control->opts = *opts;
    }
    if (control->opts.fault_inject == CAFESORT_FAULT_INJECT_SERVO) {
        control->cfg.servo_open_us = CAFESORT_PWM_MAX_US + 500;
        control->cfg.servo_maduro_open_us = CAFESORT_PWM_MAX_US + 500;
        control->cfg.servo_negro_open_us = CAFESORT_PWM_MAX_US + 500;
        log_info("control: fault inject servo_open_us=%d",
                 control->cfg.servo_open_us);
    }
    for (int servo = 0; servo < 2; servo++) {
        control->open_us[servo] = cafesort_config_servo_us(&control->cfg, servo, 1);
        control->rest_us[servo] = cafesort_config_servo_us(&control->cfg, servo, 0);
    }
    log_info("control: servo maduro reposo=%d desvio=%d; negro reposo=%d "
             "desvio=%d",
             control->rest_us[0], control->open_us[0], control->rest_us[1],
             control->open_us[1]);
    control->latest = latest;
    control->inject = inject_class != NULL && *inject_class != '\0';
    if (control->inject) {
        snprintf(control->inject_class, sizeof(control->inject_class), "%s",
                 inject_class);
    }
    control->state = CTRL_IDLE;
    control->started_ns = now_ns;
    control->state_since_ns = now_ns;
    control->now_ns = now_ns;
    control->trace_fd = -1;
    control->cam_armed = 1;
    if (cfg->stop_go) {
        log_info("control: banda PARA Y CLASIFICA (asentar %d ms, %d frames, "
                 "tope %d ms)",
                 cfg->stop_settle_ms, cfg->stop_classify_frames,
                 cfg->stop_max_ms);
    }
    if (cfg->trigger_camera) {
        log_info("control: disparo por CAMARA (%d frames, score>=%.2f, "
                 "rearme %d ms, retardo %d ms); IR ignorado",
                 cfg->camera_trigger_frames, cfg->camera_trigger_score,
                 cfg->camera_trigger_rearm_ms, cfg->camera_trigger_delay_ms);
    }

    if (cafesort_motor_open(&control->motor, cfg->pin_step, cfg->pin_dir) != 0) {
        log_error("control: motor no disponible");
        free(control);
        return -1;
    }
    control->motor.stats_enabled = 1;
    if (cafesort_pwm_start(&control->pwm, cfg->pin_servo_maduro,
                           cfg->pin_servo_negro) != 0) {
        log_error("control: PWM no disponible");
        cafesort_motor_close(&control->motor);
        free(control);
        return -1;
    }
    /* Pulsos solo durante el movimiento (+ dwell): en reposo la senal queda
     * baja y el jitter del PWM por software no hace "buscar" al servo. */
    cafesort_pwm_set_hold_ms(&control->pwm, CAFESORT_SERVO_HOLD_MS);
    set_neutral(control); /* paletas a reposo al arrancar */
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
    if (!control->opts.no_sensors) {
        if (cafesort_sensors_start(&control->sensors, cfg) == 0) {
            control->sensors_started = 1;
        } else {
            log_error("control: sensores no disponibles; sigo solo con control");
        }
    }

    if (trace_path == NULL) {
        (void)mkdir(DEFAULT_TRACE_DIR, 0755);
        trace_path = DEFAULT_TRACE_PATH;
    }
    control->trace_fd = open(trace_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (control->trace_fd >= 0) {
        static const char header[] =
            "frame_id,class,score,weight_g,decision_ms,actuate_ms,result,"
            "reason,synthetic\n";
        ssize_t written = write(control->trace_fd, header, sizeof(header) - 1);
        if (written != (ssize_t)(sizeof(header) - 1)) {
            log_error("control: no pude escribir cabecera de traza");
        }
    } else {
        log_error("control: no pude abrir la traza %s", trace_path);
    }

    if (control->opts.no_thread) {
        *out = control;
        return 0;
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
        release_hw(control);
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
    } else {
        cafesort_motor_estop(&control->motor);
        set_neutral(control);
        (void)cafesort_leds_all_off(&control->leds);
        (void)cafesort_buzzer_set(&control->buzzer, 0);
    }
    release_hw(control);
    free(control);
}
