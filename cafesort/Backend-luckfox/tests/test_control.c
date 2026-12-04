/* Tests host de la FSM de control con reloj falso y GPIO simulado.
 * Cubre B6 (reloj falso), C1 (8 estados y timeouts), C2 (correlacion y
 * stale_frame), C3 (failsafe), C5/C6 (traza y ausencia de malloc en el tick).
 * Ningun test usa sleep real: el reloj lo avanza el propio test. */
#include "core/config.h"
#include "core/control.h"
#include "core/latest.h"
#include "gpio_sim.h"
#include "telemetry/telemetry.h"

/* Cola de telemetria opcional para los tests FW-06 (NULL = sin telemetria). */
static cafesort_telemetry_t *g_harness_telemetry;

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PIN_STEP 66
#define PIN_DIR 67
#define PIN_IR 55
#define PIN_LED_ROJO 70
#define PIN_BUZZER 48

#define MS 1000000ULL
#define TICK_NS 500000ULL
#define FSM_DIVIDER 40

static int failures;
static int checks;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            failures++;                                                        \
        }                                                                      \
    } while (0)

/* --- conteo de malloc/calloc durante el tick --- */
void *__real_malloc(size_t size);
void *__real_calloc(size_t n, size_t size);
void *__real_realloc(void *ptr, size_t size);
static int alloc_window;
static int alloc_in_tick;

void *__wrap_malloc(size_t size)
{
    if (alloc_window) alloc_in_tick++;
    return __real_malloc(size);
}

void *__wrap_calloc(size_t n, size_t size)
{
    if (alloc_window) alloc_in_tick++;
    return __real_calloc(n, size);
}

void *__wrap_realloc(void *ptr, size_t size)
{
    if (alloc_window) alloc_in_tick++;
    return __real_realloc(ptr, size);
}

/* --- arnes: reloj falso, camara simulada y registro de estados --- */
typedef struct {
    cafesort_control_t *control;
    cafesort_latest_t latest;
    uint64_t now;
    int tick;
    int camera_on;
    int camera_detection;
    char camera_class[16];
    uint64_t camera_age_ns; /* edad artificial del frame al publicarlo */
    uint64_t camera_period_ns;
    uint64_t camera_last_ns;
    uint64_t frame_id;
    cafesort_control_state_t seen[256];
    int seen_count;
    int fsm_ticks;
    char trace_path[64];
} harness_t;

static void harness_record(harness_t *h)
{
    cafesort_control_snapshot_t snap;
    cafesort_control_snapshot(h->control, &snap);
    if (h->seen_count == 0 || h->seen[h->seen_count - 1] != snap.state) {
        if (h->seen_count < (int)(sizeof(h->seen) / sizeof(h->seen[0]))) {
            h->seen[h->seen_count++] = snap.state;
        }
    }
}

static void advance_ms(harness_t *h, uint64_t ms)
{
    uint64_t ticks = ms * MS / TICK_NS;
    for (uint64_t i = 0; i < ticks; i++) {
        h->now += TICK_NS;
        if (h->camera_on && h->now - h->camera_last_ns >= h->camera_period_ns) {
            h->camera_last_ns = h->now;
            h->frame_id++;
            {
                static const char *const names[] = {"maduro", "pinton",
                                                    "verde", "negro"};
                cafesort_latest_meta_t meta;
                memset(&meta, 0, sizeof(meta));
                meta.class_id = -1;
                for (int c = 0; c < 4; c++) {
                    if (strcmp(names[c], h->camera_class) == 0) {
                        meta.class_id = c;
                    }
                }
                meta.bbox[0] = 120.0f;
                meta.bbox[1] = 80.0f;
                meta.bbox[2] = 260.0f;
                meta.bbox[3] = 240.0f;
                meta.decode_ms = 120.0f;
                meta.infer_ms = 99.0f;
                meta.post_ms = 28.0f;
                meta.total_ms = 255.0f;
                cafesort_latest_set_ex(&h->latest, h->frame_id,
                                       h->now - h->camera_age_ns,
                                       h->camera_class, 0.9f,
                                       h->camera_detection, &meta);
            }
        }
        alloc_window = 1;
        cafesort_control_motor_tick(h->control, (double)TICK_NS / 1e9);
        if (++h->tick >= FSM_DIVIDER) {
            h->tick = 0;
            h->fsm_ticks++;
            cafesort_control_fsm_tick(h->control, h->now);
        }
        alloc_window = 0;
        harness_record(h);
    }
}

static cafesort_config_t base_config(void)
{
    cafesort_config_t cfg;
    cafesort_config_defaults(&cfg);
    cfg.belt_speed_m_s = 0.10;
    cfg.ir_to_gate_cm = 10.0;
    cfg.reaction_ms = 500;
    cfg.frame_max_age_ms = 250;
    cfg.gate_dwell_ms = 300;
    cfg.watchdog_ms = 500;
    cfg.fault_hold_max_s = 300;
    cfg.servo_closed_us = 1500; /* reposo = neutro 1,5 ms en estos tests */
    cfg.servo_open_us = 2000;
    return cfg;
}

