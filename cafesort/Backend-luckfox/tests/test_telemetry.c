/* Tests host FW-06: contrato, boot_id/seq, HTTP/1.1, cola, backoff e hilo.
 * Usa un servidor HTTP local en 127.0.0.1; no toca red externa. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "telemetry/http_client.h"
#include "telemetry/telemetry.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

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

/* 1.1: estructuras de tamano fijo y sin punteros (copiables por valor). */
_Static_assert(sizeof(cafesort_telemetry_event_t) <= 256,
               "evento compacto para la cola de 64");
_Static_assert(sizeof(((cafesort_telemetry_event_t *)0)->class_name) == 8,
               "class_name fijo");
_Static_assert(CAFESORT_TELEMETRY_QUEUE_MAX == 64, "cola de 64");

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void sleep_ms(int ms)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

/* ------------------------------------------------------- servidor local */

typedef enum { SRV_REPLY = 0, SRV_SLOW, SRV_CLOSE } srv_mode_t;

typedef struct {
    int listen_fd;
    uint16_t port;
    pthread_t thread;
    volatile int stop;
    pthread_mutex_t lock;
    srv_mode_t mode;
    char reply[512];
    int requests;
    int events;
    int snapshots;
    char last_request[4096];
    long seqs[256];
    int seq_count;
} server_t;

static void server_set(server_t *s, srv_mode_t mode, const char *reply)
{
    pthread_mutex_lock(&s->lock);
    s->mode = mode;
    snprintf(s->reply, sizeof(s->reply), "%s", reply != NULL ? reply : "");
    pthread_mutex_unlock(&s->lock);
}

static void *server_thread(void *arg)
{
    server_t *s = arg;
    while (!s->stop) {
        struct sockaddr_in peer;
        socklen_t len = sizeof(peer);
        char buf[4096];
        size_t got = 0;
        int fd = accept(s->listen_fd, (struct sockaddr *)&peer, &len);
        srv_mode_t mode;
        char reply[512];

        if (fd < 0) {
            if (s->stop) break;
            continue;
        }
        pthread_mutex_lock(&s->lock);
        mode = s->mode;
        snprintf(reply, sizeof(reply), "%s", s->reply);
        pthread_mutex_unlock(&s->lock);
        if (mode == SRV_SLOW) {
            sleep_ms(3000); /* nunca responde a tiempo */
            close(fd);
            continue;
        }
        /* Lee cabecera + cuerpo segun Content-Length. */
        for (;;) {
            ssize_t n = recv(fd, buf + got, sizeof(buf) - 1 - got, 0);
            char *body;
            if (n <= 0) break;
            got += (size_t)n;
            buf[got] = '\0';
            body = strstr(buf, "\r\n\r\n");
            if (body != NULL) {
                char *cl = strstr(buf, "Content-Length: ");
                long want = cl != NULL ? atol(cl + 16) : 0;
                if ((long)(got - (size_t)(body + 4 - buf)) >= want) break;
            }
        }
        buf[got] = '\0';
        pthread_mutex_lock(&s->lock);
        s->requests++;
        snprintf(s->last_request, sizeof(s->last_request), "%s", buf);
        if (strstr(buf, "POST /api/v1/events ") != NULL) {
            char *id = strstr(buf, "\"seq\":");
            s->events++;
            if (id != NULL && s->seq_count < 256) {
                s->seqs[s->seq_count++] = atol(id + 6);
            }
        } else if (strstr(buf, "POST /api/v1/telemetry ") != NULL) {
            s->snapshots++;
        }
        pthread_mutex_unlock(&s->lock);
        if (mode == SRV_REPLY) {
            (void)send(fd, reply, strlen(reply), MSG_NOSIGNAL);
        }
        close(fd);
    }
    return NULL;
}

