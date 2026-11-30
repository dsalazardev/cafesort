#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "core/run.h"

#include "core/config.h"
#include "core/control.h"
#include "core/latest.h"
#include "core/serve.h"
#include "util/log.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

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

int cafesort_run(const char *model_path, const char *config_path,
                 const char *inject_class, const char *trace_path)
{
    cafesort_config_t cfg;
    cafesort_latest_t latest;
    cafesort_control_t *control = NULL;
    char error[256];
    int rc;

    if (cafesort_config_load(config_path != NULL ? config_path
                                                 : "/root/project/cafesort.conf",
                             &cfg, error, sizeof(error)) != 0) {
        log_error("run: config invalida: %s", error);
        return 2;
    }

    if (inject_class != NULL && *inject_class != '\0') {
        if (strcmp(inject_class, "maduro") != 0 &&
            strcmp(inject_class, "pinton") != 0 &&
            strcmp(inject_class, "verde") != 0 &&
            strcmp(inject_class, "negro") != 0) {
            log_error("run: clase inyectada invalida: %s", inject_class);
            return 2;
        }
        install_inject_signals();
        if (cafesort_control_start(&control, &cfg, NULL, inject_class,
                                   trace_path) != 0) {
            return 1;
        }
        while (!g_inject_stop && !cafesort_control_stop_requested(control)) {
            struct timespec ts = {0, 100000000L};
            nanosleep(&ts, NULL);
        }
        cafesort_control_stop(control);
        return 0;
    }

    if (model_path == NULL || *model_path == '\0') {
        log_error("run: falta --model sin --inject");
        return 2;
    }

    cafesort_latest_init(&latest);
    if (cafesort_control_start(&control, &cfg, &latest, NULL, trace_path) != 0) {
        cafesort_latest_destroy(&latest);
        return 1;
    }

    rc = cafesort_serve_with_latest(model_path, cfg.port, 0, NULL, 0, &latest);
    cafesort_control_stop(control);
    cafesort_latest_destroy(&latest);
    return rc;
}
