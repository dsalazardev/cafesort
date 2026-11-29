#include "npu/yolo26_post.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

const char *const yolo26_class_names[YOLO26_CLASSES] = {
    "maduro", "pinton", "verde", "negro"
};

static float sigmoidf_local(float x)
{
    return 1.0f / (1.0f + expf(-x));
}

static void decode_anchor(const float *box, const float *cls, int hw,
                          int i, int x, int y, int stride,
                          yolo26_raw_detection_t *d)
{
    const float a0 = box[0 * hw + i];
    const float a1 = box[1 * hw + i];
    const float b0 = box[2 * hw + i];
    const float b1 = box[3 * hw + i];
    const float gx = (float)x + 0.5f;
    const float gy = (float)y + 0.5f;
    const float cx = gx + 0.5f * (b0 - a0);
    const float cy = gy + 0.5f * (b1 - a1);
    const float w = a0 + b0;
    const float hgt = a1 + b1;
    float best = 0.0f;
    int best_class = 0;

    for (int c = 0; c < YOLO26_CLASSES; c++) {
        const float score = sigmoidf_local(cls[c * hw + i]);
        if (score > best) {
            best = score;
            best_class = c;
        }
    }

    d->cx = cx * (float)stride;
    d->cy = cy * (float)stride;
    d->w = w * (float)stride;
    d->h = hgt * (float)stride;
    d->score = best;
    d->class_id = best_class;
}

static int decode_impl(const float *heads[6], yolo26_raw_detection_t *out,
                       int max_out, int filtered)
{
    static const int sizes[3] = {80, 40, 20};
    static const int strides[3] = {8, 16, 32};
    int count = 0;

    if (heads == NULL || out == NULL || max_out <= 0) {
        return 0;
    }

    for (int scale = 0; scale < 3; scale++) {
        const int h = sizes[scale];
        const int stride = strides[scale];
        const float *box = heads[scale * 2];
        const float *cls = heads[scale * 2 + 1];
        const int hw = h * h;

        if (box == NULL || cls == NULL) {
            continue;
        }

        for (int y = 0; y < h; y++) {
            for (int x = 0; x < h; x++) {
                const int i = y * h + x;
                yolo26_raw_detection_t d;
                decode_anchor(box, cls, hw, i, x, y, stride, &d);

                if (filtered &&
                    (!isfinite(d.cx) || !isfinite(d.cy) ||
                     !isfinite(d.w) || !isfinite(d.h) ||
                     d.w <= 0.0f || d.h <= 0.0f ||
                     d.score < YOLO26_CONF_THRESHOLD)) {
                    continue;
                }

                if (count < max_out) {
                    out[count] = d;
                }
                count++;

                if (count >= max_out) {
                    return count;
                }
            }
        }
    }

    return count;
}

int yolo26_decode(const float *heads[6], yolo26_raw_detection_t *out, int max_out)
{
    return decode_impl(heads, out, max_out, 1);
}

int yolo26_decode_all(const float *heads[6], yolo26_raw_detection_t *out, int max_out)
{
    return decode_impl(heads, out, max_out, 0);
}

static float clampf_local(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float iou_xyxy(const yolo26_detection_t *a, const yolo26_detection_t *b)
{
    const float ix1 = a->x1 > b->x1 ? a->x1 : b->x1;
    const float iy1 = a->y1 > b->y1 ? a->y1 : b->y1;
    const float ix2 = a->x2 < b->x2 ? a->x2 : b->x2;
    const float iy2 = a->y2 < b->y2 ? a->y2 : b->y2;
    const float iw = ix2 - ix1;
    const float ih = iy2 - iy1;

    if (iw <= 0.0f || ih <= 0.0f) {
        return 0.0f;
    }

    const float inter = iw * ih;
    const float area_a = (a->x2 - a->x1) * (a->y2 - a->y1);
    const float area_b = (b->x2 - b->x1) * (b->y2 - b->y1);
    const float denom = area_a + area_b - inter;
    return denom > 0.0f ? inter / denom : 0.0f;
}

static int compare_score_desc(const void *a, const void *b)
{
    const yolo26_raw_detection_t *da = (const yolo26_raw_detection_t *)a;
    const yolo26_raw_detection_t *db = (const yolo26_raw_detection_t *)b;
    if (da->score < db->score) return 1;
    if (da->score > db->score) return -1;
    return 0;
}

int yolo26_nms(yolo26_raw_detection_t *raw, int count,
               yolo26_detection_t *out, int max_out)
{
    int kept = 0;

    if (raw == NULL || out == NULL || count <= 0 || max_out <= 0) {
        return 0;
    }

    qsort(raw, (size_t)count, sizeof(*raw), compare_score_desc);

    for (int i = 0; i < count && kept < max_out; i++) {
        yolo26_detection_t candidate;
        int suppress = 0;

        candidate.x1 = raw[i].cx - raw[i].w * 0.5f;
        candidate.y1 = raw[i].cy - raw[i].h * 0.5f;
        candidate.x2 = raw[i].cx + raw[i].w * 0.5f;
        candidate.y2 = raw[i].cy + raw[i].h * 0.5f;

        candidate.x1 = clampf_local(candidate.x1, 0.0f, 640.0f);
        candidate.y1 = clampf_local(candidate.y1, 0.0f, 640.0f);
        candidate.x2 = clampf_local(candidate.x2, 0.0f, 640.0f);
        candidate.y2 = clampf_local(candidate.y2, 0.0f, 640.0f);
        candidate.score = raw[i].score;
        candidate.class_id = raw[i].class_id;

        if (candidate.x2 <= candidate.x1 || candidate.y2 <= candidate.y1) {
            continue;
        }

        for (int j = 0; j < kept; j++) {
            if (iou_xyxy(&candidate, &out[j]) > YOLO26_IOU_THRESHOLD) {
                suppress = 1;
                break;
            }
        }

        if (!suppress) {
            out[kept++] = candidate;
        }
    }

    return kept;
}

int yolo26_post(const float *heads[6], yolo26_detection_t *out, int max_out)
{
    static yolo26_raw_detection_t raw[YOLO26_ANCHORS];
    const int count = yolo26_decode(heads, raw, YOLO26_ANCHORS);
    return yolo26_nms(raw, count, out, max_out);
}