static void harness_open(harness_t *h, const char *name,
                         const cafesort_config_t *cfg,
                         cafesort_fault_inject_t fault)
{
    cafesort_control_opts_t opts;

    memset(h, 0, sizeof(*h));
    gpio_sim_reset();
    gpio_sim_set_input(PIN_IR, 1); /* E18-D80NK activo en bajo: 1 = libre */
    cafesort_latest_init(&h->latest);
    h->now = 1000 * MS;
    h->camera_period_ns = 100 * MS; /* ~10 fps */
    h->camera_detection = 1;
    snprintf(h->camera_class, sizeof(h->camera_class), "maduro");
    snprintf(h->trace_path, sizeof(h->trace_path), "/tmp/cafesort_%s_%d.csv",
             name, (int)getpid());
    unlink(h->trace_path);

    memset(&opts, 0, sizeof(opts));
    opts.no_thread = 1;
    opts.no_sensors = 1;
    opts.fault_inject = fault;
    opts.telemetry = g_harness_telemetry;
    if (cafesort_control_start_ex(&h->control, cfg, &h->latest, NULL,
                                  h->trace_path, &opts, h->now) != 0) {
        fprintf(stderr, "FAIL: no pude abrir control (%s)\n", name);
        failures++;
        exit(1);
    }
    harness_record(h);
}

static void harness_close(harness_t *h)
{
    cafesort_control_stop(h->control);
    cafesort_latest_destroy(&h->latest);
    unlink(h->trace_path);
}

static cafesort_control_snapshot_t snap_of(harness_t *h)
{
    cafesort_control_snapshot_t s;
    cafesort_control_snapshot(h->control, &s);
    return s;
}

/* Arranca la camara y lleva la FSM hasta ARMED con el motor en marcha. */
static void bring_to_armed(harness_t *h)
{
    h->camera_on = 1;
    advance_ms(h, 1500);
}

static void ir_pulse(harness_t *h, uint64_t active_ms)
{
    gpio_sim_set_input(PIN_IR, 0);
    advance_ms(h, active_ms);
    gpio_sim_set_input(PIN_IR, 1);
}

static int seen_in_order(const harness_t *h,
                         const cafesort_control_state_t *expected, int n)
{
    int j = 0;
    for (int i = 0; i < h->seen_count && j < n; i++) {
        if (h->seen[i] == expected[j]) j++;
    }
    return j == n;
}

static int count_lines(const char *path)
{
    FILE *f = fopen(path, "r");
    int lines = 0;
    int c;
    if (f == NULL) return -1;
    while ((c = fgetc(f)) != EOF) {
        if (c == '\n') lines++;
    }
    fclose(f);
    return lines;
}

static int read_line(const char *path, int index, char *out, size_t size)
{
    FILE *f = fopen(path, "r");
    int i = 0;
    if (f == NULL) return -1;
    while (fgets(out, (int)size, f) != NULL) {
        if (i++ == index) {
            fclose(f);
            return 0;
        }
    }
    fclose(f);
    return -1;
}

static int count_fields(const char *line)
{
    int fields = 1;
    for (const char *p = line; *p && *p != '\n'; p++) {
        if (*p == ',') fields++;
    }
    return fields;
}

/* C1: ciclo valido por los 8 estados (FAULT se cubre aparte) y 50 Hz. */
static void test_valid_cycle(void)
{
    harness_t h;
    cafesort_config_t cfg = base_config();
    cafesort_control_snapshot_t s;
    char line[256];
    static const cafesort_control_state_t cycle[] = {
        CAFESORT_CTRL_IDLE, CAFESORT_CTRL_WAIT_FRAME, CAFESORT_CTRL_ARMED,
        CAFESORT_CTRL_AT_IR, CAFESORT_CTRL_DECIDED, CAFESORT_CTRL_ACTUATING,
        CAFESORT_CTRL_CLEARING, CAFESORT_CTRL_ARMED};

    harness_open(&h, "cycle", &cfg, CAFESORT_FAULT_INJECT_NONE);
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_IDLE);

    /* Sin camara: WAIT_FRAME y el motor no recibe pasos. */
    advance_ms(&h, 1000);
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_WAIT_FRAME);
    CHECK(s.motor_steps == 0);
    CHECK(h.fsm_ticks == 50); /* 1 s a 50 Hz */

    bring_to_armed(&h);
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_ARMED);
    CHECK(s.motor_steps > 0);
    CHECK(gpio_sim_get_value(PIN_DIR) == 1);

    ir_pulse(&h, 100);
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_DECIDED);
    CHECK(s.grains == 1);

    /* delay = 10 cm / 0,10 m/s - 0,5 s = 0,5 s tras el flanco IR. */
    advance_ms(&h, 420);
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_ACTUATING);
    CHECK(s.gate == 2);
    CHECK(s.pulse_maduro_us == 2000);
    CHECK(s.pulse_negro_us == 1500);
    CHECK(gpio_sim_get_value(PIN_BUZZER) == 0);

    advance_ms(&h, 320);
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_CLEARING);
    CHECK(s.pulse_maduro_us == 1500); /* vuelve a su reposo */
    CHECK(s.trace_rows == 1);

    advance_ms(&h, 300);
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_ARMED);
    CHECK(seen_in_order(&h, cycle, (int)(sizeof(cycle) / sizeof(cycle[0]))));
    CHECK(s.faulted == 0);

    /* C5: traza con cabecera + 1 fila y los seis campos obligatorios. */
    CHECK(count_lines(h.trace_path) == 2);
    CHECK(read_line(h.trace_path, 0, line, sizeof(line)) == 0);
    CHECK(strncmp(line, "frame_id,class,score,weight_g,decision_ms", 41) == 0);
    CHECK(read_line(h.trace_path, 1, line, sizeof(line)) == 0);
    CHECK(count_fields(line) == 9);
    CHECK(strstr(line, ",maduro,") != NULL);
    CHECK(strstr(line, ",null,") != NULL);
    CHECK(strstr(line, ",ok,") != NULL);
    harness_close(&h);
}

