#include "core/serve.h"

#include "core/frame_queue.h"
#include "core/latest.h"
#include "net/tcp_server.h"
#include "npu/jpeg_decode.h"
#include "npu/rknn_engine.h"
#include "npu/yolo26_post.h"
#include "util/buffers.h"
#include "util/log.h"
#include "util/time_util.h"

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    frame_queue_t queue;
    tcp_server_t server;
    rknn_engine_t *engine;
    uint8_t rgb[CAFESORT_RGB_BYTES];
    yolo26_detection_t detections[CAFESORT_MAX_DETECTIONS];
    int max_frames;
    int json;
    cafesort_latest_t *latest;
} serve_ctx_t;

static volatile sig_atomic_t g_stop;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void install_signals(void)
{
    struct sigaction sa;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
}

static int create_worker(pthread_t *thread, void *(*fn)(void *), void *arg,
                         size_t stack_size, int priority)
{
    pthread_attr_t attr;
    struct sched_param param;
    int rc;

    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, stack_size);
    memset(&param, 0, sizeof(param));
    param.sched_priority = priority;
    if (pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED) == 0 &&
        pthread_attr_setschedpolicy(&attr, SCHED_FIFO) == 0 &&
        pthread_attr_setschedparam(&attr, &param) == 0) {
        rc = pthread_create(thread, &attr, fn, arg);
        if (rc == 0) {
            pthread_attr_destroy(&attr);
            return 0;
        }
        log_error("serve: SCHED_FIFO no disponible (%s); usando SCHED_OTHER",
                  strerror(rc));
    }
    pthread_attr_destroy(&attr);

    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, stack_size);
    rc = pthread_create(thread, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    return rc;
}

static void *rx_thread(void *arg)
{
    serve_ctx_t *ctx = (serve_ctx_t *)arg;

    while (!g_stop) {
        int client = -1;
        tcp_reader_t reader;
        int rc = tcp_server_accept(&ctx->server, &client, &g_stop);
        if (rc == -2) {
            break;
        }
        if (rc != 0 || client < 0) {
            log_error("serve: accept fallo");
            break;
        }
        frame_queue_note_accepted(&ctx->queue);
        tcp_reader_init(&reader, client);

        while (!g_stop) {
            uint8_t *jpeg = NULL;
            size_t cap = 0;
            frame_parser_t parser;
            frame_view_t view;
            frame_result_t result;

            if (frame_queue_begin_write(&ctx->queue, &jpeg, &cap) != 0) {
                break;
            }
            frame_parser_init(&parser, jpeg, cap);
            result = tcp_reader_read_frame(&reader, &parser, &view, &g_stop);

            if (result == FRAME_OK) {
                if (frame_queue_commit(&ctx->queue, view.frame_id,
                                       view.ts_ms, cafesort_now_ns(),
                                       view.jpeg_len) != 0) {
                    frame_queue_abort_write(&ctx->queue);
                    log_error("serve: commit de frame fallo");
                    break;
                }
            } else if (result == FRAME_ERR_VERSION) {
                frame_queue_abort_write(&ctx->queue);
                frame_queue_note_invalid_version(&ctx->queue);
            } else if (result == FRAME_ERR_LENGTH ||
                       result == FRAME_ERR_CAPACITY) {
                frame_queue_abort_write(&ctx->queue);
                frame_queue_note_invalid_length(&ctx->queue);
                break;
            } else if (result == FRAME_ERR_TIMEOUT) {
                frame_queue_abort_write(&ctx->queue);
                frame_queue_note_timeout(&ctx->queue);
                break;
            } else if (result == FRAME_ERR_EOF || result == FRAME_ERR_IO) {
                frame_queue_abort_write(&ctx->queue);
                frame_queue_note_closed(&ctx->queue);
                break;
            } else if (result == FRAME_ERR_STOP) {
                frame_queue_abort_write(&ctx->queue);
                break;
            } else {
                frame_queue_abort_write(&ctx->queue);
                frame_queue_note_closed(&ctx->queue);
                break;
            }
        }
        tcp_server_close_client(client);
    }

    frame_queue_stop(&ctx->queue);
    return NULL;
}

static void print_frame(const serve_ctx_t *ctx, const frame_slot_t *slot,
                        int detections, uint64_t decode_ns, uint64_t infer_ns,
                        uint64_t post_ns, uint64_t total_ns)
{
    if (ctx->json) {
        printf("{\"frame_id\":%llu,\"ts_ms\":%llu,\"detections\":%d,"
               "\"decode_ns\":%llu,\"infer_ns\":%llu,\"post_ns\":%llu,"
               "\"total_ns\":%llu}\n",
               (unsigned long long)slot->frame_id,
               (unsigned long long)slot->ts_ms, detections,
               (unsigned long long)decode_ns,
               (unsigned long long)infer_ns,
               (unsigned long long)post_ns,
               (unsigned long long)total_ns);
    } else {
        printf("frame_id=%llu ts_ms=%llu detections=%d decode_ns=%llu "
               "infer_ns=%llu post_ns=%llu total_ns=%llu\n",
               (unsigned long long)slot->frame_id,
               (unsigned long long)slot->ts_ms, detections,
               (unsigned long long)decode_ns,
               (unsigned long long)infer_ns,
               (unsigned long long)post_ns,
               (unsigned long long)total_ns);
    }
    fflush(stdout);
}

