#include "rknn_api.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EXPORT __attribute__((visibility("default")))

EXPORT unsigned fake_init_count;
EXPORT unsigned fake_destroy_count;
EXPORT unsigned fake_create_mem_count;
EXPORT unsigned fake_destroy_mem_count;
EXPORT unsigned fake_set_io_mem_count;
EXPORT unsigned fake_run_count;
EXPORT unsigned fake_dlclose_ok;

static const char *state_path(void)
{
    return getenv("FAKE_RKNN_STATE");
}

static void write_state(void)
{
    const char *path = state_path();
    FILE *f;

    if (path == NULL || path[0] == '\0') {
        return;
    }
    f = fopen(path, "w");
    if (f == NULL) {
        return;
    }
    fprintf(f, "init=%u\ndestroy=%u\ncreate=%u\ndestroy_mem=%u\n"
               "set_io=%u\nrun=%u\ndlclose=%u\n",
            fake_init_count, fake_destroy_count, fake_create_mem_count,
            fake_destroy_mem_count, fake_set_io_mem_count, fake_run_count,
            fake_dlclose_ok);
    fclose(f);
}

static void load_state(void)
{
    const char *path = state_path();
    FILE *f;
    unsigned v;

    if (path == NULL || path[0] == '\0') {
        return;
    }
    f = fopen(path, "r");
    if (f == NULL) {
        return;
    }
    if (fscanf(f, "init=%u\n", &v) == 1) fake_init_count = v;
    if (fscanf(f, "destroy=%u\n", &v) == 1) fake_destroy_count = v;
    if (fscanf(f, "create=%u\n", &v) == 1) fake_create_mem_count = v;
    if (fscanf(f, "destroy_mem=%u\n", &v) == 1) fake_destroy_mem_count = v;
    if (fscanf(f, "set_io=%u\n", &v) == 1) fake_set_io_mem_count = v;
    if (fscanf(f, "run=%u\n", &v) == 1) fake_run_count = v;
    if (fscanf(f, "dlclose=%u\n", &v) == 1) fake_dlclose_ok = v;
    fclose(f);
}

__attribute__((constructor)) static void fake_constructor(void)
{
    load_state();
}

__attribute__((destructor)) static void fake_destructor(void)
{
    fake_dlclose_ok++;
    write_state();
}

EXPORT int rknn_init(rknn_context *ctx, void *model, uint32_t size,
                     uint32_t flag, rknn_init_extend *extend)
{
    (void)model; (void)size; (void)flag; (void)extend;
    fake_init_count++;
    if (ctx != NULL) {
        *ctx = 0x12345678u;
    }
    write_state();
    return 0;
}

EXPORT int rknn_destroy(rknn_context ctx)
{
    (void)ctx;
    fake_destroy_count++;
    write_state();
    return 0;
}

static void fill_output(rknn_tensor_attr *attr, uint32_t index, int native)
{
    static const char *names[6] = {
        "cv2.0", "cv3.0", "cv2.1", "cv3.1", "cv2.2", "cv3.2"
    };
    static const uint32_t sizes[6] = {80, 80, 40, 40, 20, 20};
    const uint32_t h = sizes[index < 6 ? index : 0];
    const uint32_t w = h;
    const uint32_t elems = 4u * h * w;

    attr->index = index;
    attr->n_dims = 4;
    attr->type = RKNN_TENSOR_INT8;
    attr->fmt = native ? RKNN_TENSOR_NHWC : RKNN_TENSOR_NCHW;
    attr->qnt_type = RKNN_TENSOR_QNT_AFFINE_ASYMMETRIC;
    attr->zp = 0;
    attr->scale = 0.1f;
    attr->n_elems = elems;
    attr->size = elems;
    attr->size_with_stride = elems;
    attr->w_stride = w;
    if (native) {
        attr->dims[0] = 1; attr->dims[1] = h;
        attr->dims[2] = w; attr->dims[3] = 4;
    } else {
        attr->dims[0] = 1; attr->dims[1] = 4;
        attr->dims[2] = h; attr->dims[3] = w;
    }
    snprintf(attr->name, sizeof(attr->name), "%s",
             names[index < 6 ? index : 0]);
}