static int server_start(server_t *s)
{
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    int one = 1;

    memset(s, 0, sizeof(*s));
    pthread_mutex_init(&s->lock, NULL);
    server_set(s, SRV_REPLY,
               "HTTP/1.1 201 Created\r\nContent-Length: 2\r\n\r\n{}");
    s->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(s->listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(s->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        listen(s->listen_fd, 16) != 0 ||
        getsockname(s->listen_fd, (struct sockaddr *)&addr, &len) != 0) {
        return -1;
    }
    s->port = ntohs(addr.sin_port);
    return pthread_create(&s->thread, NULL, server_thread, s);
}

static void server_stop(server_t *s)
{
    s->stop = 1;
    shutdown(s->listen_fd, SHUT_RDWR);
    close(s->listen_fd);
    pthread_join(s->thread, NULL);
    pthread_mutex_destroy(&s->lock);
}

/* ------------------------------------------------------------- helpers */

static cafesort_telemetry_event_t sample_event(void)
{
    cafesort_telemetry_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.frame_id = 12345;
    ev.ts_ms = 1796012637356ULL;
    ev.ts_mono_ns = 1234567890123ULL;
    ev.class_id = 0;
    snprintf(ev.class_name, sizeof(ev.class_name), "maduro");
    ev.score = 0.92f;
    ev.bbox[0] = 120; ev.bbox[1] = 80; ev.bbox[2] = 260; ev.bbox[3] = 240;
    ev.latency_decode_ms = 125.4f;
    ev.latency_infer_ms = 99.4f;
    ev.latency_post_ms = 27.8f;
    ev.latency_total_ms = 254.2f;
    ev.decision_ms = 12.0f;
    snprintf(ev.result, sizeof(ev.result), "maduro");
    snprintf(ev.gate, sizeof(ev.gate), "mg90s");
    snprintf(ev.belt_state, sizeof(ev.belt_state), "running");
    return ev;
}

static cafesort_telemetry_ident_t sample_ident(void)
{
    cafesort_telemetry_ident_t id;
    memset(&id, 0, sizeof(id));
    snprintf(id.boot_id, sizeof(id.boot_id), "b7c3f1a2");
    snprintf(id.config_hash, sizeof(id.config_hash), "a1b2c3d4");
    snprintf(id.firmware, sizeof(id.firmware), "fw06-0.1.0");
    return id;
}

/* ------------------------------------------------------------------ 1.3 */
static void test_identity(void)
{
    char a[9], b[9], id[64];
    CHECK(cafesort_telemetry_boot_id(a) >= 0);
    CHECK(cafesort_telemetry_boot_id(b) >= 0);
    CHECK(strlen(a) == 8 && strlen(b) == 8);
    CHECK(strcmp(a, b) != 0); /* dos arranques no colisionan */
    CHECK(cafesort_telemetry_event_id("b7c3f1a2", 7, id, sizeof(id)) > 0);
    CHECK(strcmp(id, "b7c3f1a2:7") == 0);
    {
        cafesort_telemetry_queue_t q;
        cafesort_telemetry_event_t ev = sample_event();
        CHECK(cafesort_telemetry_queue_init(&q, 8) == 0);
        for (int i = 0; i < 5; i++) {
            CHECK(cafesort_telemetry_queue_push(&q, &ev) >= 0);
            CHECK(ev.seq == (uint64_t)i); /* seq monotono por arranque */
        }
        cafesort_telemetry_queue_destroy(&q);
    }
}

/* ------------------------------------------------------------------ 2.4 */
static void test_event_json(void)
{
    cafesort_telemetry_ident_t id = sample_ident();
    cafesort_telemetry_event_t ev = sample_event();
    char json[CAFESORT_TELEMETRY_JSON_MAX];
    char tiny[64];
    int len;

    ev.seq = 7;
    len = cafesort_telemetry_event_json(&id, &ev, json, sizeof(json));
    CHECK(len > 0 && len < (int)sizeof(json));
    CHECK(strstr(json, "\"event_id\":\"b7c3f1a2:7\"") != NULL);
    CHECK(strstr(json, "\"seq\":7,") != NULL);
    CHECK(strstr(json, "\"weight_g\":null") != NULL);
    CHECK(strstr(json, "\"fault\":null") != NULL);
    CHECK(strstr(json, "\"bbox\":[120.0,80.0,260.0,240.0]") != NULL);
    CHECK(strstr(json, "\"latency_ms\":{\"decode\":125.4,\"infer\":99.4,"
                       "\"post\":27.8,\"total\":254.2}") != NULL);
    CHECK(strstr(json, "\"gate\":\"mg90s\"") != NULL);
    CHECK(strstr(json, "\"config_hash\":\"a1b2c3d4\"") != NULL);
    CHECK(strstr(json, "\"synthetic\":false}") != NULL);

    ev.has_weight = 1;
    ev.weight_g = 1.6f;
    snprintf(ev.fault, sizeof(ev.fault), "stale_frame");
    len = cafesort_telemetry_event_json(&id, &ev, json, sizeof(json));
    CHECK(len > 0);
    CHECK(strstr(json, "\"weight_g\":1.60") != NULL);
    CHECK(strstr(json, "\"fault\":\"stale_frame\"") != NULL);

    /* Buffer chico: se rechaza sin desbordar. */
    memset(tiny, 'X', sizeof(tiny));
    CHECK(cafesort_telemetry_event_json(&id, &ev, tiny, 32) == -1);
    CHECK(tiny[40] == 'X');

    /* Campos fuera de contrato no se serializan. */
    ev = sample_event();
    snprintf(ev.class_name, sizeof(ev.class_name), "seco");
    CHECK(cafesort_telemetry_event_json(&id, &ev, json, sizeof(json)) == -1);
    ev = sample_event();
    snprintf(ev.gate, sizeof(ev.gate), "x");
    CHECK(cafesort_telemetry_event_json(&id, &ev, json, sizeof(json)) == -1);
    ev = sample_event();
    memset(ev.result, 'a', sizeof(ev.result)); /* sin terminador */
    CHECK(cafesort_telemetry_event_json(&id, &ev, json, sizeof(json)) == -1);

    /* Snapshot: nulls y contadores. */
    {
        cafesort_telemetry_snapshot_t s;
        memset(&s, 0, sizeof(s));
        s.ts_ms = 1;
        s.uptime_s = 2.5;
        s.rss_kb = 5500;
        s.queue_depth = 3;
        snprintf(s.state, sizeof(s.state), "armed");
        snprintf(s.last_error, sizeof(s.last_error), "say \"hi\"");
        CHECK(cafesort_telemetry_snapshot_add(&s, "grains", 10) == 0);
        CHECK(cafesort_telemetry_snapshot_add(&s, "stale_frame", 2) == 0);
        len = cafesort_telemetry_snapshot_json(&id, &s, json, sizeof(json));
        CHECK(len > 0);
        CHECK(strstr(json, "\"temp_c\":null,\"humidity\":null") != NULL);
        CHECK(strstr(json, "\"counters\":{\"grains\":10,\"stale_frame\":2}") !=
              NULL);
        CHECK(strstr(json, "\"last_error\":\"say \\\"hi\\\"\"") != NULL);
        s.env_valid = 1;
        s.temp_c = 24.1;
        s.humidity = 61.0;
        len = cafesort_telemetry_snapshot_json(&id, &s, json, sizeof(json));
        CHECK(strstr(json, "\"temp_c\":24.1,\"humidity\":61.0") != NULL);
    }
}

/* ------------------------------------------------------------- 2.1-2.2 */
static void test_http(server_t *srv)
{
    cafesort_http_timeouts_t t = {500, 1000};
    char head[CAFESORT_HTTP_REQUEST_HEAD_MAX];
    int status = 0;
    const char *body = "{\"a\":1}";
    struct {
        const char *reply;
        cafesort_http_result_t expect;
        int status;
    } cases[] = {
        {"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}", CAFESORT_HTTP_OK, 200},
        {"HTTP/1.1 201 Created\r\nContent-Length: 2\r\n\r\n{}", CAFESORT_HTTP_OK, 201},
        {"HTTP/1.1 409 Conflict\r\nContent-Length: 0\r\n\r\n", CAFESORT_HTTP_OK, 409},
        {"HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n", CAFESORT_HTTP_REJECTED, 400},
        {"HTTP/1.1 422 Unprocessable\r\ncontent-length: 0\r\n\r\n", CAFESORT_HTTP_REJECTED, 422},
        {"HTTP/1.1 500 Internal\r\nContent-Length: 0\r\n\r\n", CAFESORT_HTTP_RETRY, 500},
        /* Truncada: promete 50 bytes y manda 2. */
        {"HTTP/1.1 201 Created\r\nContent-Length: 50\r\n\r\n{}", CAFESORT_HTTP_RETRY, 201},
        /* Basura sin linea de estado. */
        {"hola", CAFESORT_HTTP_RETRY, 0},
    };

    CHECK(cafesort_http_build_head(head, sizeof(head), "192.168.137.1", 8000,
                                   "/api/v1/events", 42) > 0);
    CHECK(strstr(head, "POST /api/v1/events HTTP/1.1\r\n") == head);
    CHECK(strstr(head, "Host: 192.168.137.1:8000\r\n") != NULL);
    CHECK(strstr(head, "Content-Type: application/json\r\n") != NULL);
    CHECK(strstr(head, "Content-Length: 42\r\n") != NULL);
    CHECK(strstr(head, "Connection: close\r\n\r\n") != NULL);

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        server_set(srv, SRV_REPLY, cases[i].reply);
        CHECK(cafesort_http_post("127.0.0.1", srv->port, "/api/v1/events", body,
                                 strlen(body), &t, &status) == cases[i].expect);
        CHECK(status == cases[i].status);
    }
    /* El servidor recibio cabecera + cuerpo exactos. */
    pthread_mutex_lock(&srv->lock);
    CHECK(strstr(srv->last_request, "Content-Length: 7\r\n") != NULL);
    CHECK(strstr(srv->last_request, "\r\n\r\n{\"a\":1}") != NULL);
    pthread_mutex_unlock(&srv->lock);

    /* Puerto cerrado: RETRY sin colgar. */
    CHECK(cafesort_http_post("127.0.0.1", 1, "/x", body, strlen(body), &t,
                             &status) == CAFESORT_HTTP_RETRY);
    /* Host no IPv4: error local. */
    CHECK(cafesort_http_post("pc.local", 8000, "/x", body, strlen(body), &t,
                             &status) == CAFESORT_HTTP_BAD_REQUEST);
}