static void *inference_thread(void *arg)
{
    serve_ctx_t *ctx = (serve_ctx_t *)arg;
    uint64_t processed = 0;

    while (!g_stop) {
        frame_slot_t *slot = NULL;
        uint64_t decode_start;
        uint64_t decode_done;
        uint64_t infer_ns = 0;
        uint64_t post_ns = 0;
        uint64_t finished;
        int detections;

        if (!frame_queue_take(&ctx->queue, &slot)) {
            break;
        }

        decode_start = cafesort_now_ns();
        if (jpeg_decode_rgb(slot->jpeg, slot->jpeg_len,
                            ctx->rgb, sizeof(ctx->rgb)) != 0) {
            frame_queue_note_invalid_jpeg(&ctx->queue);
            frame_queue_release(&ctx->queue);
            continue;
        }
        decode_done = cafesort_now_ns();

        detections = rknn_engine_run_timed(ctx->engine, ctx->rgb,
                                           CAFESORT_INPUT_W, CAFESORT_INPUT_H,
                                           ctx->detections,
                                           CAFESORT_MAX_DETECTIONS,
                                           &infer_ns, &post_ns);
        if (detections < 0) {
            log_error("serve: inferencia fallo");
            frame_queue_release(&ctx->queue);
            g_stop = 1;
            frame_queue_stop(&ctx->queue);
            break;
        }

        finished = cafesort_now_ns();
        if (ctx->latest != NULL) {
            cafesort_latest_meta_t meta;
            frame_queue_stats_t qstats;
            cafesort_latest_stats_t lstats;

            memset(&meta, 0, sizeof(meta));
            meta.class_id = -1;
            meta.decode_ms = (float)((double)(decode_done - decode_start) / 1e6);
            meta.infer_ms = (float)((double)infer_ns / 1e6);
            meta.post_ms = (float)((double)post_ns / 1e6);
            meta.total_ms = (float)((double)(finished - slot->recv_ns) / 1e6);
            if (detections > 0) {
                int best = 0;
                for (int i = 1; i < detections; i++) {
                    if (ctx->detections[i].score > ctx->detections[best].score) {
                        best = i;
                    }
                }
                meta.class_id = ctx->detections[best].class_id;
                meta.bbox[0] = ctx->detections[best].x1;
                meta.bbox[1] = ctx->detections[best].y1;
                meta.bbox[2] = ctx->detections[best].x2;
                meta.bbox[3] = ctx->detections[best].y2;
                cafesort_latest_set_ex(
                    ctx->latest, slot->frame_id, slot->recv_ns,
                    yolo26_class_names[ctx->detections[best].class_id],
                    ctx->detections[best].score, 1, &meta);
            } else {
                cafesort_latest_set_ex(ctx->latest, slot->frame_id,
                                       slot->recv_ns, NULL, 0.0f, 0, &meta);
            }
            frame_queue_get_stats(&ctx->queue, &qstats);
            lstats.received = qstats.received;
            lstats.processed = qstats.processed + 1; /* este frame */
            lstats.dropped_old = qstats.dropped_old;
            lstats.invalid = qstats.invalid_version + qstats.invalid_length +
                             qstats.invalid_jpeg;
            cafesort_latest_set_stats(ctx->latest, &lstats);
        }
        print_frame(ctx, slot, detections, decode_done - decode_start,
                    infer_ns, post_ns, finished - slot->recv_ns);
        frame_queue_note_processed(&ctx->queue);
        frame_queue_release(&ctx->queue);
        processed++;

        if (ctx->max_frames > 0 && processed >= (uint64_t)ctx->max_frames) {
            g_stop = 1;
            frame_queue_stop(&ctx->queue);
            break;
        }
    }

    return NULL;
}

static int counters_ok(const frame_queue_stats_t *s)
{
    const uint64_t frame_sum = s->processed + s->dropped_old +
                               s->invalid_version + s->invalid_length +
                               s->invalid_jpeg + s->in_flight;
    const uint64_t conn_sum = s->closed + s->timeouts + s->active;

    return s->received == frame_sum && s->accepted == conn_sum;
}

