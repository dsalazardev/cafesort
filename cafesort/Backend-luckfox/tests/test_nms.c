#include "npu/yolo26_post.h"

#include <stdio.h>
#include <string.h>

static void set_box(yolo26_raw_detection_t *d, float cx, float cy,
                    float w, float h, float score, int cls)
{
    d->cx = cx;
    d->cy = cy;
    d->w = w;
    d->h = h;
    d->score = score;
    d->class_id = cls;
}

int test_nms(void)
{
    yolo26_raw_detection_t raw[64];
    yolo26_detection_t out[64];
    int n;

    memset(raw, 0, sizeof(raw));

    set_box(&raw[0], 100.0f, 100.0f, 20.0f, 20.0f, 0.90f, 0);
    set_box(&raw[1], 101.0f, 101.0f, 20.0f, 20.0f, 0.80f, 1);
    n = yolo26_nms(raw, 2, out, 64);
    if (n != 1 || out[0].class_id != 0) {
        fprintf(stderr, "test_nms: NMS class-agnostic fallo (n=%d)\n", n);
        return 1;
    }

    set_box(&raw[0], 100.0f, 100.0f, 20.0f, 20.0f, 0.90f, 0);
    set_box(&raw[1], 200.0f, 200.0f, 20.0f, 20.0f, 0.80f, 1);
    n = yolo26_nms(raw, 2, out, 64);
    if (n != 2) {
        fprintf(stderr, "test_nms: cajas separadas fallo (n=%d)\n", n);
        return 1;
    }

    n = yolo26_nms(raw, 0, out, 64);
    if (n != 0) {
        fprintf(stderr, "test_nms: cero entradas fallo (n=%d)\n", n);
        return 1;
    }

    for (int i = 0; i < 40; i++) {
        set_box(&raw[i], 10.0f + (float)i * 15.0f, 10.0f, 5.0f, 5.0f,
                0.90f - (float)i * 0.01f, i % 4);
    }
    n = yolo26_nms(raw, 40, out, YOLO26_MAX_DETECTIONS);
    if (n != YOLO26_MAX_DETECTIONS) {
        fprintf(stderr, "test_nms: limite de 32 fallo (n=%d)\n", n);
        return 1;
    }

    printf("test_nms: OK (class-agnostic, separadas, cero, limite 32)\n");
    return 0;
}