/* ------------------------------------------------------------------ 2.3 */
static void test_timeout(server_t *srv)
{
    cafesort_http_timeouts_t t = {500, 1000};
    int status = 0;
    uint64_t start;
    double elapsed_ms;

    server_set(srv, SRV_SLOW, NULL);
    start = now_ns();
    CHECK(cafesort_http_post("127.0.0.1", srv->port, "/api/v1/events", "{}", 2,
                             &t, &status) == CAFESORT_HTTP_RETRY);
    elapsed_ms = (double)(now_ns() - start) / 1e6;
    CHECK(elapsed_ms < 1800.0); /* recv timeout 1 s + margen */
    CHECK(elapsed_ms >= 900.0);
    printf("  timeout servidor lento: %.0f ms\n", elapsed_ms);
    /* Conexion a IP no enrutable de TEST-NET-1: timeout de connect 500 ms. */
    start = now_ns();
    CHECK(cafesort_http_post("192.0.2.1", 8000, "/x", "{}", 2, &t, &status) ==
          CAFESORT_HTTP_RETRY);
    elapsed_ms = (double)(now_ns() - start) / 1e6;
    CHECK(elapsed_ms < 1200.0);
    printf("  timeout connect: %.0f ms\n", elapsed_ms);
    server_set(srv, SRV_REPLY,
               "HTTP/1.1 201 Created\r\nContent-Length: 2\r\n\r\n{}");
    sleep_ms(3100); /* deja terminar la conexion lenta del servidor */
}

