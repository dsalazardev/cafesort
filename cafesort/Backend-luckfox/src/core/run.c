#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "core/run.h"

#include "core/config.h"
#include "core/control.h"
#include "core/latest.h"
#include "core/serve.h"
#include "telemetry/telemetry.h"
#include "util/log.h"
#include "util/time_util.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* Estatico: ~40 KiB de cola fuera de la pila del hilo principal. */
static cafesort_telemetry_t g_telemetry;

typedef struct {
    cafesort_control_t *control;
    cafesort_latest_t *latest;
    int synthetic;
} telemetry_ctx_t;

static volatile sig_atomic_t g_inject_stop;

static void on_inject_signal(int sig)
{
    (void)sig;
    g_inject_stop = 1;
}

static void install_inject_signals(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_inject_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
}

static const char *state_name(cafesort_control_state_t state)
{
    switch (state) {
    case CAFESORT_CTRL_IDLE: return "idle";
    case CAFESORT_CTRL_WAIT_FRAME: return "wait_frame";
    case CAFESORT_CTRL_ARMED: return "armed";
    case CAFESORT_CTRL_AT_IR: return "at_ir";
    case CAFESORT_CTRL_DECIDED: return "decided";
    case CAFESORT_CTRL_ACTUATING: return "actuating";
    case CAFESORT_CTRL_CLEARING: return "clearing";
    case CAFESORT_CTRL_FAULT: return "fault";
    }
    return "unknown";
}

static long read_rss_kb(void)
{
    FILE *file = fopen("/proc/self/status", "r");
    char line[128];
    long rss = 0;

    if (file == NULL) {
        return 0;
    }
    while (fgets(line, sizeof(line), file) != NULL) {
        if (strncmp(line, "VmRSS:", 6) == 0) {
            sscanf(line + 6, "%ld", &rss);
            break;
        }
    }
    fclose(file);
    return rss;
}

/* Corre en el hilo de telemetria; solo lee estado del control. */
static void fill_snapshot(void *arg, cafesort_telemetry_snapshot_t *s)
{
    telemetry_ctx_t *ctx = arg;
    cafesort_control_snapshot_t c;
    uint64_t hx_fail = 0;
    uint64_t dht_fail = 0;
    int valid = 0;

    s->rss_kb = read_rss_kb();
    s->synthetic = ctx->synthetic;
    if (ctx->control == NULL) {
        snprintf(s->state, sizeof(s->state), "starting");
        return;
    }
    cafesort_control_snapshot(ctx->control, &c);
    snprintf(s->state, sizeof(s->state), "%s", state_name(c.state));
    if (c.faulted && c.fault_reason[0] != '\0') {
        snprintf(s->last_error, sizeof(s->last_error), "FAULT %s",
                 c.fault_reason);
    }
    cafesort_control_environment(ctx->control, &s->temp_c, &s->humidity,
                                 &valid, &hx_fail, &dht_fail);
    s->env_valid = valid;
    (void)cafesort_telemetry_snapshot_add(s, "grains", c.grains);
    (void)cafesort_telemetry_snapshot_add(s, "stale_frame", c.stale_frame);
    (void)cafesort_telemetry_snapshot_add(s, "no_detection", c.no_detection);
    (void)cafesort_telemetry_snapshot_add(s, "gate_conflict", c.gate_conflict);
    (void)cafesort_telemetry_snapshot_add(s, "motor_stall", c.motor_stall);
    (void)cafesort_telemetry_snapshot_add(s, "fault_hold",
                                          (uint64_t)c.fault_hold);
    (void)cafesort_telemetry_snapshot_add(s, "trace_rows", c.trace_rows);
    (void)cafesort_telemetry_snapshot_add(s, "motor_steps", c.motor_steps);
    (void)cafesort_telemetry_snapshot_add(s, "hx711_fail", hx_fail);
    (void)cafesort_telemetry_snapshot_add(s, "dht_fail", dht_fail);
    if (ctx->latest != NULL) {
        cafesort_latest_stats_t f;
        cafesort_latest_get_stats(ctx->latest, &f);
        (void)cafesort_telemetry_snapshot_add(s, "frames_received", f.received);
        (void)cafesort_telemetry_snapshot_add(s, "frames_processed",
                                              f.processed);
        (void)cafesort_telemetry_snapshot_add(s, "frames_dropped_old",
                                              f.dropped_old);
        (void)cafesort_telemetry_snapshot_add(s, "frames_invalid", f.invalid);
    }
}

static int telemetry_setup(const cafesort_config_t *cfg, telemetry_ctx_t *ctx)
{
    cafesort_telemetry_config_t tcfg;
    char config_hash[9];

    memset(&tcfg, 0, sizeof(tcfg));
    tcfg.enabled = cfg->telemetry_enabled;
    snprintf(tcfg.host, sizeof(tcfg.host), "%s", cfg->telemetry_host);
    tcfg.port = cfg->telemetry_port;
    tcfg.period_ms = cfg->telemetry_period_ms;
    tcfg.queue_capacity = cfg->telemetry_queue;
    cafesort_telemetry_hash_hex(cfg, sizeof(*cfg), config_hash);
    if (cafesort_telemetry_init(&g_telemetry, &tcfg, config_hash, fill_snapshot,
                                ctx) != 0) {
        log_error("run: telemetria no inicializada");
        return -1;
    }
    log_info("run: telemetria %s host=%s:%u boot_id=%s config_hash=%s",
             tcfg.enabled ? "activa" : "desactivada", tcfg.host,
             (unsigned)tcfg.port, g_telemetry.ident.boot_id, config_hash);
    return 0;
}

