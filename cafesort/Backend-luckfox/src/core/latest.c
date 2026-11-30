#include "core/latest.h"

#include <stdio.h>
#include <string.h>

void cafesort_latest_init(cafesort_latest_t *latest)
{
    if (latest == NULL) {
        return;
    }
    memset(latest, 0, sizeof(*latest));
    latest->meta.class_id = -1;
    pthread_mutex_init(&latest->lock, NULL);
}

void cafesort_latest_destroy(cafesort_latest_t *latest)
{
    if (latest != NULL) {
        pthread_mutex_destroy(&latest->lock);
    }
}

void cafesort_latest_set_ex(cafesort_latest_t *latest, uint64_t frame_id,
                            uint64_t recv_ns, const char *class_name,
                            float score, int has_detection,
                            const cafesort_latest_meta_t *meta)
{
    if (latest == NULL) {
        return;
    }
    pthread_mutex_lock(&latest->lock);
    latest->frame_id = frame_id;
    latest->recv_ns = recv_ns;
    latest->score = score;
    latest->has_frame = 1;
    latest->has_detection = has_detection ? 1 : 0;
    if (has_detection && class_name != NULL) {
        snprintf(latest->class_name, sizeof(latest->class_name), "%s",
                 class_name);
    } else {
        latest->class_name[0] = '\0';
    }
    if (meta != NULL) {
        latest->meta = *meta;
    } else {
        memset(&latest->meta, 0, sizeof(latest->meta));
        latest->meta.class_id = -1;
    }
    pthread_mutex_unlock(&latest->lock);
}

void cafesort_latest_set(cafesort_latest_t *latest, uint64_t frame_id,
                         uint64_t recv_ns, const char *class_name,
                         float score, int has_detection)
{
    cafesort_latest_set_ex(latest, frame_id, recv_ns, class_name, score,
                           has_detection, NULL);
}

void cafesort_latest_get(cafesort_latest_t *latest, uint64_t *frame_id,
                         uint64_t *recv_ns, char *class_name,
                         size_t class_name_size, float *score,
                         int *has_frame, int *has_detection)
{
    if (latest == NULL) {
        return;
    }
    pthread_mutex_lock(&latest->lock);
    if (frame_id != NULL) *frame_id = latest->frame_id;
    if (recv_ns != NULL) *recv_ns = latest->recv_ns;
    if (score != NULL) *score = latest->score;
    if (has_frame != NULL) *has_frame = latest->has_frame;
    if (has_detection != NULL) *has_detection = latest->has_detection;
    if (class_name != NULL && class_name_size > 0) {
        snprintf(class_name, class_name_size, "%s", latest->class_name);
    }
    pthread_mutex_unlock(&latest->lock);
}

void cafesort_latest_get_meta(cafesort_latest_t *latest,
                              cafesort_latest_meta_t *meta)
{
    if (latest == NULL || meta == NULL) {
        return;
    }
    pthread_mutex_lock(&latest->lock);
    *meta = latest->meta;
    pthread_mutex_unlock(&latest->lock);
}

void cafesort_latest_set_stats(cafesort_latest_t *latest,
                               const cafesort_latest_stats_t *stats)
{
    if (latest == NULL || stats == NULL) {
        return;
    }
    pthread_mutex_lock(&latest->lock);
    latest->stats = *stats;
    pthread_mutex_unlock(&latest->lock);
}

void cafesort_latest_get_stats(cafesort_latest_t *latest,
                               cafesort_latest_stats_t *stats)
{
    if (latest == NULL || stats == NULL) {
        return;
    }
    pthread_mutex_lock(&latest->lock);
    *stats = latest->stats;
    pthread_mutex_unlock(&latest->lock);
}
