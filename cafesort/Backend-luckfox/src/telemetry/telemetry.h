#ifndef CAFESORT_TELEMETRY_H
#define CAFESORT_TELEMETRY_H

#include "telemetry/http_client.h"

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#define CAFESORT_TELEMETRY_SCHEMA_VERSION 1
#define CAFESORT_TELEMETRY_QUEUE_MAX 64
#define CAFESORT_TELEMETRY_JSON_MAX 2048
#define CAFESORT_TELEMETRY_COUNTERS_MAX 24
#define CAFESORT_TELEMETRY_FIRMWARE "fw06-0.1.0"

/* Evento por grano: campos fijos, sin punteros (se copia por valor a la
 * cola). Ver contrato en openspec firmware-telemetry / app/models.py. */
typedef struct {
    uint64_t seq;          /* lo asigna cafesort_telemetry_push */
    uint64_t frame_id;
    uint64_t ts_ms;        /* epoch ms del flanco IR (informativo) */
    uint64_t ts_mono_ns;   /* CLOCK_MONOTONIC del flanco IR */
    int32_t class_id;      /* 0..3 */
    char class_name[8];    /* maduro|pinton|verde|negro */
    float score;           /* 0..1 */
    float bbox[4];         /* x1,y1,x2,y2 en pixeles 640x640 */
    float weight_g;
    int32_t has_weight;    /* 0 => "weight_g": null */
    float latency_decode_ms;
    float latency_infer_ms;
    float latency_post_ms;
    float latency_total_ms;
    float decision_ms;
    char result[8];        /* maduro|rechazo|paso */
    char gate[8];          /* mg90s|sg90|none */
    char belt_state[8];    /* running|stopped|fault */
    char fault[24];        /* "" => null */
    int32_t synthetic;
} cafesort_telemetry_event_t;

typedef struct {
    char name[24];
    uint64_t value;
} cafesort_telemetry_counter_t;

/* Snapshot periodico de /api/v1/telemetry. */
typedef struct {
    uint64_t ts_ms;
    double uptime_s;
    int64_t rss_kb;
    double temp_c;
    double humidity;
    int32_t env_valid;     /* 0 => temp_c/humidity null */
    int32_t queue_depth;
    char state[24];
    char last_error[64];   /* "" => null */
    int32_t synthetic;
    int32_t counter_count;
    cafesort_telemetry_counter_t counters[CAFESORT_TELEMETRY_COUNTERS_MAX];
} cafesort_telemetry_snapshot_t;

typedef struct {
    char boot_id[9];       /* 8 hex */
    char config_hash[9];   /* 8 hex */
    char firmware[24];
} cafesort_telemetry_ident_t;

/* Cola estatica: el productor (control) nunca espera. */
typedef struct {
    cafesort_telemetry_event_t items[CAFESORT_TELEMETRY_QUEUE_MAX];
    int capacity;
    int head;
    int count;
    uint64_t next_seq;
    pthread_mutex_t lock;
    volatile uint64_t dropped;   /* cola llena (drop-oldest) */
    volatile uint64_t busy;      /* trylock ocupado: evento descartado */
    volatile uint64_t enqueued;
} cafesort_telemetry_queue_t;

/* Rellena un snapshot; lo llama el hilo de telemetria, fuera del control. */
typedef void (*cafesort_telemetry_snapshot_fn)(void *ctx,
                                               cafesort_telemetry_snapshot_t *s);

typedef struct {
    int enabled;
    char host[16];
    uint16_t port;
    int period_ms;
    int queue_capacity;
} cafesort_telemetry_config_t;

typedef struct cafesort_telemetry_s {
    cafesort_telemetry_config_t cfg;
    cafesort_telemetry_ident_t ident;
    cafesort_telemetry_queue_t queue;
    cafesort_http_timeouts_t timeouts;
    cafesort_telemetry_snapshot_fn snapshot_fn;
    void *snapshot_ctx;
    pthread_t thread;
    int thread_started;
    volatile int stop;
    uint64_t start_mono_ns;
    /* Contadores (escritos solo por el hilo de telemetria). */
    volatile uint64_t sent;
    volatile uint64_t failed;
    volatile uint64_t rejected;
    volatile uint64_t snapshots_sent;
    volatile uint64_t snapshots_failed;
    int backoff_attempt;
    uint64_t next_event_ns;
    uint64_t next_snapshot_ns;
    uint32_t rng;
    char last_error[64];
} cafesort_telemetry_t;

/* --- identidad --- */
int cafesort_telemetry_boot_id(char out[9]);
/* FNV-1a de 32 bits en hex (8). */
void cafesort_telemetry_hash_hex(const void *data, size_t len, char out[9]);
int cafesort_telemetry_event_id(const char *boot_id, uint64_t seq, char *out,
                                size_t out_size);

/* --- serializacion (snprintf en buffer del llamador; -1 si no cabe) --- */
int cafesort_telemetry_event_json(const cafesort_telemetry_ident_t *ident,
                                  const cafesort_telemetry_event_t *ev,
                                  char *out, size_t out_size);
int cafesort_telemetry_snapshot_json(const cafesort_telemetry_ident_t *ident,
                                     const cafesort_telemetry_snapshot_t *s,
                                     char *out, size_t out_size);
int cafesort_telemetry_snapshot_add(cafesort_telemetry_snapshot_t *s,
                                    const char *name, uint64_t value);

/* --- cola --- */
int cafesort_telemetry_queue_init(cafesort_telemetry_queue_t *q, int capacity);
void cafesort_telemetry_queue_destroy(cafesort_telemetry_queue_t *q);
/* Productor sin espera: 0 encolado, 1 encolado con drop-oldest, -1 lock
 * ocupado (descartado). Asigna seq. */
int cafesort_telemetry_queue_push(cafesort_telemetry_queue_t *q,
                                  cafesort_telemetry_event_t *ev);
int cafesort_telemetry_queue_peek(cafesort_telemetry_queue_t *q,
                                  cafesort_telemetry_event_t *out);
void cafesort_telemetry_queue_pop(cafesort_telemetry_queue_t *q);
int cafesort_telemetry_queue_depth(cafesort_telemetry_queue_t *q);

/* --- backoff: 1,2,4,8,16,30 s con jitter +-20 % (rand32 uniforme) --- */
uint32_t cafesort_telemetry_backoff_ms(int attempt, uint32_t rand32);

/* --- ciclo de vida --- */
int cafesort_telemetry_init(cafesort_telemetry_t *t,
                            const cafesort_telemetry_config_t *cfg,
                            const char *config_hash,
                            cafesort_telemetry_snapshot_fn fn, void *ctx);
/* Crea el hilo solo si cfg.enabled; devuelve 0 tambien si queda deshabilitada. */
int cafesort_telemetry_start(cafesort_telemetry_t *t);
int cafesort_telemetry_running(const cafesort_telemetry_t *t);
/* Encola desde el control: nunca bloquea, no reserva memoria. */
int cafesort_telemetry_push(cafesort_telemetry_t *t,
                            cafesort_telemetry_event_t *ev);
/* Un paso del bucle de envio (para tests con reloj falso). Devuelve los ms
 * a esperar antes del siguiente paso. */
uint32_t cafesort_telemetry_step(cafesort_telemetry_t *t, uint64_t now_ns);
/* Detiene y une el hilo (la cola sigue valida para push). */
void cafesort_telemetry_stop(cafesort_telemetry_t *t);
/* Libera la cola; llamar despues de que nadie haga push. */
void cafesort_telemetry_destroy(cafesort_telemetry_t *t);

#endif