/* Negro -> SG90 y buzzer; pinton/verde -> paso sin compuerta. */
/* Servos en espejo: SG90 reposo 1750 / desvio 1250 (medido con camara). */
static void test_mirrored_servo(void)
{
    harness_t h;
    cafesort_config_t cfg = base_config();
    cafesort_control_snapshot_t s;

    cfg.servo_negro_closed_us = 1750;
    cfg.servo_negro_open_us = 1250;
    harness_open(&h, "mirror", &cfg, CAFESORT_FAULT_INJECT_NONE);
    s = snap_of(&h);
    CHECK(s.pulse_negro_us == 1750);  /* arranca en reposo */
    CHECK(s.pulse_maduro_us == 1500);
    snprintf(h.camera_class, sizeof(h.camera_class), "negro");
    bring_to_armed(&h);
    ir_pulse(&h, 100);
    advance_ms(&h, 420);
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_ACTUATING);
    CHECK(s.pulse_negro_us == 1250);  /* desvia */
    advance_ms(&h, 320);
    s = snap_of(&h);
    CHECK(s.pulse_negro_us == 1750);  /* vuelve a su lugar */
    h.camera_on = 0;
    advance_ms(&h, 700);
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_FAULT);
    CHECK(s.pulse_negro_us == 1750);  /* FAULT = reposo */
    harness_close(&h);
}

/* trigger=camera: 3 frames con deteccion disparan; actua sin retardo; objeto
 * quieto re-dispara tras rearm_ms; IR fisico ignorado; sin deteccion nada. */
static void test_camera_trigger(void)
{
    harness_t h;
    cafesort_config_t cfg = base_config();
    cafesort_control_snapshot_t s;

    cfg.trigger_camera = 1;
    cfg.camera_trigger_frames = 3;
    cfg.camera_trigger_score = 0.5;
    cfg.camera_trigger_rearm_ms = 5000;
    cfg.camera_trigger_delay_ms = 0;

    harness_open(&h, "camtrig", &cfg, CAFESORT_FAULT_INJECT_NONE);
    gpio_sim_set_input(PIN_IR, 0); /* IR tapado: debe ignorarse */
    bring_to_armed(&h);            /* 1,5 s de camara con deteccion */
    s = snap_of(&h);
    CHECK(s.faulted == 0);
    CHECK(s.grains == 1);          /* un disparo, no uno por frame */
    advance_ms(&h, 3000);
    s = snap_of(&h);
    CHECK(s.grains == 1);          /* objeto quieto: espera el rearme */
    CHECK(s.trace_rows == 1);
    CHECK(s.pulse_maduro_us == 1500); /* ya actuo y volvio */
    advance_ms(&h, 3000);          /* >5 s desde el disparo */
    CHECK(snap_of(&h).grains == 2);
    CHECK(snap_of(&h).faulted == 0);
    harness_close(&h);

    /* Actua sin retardo: compuerta abierta ~1-2 ticks tras el disparo. */
    harness_open(&h, "camtrig2", &cfg, CAFESORT_FAULT_INJECT_NONE);
    h.camera_on = 1;
    for (int i = 0; i < 200 && snap_of(&h).grains == 0; i++) {
        advance_ms(&h, 20);
    }
    advance_ms(&h, 60);
    s = snap_of(&h);
    CHECK(s.grains == 1);
    CHECK(s.state == CAFESORT_CTRL_ACTUATING);
    CHECK(s.pulse_maduro_us == 2000);
    harness_close(&h);

    /* Sin deteccion no dispara. */
    harness_open(&h, "camtrig3", &cfg, CAFESORT_FAULT_INJECT_NONE);
    h.camera_detection = 0;
    bring_to_armed(&h);
    advance_ms(&h, 6000);
    CHECK(snap_of(&h).grains == 0);
    CHECK(snap_of(&h).no_detection == 0);
    harness_close(&h);
}

