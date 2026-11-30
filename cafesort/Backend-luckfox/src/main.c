#include "core/config.h"
#include "core/motor.h"
#include "core/run.h"
#include "core/sensors.h"
#include "core/serve.h"
#include "io_test.h"
#include "npu/jpeg_decode.h"
#include "npu/rknn_engine.h"
#include "npu/yolo26_post.h"
#include "util/buffers.h"
#include "util/log.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t g_jpeg[CAFESORT_JPEG_MAX];
static uint8_t g_rgb[CAFESORT_RGB_BYTES];

static int read_file(const char *path, uint8_t *buf, size_t cap, size_t *size)
{
    FILE *f;
    long len;

    if (path == NULL || buf == NULL || size == NULL) {
        return -1;
    }
    f = fopen(path, "rb");
    if (f == NULL) {
        log_error("no pude abrir %s", path);
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    len = ftell(f);
    if (len <= 0 || (size_t)len > cap || fseek(f, 0, SEEK_SET) != 0) {
        log_error("archivo invalido o demasiado grande: %s", path);
        fclose(f);
        return -1;
    }
    if (fread(buf, 1, (size_t)len, f) != (size_t)len) {
        fclose(f);
        return -1;
    }
    fclose(f);
    *size = (size_t)len;
    return 0;
}

static void usage(const char *program)
{
    fprintf(stderr,
            "Uso:\n"
            "  %s smoke --model <modelo.rknn> --image <frame.jpg> [--dump-dir <dir>]\n"
            "  %s serve --model <modelo.rknn> [--port 5000] [--frames N] [--dump-dir <dir>] [--json]\n"
            "  %s run --model <modelo.rknn> [--config <cafesort.conf>] [--trace <csv>]\n"
            "  %s run --inject <maduro|pinton|verde|negro> [--config <cafesort.conf>] [--trace <csv>]\n"
            "  %s motor --speed <pasos_s> [--seconds <s>] [--accel <pasos_s2>] [--config <cafesort.conf>]\n"
            "  %s io --test\n"
            "  %s sensors --test\n"
            "\n"
            "El frame debe ser JPEG 640x640 RGB. smoke no abre red ni GPIO.\n"
            "serve solo abre TCP 5000 y no toca GPIO ni actuadores.\n"
            "run integra TCP, inferencia y FSM; --inject es solo banco.\n"
            "motor mueve STEP/DIR con rampa, sin FSM ni servos.\n"
            "io --test prueba servos, LEDs, buzzer e IR; no toca STEP ni FSM.\n"
            "sensors --test lee HX711 y DHT una vez.\n",
            program, program, program, program, program, program, program);
}

int main(int argc, char **argv)
{
    const char *model = NULL;
    const char *image = NULL;
    const char *dump_dir = NULL;
    const char *config = NULL;
    const char *inject = NULL;
    const char *trace = NULL;
    int synthetic_ir_ms = 0;
    cafesort_fault_inject_t fault = CAFESORT_FAULT_INJECT_NONE;
    size_t jpeg_size = 0;
    rknn_engine_t *engine = NULL;
    yolo26_detection_t detections[CAFESORT_MAX_DETECTIONS];
    int count;

    if (argc < 2) {
        usage(argv[0]);
        return 2;
    }

    if (strcmp(argv[1], "io") == 0) {
        if (argc != 3 || strcmp(argv[2], "--test") != 0) {
            usage(argv[0]);
            return 2;
        }
        return cafesort_io_test();
    }

    if (strcmp(argv[1], "sensors") == 0) {
        if (argc != 3 || strcmp(argv[2], "--test") != 0) {
            usage(argv[0]);
            return 2;
        }
        return cafesort_sensors_test();
    }

    if (strcmp(argv[1], "motor") == 0) {
        cafesort_config_t cfg;
        char error[256];
        double speed = 0.0;
        double seconds = 5.0;
        double accel = 0.0;

        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--speed") == 0 && i + 1 < argc) {
                char *end = NULL;
                errno = 0;
                speed = strtod(argv[++i], &end);
                if (errno != 0 || end == argv[i] || *end != '\0' ||
                    speed < 1.0 || speed > 2500.0) {
                    log_error("speed invalida: %s", argv[i]);
                    return 2;
                }
            } else if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
                char *end = NULL;
                errno = 0;
                seconds = strtod(argv[++i], &end);
                if (errno != 0 || end == argv[i] || *end != '\0' ||
                    seconds < 0.1 || seconds > 60.0) {
                    log_error("seconds invalido: %s", argv[i]);
                    return 2;
                }
            } else if (strcmp(argv[i], "--accel") == 0 && i + 1 < argc) {
                char *end = NULL;
                errno = 0;
                accel = strtod(argv[++i], &end);
                if (errno != 0 || end == argv[i] || *end != '\0' ||
                    accel < 100.0 || accel > 100000.0) {
                    log_error("accel invalida: %s", argv[i]);
                    return 2;
                }
            } else if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
                config = argv[++i];
            } else {
                log_error("argumento desconocido: %s", argv[i]);
                usage(argv[0]);
                return 2;
            }
        }
        if (speed <= 0.0) {
            usage(argv[0]);
            return 2;
        }
        cafesort_config_defaults(&cfg);
        if (cafesort_config_load(config != NULL ? config
                                                : "/root/project/cafesort.conf",
                                 &cfg, error, sizeof(error)) != 0) {
            log_error("motor: config invalida: %s", error);
            return 2;
        }
        if (accel > 0.0) {
            cfg.accel_steps_s2 = accel;
        }
        return cafesort_motor_bench(cfg.pin_step, cfg.pin_dir, speed,
                                    (double)cfg.accel_steps_s2, seconds);
    }

    if (strcmp(argv[1], "run") == 0) {
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--model") == 0 && i + 1 < argc) {
                model = argv[++i];
            } else if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
                config = argv[++i];
            } else if (strcmp(argv[i], "--inject") == 0 && i + 1 < argc) {
                inject = argv[++i];
            } else if (strcmp(argv[i], "--trace") == 0 && i + 1 < argc) {
                trace = argv[++i];
            } else if (strcmp(argv[i], "--synthetic-ir") == 0 && i + 1 < argc) {
                char *end = NULL;
                long value;
                errno = 0;
                value = strtol(argv[++i], &end, 10);
                if (errno != 0 || end == argv[i] || *end != '\0' ||
                    value < 500 || value > 60000) {
                    log_error("synthetic-ir invalido (500-60000 ms): %s", argv[i]);
                    return 2;
                }
                synthetic_ir_ms = (int)value;
            } else if (strcmp(argv[i], "--fault") == 0 && i + 1 < argc) {
                if (cafesort_fault_inject_parse(argv[++i], &fault) != 0) {
                    log_error("fault invalido: %s", argv[i]);
                    return 2;
                }
            } else {
                log_error("argumento desconocido: %s", argv[i]);
                usage(argv[0]);
                return 2;
            }
        }
        if (model == NULL && inject == NULL) {
            usage(argv[0]);
            return 2;
        }
        return cafesort_run_ex(model, config, inject, trace, synthetic_ir_ms,
                               fault);
    }

    if (strcmp(argv[1], "serve") == 0) {
        uint16_t port = 5000;
        int max_frames = 0;
        int json = 0;

        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--model") == 0 && i + 1 < argc) {
                model = argv[++i];
            } else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
                char *end = NULL;
                unsigned long value;
                errno = 0;
                value = strtoul(argv[++i], &end, 10);
                if (errno != 0 || end == argv[i] || *end != '\0' ||
                    value == 0 || value > 65535) {
                    log_error("puerto invalido: %s", argv[i]);
                    return 2;
                }
                port = (uint16_t)value;
            } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
                char *end = NULL;
                long value;
                errno = 0;
                value = strtol(argv[++i], &end, 10);
                if (errno != 0 || end == argv[i] || *end != '\0' || value < 0) {
                    log_error("frames invalido: %s", argv[i]);
                    return 2;
                }
                max_frames = (int)value;
            } else if (strcmp(argv[i], "--dump-dir") == 0 && i + 1 < argc) {
                dump_dir = argv[++i];
            } else if (strcmp(argv[i], "--json") == 0) {
                json = 1;
            } else {
                log_error("argumento desconocido: %s", argv[i]);
                usage(argv[0]);
                return 2;
            }
        }
        if (model == NULL) {
            usage(argv[0]);
            return 2;
        }
        return cafesort_serve(model, port, max_frames, dump_dir, json);
    }

    if (strcmp(argv[1], "smoke") != 0) {
        usage(argv[0]);
        return 2;
    }

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--model") == 0 && i + 1 < argc) {
            model = argv[++i];
        } else if (strcmp(argv[i], "--image") == 0 && i + 1 < argc) {
            image = argv[++i];
        } else if (strcmp(argv[i], "--dump-dir") == 0 && i + 1 < argc) {
            dump_dir = argv[++i];
        } else {
            log_error("argumento desconocido: %s", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }

    if (model == NULL || image == NULL) {
        usage(argv[0]);
        return 2;
    }

    if (read_file(image, g_jpeg, sizeof(g_jpeg), &jpeg_size) != 0) {
        return 1;
    }
    if (jpeg_decode_rgb(g_jpeg, jpeg_size, g_rgb, sizeof(g_rgb)) != 0) {
        return 1;
    }

    if (rknn_engine_open(&engine, model) != 0) {
        return 1;
    }

    if (dump_dir != NULL &&
        rknn_engine_set_dump_dir(engine, dump_dir) != 0) {
        rknn_engine_close(engine);
        return 1;
    }

    count = rknn_engine_run(engine, g_rgb, CAFESORT_INPUT_W, CAFESORT_INPUT_H,
                            detections, CAFESORT_MAX_DETECTIONS);
    if (count < 0) {
        rknn_engine_close(engine);
        return 1;
    }

    printf("detecciones=%d\n", count);
    for (int i = 0; i < count; i++) {
        const yolo26_detection_t *d = &detections[i];
        printf("%s %.4f %.1f %.1f %.1f %.1f\n",
               yolo26_class_names[d->class_id], (double)d->score,
               (double)d->x1, (double)d->y1, (double)d->x2, (double)d->y2);
    }

    rknn_engine_close(engine);
    return 0;
}
