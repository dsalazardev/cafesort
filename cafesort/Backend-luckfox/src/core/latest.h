#ifndef CAFESORT_LATEST_H
#define CAFESORT_LATEST_H

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#define CAFESORT_CLASS_NAME_MAX 16

/* Datos del frame para la telemetria (FW-06). */
typedef struct {
    int class_id;          /* -1 sin deteccion */
    float bbox[4];         /* x1,y1,x2,y2 en pixeles 640x640 */
    float decode_ms;
    float infer_ms;
    float post_ms;
    float total_ms;        /* recepcion -> fin de post */
} cafesort_latest_meta_t;

/* Contadores de la cola de frames publicados por `serve` (FW-06). */
typedef struct {
    uint64_t received;
    uint64_t processed;
    uint64_t dropped_old;
    uint64_t invalid;
} cafesort_latest_stats_t;

typedef struct {
    pthread_mutex_t lock;
    uint64_t frame_id;
    uint64_t recv_ns;
    float score;
    char class_name[CAFESORT_CLASS_NAME_MAX];
    int has_frame;
    int has_detection;
    cafesort_latest_meta_t meta;
    cafesort_latest_stats_t stats;
} cafesort_latest_t;

void cafesort_latest_init(cafesort_latest_t *latest);
void cafesort_latest_destroy(cafesort_latest_t *latest);
void cafesort_latest_set(cafesort_latest_t *latest, uint64_t frame_id,
                         uint64_t recv_ns, const char *class_name,
                         float score, int has_detection);
/* Igual que set, publicando meta en la misma seccion critica (meta NULL =>
 * meta vacia). */
void cafesort_latest_set_ex(cafesort_latest_t *latest, uint64_t frame_id,
                            uint64_t recv_ns, const char *class_name,
                            float score, int has_detection,
                            const cafesort_latest_meta_t *meta);
void cafesort_latest_get(cafesort_latest_t *latest, uint64_t *frame_id,
                         uint64_t *recv_ns, char *class_name,
                         size_t class_name_size, float *score,
                         int *has_frame, int *has_detection);
void cafesort_latest_get_meta(cafesort_latest_t *latest,
                              cafesort_latest_meta_t *meta);
void cafesort_latest_set_stats(cafesort_latest_t *latest,
                               const cafesort_latest_stats_t *stats);
void cafesort_latest_get_stats(cafesort_latest_t *latest,
                               cafesort_latest_stats_t *stats);

#endif