static void test_class_routing(void)
{
    static const char *classes[] = {"negro", "pinton", "verde"};
    for (int i = 0; i < 3; i++) {
        harness_t h;
        cafesort_config_t cfg = base_config();
        cafesort_control_snapshot_t s;
        char line[256];

        harness_open(&h, classes[i], &cfg, CAFESORT_FAULT_INJECT_NONE);
        snprintf(h.camera_class, sizeof(h.camera_class), "%s", classes[i]);
        bring_to_armed(&h);
        ir_pulse(&h, 100);
        advance_ms(&h, 420);
        s = snap_of(&h);
        CHECK(s.state == CAFESORT_CTRL_ACTUATING);
        if (i == 0) {
            CHECK(s.gate == 1);
            CHECK(s.pulse_negro_us == 2000);
            CHECK(s.pulse_maduro_us == 1500);
            CHECK(gpio_sim_get_value(PIN_BUZZER) == 1);
            CHECK(gpio_sim_get_value(PIN_LED_ROJO) == 1);
        } else {
            CHECK(s.gate == 0);
            CHECK(s.pulse_negro_us == 1500);
            CHECK(s.pulse_maduro_us == 1500);
            CHECK(gpio_sim_get_value(PIN_BUZZER) == 0);
        }
        advance_ms(&h, 700);
        CHECK(read_line(h.trace_path, 1, line, sizeof(line)) == 0);
        CHECK(strstr(line, i == 0 ? ",rechazo," : ",paso,") != NULL);
        CHECK(gpio_sim_get_value(PIN_BUZZER) == 0);
        harness_close(&h);
    }
}

/* C2: frame de 240 ms se usa; frame de 300 ms se descarta sin mover compuertas. */
static void test_frame_age(void)
{
    harness_t h;
    cafesort_config_t cfg = base_config();
    cafesort_control_snapshot_t s;
    char line[256];

    harness_open(&h, "fresh", &cfg, CAFESORT_FAULT_INJECT_NONE);
    h.camera_age_ns = 140 * MS; /* + hasta 100 ms de periodo = <=240 ms */
    bring_to_armed(&h);
    ir_pulse(&h, 100);
    s = snap_of(&h);
    CHECK(s.stale_frame == 0);
    CHECK(s.grains == 1);
    harness_close(&h);

    harness_open(&h, "stale", &cfg, CAFESORT_FAULT_INJECT_NONE);
    h.camera_age_ns = 300 * MS;
    bring_to_armed(&h);
    ir_pulse(&h, 100);
    advance_ms(&h, 1200);
    s = snap_of(&h);
    CHECK(s.stale_frame == 1);
    CHECK(s.grains == 0);
    CHECK(s.gate == 0);
    CHECK(s.pulse_maduro_us == 1500);
    CHECK(s.pulse_negro_us == 1500);
    CHECK(s.state == CAFESORT_CTRL_ARMED);
    CHECK(s.faulted == 0);
    CHECK(read_line(h.trace_path, 1, line, sizeof(line)) == 0);
    CHECK(strstr(line, ",descartado,stale_frame,") != NULL);
    harness_close(&h);

    /* Inyeccion de banco: --fault stale envejece 400 ms el frame. */
    harness_open(&h, "stale_inject", &cfg, CAFESORT_FAULT_INJECT_STALE);
    bring_to_armed(&h);
    ir_pulse(&h, 100);
    advance_ms(&h, 1200);
    s = snap_of(&h);
    CHECK(s.stale_frame == 1);
    CHECK(s.pulse_maduro_us == 1500);
    harness_close(&h);

    /* Frame sin deteccion: no se actua. */
    harness_open(&h, "nodet", &cfg, CAFESORT_FAULT_INJECT_NONE);
    h.camera_detection = 0;
    bring_to_armed(&h);
    ir_pulse(&h, 100);
    advance_ms(&h, 1200);
    s = snap_of(&h);
    CHECK(s.no_detection == 1);
    CHECK(s.pulse_maduro_us == 1500);
    CHECK(s.state == CAFESORT_CTRL_ARMED);
    harness_close(&h);
}

static void check_failsafe_outputs(harness_t *h, const char *reason)
{
    cafesort_control_snapshot_t s = snap_of(h);
    CHECK(s.state == CAFESORT_CTRL_FAULT);
    CHECK(s.faulted == 1);
    CHECK(strcmp(s.fault_reason, reason) == 0);
    CHECK(gpio_sim_get_value(PIN_STEP) == 0);
    CHECK(gpio_sim_get_value(PIN_DIR) == 1); /* DIR sin cambios */
    CHECK(s.pulse_maduro_us == 1500);
    CHECK(s.pulse_negro_us == 1500);
    CHECK(gpio_sim_get_value(PIN_LED_ROJO) == 1);
    CHECK(gpio_sim_get_value(PIN_BUZZER) == 1);
    if (strcmp(s.fault_reason, reason) != 0) {
        fprintf(stderr, "  fault_reason='%s' esperado='%s'\n", s.fault_reason,
                reason);
    }
}

