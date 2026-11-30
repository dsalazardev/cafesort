#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "telemetry/telemetry.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define TELEMETRY_STACK_BYTES (64u * 1024u)
#define TELEMETRY_PRIORITY 5
#define TELEMETRY_IDLE_MS 50u

static const uint32_t k_backoff_ms[] = {1000u, 2000u, 4000u, 8000u, 16000u,
                                        30000u};

static uint64_t mono_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static uint64_t wall_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
        return 0;
    }
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

/* ------------------------------------------------------------ identidad */

void cafesort_telemetry_hash_hex(const void *data, size_t len, char out[9])
{
    const unsigned char *p = data;
    uint32_t hash = 2166136261u;

    for (size_t i = 0; p != NULL && i < len; i++) {
        hash ^= p[i];
        hash *= 16777619u;
    }
    snprintf(out, 9, "%08x", hash);
}

int cafesort_telemetry_boot_id(char out[9])
{
    unsigned char raw[4];
    int fd = open("/dev/urandom", O_RDONLY);
    int ok = 0;

    if (fd >= 0) {
        ok = read(fd, raw, sizeof(raw)) == (ssize_t)sizeof(raw);
        close(fd);
    }
    if (ok) {
        snprintf(out, 9, "%02x%02x%02x%02x", raw[0], raw[1], raw[2], raw[3]);
        return 0;
    }
    {
        /* Fallback: reloj monotono + PID. */
        struct {
            uint64_t mono;
            pid_t pid;
        } seed = {mono_ns(), getpid()};
        cafesort_telemetry_hash_hex(&seed, sizeof(seed), out);
    }
    return 1;
}

int cafesort_telemetry_event_id(const char *boot_id, uint64_t seq, char *out,
                                size_t out_size)
{
    int n = snprintf(out, out_size, "%s:%llu", boot_id,
                     (unsigned long long)seq);
    return (n < 0 || (size_t)n >= out_size) ? -1 : n;
}

/* --------------------------------------------------------- serializacion */

typedef struct {
    char *buf;
    size_t size;
    size_t len;
    int overflow;
} json_writer_t;