/* ------------------------------------------------------------------ 3.1 */
typedef struct {
    cafesort_telemetry_queue_t *q;
    volatile int locked;
    volatile int release;
} locker_t;

static void *hold_lock(void *arg)
{
    locker_t *l = arg;
    pthread_mutex_lock(&l->q->lock);
    l->locked = 1;
    while (!l->release) {
        sleep_ms(1);
    }
    pthread_mutex_unlock(&l->q->lock);
    return NULL;
}

static void test_queue(void)
{
    cafesort_telemetry_queue_t q;
    cafesort_telemetry_event_t ev = sample_event();
    cafesort_telemetry_event_t out;

    CHECK(cafesort_telemetry_queue_init(&q, 64) == 0);
    for (int i = 0; i < 64; i++) {
        CHECK(cafesort_telemetry_queue_push(&q, &ev) == 0);
    }
    CHECK(cafesort_telemetry_queue_depth(&q) == 64);
    CHECK(q.dropped == 0);
    CHECK(cafesort_telemetry_queue_push(&q, &ev) == 1); /* evento 65 */
    CHECK(q.dropped == 1);
    CHECK(cafesort_telemetry_queue_depth(&q) == 64);
    CHECK(cafesort_telemetry_queue_peek(&q, &out) && out.seq == 1); /* 0 fuera */

    /* Lock ocupado: el productor no espera. */
    {
        locker_t l = {&q, 0, 0};
        pthread_t th;
        uint64_t start;
        pthread_create(&th, NULL, hold_lock, &l);
        while (!l.locked) sleep_ms(1);
        start = now_ns();
        CHECK(cafesort_telemetry_queue_push(&q, &ev) == -1);
        CHECK((now_ns() - start) < 1000000ULL); /* <1 ms */
        CHECK(q.busy == 1);
        l.release = 1;
        pthread_join(th, NULL);
    }
    cafesort_telemetry_queue_destroy(&q);
    CHECK(cafesort_telemetry_queue_init(&q, 65) != 0);
}

