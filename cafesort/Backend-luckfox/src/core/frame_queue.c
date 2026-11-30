#include "core/frame_queue.h"

#include <string.h>

int frame_queue_init(frame_queue_t *queue)
{
    if (queue == NULL) {
        return -1;
    }
    memset(queue, 0, sizeof(*queue));
    queue->ready = -1;
    queue->filling = -1;
    queue->inflight = -1;
    queue->slots[0].state = FRAME_SLOT_FREE;
    queue->slots[1].state = FRAME_SLOT_FREE;
    if (pthread_mutex_init(&queue->mutex, NULL) != 0) {
        return -1;
    }
    if (pthread_cond_init(&queue->cond, NULL) != 0) {
        pthread_mutex_destroy(&queue->mutex);
        return -1;
    }
    return 0;
}

void frame_queue_destroy(frame_queue_t *queue)
{
    if (queue == NULL) {
        return;
    }
    pthread_cond_destroy(&queue->cond);
    pthread_mutex_destroy(&queue->mutex);
}

int frame_queue_begin_write(frame_queue_t *queue, uint8_t **jpeg, size_t *cap)
{
    frame_slot_t *slot = NULL;
    int index = -1;

    if (queue == NULL || jpeg == NULL || cap == NULL) {
        return -1;
    }

    pthread_mutex_lock(&queue->mutex);
    if (queue->stop) {
        pthread_mutex_unlock(&queue->mutex);
        return -1;
    }

    for (int i = 0; i < 2; i++) {
        if (queue->slots[i].state == FRAME_SLOT_FREE) {
            index = i;
            break;
        }
    }
    if (index < 0 && queue->ready >= 0) {
        queue->dropped_old++;
        queue->slots[queue->ready].state = FRAME_SLOT_FREE;
        index = queue->ready;
        queue->ready = -1;
    }
    if (index < 0) {
        pthread_mutex_unlock(&queue->mutex);
        return -1;
    }

    slot = &queue->slots[index];
    slot->state = FRAME_SLOT_FILLING;
    slot->jpeg_len = 0;
    queue->filling = index;
    *jpeg = slot->jpeg;
    *cap = sizeof(slot->jpeg);
    pthread_mutex_unlock(&queue->mutex);
    return 0;
}

int frame_queue_commit(frame_queue_t *queue, uint64_t frame_id, uint64_t ts_ms,
                       uint64_t recv_ns, size_t jpeg_len)
{
    frame_slot_t *slot;
    int index;

    if (queue == NULL || jpeg_len > FRAME_JPEG_MAX) {
        return -1;
    }

    pthread_mutex_lock(&queue->mutex);
    index = queue->filling;
    if (index < 0 || queue->slots[index].state != FRAME_SLOT_FILLING) {
        pthread_mutex_unlock(&queue->mutex);
        return -1;
    }
    slot = &queue->slots[index];

    if (queue->has_last_frame_id &&
        frame_id != queue->last_frame_id + 1) {
        queue->frame_gap++;
    }
    queue->last_frame_id = frame_id;
    queue->has_last_frame_id = 1;

    if (queue->ready >= 0 && queue->ready != index) {
        queue->slots[queue->ready].state = FRAME_SLOT_FREE;
        queue->dropped_old++;
    }
    slot->frame_id = frame_id;
    slot->ts_ms = ts_ms;
    slot->recv_ns = recv_ns;
    slot->jpeg_len = jpeg_len;
    slot->state = FRAME_SLOT_READY;
    queue->filling = -1;
    queue->ready = index;
    queue->received++;
    pthread_cond_signal(&queue->cond);
    pthread_mutex_unlock(&queue->mutex);
    return 0;
}

void frame_queue_abort_write(frame_queue_t *queue)
{
    if (queue == NULL) {
        return;
    }
    pthread_mutex_lock(&queue->mutex);
    if (queue->filling >= 0 &&
        queue->slots[queue->filling].state == FRAME_SLOT_FILLING) {
        queue->slots[queue->filling].state = FRAME_SLOT_FREE;
        queue->filling = -1;
    }
    pthread_mutex_unlock(&queue->mutex);
}

