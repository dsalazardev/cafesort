#include "core/frame_queue.h"

#include <stdio.h>
#include <string.h>

static int commit_dummy(frame_queue_t *q, uint64_t id, size_t len)
{
    uint8_t *jpeg = NULL;
    size_t cap = 0;

    if (frame_queue_begin_write(q, &jpeg, &cap) != 0 || cap < len) {
        return -1;
    }
    memset(jpeg, 0x33, len);
    return frame_queue_commit(q, id, id * 10, 1000 + id, len);
}

static int frames_ok(const frame_queue_stats_t *s)
{
    return s->received == s->processed + s->dropped_old +
                          s->invalid_version + s->invalid_length +
                          s->invalid_jpeg + s->in_flight;
}

static int connections_ok(const frame_queue_stats_t *s)
{
    return s->accepted == s->closed + s->timeouts + s->active;
}

static int slow_consumer_case(void)
{
    static frame_queue_t q;
    frame_slot_t *slot = NULL;
    frame_queue_stats_t s;

    if (frame_queue_init(&q) != 0) {
        return 1;
    }
    if (commit_dummy(&q, 1, 16) != 0 || !frame_queue_take(&q, &slot) ||
        commit_dummy(&q, 2, 16) != 0 || commit_dummy(&q, 3, 16) != 0 ||
        commit_dummy(&q, 4, 16) != 0 || commit_dummy(&q, 5, 16) != 0) {
        return 1;
    }
    frame_queue_note_processed(&q);
    frame_queue_release(&q);
    if (!frame_queue_take(&q, &slot)) {
        return 1;
    }
    frame_queue_note_processed(&q);
    frame_queue_release(&q);
    for (uint64_t id = 6; id <= 10; id++) {
        if (commit_dummy(&q, id, 16) != 0 ||
            !frame_queue_take(&q, &slot)) {
            return 1;
        }
        frame_queue_note_processed(&q);
        frame_queue_release(&q);
    }
    frame_queue_get_stats(&q, &s);
    if (s.received != 10 || s.processed + s.dropped_old != s.received ||
        s.dropped_old != 3 || s.frame_gap != 0) {
        fprintf(stderr,
                "test_queue: caso lento r=%llu p=%llu d=%llu g=%llu\n",
                (unsigned long long)s.received,
                (unsigned long long)s.processed,
                (unsigned long long)s.dropped_old,
                (unsigned long long)s.frame_gap);
        return 1;
    }
    frame_queue_destroy(&q);
    return 0;
}

int test_queue(void)
{
    static frame_queue_t q;
    frame_slot_t *slot = NULL;
    frame_queue_stats_t s;

    if (frame_queue_init(&q) != 0) {
        fprintf(stderr, "test_queue: init fallo\n");
        return 1;
    }

    if (commit_dummy(&q, 1, 16) != 0 || !frame_queue_take(&q, &slot)) {
        fprintf(stderr, "test_queue: primer frame fallo\n");
        return 1;
    }
    frame_queue_note_processed(&q);
    frame_queue_release(&q);

    if (commit_dummy(&q, 2, 16) != 0 || commit_dummy(&q, 3, 16) != 0) {
        fprintf(stderr, "test_queue: drop-oldest fallo al encolar\n");
        return 1;
    }
    frame_queue_get_stats(&q, &s);
    if (s.received != 3 || s.dropped_old != 1 || s.processed != 1 ||
        s.in_flight != 1 || !frames_ok(&s)) {
        fprintf(stderr, "test_queue: drop-oldest incorrecto\n");
        return 1;
    }
    if (!frame_queue_take(&q, &slot)) {
        fprintf(stderr, "test_queue: no pude tomar el frame pendiente\n");
        return 1;
    }
    frame_queue_note_processed(&q);
    frame_queue_release(&q);

    if (commit_dummy(&q, 4, 16) != 0 || !frame_queue_take(&q, &slot)) {
        fprintf(stderr, "test_queue: frame invalido fallo\n");
        return 1;
    }
    frame_queue_note_invalid_jpeg(&q);
    frame_queue_release(&q);

    frame_queue_note_invalid_version(&q);
    frame_queue_note_invalid_length(&q);
    frame_queue_get_stats(&q, &s);
    if (s.received != 6 || s.invalid_version != 1 ||
        s.invalid_length != 1 || s.invalid_jpeg != 1 || !frames_ok(&s)) {
        fprintf(stderr, "test_queue: cuadratura de invalidos fallo\n");
        return 1;
    }

    if (commit_dummy(&q, 7, 16) != 0 || !frame_queue_take(&q, &slot) ||
        commit_dummy(&q, 9, 16) != 0) {
        fprintf(stderr, "test_queue: frames con gap fallo\n");
        return 1;
    }
    frame_queue_stop(&q);
    frame_queue_get_stats(&q, &s);
    if (s.received != 8 || s.in_flight != 2 || s.frame_gap != 2 ||
        !frames_ok(&s)) {
        fprintf(stderr, "test_queue: stop con vuelo/pendiente incorrecto\n");
        return 1;
    }

    frame_queue_note_processed(&q);
    frame_queue_release(&q);
    if (!frame_queue_take(&q, &slot)) {
        fprintf(stderr, "test_queue: no pude drenar el pendiente\n");
        return 1;
    }
    frame_queue_note_processed(&q);
    frame_queue_release(&q);
    frame_queue_get_stats(&q, &s);
    if (s.received != 8 || s.processed != 4 || s.in_flight != 0 ||
        !frames_ok(&s)) {
        fprintf(stderr, "test_queue: cuadratura final fallo\n");
        return 1;
    }

    frame_queue_note_accepted(&q);
    frame_queue_note_closed(&q);
    frame_queue_get_stats(&q, &s);
    if (!connections_ok(&s) || s.accepted != 1 || s.closed != 1) {
        fprintf(stderr, "test_queue: cuadratura de conexion fallo\n");
        return 1;
    }
    frame_queue_note_accepted(&q);
    frame_queue_note_timeout(&q);
    frame_queue_get_stats(&q, &s);
    if (!connections_ok(&s) || s.accepted != 2 || s.timeouts != 1) {
        fprintf(stderr, "test_queue: cuadratura de timeout fallo\n");
        return 1;
    }

    frame_queue_destroy(&q);
    if (slow_consumer_case() != 0) {
        fprintf(stderr, "test_queue: caso de consumidor lento fallo\n");
        return 1;
    }
    printf("test_queue: OK (drop-oldest, lento, gap, stop, cuadraturas)\n");
    return 0;
}
