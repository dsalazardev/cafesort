#ifndef CAFESORT_FRAME_QUEUE_H
#define CAFESORT_FRAME_QUEUE_H

#include "net/frame_proto.h"

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    FRAME_SLOT_FREE = 0,
    FRAME_SLOT_FILLING,
    FRAME_SLOT_READY,
    FRAME_SLOT_INFLIGHT
} frame_slot_state_t;

typedef struct {
    uint8_t jpeg[FRAME_JPEG_MAX];
    size_t jpeg_len;
    uint64_t frame_id;
    uint64_t ts_ms;
    uint64_t recv_ns;
    frame_slot_state_t state;
} frame_slot_t;

typedef struct {
    frame_slot_t slots[2];
    int ready;
    int filling;
    int inflight;

    uint64_t received;
    uint64_t processed;
    uint64_t dropped_old;
    uint64_t invalid_version;
    uint64_t invalid_length;
    uint64_t invalid_jpeg;
    uint64_t frame_gap;

    uint64_t accepted;
    uint64_t closed;
    uint64_t timeouts;
    uint64_t active;

    uint64_t last_frame_id;
    int has_last_frame_id;
    int stop;

    pthread_mutex_t mutex;
    pthread_cond_t cond;
} frame_queue_t;

typedef struct {
    uint64_t received;
    uint64_t processed;
    uint64_t dropped_old;
    uint64_t invalid_version;
    uint64_t invalid_length;
    uint64_t invalid_jpeg;
    uint64_t frame_gap;
    uint64_t in_flight;
    uint64_t accepted;
    uint64_t closed;
    uint64_t timeouts;
    uint64_t active;
} frame_queue_stats_t;

int frame_queue_init(frame_queue_t *queue);
void frame_queue_destroy(frame_queue_t *queue);

int frame_queue_begin_write(frame_queue_t *queue, uint8_t **jpeg, size_t *cap);
int frame_queue_commit(frame_queue_t *queue, uint64_t frame_id, uint64_t ts_ms,
                       uint64_t recv_ns, size_t jpeg_len);
void frame_queue_abort_write(frame_queue_t *queue);
int frame_queue_take(frame_queue_t *queue, frame_slot_t **slot);
void frame_queue_release(frame_queue_t *queue);
void frame_queue_stop(frame_queue_t *queue);

void frame_queue_note_invalid_version(frame_queue_t *queue);
void frame_queue_note_invalid_length(frame_queue_t *queue);
void frame_queue_note_invalid_jpeg(frame_queue_t *queue);
void frame_queue_note_processed(frame_queue_t *queue);
void frame_queue_note_accepted(frame_queue_t *queue);
void frame_queue_note_closed(frame_queue_t *queue);
void frame_queue_note_timeout(frame_queue_t *queue);
void frame_queue_get_stats(frame_queue_t *queue, frame_queue_stats_t *stats);

#endif