/* ------------------------------------------------------------------ 3.2 */
static void test_backoff(void)
{
    const uint32_t mid = 2147483648u; /* factor 1.0 */
    const uint32_t expect[] = {1000, 2000, 4000, 8000, 16000, 30000, 30000};
    for (int i = 0; i < 7; i++) {
        uint32_t v = cafesort_telemetry_backoff_ms(i, mid);
        CHECK(v >= expect[i] - 1 && v <= expect[i] + 1);
    }
    CHECK(cafesort_telemetry_backoff_ms(0, 0) == 800);
    CHECK(cafesort_telemetry_backoff_ms(0, 4294967295u) == 1200);
    CHECK(cafesort_telemetry_backoff_ms(5, 0) == 24000);
    CHECK(cafesort_telemetry_backoff_ms(9, 4294967295u) == 36000);
}

/* Reloj falso: step() con fallos aplica backoff sin sleep real. */
static void test_step_fake_clock(void)
{
    cafesort_telemetry_t t;
    cafesort_telemetry_config_t cfg = {1, "127.0.0.1", 1, 0, 8}; /* puerto 1 */
    cafesort_telemetry_event_t ev = sample_event();
    uint64_t now = 1000000000ULL;
    uint64_t gate;

    CHECK(cafesort_telemetry_init(&t, &cfg, "a1b2c3d4", NULL, NULL) == 0);
    t.timeouts.connect_timeout_ms = 100;
    CHECK(cafesort_telemetry_push(&t, &ev) == 0);
    (void)cafesort_telemetry_step(&t, now);
    CHECK(t.failed == 1);
    CHECK(t.backoff_attempt == 1);
    gate = t.next_event_ns;
    CHECK(gate >= now + 800000000ULL && gate <= now + 1200000000ULL);
    /* Antes del plazo no se reintenta. */
    (void)cafesort_telemetry_step(&t, gate - 1);
    CHECK(t.failed == 1);
    (void)cafesort_telemetry_step(&t, gate);
    CHECK(t.failed == 2);
    CHECK(t.next_event_ns >= gate + 1600000000ULL); /* ~2 s */
    CHECK(cafesort_telemetry_queue_depth(&t.queue) == 1); /* mismo evento */
    cafesort_telemetry_stop(&t);
    cafesort_telemetry_destroy(&t);
}

/* ------------------------------------------------------------------ 3.3 */
static void fake_snapshot(void *ctx, cafesort_telemetry_snapshot_t *s)
{
    (void)ctx;
    snprintf(s->state, sizeof(s->state), "armed");
    (void)cafesort_telemetry_snapshot_add(s, "grains", 3);
}

static void test_thread(server_t *srv)
{
    cafesort_telemetry_t t;
    cafesort_telemetry_config_t cfg;
    cafesort_telemetry_event_t ev = sample_event();
    uint64_t start;

    memset(&cfg, 0, sizeof(cfg));
    cfg.enabled = 1;
    snprintf(cfg.host, sizeof(cfg.host), "127.0.0.1");
    cfg.port = srv->port;
    cfg.period_ms = 1000;
    cfg.queue_capacity = 64;
    pthread_mutex_lock(&srv->lock);
    srv->events = 0;
    srv->snapshots = 0;
    srv->seq_count = 0;
    pthread_mutex_unlock(&srv->lock);
    server_set(srv, SRV_REPLY,
               "HTTP/1.1 201 Created\r\nContent-Length: 2\r\n\r\n{}");

    CHECK(cafesort_telemetry_init(&t, &cfg, "a1b2c3d4", fake_snapshot, NULL) == 0);
    CHECK(cafesort_telemetry_start(&t) == 0);
    CHECK(cafesort_telemetry_running(&t));
    for (int i = 0; i < 10; i++) {
        start = now_ns();
        CHECK(cafesort_telemetry_push(&t, &ev) >= 0);
        CHECK(now_ns() - start < 2000000ULL); /* el productor no espera red */
    }
    for (int i = 0; i < 100 && cafesort_telemetry_queue_depth(&t.queue) > 0; i++) {
        sleep_ms(20);
    }
    sleep_ms(1200);
    start = now_ns();
    cafesort_telemetry_stop(&t);
    CHECK(now_ns() - start < 2500000000ULL);
    CHECK(!cafesort_telemetry_running(&t));
    pthread_mutex_lock(&srv->lock);
    CHECK(srv->events == 10);
    CHECK(srv->snapshots >= 1);
    for (int i = 0; i < srv->seq_count; i++) {
        CHECK(srv->seqs[i] == i); /* drenaje en orden seq */
    }
    pthread_mutex_unlock(&srv->lock);
    CHECK(t.sent == 10);
    CHECK(t.failed == 0);
    cafesort_telemetry_destroy(&t);

    /* telemetry_enabled=0: no hay hilo ni envio. */
    cfg.enabled = 0;
    CHECK(cafesort_telemetry_init(&t, &cfg, "a1b2c3d4", NULL, NULL) == 0);
    CHECK(cafesort_telemetry_start(&t) == 0);
    CHECK(!cafesort_telemetry_running(&t));
    CHECK(cafesort_telemetry_push(&t, &ev) == -1);
    cafesort_telemetry_stop(&t);
    cafesort_telemetry_destroy(&t);
}