static void jw_raw(json_writer_t *w, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

#include <stdarg.h>

static void jw_raw(json_writer_t *w, const char *fmt, ...)
{
    va_list args;
    int n;

    if (w->overflow) {
        return;
    }
    va_start(args, fmt);
    n = vsnprintf(w->buf + w->len, w->size - w->len, fmt, args);
    va_end(args);
    if (n < 0 || (size_t)n >= w->size - w->len) {
        w->overflow = 1;
        return;
    }
    w->len += (size_t)n;
}

/* Cadena JSON con escape de comillas, barra y controles. */
static void jw_str(json_writer_t *w, const char *text)
{
    jw_raw(w, "\"");
    for (const unsigned char *p = (const unsigned char *)text;
         p != NULL && *p != '\0' && !w->overflow; p++) {
        if (*p == '"' || *p == '\\') {
            jw_raw(w, "\\%c", *p);
        } else if (*p < 0x20) {
            jw_raw(w, "\\u%04x", *p);
        } else {
            jw_raw(w, "%c", *p);
        }
    }
    jw_raw(w, "\"");
}

static double finite_or_zero(double value)
{
    return isfinite(value) ? value : 0.0;
}

static double non_negative(double value)
{
    value = finite_or_zero(value);
    return value < 0.0 ? 0.0 : value;
}

static int valid_class(const char *name)
{
    return strcmp(name, "maduro") == 0 || strcmp(name, "pinton") == 0 ||
           strcmp(name, "verde") == 0 || strcmp(name, "negro") == 0;
}

static int one_of(const char *value, const char *a, const char *b,
                  const char *c)
{
    return strcmp(value, a) == 0 || strcmp(value, b) == 0 ||
           strcmp(value, c) == 0;
}

int cafesort_telemetry_event_json(const cafesort_telemetry_ident_t *ident,
                                  const cafesort_telemetry_event_t *ev,
                                  char *out, size_t out_size)
{
    json_writer_t w = {out, out_size, 0, 0};
    char event_id[64];
    double score;

    if (ident == NULL || ev == NULL || out == NULL || out_size == 0) {
        return -1;
    }
    /* Valores fuera del contrato se rechazan aqui y no viajan (el backend
     * responderia 422 y el evento se perderia igual). */
    if (memchr(ev->class_name, '\0', sizeof(ev->class_name)) == NULL ||
        memchr(ev->result, '\0', sizeof(ev->result)) == NULL ||
        memchr(ev->gate, '\0', sizeof(ev->gate)) == NULL ||
        memchr(ev->belt_state, '\0', sizeof(ev->belt_state)) == NULL ||
        memchr(ev->fault, '\0', sizeof(ev->fault)) == NULL) {
        return -1;
    }
    if (!valid_class(ev->class_name) || ev->class_id < 0 || ev->class_id > 3 ||
        !one_of(ev->result, "maduro", "rechazo", "paso") ||
        !one_of(ev->gate, "mg90s", "sg90", "none") ||
        !one_of(ev->belt_state, "running", "stopped", "fault")) {
        return -1;
    }
    if (cafesort_telemetry_event_id(ident->boot_id, ev->seq, event_id,
                                    sizeof(event_id)) < 0) {
        return -1;
    }
    score = non_negative(ev->score);
    if (score > 1.0) {
        score = 1.0;
    }

    jw_raw(&w, "{\"schema_version\":%d,\"event_id\":",
           CAFESORT_TELEMETRY_SCHEMA_VERSION);
    jw_str(&w, event_id);
    jw_raw(&w, ",\"boot_id\":");
    jw_str(&w, ident->boot_id);
    jw_raw(&w,
           ",\"seq\":%llu,\"frame_id\":%llu,\"ts_ms\":%llu,"
           "\"ts_mono_ns\":%llu,\"class_id\":%d,\"class_name\":",
           (unsigned long long)ev->seq, (unsigned long long)ev->frame_id,
           (unsigned long long)ev->ts_ms, (unsigned long long)ev->ts_mono_ns,
           (int)ev->class_id);
    jw_str(&w, ev->class_name);
    jw_raw(&w, ",\"score\":%.4f,\"bbox\":[%.1f,%.1f,%.1f,%.1f],", score,
           finite_or_zero(ev->bbox[0]), finite_or_zero(ev->bbox[1]),
           finite_or_zero(ev->bbox[2]), finite_or_zero(ev->bbox[3]));
    if (ev->has_weight && isfinite(ev->weight_g) && ev->weight_g >= 0.0f) {
        jw_raw(&w, "\"weight_g\":%.2f,", (double)ev->weight_g);
    } else {
        jw_raw(&w, "\"weight_g\":null,");
    }
    jw_raw(&w,
           "\"latency_ms\":{\"decode\":%.1f,\"infer\":%.1f,\"post\":%.1f,"
           "\"total\":%.1f},\"decision_ms\":%.1f,\"result\":",
           non_negative(ev->latency_decode_ms),
           non_negative(ev->latency_infer_ms),
           non_negative(ev->latency_post_ms),
           non_negative(ev->latency_total_ms), non_negative(ev->decision_ms));
    jw_str(&w, ev->result);
    jw_raw(&w, ",\"gate\":");
    jw_str(&w, ev->gate);
    jw_raw(&w, ",\"belt_state\":");
    jw_str(&w, ev->belt_state);
    jw_raw(&w, ",\"fault\":");
    if (ev->fault[0] != '\0') {
        jw_str(&w, ev->fault);
    } else {
        jw_raw(&w, "null");
    }
    jw_raw(&w, ",\"firmware\":");
    jw_str(&w, ident->firmware);
    jw_raw(&w, ",\"config_hash\":");
    jw_str(&w, ident->config_hash);
    jw_raw(&w, ",\"synthetic\":%s}", ev->synthetic ? "true" : "false");
    return w.overflow ? -1 : (int)w.len;
}

int cafesort_telemetry_snapshot_add(cafesort_telemetry_snapshot_t *s,
                                    const char *name, uint64_t value)
{
    if (s == NULL || name == NULL ||
        s->counter_count >= CAFESORT_TELEMETRY_COUNTERS_MAX ||
        strlen(name) >= sizeof(s->counters[0].name)) {
        return -1;
    }
    snprintf(s->counters[s->counter_count].name,
             sizeof(s->counters[0].name), "%s", name);
    s->counters[s->counter_count].value = value;
    s->counter_count++;
    return 0;
}

int cafesort_telemetry_snapshot_json(const cafesort_telemetry_ident_t *ident,
                                     const cafesort_telemetry_snapshot_t *s,
                                     char *out, size_t out_size)
{
    json_writer_t w = {out, out_size, 0, 0};

    if (ident == NULL || s == NULL || out == NULL || out_size == 0 ||
        s->state[0] == '\0') {
        return -1;
    }
    jw_raw(&w, "{\"schema_version\":%d,\"boot_id\":",
           CAFESORT_TELEMETRY_SCHEMA_VERSION);
    jw_str(&w, ident->boot_id);
    jw_raw(&w, ",\"ts_ms\":%llu,\"uptime_s\":%.1f,\"firmware\":",
           (unsigned long long)s->ts_ms, non_negative(s->uptime_s));
    jw_str(&w, ident->firmware);
    jw_raw(&w, ",\"rss_kb\":%lld,", (long long)(s->rss_kb < 0 ? 0 : s->rss_kb));
    if (s->env_valid && isfinite(s->temp_c) && isfinite(s->humidity)) {
        jw_raw(&w, "\"temp_c\":%.1f,\"humidity\":%.1f,", s->temp_c,
               s->humidity);
    } else {
        jw_raw(&w, "\"temp_c\":null,\"humidity\":null,");
    }
    jw_raw(&w, "\"queue_depth\":%d,\"counters\":{",
           s->queue_depth < 0 ? 0 : (int)s->queue_depth);
    for (int i = 0; i < s->counter_count; i++) {
        if (i > 0) {
            jw_raw(&w, ",");
        }
        jw_str(&w, s->counters[i].name);
        /* Pydantic dict[str,int]: se limita a int64 positivo. */
        jw_raw(&w, ":%llu", (unsigned long long)(s->counters[i].value &
                                                 0x7fffffffffffffffULL));
    }
    jw_raw(&w, "},\"state\":");
    jw_str(&w, s->state);
    jw_raw(&w, ",\"last_error\":");
    if (s->last_error[0] != '\0') {
        jw_str(&w, s->last_error);
    } else {
        jw_raw(&w, "null");
    }
    jw_raw(&w, ",\"synthetic\":%s}", s->synthetic ? "true" : "false");
    return w.overflow ? -1 : (int)w.len;
}

/* ----------------------------------------------------------------- cola */

int cafesort_telemetry_queue_init(cafesort_telemetry_queue_t *q, int capacity)
{
    if (q == NULL || capacity < 1 || capacity > CAFESORT_TELEMETRY_QUEUE_MAX) {
        return -1;
    }
    memset(q, 0, sizeof(*q));
    q->capacity = capacity;
    return pthread_mutex_init(&q->lock, NULL) == 0 ? 0 : -1;
}

void cafesort_telemetry_queue_destroy(cafesort_telemetry_queue_t *q)
{
    if (q != NULL) {
        pthread_mutex_destroy(&q->lock);
    }
}

int cafesort_telemetry_queue_push(cafesort_telemetry_queue_t *q,
                                  cafesort_telemetry_event_t *ev)
{
    int rc = 0;
    int tail;

    if (q == NULL || ev == NULL) {
        return -1;
    }
    if (pthread_mutex_trylock(&q->lock) != 0) {
        q->busy++; /* solo el hilo de control escribe este contador */
        return -1;
    }
    ev->seq = q->next_seq++;
    if (q->count == q->capacity) {
        q->head = (q->head + 1) % q->capacity;
        q->count--;
        q->dropped++;
        rc = 1;
    }
    tail = (q->head + q->count) % q->capacity;
    q->items[tail] = *ev;
    q->count++;
    q->enqueued++;
    pthread_mutex_unlock(&q->lock);
    return rc;
}

int cafesort_telemetry_queue_peek(cafesort_telemetry_queue_t *q,
                                  cafesort_telemetry_event_t *out)
{
    int has = 0;

    if (q == NULL || out == NULL) {
        return 0;
    }
    pthread_mutex_lock(&q->lock);
    if (q->count > 0) {
        *out = q->items[q->head];
        has = 1;
    }
    pthread_mutex_unlock(&q->lock);
    return has;
}

/* Saca la cabeza solo si sigue siendo el mismo seq que se envio. */
static void queue_pop_seq(cafesort_telemetry_queue_t *q, uint64_t seq)
{
    pthread_mutex_lock(&q->lock);
    if (q->count > 0 && q->items[q->head].seq == seq) {
        q->head = (q->head + 1) % q->capacity;
        q->count--;
    }
    pthread_mutex_unlock(&q->lock);
}

void cafesort_telemetry_queue_pop(cafesort_telemetry_queue_t *q)
{
    if (q == NULL) {
        return;
    }
    pthread_mutex_lock(&q->lock);
    if (q->count > 0) {
        q->head = (q->head + 1) % q->capacity;
        q->count--;
    }
    pthread_mutex_unlock(&q->lock);
}

int cafesort_telemetry_queue_depth(cafesort_telemetry_queue_t *q)
{
    int depth;

    if (q == NULL) {
        return 0;
    }
    pthread_mutex_lock(&q->lock);
    depth = q->count;
    pthread_mutex_unlock(&q->lock);
    return depth;
}

/* --------------------------------------------------------------- backoff */

uint32_t cafesort_telemetry_backoff_ms(int attempt, uint32_t rand32)
{
    const int last = (int)(sizeof(k_backoff_ms) / sizeof(k_backoff_ms[0])) - 1;
    uint32_t base;
    /* factor en [0.8, 1.2] */
    double factor = 0.8 + 0.4 * ((double)rand32 / 4294967295.0);

    if (attempt < 0) {
        attempt = 0;
    }
    base = k_backoff_ms[attempt > last ? last : attempt];
    return (uint32_t)((double)base * factor + 0.5);
}

static uint32_t xorshift32(uint32_t *state)
{
    uint32_t x = *state != 0 ? *state : 0x9e3779b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

/* ---------------------------------------------------------- ciclo de vida */

int cafesort_telemetry_init(cafesort_telemetry_t *t,
                            const cafesort_telemetry_config_t *cfg,
                            const char *config_hash,
                            cafesort_telemetry_snapshot_fn fn, void *ctx)
{
    if (t == NULL || cfg == NULL) {
        return -1;
    }
    memset(t, 0, sizeof(*t));
    t->cfg = *cfg;
    if (cafesort_telemetry_queue_init(&t->queue, cfg->queue_capacity) != 0) {
        return -1;
    }
    (void)cafesort_telemetry_boot_id(t->ident.boot_id);
    snprintf(t->ident.config_hash, sizeof(t->ident.config_hash), "%s",
             (config_hash != NULL && config_hash[0] != '\0') ? config_hash
                                                             : "00000000");
    snprintf(t->ident.firmware, sizeof(t->ident.firmware), "%s",
             CAFESORT_TELEMETRY_FIRMWARE);
    t->timeouts.connect_timeout_ms = 500;
    t->timeouts.io_timeout_ms = 1000;
    t->snapshot_fn = fn;
    t->snapshot_ctx = ctx;
    t->start_mono_ns = mono_ns();
    {
        char seed_hex[9];
        unsigned long seed = 0;
        snprintf(seed_hex, sizeof(seed_hex), "%s", t->ident.boot_id);
        sscanf(seed_hex, "%lx", &seed);
        t->rng = (uint32_t)seed;
    }
    return 0;
}

int cafesort_telemetry_push(cafesort_telemetry_t *t,
                            cafesort_telemetry_event_t *ev)
{
    if (t == NULL || !t->cfg.enabled) {
        return -1;
    }
    return cafesort_telemetry_queue_push(&t->queue, ev);
}

static void set_error(cafesort_telemetry_t *t, const char *what, int status)
{
    if (status > 0) {
        snprintf(t->last_error, sizeof(t->last_error), "%s http %d", what,
                 status);
    } else {
        snprintf(t->last_error, sizeof(t->last_error), "%s sin respuesta",
                 what);
    }
}

uint32_t cafesort_telemetry_step(cafesort_telemetry_t *t, uint64_t now_ns)
{
    static char json[CAFESORT_TELEMETRY_JSON_MAX]; /* solo este hilo */
    cafesort_telemetry_event_t ev;
    uint32_t wait_ms = TELEMETRY_IDLE_MS;

    if (t == NULL) {
        return TELEMETRY_IDLE_MS;
    }

    /* Eventos: uno por paso, respetando el backoff. */
    if (now_ns >= t->next_event_ns &&
        cafesort_telemetry_queue_peek(&t->queue, &ev)) {
        int len = cafesort_telemetry_event_json(&t->ident, &ev, json,
                                                sizeof(json));
        if (len < 0) {
            queue_pop_seq(&t->queue, ev.seq);
            t->rejected++;
            snprintf(t->last_error, sizeof(t->last_error),
                     "evento %llu no serializable",
                     (unsigned long long)ev.seq);
        } else {
            int status = 0;
            cafesort_http_result_t r = cafesort_http_post(
                t->cfg.host, t->cfg.port, "/api/v1/events", json, (size_t)len,
                &t->timeouts, &status);
            if (r == CAFESORT_HTTP_OK) {
                queue_pop_seq(&t->queue, ev.seq);
                t->sent++;
                t->backoff_attempt = 0;
                t->next_event_ns = 0;
            } else if (r == CAFESORT_HTTP_REJECTED ||
                       r == CAFESORT_HTTP_BAD_REQUEST) {
                queue_pop_seq(&t->queue, ev.seq);
                t->rejected++;
                set_error(t, "evento rechazado", status);
            } else {
                uint32_t delay = cafesort_telemetry_backoff_ms(
                    t->backoff_attempt, xorshift32(&t->rng));
                t->failed++;
                if (t->backoff_attempt < 16) {
                    t->backoff_attempt++;
                }
                t->next_event_ns = now_ns + (uint64_t)delay * 1000000ULL;
                set_error(t, "evento", status);
            }
        }
        if (cafesort_telemetry_queue_depth(&t->queue) > 0 &&
            t->next_event_ns <= now_ns) {
            wait_ms = 0; /* drenar sin esperar */
        }
    }

    /* Snapshot periodico: un intento, sin reintento (el siguiente lo cubre). */
    if (t->cfg.period_ms > 0 && now_ns >= t->next_snapshot_ns) {
        static cafesort_telemetry_snapshot_t snap; /* solo este hilo */
        int len;

        memset(&snap, 0, sizeof(snap));
        snap.ts_ms = wall_ms();
        snap.uptime_s = (double)(now_ns - t->start_mono_ns) / 1e9;
        snprintf(snap.state, sizeof(snap.state), "unknown");
        if (t->snapshot_fn != NULL) {
            t->snapshot_fn(t->snapshot_ctx, &snap);
        }
        snap.queue_depth = cafesort_telemetry_queue_depth(&t->queue);
        (void)cafesort_telemetry_snapshot_add(&snap, "telemetry_sent", t->sent);
        (void)cafesort_telemetry_snapshot_add(&snap, "telemetry_failed",
                                              t->failed);
        (void)cafesort_telemetry_snapshot_add(&snap, "telemetry_dropped",
                                              t->queue.dropped + t->queue.busy);
        (void)cafesort_telemetry_snapshot_add(&snap, "telemetry_rejected",
                                              t->rejected);
        if (snap.last_error[0] == '\0' && t->last_error[0] != '\0') {
            snprintf(snap.last_error, sizeof(snap.last_error), "%s",
                     t->last_error);
        }
        len = cafesort_telemetry_snapshot_json(&t->ident, &snap, json,
                                               sizeof(json));
        if (len >= 0) {
            int status = 0;
            cafesort_http_result_t r = cafesort_http_post(
                t->cfg.host, t->cfg.port, "/api/v1/telemetry", json,
                (size_t)len, &t->timeouts, &status);
            if (r == CAFESORT_HTTP_OK) {
                t->snapshots_sent++;
            } else {
                t->snapshots_failed++;
                t->failed++;
                set_error(t, "telemetria", status);
            }
        } else {
            t->snapshots_failed++;
        }
        t->next_snapshot_ns = now_ns + (uint64_t)t->cfg.period_ms * 1000000ULL;
    }
    return wait_ms;
}

static void *telemetry_thread(void *arg)
{
    cafesort_telemetry_t *t = arg;

    while (!t->stop) {
        uint32_t wait_ms = cafesort_telemetry_step(t, mono_ns());
        if (wait_ms > 0) {
            struct timespec ts = {0, (long)wait_ms * 1000000L};
            while (nanosleep(&ts, &ts) != 0 && errno == EINTR && !t->stop) {
                /* Reintentar. */
            }
        }
    }
    return NULL;
}

int cafesort_telemetry_start(cafesort_telemetry_t *t)
{
    pthread_attr_t attr;
    struct sched_param sp;
    int rc;

    if (t == NULL) {
        return -1;
    }
    if (!t->cfg.enabled) {
        return 0; /* deshabilitada: no hay hilo ni socket */
    }
    t->stop = 0;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, TELEMETRY_STACK_BYTES);
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = TELEMETRY_PRIORITY;
    pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
    pthread_attr_setschedparam(&attr, &sp);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    rc = pthread_create(&t->thread, &attr, telemetry_thread, t);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        /* Host sin CAP_SYS_NICE: prioridad normal. */
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, TELEMETRY_STACK_BYTES);
        rc = pthread_create(&t->thread, &attr, telemetry_thread, t);
        pthread_attr_destroy(&attr);
    }
    if (rc != 0) {
        return -1;
    }
    t->thread_started = 1;
    return 0;
}

int cafesort_telemetry_running(const cafesort_telemetry_t *t)
{
    return t != NULL && t->thread_started;
}

void cafesort_telemetry_stop(cafesort_telemetry_t *t)
{
    if (t == NULL) {
        return;
    }
    t->stop = 1;
    if (t->thread_started) {
        pthread_join(t->thread, NULL);
        t->thread_started = 0;
    }
}

void cafesort_telemetry_destroy(cafesort_telemetry_t *t)
{
    if (t != NULL) {
        cafesort_telemetry_queue_destroy(&t->queue);
    }
}