int frame_queue_take(frame_queue_t *queue, frame_slot_t **slot)
{
    if (queue == NULL || slot == NULL) {
        return 0;
    }

    pthread_mutex_lock(&queue->mutex);
    while (!queue->stop && queue->ready < 0) {
        pthread_cond_wait(&queue->cond, &queue->mutex);
    }
    if (queue->ready < 0) {
        pthread_mutex_unlock(&queue->mutex);
        return 0;
    }

    *slot = &queue->slots[queue->ready];
    (*slot)->state = FRAME_SLOT_INFLIGHT;
    queue->inflight = queue->ready;
    queue->ready = -1;
    pthread_mutex_unlock(&queue->mutex);
    return 1;
}

void frame_queue_release(frame_queue_t *queue)
{
    if (queue == NULL) {
        return;
    }
    pthread_mutex_lock(&queue->mutex);
    if (queue->inflight >= 0) {
        queue->slots[queue->inflight].state = FRAME_SLOT_FREE;
        queue->inflight = -1;
    }
    pthread_mutex_unlock(&queue->mutex);
}

void frame_queue_stop(frame_queue_t *queue)
{
    if (queue == NULL) {
        return;
    }
    pthread_mutex_lock(&queue->mutex);
    queue->stop = 1;
    pthread_cond_broadcast(&queue->cond);
    pthread_mutex_unlock(&queue->mutex);
}

void frame_queue_note_invalid_version(frame_queue_t *queue)
{
    pthread_mutex_lock(&queue->mutex);
    queue->received++;
    queue->invalid_version++;
    pthread_mutex_unlock(&queue->mutex);
}

void frame_queue_note_invalid_length(frame_queue_t *queue)
{
    pthread_mutex_lock(&queue->mutex);
    queue->received++;
    queue->invalid_length++;
    pthread_mutex_unlock(&queue->mutex);
}

void frame_queue_note_invalid_jpeg(frame_queue_t *queue)
{
    pthread_mutex_lock(&queue->mutex);
    queue->invalid_jpeg++;
    pthread_mutex_unlock(&queue->mutex);
}

void frame_queue_note_processed(frame_queue_t *queue)
{
    pthread_mutex_lock(&queue->mutex);
    queue->processed++;
    pthread_mutex_unlock(&queue->mutex);
}

void frame_queue_note_accepted(frame_queue_t *queue)
{
    pthread_mutex_lock(&queue->mutex);
    queue->accepted++;
    queue->active = 1;
    pthread_mutex_unlock(&queue->mutex);
}

void frame_queue_note_closed(frame_queue_t *queue)
{
    pthread_mutex_lock(&queue->mutex);
    queue->closed++;
    queue->active = 0;
    pthread_mutex_unlock(&queue->mutex);
}

void frame_queue_note_timeout(frame_queue_t *queue)
{
    pthread_mutex_lock(&queue->mutex);
    queue->timeouts++;
    queue->active = 0;
    pthread_mutex_unlock(&queue->mutex);
}

void frame_queue_get_stats(frame_queue_t *queue, frame_queue_stats_t *stats)
{
    if (queue == NULL || stats == NULL) {
        return;
    }
    memset(stats, 0, sizeof(*stats));
    pthread_mutex_lock(&queue->mutex);
    stats->received = queue->received;
    stats->processed = queue->processed;
    stats->dropped_old = queue->dropped_old;
    stats->invalid_version = queue->invalid_version;
    stats->invalid_length = queue->invalid_length;
    stats->invalid_jpeg = queue->invalid_jpeg;
    stats->frame_gap = queue->frame_gap;
    stats->accepted = queue->accepted;
    stats->closed = queue->closed;
    stats->timeouts = queue->timeouts;
    stats->active = queue->active;
    if (queue->slots[0].state != FRAME_SLOT_FREE) stats->in_flight++;
    if (queue->slots[1].state != FRAME_SLOT_FREE) stats->in_flight++;
    pthread_mutex_unlock(&queue->mutex);
}