/* Backend caido y luego arriba: cola, backoff, drenaje y descartes. */
static void test_outage(server_t *srv)
{
    cafesort_telemetry_t t;
    cafesort_telemetry_config_t cfg;
    cafesort_telemetry_event_t ev = sample_event();

    memset(&cfg, 0, sizeof(cfg));
    cfg.enabled = 1;
    snprintf(cfg.host, sizeof(cfg.host), "127.0.0.1");
    cfg.port = srv->port;
    cfg.period_ms = 0;
    cfg.queue_capacity = 4;
    pthread_mutex_lock(&srv->lock);
    srv->events = 0;
    srv->seq_count = 0;
    pthread_mutex_unlock(&srv->lock);
    server_set(srv, SRV_REPLY,
               "HTTP/1.1 500 Internal\r\nContent-Length: 0\r\n\r\n");
    CHECK(cafesort_telemetry_init(&t, &cfg, "a1b2c3d4", NULL, NULL) == 0);
    CHECK(cafesort_telemetry_start(&t) == 0);
    for (int i = 0; i < 6; i++) {
        CHECK(cafesort_telemetry_push(&t, &ev) >= 0);
    }
    sleep_ms(300);
    CHECK(t.failed >= 1);
    CHECK(t.queue.dropped == 2); /* 6 eventos en cola de 4 */
    server_set(srv, SRV_REPLY,
               "HTTP/1.1 201 Created\r\nContent-Length: 2\r\n\r\n{}");
    for (int i = 0; i < 60 && cafesort_telemetry_queue_depth(&t.queue) > 0; i++) {
        sleep_ms(100);
    }
    CHECK(cafesort_telemetry_queue_depth(&t.queue) == 0);
    CHECK(t.sent == 4);
    pthread_mutex_lock(&srv->lock);
    /* Primer intento fallido (seq 0 o 2) + los 4 que sobrevivieron, en orden. */
    CHECK(srv->seq_count >= 4);
    CHECK(srv->seqs[srv->seq_count - 4] == 2);
    CHECK(srv->seqs[srv->seq_count - 1] == 5);
    pthread_mutex_unlock(&srv->lock);
    cafesort_telemetry_stop(&t);
    cafesort_telemetry_destroy(&t);
}

int main(void)
{
    server_t srv;

    if (server_start(&srv) != 0) {
        fprintf(stderr, "no pude abrir el servidor local\n");
        return 1;
    }
    test_identity();
    test_event_json();
    test_http(&srv);
    test_timeout(&srv);
    test_queue();
    test_backoff();
    test_step_fake_clock();
    test_thread(&srv);
    test_outage(&srv);
    server_stop(&srv);

    printf("sizeof(event)=%zu sizeof(snapshot)=%zu sizeof(queue)=%zu\n",
           sizeof(cafesort_telemetry_event_t),
           sizeof(cafesort_telemetry_snapshot_t),
           sizeof(cafesort_telemetry_queue_t));
    if (failures == 0) {
        printf("test_telemetry: PASS (%d checks)\n", checks);
    } else {
        printf("test_telemetry: FAIL (%d/%d)\n", failures, checks);
    }
    return failures == 0 ? 0 : 1;
}
