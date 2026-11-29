#ifndef CAFESORT_YOLO26_POST_H
#define CAFESORT_YOLO26_POST_H

#define YOLO26_CLASSES 4
#define YOLO26_ANCHORS 8400
#define YOLO26_CONF_THRESHOLD 0.25f
#define YOLO26_IOU_THRESHOLD 0.45f
#define YOLO26_MAX_DETECTIONS 32

typedef struct {
    float cx;
    float cy;
    float w;
    float h;
    float score;
    int class_id;
} yolo26_raw_detection_t;

typedef struct {
    float x1;
    float y1;
    float x2;
    float y2;
    float score;
    int class_id;
} yolo26_detection_t;

extern const char *const yolo26_class_names[YOLO26_CLASSES];

/* Six heads in cv2.0, cv3.0, cv2.1, cv3.1, cv2.2, cv3.2 order. */
int yolo26_decode(const float *heads[6], yolo26_raw_detection_t *out, int max_out);
/* Same decode without confidence filtering; returns up to 8400 anchors. */
int yolo26_decode_all(const float *heads[6], yolo26_raw_detection_t *out, int max_out);
int yolo26_nms(yolo26_raw_detection_t *raw, int count,
               yolo26_detection_t *out, int max_out);
int yolo26_post(const float *heads[6], yolo26_detection_t *out, int max_out);

#endif