/* C3: sin frame >500 ms, buzzer 5 s, sin pasos y aviso FAULT_HOLD a 300 s. */
static void test_no_frame_and_hold(void)
{
    harness_t h;
    cafesort_config_t cfg = base_config();
    cafesort_control_snapshot_t s;
    uint64_t steps;

    harness_open(&h, "noframe", &cfg, CAFESORT_FAULT_INJECT_NONE);
    bring_to_armed(&h);
    h.camera_on = 0;
    /* El ultimo frame pudo llegar hasta 100 ms antes de apagar la camara. */
    advance_ms(&h, 380);
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_ARMED);
    advance_ms(&h, 240);
    check_failsafe_outputs(&h, "sin frame >500ms");
    steps = snap_of(&h).motor_steps;

    /* Sin auto-reset aunque vuelva la camara. */
    h.camera_on = 1;
    advance_ms(&h, 5100);
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_FAULT);
    CHECK(s.motor_steps == steps);
    CHECK(gpio_sim_get_value(PIN_BUZZER) == 0); /* buzzer 5 s y apaga */
    CHECK(s.fault_hold == 0);

    advance_ms(&h, 295 * 1000);
    s = snap_of(&h);
    CHECK(s.fault_hold == 1);
    CHECK(gpio_sim_get_value(PIN_BUZZER) == 1);
    CHECK(gpio_sim_get_value(PIN_STEP) == 0);
    CHECK(s.motor_steps == steps);
    CHECK(s.pulse_maduro_us == 1500);
    harness_close(&h);
}

static void test_first_frame_timeout(void)
{
    harness_t h;
    cafesort_config_t cfg = base_config();

    /* Sin frames al arrancar: espera sin FAULT y sin mover el motor; cuando
     * llegan frames arranca sin reiniciar el proceso. */
    harness_open(&h, "noinit", &cfg, CAFESORT_FAULT_INJECT_NONE);
    advance_ms(&h, 30000);
    CHECK(snap_of(&h).state == CAFESORT_CTRL_WAIT_FRAME);
    CHECK(snap_of(&h).faulted == 0);
    CHECK(snap_of(&h).motor_steps == 0);
    CHECK(gpio_sim_get_value(PIN_LED_ROJO) == 0);
    bring_to_armed(&h);
    CHECK(snap_of(&h).state == CAFESORT_CTRL_ARMED);
    CHECK(snap_of(&h).motor_steps > 0);
    harness_close(&h);
}

static void test_ir_stuck(void)
{
    harness_t h;
    cafesort_config_t cfg = base_config();

    harness_open(&h, "irstuck", &cfg, CAFESORT_FAULT_INJECT_NONE);
    bring_to_armed(&h);
    gpio_sim_set_input(PIN_IR, 0);
    advance_ms(&h, 1900);
    CHECK(snap_of(&h).faulted == 0);
    advance_ms(&h, 200);
    check_failsafe_outputs(&h, "IR activo >2s");
    harness_close(&h);
}

static void test_motor_stall(void)
{
    harness_t h;
    cafesort_config_t cfg = base_config();
    cafesort_control_snapshot_t s;

    harness_open(&h, "stall", &cfg, CAFESORT_FAULT_INJECT_STALL);
    bring_to_armed(&h);
    advance_ms(&h, 1400); /* <3 s desde el arranque del motor */
    CHECK(snap_of(&h).faulted == 0);
    advance_ms(&h, 1300);
    s = snap_of(&h);
    CHECK(s.motor_stall == 1);
    check_failsafe_outputs(&h, "motor_stall");
    harness_close(&h);
}

static void test_servo_out_of_range(void)
{
    harness_t h;
    cafesort_config_t cfg = base_config();

    harness_open(&h, "servo", &cfg, CAFESORT_FAULT_INJECT_SERVO);
    bring_to_armed(&h);
    ir_pulse(&h, 100);
    advance_ms(&h, 420);
    check_failsafe_outputs(&h, "servo fuera de rango");
    harness_close(&h);
}

/* 3 gate_conflict en 30 s -> FAULT; los granos solapados no se actuan. */
static void test_gate_conflict(void)
{
    harness_t h;
    cafesort_config_t cfg = base_config();
    cafesort_control_snapshot_t s;

    harness_open(&h, "conflict", &cfg, CAFESORT_FAULT_INJECT_NONE);
    bring_to_armed(&h);
    ir_pulse(&h, 60);  /* grano 1 -> DECIDED */
    advance_ms(&h, 60);
    ir_pulse(&h, 60);  /* conflicto 1 (DECIDED) */
    advance_ms(&h, 60);
    s = snap_of(&h);
    CHECK(s.gate_conflict == 1);
    CHECK(s.faulted == 0);
    ir_pulse(&h, 60);  /* conflicto 2 */
    advance_ms(&h, 60);
    CHECK(snap_of(&h).faulted == 0);
    ir_pulse(&h, 60);  /* conflicto 3 -> FAULT */
    s = snap_of(&h);
    CHECK(s.gate_conflict == 3);
    CHECK(s.grains == 1);
    check_failsafe_outputs(&h, "gate_conflict 3/30s");
    harness_close(&h);

    /* Conflictos separados >30 s no se acumulan. */
    harness_open(&h, "conflict_slow", &cfg, CAFESORT_FAULT_INJECT_NONE);
    bring_to_armed(&h);
    for (int i = 0; i < 3; i++) {
        ir_pulse(&h, 60);
        advance_ms(&h, 60);
        ir_pulse(&h, 60);
        advance_ms(&h, 31000);
    }
    s = snap_of(&h);
    CHECK(s.gate_conflict == 3);
    CHECK(s.faulted == 0);
    harness_close(&h);
}

