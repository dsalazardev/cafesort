#include "core/frame_queue.h"
#include "net/frame_proto.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define WARMUP_FRAMES 100
#define TEST_FRAMES 1000
#define TEST_JPEG_BYTES 1024

typedef struct {
    frame_queue_t *queue;
    int start_id;
    int count;
} producer_args_t;

static void sleep_us(long usec)
{
    struct timespec ts;
    ts.tv_sec = usec / 1000000;
    ts.tv_nsec = (usec % 1000000) * 1000;
    nanosleep(&ts, NULL);
}

static size_t rss_kb(void)
{
    FILE *f = fopen("/proc/self/statm", "r");
    long total = 0;
    long resident = 0;
    long page_size = sysconf(_SC_PAGESIZE);

    if (f == NULL) {
        return 0;
    }
    if (fscanf(f, "%ld %ld", &total, &resident) != 2) {
        resident = 0;
    }
    fclose(f);
    return (size_t)(resident * page_size / 1024);
}

static void *producer_thread(void *arg)
{
    producer_args_t *args = (producer_args_t *)arg;
    uint8_t raw[4 + FRAME_POST_LENGTH + TEST_JPEG_BYTES];

    for (int i = 0; i < args->count; i++) {
        uint8_t *jpeg = NULL;
        size_t cap = 0;
        frame_parser_t parser;
        frame_view_t view;
        size_t used = 0;
        uint64_t id = (uint64_t)(args->start_id + i);

        frame_write_be32(raw, (uint32_t)(FRAME_POST_LENGTH + TEST_JPEG_BYTES));
        raw[4] = FRAME_VERSION;
        frame_write_be64(raw + 5, id);
        frame_write_be64(raw + 13, id * 100);
        memset(raw + 21, 0x66, TEST_JPEG_BYTES);

        if (frame_queue_begin_write(args->queue, &jpeg, &cap) != 0) {
            return NULL;
        }
        frame_parser_init(&parser, jpeg, cap);
        if (frame_parser_feed(&parser, raw, sizeof(raw), &used, &view) != FRAME_OK ||
            frame_queue_commit(args->queue, view.frame_id, view.ts_ms, 0,
                               view.jpeg_len) != 0) {
            frame_queue_abort_write(args->queue);
            return NULL;
        }
        sleep_us(1000);
    }
    return NULL;
}

static void *consumer_thread(void *arg)
{
    frame_queue_t *queue = (frame_queue_t *)arg;
    frame_slot_t *slot = NULL;

    while (frame_queue_take(queue, &slot)) {
        frame_queue_note_processed(queue);
        frame_queue_release(queue);
        sleep_us(100);
    }
    return NULL;
}

static int run_frames(frame_queue_t *queue, int start_id, int count)
{
    producer_args_t args;
    pthread_t producer;
    pthread_t consumer;

    args.queue = queue;
    args.start_id = start_id;
    args.count = count;

    if (pthread_create(&consumer, NULL, consumer_thread, queue) != 0) {
        return -1;
    }
    if (pthread_create(&producer, NULL, producer_thread, &args) != 0) {
        frame_queue_stop(queue);
        pthread_join(consumer, NULL);
        return -1;
    }
    pthread_join(producer, NULL);

    for (int i = 0; i < 5000; i++) {
        frame_queue_stats_t s;
        frame_queue_get_stats(queue, &s);
        if (s.processed >= (uint64_t)(start_id + count - 1)) {
            break;
        }
        sleep_us(1000);
    }
    frame_queue_stop(queue);
    pthread_join(consumer, NULL);
    return 0;
}

int main(void)
{
    frame_queue_t queue;
    frame_queue_stats_t stats;
    size_t rss_before;
    size_t rss_after;

    if (frame_queue_init(&queue) != 0) {
        fprintf(stderr, "test_integration: init fallo\n");
        return 1;
    }
    rss_before = rss_kb();
    if (run_frames(&queue, 1, WARMUP_FRAMES + TEST_FRAMES) != 0) {
        fprintf(stderr, "test_integration: 1100 frames fallo\n");
        return 1;
    }
    rss_after = rss_kb();
    frame_queue_get_stats(&queue, &stats);

    if (stats.received != WARMUP_FRAMES + TEST_FRAMES ||
        stats.processed != WARMUP_FRAMES + TEST_FRAMES ||
        stats.dropped_old != 0 || stats.in_flight != 0 ||
        stats.frame_gap != 0) {
        fprintf(stderr,
                "test_integration: contadores r=%llu p=%llu d=%llu f=%llu g=%llu\n",
                (unsigned long long)stats.received,
                (unsigned long long)stats.processed,
                (unsigned long long)stats.dropped_old,
                (unsigned long long)stats.in_flight,
                (unsigned long long)stats.frame_gap);
        return 1;
    }
    if (rss_before == 0 || rss_after == 0 || rss_after > rss_before + 1024) {
        fprintf(stderr, "test_integration: RSS before=%zu KB after=%zu KB\n",
                rss_before, rss_after);
        return 1;
    }

    frame_queue_destroy(&queue);
    printf("test_integration: OK (%d+%d frames, RSS %zu -> %zu KB)\n",
           WARMUP_FRAMES, TEST_FRAMES, rss_before, rss_after);
    return 0;
}
