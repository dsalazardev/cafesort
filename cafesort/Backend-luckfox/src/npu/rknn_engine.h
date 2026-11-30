#ifndef CAFESORT_RKNN_ENGINE_H
#define CAFESORT_RKNN_ENGINE_H

#include "npu/yolo26_post.h"
#include <stdint.h>

typedef struct rknn_engine rknn_engine_t;

int rknn_engine_open(rknn_engine_t **engine, const char *model_path);
int rknn_engine_set_dump_dir(rknn_engine_t *engine, const char *dir);
int rknn_engine_run(rknn_engine_t *engine, const uint8_t *rgb, int width, int height,
                    yolo26_detection_t *out, int max_out);
int rknn_engine_run_timed(rknn_engine_t *engine, const uint8_t *rgb,
                          int width, int height,
                          yolo26_detection_t *out, int max_out,
                          uint64_t *infer_ns, uint64_t *post_ns);
/* Cierra el engine y libera la memoria RKNN (1 entrada + 6 salidas) y el
 * contexto. Debe llamarse UNA sola vez por open exitoso; no es idempotente y
 * el puntero queda inválido tras la llamada. */
void rknn_engine_close(rknn_engine_t *engine);

#endif