/* Recuperacion explicita: un run nuevo arranca en IDLE sin energizar. */
/* FW-06 4.1: la FSM encola eventos completos sin malloc ni espera; los
 * granos sin clase no generan evento. Vuelca JSON para validar contra el
 * backend (EventIn). */
static void test_telemetry_events(void)
{
    static cafesort_telemetry_t tel;
    cafesort_telemetry_config_t tcfg;
    cafesort_telemetry_event_t ev;
    cafesort_config_t cfg = base_config();
    harness_t h;
    char json[CAFESORT_TELEMETRY_JSON_MAX];
    FILE *dump;

    memset(&tcfg, 0, sizeof(tcfg));
    tcfg.enabled = 1;
    snprintf(tcfg.host, sizeof(tcfg.host), "127.0.0.1");
    tcfg.port = 8000;
    tcfg.period_ms = 0;
    tcfg.queue_capacity = 64;
    CHECK(cafesort_telemetry_init(&tel, &tcfg, "a1b2c3d4", NULL, NULL) == 0);
    g_harness_telemetry = &tel; /* sin hilo: solo la cola */

    harness_open(&h, "tel_ok", &cfg, CAFESORT_FAULT_INJECT_NONE);
    bring_to_armed(&h);
    ir_pulse(&h, 100);
    advance_ms(&h, 1200);
    CHECK(cafesort_telemetry_queue_depth(&tel.queue) == 1);
    CHECK(cafesort_telemetry_queue_peek(&tel.queue, &ev));
    CHECK(ev.seq == 0);
    CHECK(ev.class_id == 0 && strcmp(ev.class_name, "maduro") == 0);
    CHECK(strcmp(ev.result, "maduro") == 0 && strcmp(ev.gate, "mg90s") == 0);
    CHECK(strcmp(ev.belt_state, "running") == 0);
    CHECK(ev.fault[0] == '\0' && ev.has_weight == 0);
    CHECK(ev.bbox[2] == 260.0f && ev.latency_infer_ms == 99.0f);
    CHECK(ev.decision_ms >= 0.0f && ev.decision_ms <= 40.0f);
    CHECK(ev.ts_mono_ns > 0 && ev.ts_ms > 0 && ev.frame_id > 0);
    dump = fopen("/tmp/cafesort_fw06_events.jsonl", "w");
    CHECK(cafesort_telemetry_event_json(&tel.ident, &ev, json, sizeof(json)) >
          0);
    if (dump != NULL) fprintf(dump, "%s\n", json);
    cafesort_telemetry_queue_pop(&tel.queue);
    harness_close(&h);

    /* Negro -> sg90. */
    harness_open(&h, "tel_negro", &cfg, CAFESORT_FAULT_INJECT_NONE);
    snprintf(h.camera_class, sizeof(h.camera_class), "negro");
    bring_to_armed(&h);
    ir_pulse(&h, 100);
    advance_ms(&h, 1200);
    CHECK(cafesort_telemetry_queue_peek(&tel.queue, &ev));
    CHECK(strcmp(ev.result, "rechazo") == 0 && strcmp(ev.gate, "sg90") == 0);
    CHECK(ev.seq == 1);
    CHECK(cafesort_telemetry_event_json(&tel.ident, &ev, json, sizeof(json)) >
          0);
    if (dump != NULL) fprintf(dump, "%s\n", json);
    cafesort_telemetry_queue_pop(&tel.queue);
    harness_close(&h);

    /* Frame viejo con clase: evento paso/none/stale_frame. */
    harness_open(&h, "tel_stale", &cfg, CAFESORT_FAULT_INJECT_NONE);
    h.camera_age_ns = 300 * MS;
    bring_to_armed(&h);
    ir_pulse(&h, 100);
    advance_ms(&h, 600);
    CHECK(cafesort_telemetry_queue_peek(&tel.queue, &ev));
    CHECK(strcmp(ev.result, "paso") == 0 && strcmp(ev.gate, "none") == 0);
    CHECK(strcmp(ev.fault, "stale_frame") == 0);
    CHECK(cafesort_telemetry_event_json(&tel.ident, &ev, json, sizeof(json)) >
          0);
    if (dump != NULL) fprintf(dump, "%s\n", json);
    cafesort_telemetry_queue_pop(&tel.queue);
    harness_close(&h);

    /* Sin deteccion: no hay clase valida, no hay evento. */
    harness_open(&h, "tel_nodet", &cfg, CAFESORT_FAULT_INJECT_NONE);
    h.camera_detection = 0;
    bring_to_armed(&h);
    ir_pulse(&h, 100);
    advance_ms(&h, 600);
    CHECK(snap_of(&h).no_detection == 1);
    CHECK(cafesort_telemetry_queue_depth(&tel.queue) == 0);
    harness_close(&h);

    /* Rafaga: 70 granos con cola de 64 => drop-oldest, control sin FAULT. */
    harness_open(&h, "tel_burst", &cfg, CAFESORT_FAULT_INJECT_NONE);
    bring_to_armed(&h);
    for (int i = 0; i < 70; i++) {
        ir_pulse(&h, 60);
        advance_ms(&h, 1200);
    }
    CHECK(snap_of(&h).grains == 70);
    CHECK(snap_of(&h).faulted == 0);
    CHECK(cafesort_telemetry_queue_depth(&tel.queue) == 64);
    CHECK(tel.queue.dropped == 6);
    harness_close(&h);

    if (dump != NULL) fclose(dump);
    g_harness_telemetry = NULL;
    cafesort_telemetry_stop(&tel);
    cafesort_telemetry_destroy(&tel);
}

