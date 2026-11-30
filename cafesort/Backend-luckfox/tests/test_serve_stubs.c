#include "npu/rknn_engine.h"

#include <stddef.h>
#include <stdlib.h>

unsigned test_create_mem_calls;
unsigned test_set_io_mem_calls;
unsigned test_run_calls;
unsigned test_close_calls;
unsigned test_malloc_calls;

void *__real_malloc(size_t size);

void *__wrap_malloc(size_t size)
{
    test_malloc_calls++;
    return __real_malloc(size);
}

int rknn_engine_open(rknn_engine_t **engine, const char *model_path)
{
    (void)model_path;
    test_create_mem_calls = 1;
    test_set_io_mem_calls = 6;
    *engine = (rknn_engine_t *)(void *)1;
    return 0;
}

int rknn_engine_set_dump_dir(rknn_engine_t *engine, const char *dir)
{
    (void)engine; (void)dir;
    return 0;
}

int rknn_engine_run(rknn_engine_t *engine, const uint8_t *rgb, int width, int height,
                    yolo26_detection_t *out, int max_out)
{
    (void)engine; (void)rgb; (void)width; (void)height; (void)out; (void)max_out;
    return 0;
}

int rknn_engine_run_timed(rknn_engine_t *engine, const uint8_t *rgb,
                          int width, int height,
                          yolo26_detection_t *out, int max_out,
                          uint64_t *infer_ns, uint64_t *post_ns)
{
    (void)engine; (void)rgb; (void)width; (void)height; (void)max_out;
    test_run_calls++;
    if (infer_ns != NULL) *infer_ns = 10;
    if (post_ns != NULL) *post_ns = 20;
    if (out != NULL) {
        out[0].x1 = 1.0f;
        out[0].y1 = 2.0f;
        out[0].x2 = 3.0f;
        out[0].y2 = 4.0f;
        out[0].score = 0.9f;
        out[0].class_id = 0;
    }
    return 1;
}

void rknn_engine_close(rknn_engine_t *engine)
{
    (void)engine;
    test_close_calls++;
}