static void print_summary(const frame_queue_stats_t *s, int json)
{
    if (json) {
        printf("{\"summary\":{\"received\":%llu,\"processed\":%llu,"
               "\"dropped_old\":%llu,\"invalid_version\":%llu,"
               "\"invalid_length\":%llu,\"invalid_jpeg\":%llu,"
               "\"frame_gap\":%llu,\"in_flight\":%llu,\"accepted\":%llu,"
               "\"closed\":%llu,\"timeouts\":%llu,\"active\":%llu,"
               "\"counters_ok\":%s}}\n",
               (unsigned long long)s->received,
               (unsigned long long)s->processed,
               (unsigned long long)s->dropped_old,
               (unsigned long long)s->invalid_version,
               (unsigned long long)s->invalid_length,
               (unsigned long long)s->invalid_jpeg,
               (unsigned long long)s->frame_gap,
               (unsigned long long)s->in_flight,
               (unsigned long long)s->accepted,
               (unsigned long long)s->closed,
               (unsigned long long)s->timeouts,
               (unsigned long long)s->active,
               counters_ok(s) ? "true" : "false");
    } else {
        printf("summary received=%llu processed=%llu dropped_old=%llu "
               "invalid_version=%llu invalid_length=%llu invalid_jpeg=%llu "
               "frame_gap=%llu in_flight=%llu accepted=%llu closed=%llu "
               "timeouts=%llu active=%llu counters_ok=%s\n",
               (unsigned long long)s->received,
               (unsigned long long)s->processed,
               (unsigned long long)s->dropped_old,
               (unsigned long long)s->invalid_version,
               (unsigned long long)s->invalid_length,
               (unsigned long long)s->invalid_jpeg,
               (unsigned long long)s->frame_gap,
               (unsigned long long)s->in_flight,
               (unsigned long long)s->accepted,
               (unsigned long long)s->closed,
               (unsigned long long)s->timeouts,
               (unsigned long long)s->active,
               counters_ok(s) ? "true" : "false");
    }
    fflush(stdout);
}

int cafesort_serve_with_latest(const char *model_path, uint16_t port,
                               int max_frames, const char *dump_dir, int json,
                               cafesort_latest_t *latest)
{
    serve_ctx_t *ctx;
    pthread_t rx;
    pthread_t inference;
    frame_queue_stats_t stats;
    int rc = 1;

    if (model_path == NULL || port == 0) {
        return 1;
    }

    ctx = calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        log_error("serve: sin memoria para el contexto");
        return 1;
    }
    ctx->max_frames = max_frames;
    ctx->json = json;
    ctx->latest = latest;
    g_stop = 0;

    if (frame_queue_init(&ctx->queue) != 0) {
        log_error("serve: no pude inicializar la cola");
        free(ctx);
        return 1;
    }
    if (rknn_engine_open(&ctx->engine, model_path) != 0) {
        frame_queue_destroy(&ctx->queue);
        free(ctx);
        return 1;
    }
    if (dump_dir != NULL &&
        rknn_engine_set_dump_dir(ctx->engine, dump_dir) != 0) {
        rknn_engine_close(ctx->engine);
        frame_queue_destroy(&ctx->queue);
        free(ctx);
        return 1;
    }
    if (tcp_server_open(&ctx->server, port) != 0) {
        log_error("serve: no pude abrir TCP %u", (unsigned)port);
        rknn_engine_close(ctx->engine);
        frame_queue_destroy(&ctx->queue);
        free(ctx);
        return 1;
    }

    install_signals();
    log_info("serve: escuchando TCP %u", (unsigned)tcp_server_port(&ctx->server));

    {
        int inference_ok = create_worker(&inference, inference_thread, ctx,
                                         256u * 1024u, 20);
        int rx_ok = inference_ok == 0 ?
            create_worker(&rx, rx_thread, ctx, 64u * 1024u, 10) : -1;
        if (rx_ok != 0 || inference_ok != 0) {
            log_error("serve: no pude crear los hilos");
            g_stop = 1;
            frame_queue_stop(&ctx->queue);
            if (inference_ok == 0) {
                pthread_join(inference, NULL);
            }
            if (rx_ok == 0) {
                pthread_join(rx, NULL);
            }
            tcp_server_close(&ctx->server);
            frame_queue_destroy(&ctx->queue);
            rknn_engine_close(ctx->engine);
            free(ctx);
            return 1;
        }
    }

    pthread_join(rx, NULL);
    pthread_join(inference, NULL);
    tcp_server_close(&ctx->server);
    frame_queue_get_stats(&ctx->queue, &stats);
    print_summary(&stats, json);
    if (counters_ok(&stats)) {
        rc = 0;
    } else {
        log_error("serve: contadores inconsistentes");
    }

    frame_queue_destroy(&ctx->queue);
    rknn_engine_close(ctx->engine);
    free(ctx);
    return rc;
}

int cafesort_serve(const char *model_path, uint16_t port, int max_frames,
                   const char *dump_dir, int json)
{
    return cafesort_serve_with_latest(model_path, port, max_frames, dump_dir,
                                       json, NULL);
}