static void test_recovery(void)
{
    harness_t h;
    cafesort_config_t cfg = base_config();
    cafesort_control_snapshot_t s;

    harness_open(&h, "recover1", &cfg, CAFESORT_FAULT_INJECT_NONE);
    bring_to_armed(&h);
    h.camera_on = 0;
    advance_ms(&h, 700);
    CHECK(snap_of(&h).faulted == 1);
    harness_close(&h);
    CHECK(gpio_sim_is_exported(PIN_STEP) == 0);
    CHECK(gpio_sim_get_value(PIN_BUZZER) == 0);

    harness_open(&h, "recover2", &cfg, CAFESORT_FAULT_INJECT_NONE);
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_IDLE);
    CHECK(s.faulted == 0);
    advance_ms(&h, 200);
    CHECK(snap_of(&h).motor_steps == 0);
    bring_to_armed(&h);
    CHECK(snap_of(&h).state == CAFESORT_CTRL_ARMED);
    harness_close(&h);
}

/* Para y clasifica: la banda espera quieta; con un grano clasificado avanza
 * hasta la compuerta, actua y vuelve a parar. Sin deteccion no se mueve. */
static void test_stop_go(void)
{
    harness_t h;
    cafesort_config_t cfg = base_config();
    cafesort_control_snapshot_t s;
    uint64_t steps_a;

    cfg.trigger_camera = 1;
    cfg.camera_trigger_frames = 1;
    cfg.camera_trigger_score = 0.5;
    cfg.camera_trigger_rearm_ms = 5000;
    cfg.camera_trigger_delay_ms = 1000;
    cfg.stop_go = 1;
    cfg.stop_settle_ms = 200;
    cfg.stop_classify_frames = 3;
    cfg.stop_max_ms = 4000;
    cfg.belt_speed_m_s = 0.0125; /* 250 pasos/s: frena en ~125 ms */

    harness_open(&h, "stopgo", &cfg, CAFESORT_FAULT_INJECT_NONE);
    h.camera_on = 1;
    h.camera_detection = 0;
    advance_ms(&h, 2000);           /* sin grano: banda quieta */
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_ARMED);
    CHECK(s.motor_steps == 0);
    CHECK(s.faulted == 0);

    snprintf(h.camera_class, sizeof(h.camera_class), "negro");
    h.camera_detection = 1;
    advance_ms(&h, 300);            /* dispara y vota, banda quieta */
    CHECK(snap_of(&h).motor_steps == 0);
    CHECK(snap_of(&h).grains == 0);
    for (int i = 0; i < 100 && snap_of(&h).grains == 0; i++) {
        advance_ms(&h, 20);
    }
    s = snap_of(&h);
    CHECK(s.grains == 1);
    CHECK(s.state == CAFESORT_CTRL_DECIDED);
    CHECK(s.pulse_negro_us == 1500); /* viajando a la compuerta */
    CHECK(gpio_sim_get_value(PIN_LED_ROJO) == 1); /* LED ya al clasificar */
    h.camera_detection = 0;         /* el grano sale de la vista */
    advance_ms(&h, 300);
    CHECK(snap_of(&h).motor_steps > 0);
    advance_ms(&h, 800);            /* 1,1 s > retardo de 1 s */
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_ACTUATING);
    CHECK(s.pulse_negro_us == 2000);
    advance_ms(&h, 1000);           /* dwell + clearing + frenado */
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_ARMED);
    CHECK(s.pulse_negro_us == 1500);
    steps_a = s.motor_steps;
    advance_ms(&h, 1000);
    CHECK(snap_of(&h).motor_steps == steps_a); /* quieta otra vez */
    CHECK(snap_of(&h).faulted == 0);
    harness_close(&h);

    /* Dispara pero no confirma la clase: no se mueve. */
    harness_open(&h, "stopgo2", &cfg, CAFESORT_FAULT_INJECT_NONE);
    h.camera_on = 1;
    h.camera_detection = 0;
    advance_ms(&h, 1500);
    h.camera_detection = 1;
    advance_ms(&h, 150);            /* dispara */
    h.camera_detection = 0;
    advance_ms(&h, 1500);
    s = snap_of(&h);
    CHECK(s.grains == 0);
    CHECK(s.no_detection == 1);
    CHECK(s.motor_steps == 0);
    CHECK(s.faulted == 0);
    harness_close(&h);
}

