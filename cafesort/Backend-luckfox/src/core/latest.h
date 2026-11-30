#ifndef CAFESORT_LATEST_H
#define CAFESORT_LATEST_H

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#define CAFESORT_CLASS_NAME_MAX 16

typedef struct {
    pthread_mutex_t lock;
    uint64_t frame_id;
    uint64_t recv_ns;
    float score;
    char class_name[CAFESORT_CLASS_NAME_MAX];
    int has_frame;
    int has_detection;
} cafesort_latest_t;

void cafesort_latest_init(cafesort_latest_t *latest);
void cafesort_latest_destroy(cafesort_latest_t *latest);
void cafesort_latest_set(cafesort_latest_t *latest, uint64_t frame_id,
                         uint64_t recv_ns, const char *class_name,
                         float score, int has_detection);
void cafesort_latest_get(cafesort_latest_t *latest, uint64_t *frame_id,
                         uint64_t *recv_ns, char *class_name,
                         size_t class_name_size, float *score,
                         int *has_frame, int *has_detection);

#endif
