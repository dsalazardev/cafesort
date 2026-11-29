#include "npu/yolo26_post.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define S80 6400
#define S40 1600
#define S20 400

static float b80[4 * S80];
static float c80[4 * S80];
static float b40[4 * S40];
static float c40[4 * S40];
static float b20[4 * S20];
static float c20[4 * S20];
static yolo26_raw_detection_t all[YOLO26_ANCHORS];

static int closef(float a, float b)
{
    return fabsf(a - b) <= 1e-4f;
}

static int read_expected(const char *path, float expected[8])
{
    char buf[4096];
    FILE *f;
    char *p;
    size_t n;

    if (path == NULL) {
        return -1;
    }
    f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "test_postprocess: no pude abrir %s\n", path);
        return -1;
    }
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';

    p = strstr(buf, "\"expected\"");
    if (p == NULL) {
        return -1;
    }
    p = strchr(p, '[');
    if (p == NULL) {
        return -1;
    }
    p++;
    for (int i = 0; i < 8; i++) {
        char *end = NULL;
        expected[i] = strtof(p, &end);
        if (end == p) {
            return -1;
        }
        p = end;
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ',') {
            p++;
        }
    }
    return 0;
}

int test_postprocess(const char *reference_path)
{
    const float *heads[6] = { b80, c80, b40, c40, b20, c20 };
    yolo26_raw_detection_t raw[8];
    yolo26_detection_t det[8];
    float expected[8];
    int raw_count;
    int det_count;

    memset(b80, 0, sizeof(b80));
    memset(c80, 0, sizeof(c80));
    memset(b40, 0, sizeof(b40));
    memset(c40, 0, sizeof(c40));
    memset(b20, 0, sizeof(b20));
    memset(c20, 0, sizeof(c20));

    b80[0 * S80 + 0] = 1.0f;
    b80[1 * S80 + 0] = 2.0f;
    b80[2 * S80 + 0] = 3.0f;
    b80[3 * S80 + 0] = 4.0f;

    raw_count = yolo26_decode(heads, raw, 8);
    if (raw_count != 1) {
        fprintf(stderr, "test_postprocess: esperaba 1 raw, obtuve %d\n", raw_count);
        return 1;
    }

    if (yolo26_decode_all(heads, all, YOLO26_ANCHORS) != YOLO26_ANCHORS) {
        fprintf(stderr, "test_postprocess: decode_all no devolvio 8400 anclas\n");
        return 1;
    }
    if (!closef(all[0].cx, 12.0f) || !closef(all[0].cy, 12.0f) ||
        !closef(all[0].w, 32.0f) || !closef(all[0].h, 48.0f) ||
        !closef(all[0].score, 0.5f) || all[0].class_id != 0) {
        fprintf(stderr, "test_postprocess: decode_all ancla 0 incorrecta\n");
        return 1;
    }
    if (!closef(raw[0].cx, 12.0f) || !closef(raw[0].cy, 12.0f) ||
        !closef(raw[0].w, 32.0f) || !closef(raw[0].h, 48.0f) ||
        !closef(raw[0].score, 0.5f) || raw[0].class_id != 0) {
        fprintf(stderr, "test_postprocess: vector sintetico incorrecto: "
                        "cx=%.4f cy=%.4f w=%.4f h=%.4f score=%.4f class=%d\n",
                raw[0].cx, raw[0].cy, raw[0].w, raw[0].h,
                raw[0].score, raw[0].class_id);
        return 1;
    }

    if (reference_path != NULL) {
        if (read_expected(reference_path, expected) != 0) {
            fprintf(stderr, "test_postprocess: referencia invalida\n");
            return 1;
        }
        if (!closef(expected[0], raw[0].cx) || !closef(expected[1], raw[0].cy) ||
            !closef(expected[2], raw[0].w) || !closef(expected[3], raw[0].h)) {
            fprintf(stderr, "test_postprocess: C no coincide con tail_ref.json\n");
            return 1;
        }
        for (int i = 4; i < 8; i++) {
            if (!closef(expected[i], 0.5f)) {
                fprintf(stderr, "test_postprocess: score de referencia inesperado\n");
                return 1;
            }
        }
    }

    det_count = yolo26_post(heads, det, 8);
    if (det_count != 1) {
        fprintf(stderr, "test_postprocess: NMS esperaba 1, obtuve %d\n", det_count);
        return 1;
    }
    if (!closef(det[0].x1, 0.0f) || !closef(det[0].y1, 0.0f) ||
        !closef(det[0].x2, 28.0f) || !closef(det[0].y2, 36.0f)) {
        fprintf(stderr, "test_postprocess: caja final inesperada: %.2f %.2f %.2f %.2f\n",
                det[0].x1, det[0].y1, det[0].x2, det[0].y2);
        return 1;
    }

    printf("test_postprocess: OK (raw 12,12,32,48; final 0,0,28,36)\n");
    return 0;
}