/* Cada compuerta tiene su propio viaje desde la camara. */
static void test_gate_delays(void)
{
    static const char *const cls[2] = {"negro", "maduro"};
    static const int delay_ms[2] = {1000, 2000};
    harness_t h;
    cafesort_config_t cfg = base_config();

    cfg.trigger_camera = 1;
    cfg.camera_trigger_frames = 1;
    cfg.camera_trigger_delay_ms = 500;
    cfg.gate_negro_delay_ms = 1000;
    cfg.gate_maduro_delay_ms = 2000;
    cfg.stop_go = 1;
    cfg.stop_settle_ms = 200;
    cfg.belt_speed_m_s = 0.0125;

    for (int k = 0; k < 2; k++) {
        cafesort_control_snapshot_t s;
        harness_open(&h, cls[k], &cfg, CAFESORT_FAULT_INJECT_NONE);
        h.camera_on = 1;
        h.camera_detection = 0;
        advance_ms(&h, 1000);
        snprintf(h.camera_class, sizeof(h.camera_class), "%s", cls[k]);
        h.camera_detection = 1;
        for (int i = 0; i < 200 && snap_of(&h).grains == 0; i++) {
            advance_ms(&h, 20);
        }
        h.camera_detection = 0;
        advance_ms(&h, (uint64_t)delay_ms[k] - 100);
        s = snap_of(&h);
        CHECK(s.state == CAFESORT_CTRL_DECIDED); /* aun no llega */
        advance_ms(&h, 200);
        s = snap_of(&h);
        CHECK(s.state == CAFESORT_CTRL_ACTUATING);
        harness_close(&h);
    }
}

/* Negro por debajo del umbral se cuenta como maduro. */
static void test_negro_min_score(void)
{
    harness_t h;
    cafesort_config_t cfg = base_config();
    cafesort_control_snapshot_t s;

    cfg.trigger_camera = 1;
    cfg.camera_trigger_frames = 1;
    cfg.camera_trigger_delay_ms = 500;
    cfg.stop_go = 1;
    cfg.stop_settle_ms = 200;
    cfg.belt_speed_m_s = 0.0125;
    cfg.negro_min_score = 0.95; /* el arnes publica score 0.9 */
    cfg.negro_low_class = 0;

    harness_open(&h, "negrolow", &cfg, CAFESORT_FAULT_INJECT_NONE);
    h.camera_on = 1;
    h.camera_detection = 0;
    advance_ms(&h, 1000);
    snprintf(h.camera_class, sizeof(h.camera_class), "negro");
    h.camera_detection = 1;
    for (int i = 0; i < 200 && snap_of(&h).grains == 0; i++) {
        advance_ms(&h, 20);
    }
    h.camera_detection = 0;
    advance_ms(&h, 700);
    s = snap_of(&h);
    CHECK(s.state == CAFESORT_CTRL_ACTUATING);
    CHECK(s.pulse_maduro_us == 2000); /* compuerta de maduro */
    CHECK(s.pulse_negro_us == 1500);
    harness_close(&h);

    cfg.negro_min_score = 0.80; /* 0.9 >= 0.80: sigue siendo negro */
    harness_open(&h, "negrohigh", &cfg, CAFESORT_FAULT_INJECT_NONE);
    h.camera_on = 1;
    h.camera_detection = 0;
    advance_ms(&h, 1000);
    snprintf(h.camera_class, sizeof(h.camera_class), "negro");
    h.camera_detection = 1;
    for (int i = 0; i < 200 && snap_of(&h).grains == 0; i++) {
        advance_ms(&h, 20);
    }
    h.camera_detection = 0;
    advance_ms(&h, 700);
    s = snap_of(&h);
    CHECK(s.pulse_negro_us == 2000);
    CHECK(s.pulse_maduro_us == 1500);
    harness_close(&h);
}

int main(void)
{
    cafesort_fault_inject_t fault;

    CHECK(cafesort_fault_inject_parse("stall", &fault) == 0 &&
          fault == CAFESORT_FAULT_INJECT_STALL);
    CHECK(cafesort_fault_inject_parse("bogus", &fault) != 0);

    test_valid_cycle();
    test_class_routing();
    test_mirrored_servo();
    test_camera_trigger();
    test_stop_go();
    test_gate_delays();
    test_negro_min_score();
    test_frame_age();
    test_no_frame_and_hold();
    test_first_frame_timeout();
    test_ir_stuck();
    test_motor_stall();
    test_servo_out_of_range();
    test_gate_conflict();
    test_recovery();
    test_telemetry_events();

    CHECK(alloc_in_tick == 0);
    if (alloc_in_tick != 0) {
        fprintf(stderr, "  malloc en el tick: %d\n", alloc_in_tick);
    }
    if (failures == 0) {
        printf("test_control: PASS (%d checks, malloc_in_tick=%d)\n", checks,
               alloc_in_tick);
    } else {
        printf("test_control: FAIL (%d/%d)\n", failures, checks);
    }
    return failures == 0 ? 0 : 1;
}