/* Tras parar el control: intenta drenar la cola hasta 3 s y cierra. */
static void telemetry_teardown(void)
{
    if (cafesort_telemetry_running(&g_telemetry)) {
        uint64_t deadline = cafesort_now_ns() + 3000000000ULL;
        while (cafesort_telemetry_queue_depth(&g_telemetry.queue) > 0 &&
               cafesort_now_ns() < deadline &&
               g_telemetry.backoff_attempt == 0) {
            struct timespec ts = {0, 50000000L};
            nanosleep(&ts, NULL);
        }
    }
    log_info("run: telemetria sent=%llu failed=%llu dropped=%llu "
             "rejected=%llu snapshots=%llu pendientes=%d",
             (unsigned long long)g_telemetry.sent,
             (unsigned long long)g_telemetry.failed,
             (unsigned long long)(g_telemetry.queue.dropped +
                                  g_telemetry.queue.busy),
             (unsigned long long)g_telemetry.rejected,
             (unsigned long long)g_telemetry.snapshots_sent,
             cafesort_telemetry_queue_depth(&g_telemetry.queue));
    cafesort_telemetry_stop(&g_telemetry); /* ya no lee el control */
}

int cafesort_run(const char *model_path, const char *config_path,
                 const char *inject_class, const char *trace_path)
{
    return cafesort_run_ex(model_path, config_path, inject_class, trace_path,
                           0, CAFESORT_FAULT_INJECT_NONE);
}

int cafesort_run_ex(const char *model_path, const char *config_path,
                    const char *inject_class, const char *trace_path,
                    int synthetic_ir_ms, cafesort_fault_inject_t fault)
{
    cafesort_control_opts_t opts;
    cafesort_config_t cfg;
    cafesort_latest_t latest;
    cafesort_control_t *control = NULL;
    telemetry_ctx_t tctx;
    char error[256];
    int injecting = inject_class != NULL && *inject_class != '\0';
    int rc;

    memset(&opts, 0, sizeof(opts));
    memset(&tctx, 0, sizeof(tctx));
    opts.synthetic_ir_ms = synthetic_ir_ms;
    opts.fault_inject = fault;
    if (synthetic_ir_ms > 0 || fault != CAFESORT_FAULT_INJECT_NONE) {
        log_info("run: banco synthetic_ir_ms=%d fault=%d", synthetic_ir_ms,
                 (int)fault);
    }

    if (cafesort_config_load(config_path != NULL ? config_path
                                                 : "/root/project/cafesort.conf",
                             &cfg, error, sizeof(error)) != 0) {
        log_error("run: config invalida: %s", error);
        return 2;
    }

    if (injecting) {
        if (strcmp(inject_class, "maduro") != 0 &&
            strcmp(inject_class, "pinton") != 0 &&
            strcmp(inject_class, "verde") != 0 &&
            strcmp(inject_class, "negro") != 0) {
            log_error("run: clase inyectada invalida: %s", inject_class);
            return 2;
        }
    } else if (model_path == NULL || *model_path == '\0') {
        log_error("run: falta --model sin --inject");
        return 2;
    }

    tctx.synthetic = injecting || synthetic_ir_ms > 0;
    if (telemetry_setup(&cfg, &tctx) != 0) {
        return 1;
    }
    if (cfg.telemetry_enabled) {
        opts.telemetry = &g_telemetry;
    }

    if (injecting) {
        install_inject_signals();
        if (cafesort_control_start_ex(&control, &cfg, NULL, inject_class,
                                      trace_path, &opts,
                                      cafesort_now_ns()) != 0) {
            cafesort_telemetry_destroy(&g_telemetry);
            return 1;
        }
        tctx.control = control;
        if (cafesort_telemetry_start(&g_telemetry) != 0) {
            log_error("run: hilo de telemetria no disponible; sigo sin ella");
        }
        while (!g_inject_stop && !cafesort_control_stop_requested(control)) {
            struct timespec ts = {0, 100000000L};
            nanosleep(&ts, NULL);
        }
        telemetry_teardown();
        cafesort_control_stop(control);
        cafesort_telemetry_destroy(&g_telemetry);
        return 0;
    }

    cafesort_latest_init(&latest);
    tctx.latest = &latest;
    if (cafesort_control_start_ex(&control, &cfg, &latest, NULL, trace_path,
                                  &opts, cafesort_now_ns()) != 0) {
        cafesort_telemetry_destroy(&g_telemetry);
        cafesort_latest_destroy(&latest);
        return 1;
    }
    tctx.control = control;
    /* Despues de abrir la FSM y antes de aceptar frames (D9). */
    if (cafesort_telemetry_start(&g_telemetry) != 0) {
        log_error("run: hilo de telemetria no disponible; sigo sin ella");
    }

    rc = cafesort_serve_with_latest(model_path, cfg.port, 0, NULL, 0, &latest);
    telemetry_teardown();
    cafesort_control_stop(control);
    cafesort_telemetry_destroy(&g_telemetry);
    cafesort_latest_destroy(&latest);
    return rc;
}