EXPORT int rknn_query(rknn_context ctx, rknn_query_cmd cmd,
                      void *info, uint32_t size)
{
    (void)ctx; (void)size;
    if (info == NULL) {
        return 0;
    }
    switch (cmd) {
    case RKNN_QUERY_SDK_VERSION: {
        rknn_sdk_version *v = (rknn_sdk_version *)info;
        snprintf(v->api_version, sizeof(v->api_version), "fake-2.3.2");
        snprintf(v->drv_version, sizeof(v->drv_version), "fake-0.0.1");
        break;
    }
    case RKNN_QUERY_IN_OUT_NUM: {
        rknn_input_output_num *v = (rknn_input_output_num *)info;
        v->n_input = 1;
        v->n_output = 6;
        break;
    }
    case RKNN_QUERY_INPUT_ATTR: {
        rknn_tensor_attr *a = (rknn_tensor_attr *)info;
        memset(a, 0, sizeof(*a));
        a->index = 0;
        a->n_dims = 4;
        a->dims[0] = 1; a->dims[1] = 640;
        a->dims[2] = 640; a->dims[3] = 3;
        a->type = RKNN_TENSOR_UINT8;
        a->fmt = RKNN_TENSOR_NHWC;
        a->qnt_type = RKNN_TENSOR_QNT_AFFINE_ASYMMETRIC;
        a->zp = -128;
        a->scale = 1.0f / 255.0f;
        a->n_elems = 640u * 640u * 3u;
        a->size = a->n_elems;
        a->size_with_stride = a->n_elems;
        a->w_stride = 640;
        snprintf(a->name, sizeof(a->name), "images");
        break;
    }
    case RKNN_QUERY_OUTPUT_ATTR: {
        rknn_tensor_attr *a = (rknn_tensor_attr *)info;
        fill_output(a, a->index, 0);
        break;
    }
    case RKNN_QUERY_NATIVE_NHWC_OUTPUT_ATTR: {
        rknn_tensor_attr *a = (rknn_tensor_attr *)info;
        fill_output(a, a->index, 1);
        break;
    }
    default:
        break;
    }
    return 0;
}

EXPORT rknn_tensor_mem *rknn_create_mem(rknn_context ctx, uint32_t size)
{
    rknn_tensor_mem *mem;
    (void)ctx;
    fake_create_mem_count++;
    mem = calloc(1, sizeof(*mem));
    if (mem == NULL) {
        return NULL;
    }
    mem->size = size;
    mem->virt_addr = calloc(1, size ? size : 1);
    mem->fd = -1;
    write_state();
    return mem;
}

EXPORT int rknn_destroy_mem(rknn_context ctx, rknn_tensor_mem *mem)
{
    (void)ctx;
    fake_destroy_mem_count++;
    if (mem != NULL) {
        free(mem->virt_addr);
        free(mem);
    }
    write_state();
    return 0;
}

EXPORT int rknn_set_io_mem(rknn_context ctx, rknn_tensor_mem *mem,
                           rknn_tensor_attr *attr)
{
    (void)ctx; (void)mem; (void)attr;
    fake_set_io_mem_count++;
    write_state();
    return 0;
}

EXPORT int rknn_run(rknn_context ctx, rknn_run_extend *extend)
{
    (void)ctx; (void)extend;
    fake_run_count++;
    write_state();
    return 0;
}

EXPORT int rknn_outputs_get(rknn_context ctx, uint32_t count,
                            rknn_output outputs[], rknn_output_extend *extend)
{
    (void)ctx; (void)count; (void)outputs; (void)extend;
    return 0;
}

EXPORT int rknn_outputs_release(rknn_context ctx, uint32_t count,
                                rknn_output outputs[])
{
    (void)ctx; (void)count; (void)outputs;
    return 0;
}
