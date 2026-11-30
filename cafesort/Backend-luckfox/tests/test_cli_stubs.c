#include "core/motor.h"
#include "core/run.h"
#include "core/serve.h"
#include "npu/rknn_engine.h"

int cafesort_io_test(void)
{
    return 0;
}

int cafesort_sensors_test(void)
{
    return 0;
}

int cafesort_motor_bench(int step_pin, int dir_pin, double target_steps_s,
                         double accel_steps_s2, double seconds)
{
    (void)step_pin; (void)dir_pin; (void)target_steps_s;
    (void)accel_steps_s2; (void)seconds;
    return 42;
}

int cafesort_run(const char *model_path, const char *config_path,
                 const char *inject_class, const char *trace_path)
{
    (void)model_path; (void)config_path; (void)inject_class; (void)trace_path;
    return 42;
}

int cafesort_run_ex(const char *model_path, const char *config_path,
                    const char *inject_class, const char *trace_path,
                    int synthetic_ir_ms, cafesort_fault_inject_t fault)
{
    (void)synthetic_ir_ms; (void)fault;
    return cafesort_run(model_path, config_path, inject_class, trace_path);
}

int cafesort_fault_inject_parse(const char *text, cafesort_fault_inject_t *out)
{
    (void)text;
    *out = CAFESORT_FAULT_INJECT_NONE;
    return 0;
}

int cafesort_serve(const char *model_path, uint16_t port, int max_frames,
                   const char *dump_dir, int json)
{
    (void)model_path; (void)port; (void)max_frames; (void)dump_dir; (void)json;
    return 42;
}

int rknn_engine_open(rknn_engine_t **engine, const char *model_path)
{
    (void)engine; (void)model_path;
    return -1;
}

int rknn_engine_set_dump_dir(rknn_engine_t *engine, const char *dir)
{
    (void)engine; (void)dir;
    return -1;
}

int rknn_engine_run(rknn_engine_t *engine, const uint8_t *rgb, int width, int height,
                    yolo26_detection_t *out, int max_out)
{
    (void)engine; (void)rgb; (void)width; (void)height; (void)out; (void)max_out;
    return -1;
}

int rknn_engine_run_timed(rknn_engine_t *engine, const uint8_t *rgb,
                          int width, int height,
                          yolo26_detection_t *out, int max_out,
                          uint64_t *infer_ns, uint64_t *post_ns)
{
    (void)engine; (void)rgb; (void)width; (void)height; (void)out; (void)max_out;
    (void)infer_ns; (void)post_ns;
    return -1;
}

void rknn_engine_close(rknn_engine_t *engine)
{
    (void)engine;
}
