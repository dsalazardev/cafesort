#include "npu/rknn_engine.h"
#include "npu/runtime_candidates.h"
#include "util/log.h"
#include "util/time_util.h"

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "rknn_api.h"

#define RKNN_MAX_OUTPUTS 8
#define RKNN_PATH_MAX 512

typedef int (*fn_rknn_init)(rknn_context *, void *, uint32_t, uint32_t, rknn_init_extend *);
typedef int (*fn_rknn_destroy)(rknn_context);
typedef int (*fn_rknn_query)(rknn_context, rknn_query_cmd, void *, uint32_t);
typedef int (*fn_rknn_run)(rknn_context, rknn_run_extend *);
typedef rknn_tensor_mem *(*fn_rknn_create_mem)(rknn_context, uint32_t);
typedef int (*fn_rknn_destroy_mem)(rknn_context, rknn_tensor_mem *);
typedef int (*fn_rknn_set_io_mem)(rknn_context, rknn_tensor_mem *, rknn_tensor_attr *);

struct rknn_engine {
    void *lib;
    rknn_context ctx;
    char lib_path[RKNN_PATH_MAX];
    char model_path[RKNN_PATH_MAX];
    char dump_dir[RKNN_PATH_MAX];
    char api_version[256];
    char drv_version[256];
    rknn_input_output_num io;
    rknn_tensor_attr in_attr;
    rknn_tensor_attr logical_out_attrs[RKNN_MAX_OUTPUTS];
    rknn_tensor_attr out_attrs[RKNN_MAX_OUTPUTS];
    rknn_tensor_mem *in_mem;
    rknn_tensor_mem *out_mems[RKNN_MAX_OUTPUTS];
    float *out_floats[RKNN_MAX_OUTPUTS];

    fn_rknn_init init;
    fn_rknn_destroy destroy;
    fn_rknn_query query;
    fn_rknn_run run;
    fn_rknn_create_mem create_mem;
    fn_rknn_destroy_mem destroy_mem;
    fn_rknn_set_io_mem set_io_mem;
};

static int read_file(const char *path, void **data, size_t *size)
{
    FILE *f;
    long length;
    void *buf;

    if (path == NULL || data == NULL || size == NULL) {
        return -1;
    }

    f = fopen(path, "rb");
    if (f == NULL) {
        log_error("rknn: no pude abrir el modelo %s", path);
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    length = ftell(f);
    if (length <= 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return -1;
    }

    buf = malloc((size_t)length);
    if (buf == NULL) {
        fclose(f);
        return -1;
    }
    if (fread(buf, 1, (size_t)length, f) != (size_t)length) {
        free(buf);
        fclose(f);
        return -1;
    }
    fclose(f);
    *data = buf;
    *size = (size_t)length;
    return 0;
}

static int resolve_symbols(rknn_engine_t *e)
{
    *(void **)(&e->init) = dlsym(e->lib, "rknn_init");
    *(void **)(&e->destroy) = dlsym(e->lib, "rknn_destroy");
    *(void **)(&e->query) = dlsym(e->lib, "rknn_query");
    *(void **)(&e->run) = dlsym(e->lib, "rknn_run");
    *(void **)(&e->create_mem) = dlsym(e->lib, "rknn_create_mem");
    *(void **)(&e->destroy_mem) = dlsym(e->lib, "rknn_destroy_mem");
    *(void **)(&e->set_io_mem) = dlsym(e->lib, "rknn_set_io_mem");

    if (e->init == NULL || e->destroy == NULL || e->query == NULL ||
        e->run == NULL || e->create_mem == NULL ||
        e->destroy_mem == NULL || e->set_io_mem == NULL) {
        log_error("rknn: faltan simbolos en %s: %s", e->lib_path, dlerror());
        return -1;
    }
    return 0;
}

static void print_tensor_attr(const char *kind, const rknn_tensor_attr *attr)
{
    char dims[160];
    size_t used = 0;
    dims[0] = '\0';
    for (uint32_t i = 0; i < attr->n_dims && used + 16 < sizeof(dims); i++) {
        int n = snprintf(dims + used, sizeof(dims) - used, "%s%u",
                         i ? "x" : "", attr->dims[i]);
        if (n < 0) break;
        used += (size_t)n;
    }
    log_info("rknn %s[%u] name=%s dims=%s dtype=%s fmt=%s qnt=%s scale=%g zp=%d",
             kind, attr->index, attr->name, dims, get_type_string(attr->type),
             get_format_string(attr->fmt), get_qnt_type_string(attr->qnt_type),
             (double)attr->scale, (int)attr->zp);
}

static int query_model_attrs(rknn_engine_t *e)
{
    rknn_sdk_version version;

    memset(&version, 0, sizeof(version));
    if (e->query(e->ctx, RKNN_QUERY_SDK_VERSION, &version, sizeof(version)) != 0) {
        log_error("rknn: rknn_query(SDK_VERSION) fallo");
        return -1;
    }
    snprintf(e->api_version, sizeof(e->api_version), "%s", version.api_version);
    snprintf(e->drv_version, sizeof(e->drv_version), "%s", version.drv_version);
    log_info("rknn: api_version=%s drv_version=%s",
             e->api_version, e->drv_version);

    memset(&e->io, 0, sizeof(e->io));
    if (e->query(e->ctx, RKNN_QUERY_IN_OUT_NUM, &e->io, sizeof(e->io)) != 0) {
        log_error("rknn: rknn_query(IN_OUT_NUM) fallo");
        return -1;
    }
    log_info("rknn: inputs=%u outputs=%u", e->io.n_input, e->io.n_output);

    if (e->io.n_input != 1 || e->io.n_output != 6 ||
        e->io.n_output > RKNN_MAX_OUTPUTS) {
        log_error("rknn: se esperaban 1 input y 6 outputs");
        return -1;
    }

    memset(&e->in_attr, 0, sizeof(e->in_attr));
    e->in_attr.index = 0;
    if (e->query(e->ctx, RKNN_QUERY_INPUT_ATTR,
                 &e->in_attr, sizeof(e->in_attr)) != 0) {
        log_error("rknn: rknn_query(INPUT_ATTR) fallo");
        return -1;
    }
    print_tensor_attr("input", &e->in_attr);
    if (e->in_attr.n_dims != 4) {
        log_error("rknn: la entrada no tiene 4 dimensiones");
        return -1;
    }
    e->in_attr.type = RKNN_TENSOR_UINT8;
    e->in_attr.fmt = RKNN_TENSOR_NHWC;
    e->in_attr.pass_through = 0;

    for (uint32_t i = 0; i < e->io.n_output; i++) {
        memset(&e->logical_out_attrs[i], 0, sizeof(e->logical_out_attrs[i]));
        e->logical_out_attrs[i].index = i;
        if (e->query(e->ctx, RKNN_QUERY_OUTPUT_ATTR,
                     &e->logical_out_attrs[i],
                     sizeof(e->logical_out_attrs[i])) != 0) {
            log_error("rknn: rknn_query(OUTPUT_ATTR) fallo en %u", i);
            return -1;
        }
        print_tensor_attr("output", &e->logical_out_attrs[i]);

        memset(&e->out_attrs[i], 0, sizeof(e->out_attrs[i]));
        e->out_attrs[i].index = i;
        if (e->query(e->ctx, RKNN_QUERY_NATIVE_NHWC_OUTPUT_ATTR,
                     &e->out_attrs[i], sizeof(e->out_attrs[i])) != 0) {
            log_error("rknn: rknn_query(NATIVE_NHWC_OUTPUT_ATTR) fallo en %u", i);
            return -1;
        }
        print_tensor_attr("native", &e->out_attrs[i]);
        if (e->out_attrs[i].fmt != RKNN_TENSOR_NHWC ||
            e->out_attrs[i].n_dims != 4 ||
            e->out_attrs[i].dims[3] != 4) {
            log_error("rknn: salida nativa %u no es NHWC con 4 canales", i);
            return -1;
        }
    }
    return 0;
}

static int release_io(rknn_engine_t *e)
{
    int mems = 0;

    if (e == NULL) {
        return 0;
    }
    for (int i = 0; i < 6; i++) {
        if (e->out_mems[i] != NULL && e->destroy_mem != NULL) {
            e->destroy_mem(e->ctx, e->out_mems[i]);
            mems++;
        }
        e->out_mems[i] = NULL;
        free(e->out_floats[i]);
        e->out_floats[i] = NULL;
    }
    if (e->in_mem != NULL && e->destroy_mem != NULL) {
        e->destroy_mem(e->ctx, e->in_mem);
        mems++;
    }
    e->in_mem = NULL;
    return mems;
}

static int count_open_fds(void)
{
    DIR *dir = opendir("/proc/self/fd");
    int count = 0;
    struct dirent *entry;

    if (dir == NULL) {
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] != '.') {
            count++;
        }
    }
    closedir(dir);
    return count;
}

static int prepare_io(rknn_engine_t *e)
{
    const uint32_t in_size = e->in_attr.size_with_stride ?
                             e->in_attr.size_with_stride : e->in_attr.size;

    e->in_mem = e->create_mem(e->ctx, in_size);
    if (e->in_mem == NULL || e->in_mem->virt_addr == NULL) {
        log_error("rknn: no pude crear memoria de entrada persistente");
        release_io(e);
        return -1;
    }
    if (e->set_io_mem(e->ctx, e->in_mem, &e->in_attr) != 0) {
        log_error("rknn: rknn_set_io_mem de entrada fallo");
        release_io(e);
        return -1;
    }

    for (int i = 0; i < 6; i++) {
        const uint32_t size = e->out_attrs[i].size_with_stride ?
                              e->out_attrs[i].size_with_stride :
                              e->out_attrs[i].size;
        e->out_mems[i] = e->create_mem(e->ctx, size);
        if (e->out_mems[i] == NULL || e->out_mems[i]->virt_addr == NULL) {
            log_error("rknn: no pude crear memoria de salida persistente %d", i);
            release_io(e);
            return -1;
        }
        if (e->set_io_mem(e->ctx, e->out_mems[i], &e->out_attrs[i]) != 0) {
            log_error("rknn: rknn_set_io_mem de salida %d fallo", i);
            release_io(e);
            return -1;
        }
        e->out_floats[i] = malloc((size_t)e->out_attrs[i].n_elems *
                                  sizeof(float));
        if (e->out_floats[i] == NULL) {
            log_error("rknn: sin memoria para buffers float persistentes");
            release_io(e);
            return -1;
        }
    }
    return 0;
}

static int map_heads(const rknn_tensor_attr *attrs, void **bufs,
                     int count, const float *heads[6])
{
    static const char *names[6] = {
        "cv2.0", "cv3.0", "cv2.1", "cv3.1", "cv2.2", "cv3.2"
    };

    for (int i = 0; i < 6; i++) {
        heads[i] = NULL;
    }

    for (int i = 0; i < count; i++) {
        int slot = -1;
        for (int n = 0; n < 6; n++) {
            if (strstr(attrs[i].name, names[n]) != NULL) {
                slot = n;
                break;
            }
        }
        if (slot < 0) {
            log_error("rknn: salida desconocida: %s", attrs[i].name);
            return -1;
        }
        if (heads[slot] != NULL) {
            log_error("rknn: salida duplicada para %s", names[slot]);
            return -1;
        }
        heads[slot] = (const float *)bufs[i];
    }

    for (int i = 0; i < 6; i++) {
        if (heads[i] == NULL) {
            log_error("rknn: falta la salida %s", names[i]);
            return -1;
        }
    }
    return 0;
}

static uint32_t elem_size(rknn_tensor_type type)
{
    switch (type) {
    case RKNN_TENSOR_FLOAT32:
        return 4;
    case RKNN_TENSOR_INT16:
    case RKNN_TENSOR_UINT16:
        return 2;
    case RKNN_TENSOR_INT8:
    case RKNN_TENSOR_UINT8:
        return 1;
    default:
        return 0;
    }
}

static int copy_input_rgb(const rknn_tensor_attr *attr, void *dst,
                          const uint8_t *src, int width, int height)
{
    const uint32_t h = attr->dims[1];
    const uint32_t w = attr->dims[2];
    const uint32_t c = attr->dims[3];
    const uint32_t stride = attr->w_stride ? attr->w_stride : w;
    const uint32_t mem_size = attr->size_with_stride ?
                              attr->size_with_stride : attr->size;
    uint8_t *out = (uint8_t *)dst;

    if (h != (uint32_t)height || w != (uint32_t)width || c != 3 ||
        mem_size < stride * h * c) {
        log_error("rknn: entrada nativa inesperada: dims=%ux%ux%u w_stride=%u size=%u",
                  h, w, c, stride, mem_size);
        return -1;
    }
    if (stride == w) {
        memcpy(out, src, (size_t)w * h * c);
    } else {
        for (uint32_t y = 0; y < h; y++) {
            memcpy(out + (size_t)y * stride * c,
                   src + (size_t)y * w * c, (size_t)w * c);
        }
    }
    return 0;
}

static int native_to_nchw_float(const rknn_tensor_attr *attr,
                                const void *src, float *dst)
{
    const uint32_t h = attr->dims[1];
    const uint32_t w = attr->dims[2];
    const uint32_t c = attr->dims[3];
    const uint32_t hw = h * w;
    const uint32_t stride = attr->w_stride ? attr->w_stride : w;
    const uint32_t esize = elem_size(attr->type);
    const uint32_t mem_size = attr->size_with_stride ?
                              attr->size_with_stride : attr->size;
    const float scale = attr->scale != 0.0f ? attr->scale : 1.0f;
    const float zp = (float)attr->zp;

    if (c != 4 || attr->n_elems != hw * c || esize == 0 ||
        mem_size < stride * h * c * esize) {
        log_error("rknn: salida nativa inesperada: dims=%ux%ux%u stride=%u n_elems=%u size=%u",
                  h, w, c, stride, attr->n_elems, mem_size);
        return -1;
    }

    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            for (uint32_t ch = 0; ch < c; ch++) {
                const uint32_t si = (y * stride + x) * c + ch;
                const uint32_t di = ch * hw + y * w + x;
                float v;

                switch (attr->type) {
                case RKNN_TENSOR_FLOAT32:
                    v = ((const float *)src)[si];
                    break;
                case RKNN_TENSOR_INT8:
                    v = (float)((const int8_t *)src)[si];
                    break;
                case RKNN_TENSOR_UINT8:
                    v = (float)((const uint8_t *)src)[si];
                    break;
                case RKNN_TENSOR_INT16:
                    v = (float)((const int16_t *)src)[si];
                    break;
                case RKNN_TENSOR_UINT16:
                    v = (float)((const uint16_t *)src)[si];
                    break;
                default:
                    return -1;
                }
                if (attr->type != RKNN_TENSOR_FLOAT32) {
                    v = (v - zp) * scale;
                }
                dst[di] = v;
            }
        }
    }
    return 0;
}

static yolo26_raw_detection_t g_all[YOLO26_ANCHORS];

static int make_path(char *dst, size_t cap, const char *dir, const char *name)
{
    const int n = snprintf(dst, cap, "%s/%s", dir, name);
    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

static int dump_outputs(rknn_engine_t *e, const float *heads[6])
{
    static const char *names[6] = {
        "cv2.0", "cv3.0", "cv2.1", "cv3.1", "cv2.2", "cv3.2"
    };
    static const int elements[6] = { 4 * 80 * 80, 4 * 80 * 80,
                                     4 * 40 * 40, 4 * 40 * 40,
                                     4 * 20 * 20, 4 * 20 * 20 };
    char path[RKNN_PATH_MAX + 64];
    FILE *f;
    int all_count;

    if (mkdir(e->dump_dir, 0777) != 0 && errno != EEXIST) {
        log_error("rknn: no pude crear el directorio de volcado %s: %s",
                  e->dump_dir, strerror(errno));
        return -1;
    }

    for (int i = 0; i < 6; i++) {
        char name[32];
        snprintf(name, sizeof(name), "head_%s.bin", names[i]);
        if (make_path(path, sizeof(path), e->dump_dir, name) != 0) {
            log_error("rknn: ruta de volcado demasiado larga");
            return -1;
        }
        f = fopen(path, "wb");
        if (f == NULL) {
            log_error("rknn: no pude abrir %s: %s", path, strerror(errno));
            return -1;
        }
        if (fwrite(heads[i], sizeof(float), (size_t)elements[i], f) !=
            (size_t)elements[i]) {
            log_error("rknn: escritura incompleta en %s", path);
            fclose(f);
            return -1;
        }
        fclose(f);
    }

    all_count = yolo26_decode_all(heads, g_all, YOLO26_ANCHORS);
    if (make_path(path, sizeof(path), e->dump_dir, "decoded.bin") != 0) {
        return -1;
    }
    f = fopen(path, "wb");
    if (f == NULL) {
        log_error("rknn: no pude abrir %s: %s", path, strerror(errno));
        return -1;
    }
    if (fwrite(g_all, sizeof(g_all[0]), (size_t)all_count, f) !=
        (size_t)all_count) {
        log_error("rknn: escritura incompleta en %s", path);
        fclose(f);
        return -1;
    }
    fclose(f);

    if (make_path(path, sizeof(path), e->dump_dir, "dump.json") != 0) {
        return -1;
    }
    f = fopen(path, "wb");
    if (f == NULL) {
        log_error("rknn: no pude abrir %s: %s", path, strerror(errno));
        return -1;
    }

    fprintf(f, "{\n");
    fprintf(f, "  \"model\": \"%s\",\n", e->model_path);
    fprintf(f, "  \"runtime\": \"%s\",\n", e->lib_path);
    fprintf(f, "  \"api_version\": \"%s\",\n", e->api_version);
    fprintf(f, "  \"drv_version\": \"%s\",\n", e->drv_version);
    fprintf(f, "  \"heads\": [\n");
    for (int i = 0; i < 6; i++) {
        fprintf(f, "    {\"name\": \"%s\", \"file\": \"head_%s.bin\", "
                   "\"elements\": %d, \"bytes\": %d}%s\n",
                names[i], names[i], elements[i],
                elements[i] * (int)sizeof(float), i < 5 ? "," : "");
    }
    fprintf(f, "  ],\n  \"decoded\": {\"file\": \"decoded.bin\", "
               "\"count\": %d, \"record_bytes\": %lu},\n",
            all_count, (unsigned long)sizeof(g_all[0]));
    fprintf(f, "  \"outputs\": [\n");
    for (uint32_t i = 0; i < e->io.n_output; i++) {
        const rknn_tensor_attr *a = &e->logical_out_attrs[i];
        fprintf(f, "    {\"index\": %u, \"name\": \"%s\", \"dims\": [",
                a->index, a->name);
        for (uint32_t d = 0; d < a->n_dims; d++) {
            fprintf(f, "%s%u", d ? ", " : "", a->dims[d]);
        }
        fprintf(f, "], \"type\": \"%s\", \"fmt\": \"%s\", \"qnt\": \"%s\", "
                   "\"scale\": %.9g, \"zp\": %d}%s\n",
                get_type_string(a->type), get_format_string(a->fmt),
                get_qnt_type_string(a->qnt_type), (double)a->scale,
                (int)a->zp, i + 1 < e->io.n_output ? "," : "");
    }
    fprintf(f, "  ]\n}\n");

    if (fclose(f) != 0) {
        log_error("rknn: no pude cerrar %s", path);
        return -1;
    }
    log_info("rknn: volcado escrito en %s", e->dump_dir);
    return 0;
}

int rknn_engine_set_dump_dir(rknn_engine_t *e, const char *dir)
{
    if (e == NULL || dir == NULL) {
        return -1;
    }
    if (snprintf(e->dump_dir, sizeof(e->dump_dir), "%s", dir) >=
        (int)sizeof(e->dump_dir)) {
        log_error("rknn: ruta de volcado demasiado larga");
        return -1;
    }
    return 0;
}

int rknn_engine_open(rknn_engine_t **engine, const char *model_path)
{
    const char *candidates[RKNN_RUNTIME_MAX_CANDIDATES];
    int candidate_count = 0;
    void *model = NULL;
    size_t model_size = 0;

    if (engine == NULL || model_path == NULL) {
        return -1;
    }
    *engine = NULL;

    if (read_file(model_path, &model, &model_size) != 0) {
        return -1;
    }

    candidate_count = rknn_runtime_candidates(getenv("CAFESORT_RKNN_LIB"),
                                              candidates);

    for (int i = 0; i < candidate_count; i++) {
        rknn_engine_t *e = calloc(1, sizeof(*e));
        if (e == NULL) {
            break;
        }
        snprintf(e->lib_path, sizeof(e->lib_path), "%s", candidates[i]);
        snprintf(e->model_path, sizeof(e->model_path), "%s", model_path);
        log_info("rknn: probando runtime %s", e->lib_path);

        e->lib = dlopen(e->lib_path, RTLD_NOW | RTLD_LOCAL);
        if (e->lib == NULL) {
            log_error("rknn: dlopen fallo: %s", dlerror());
            free(e);
            continue;
        }
        if (resolve_symbols(e) != 0) {
            dlclose(e->lib);
            free(e);
            continue;
        }

        e->ctx = 0;
        if (e->init(&e->ctx, model, (uint32_t)model_size, 0, NULL) != 0) {
            log_error("rknn: rknn_init rechazo el modelo con %s", e->lib_path);
            dlclose(e->lib);
            free(e);
            continue;
        }
        if (query_model_attrs(e) != 0 || prepare_io(e) != 0) {
            release_io(e);
            e->destroy(e->ctx);
            dlclose(e->lib);
            free(e);
            continue;
        }

        log_info("rknn: runtime activo %s", e->lib_path);
        *engine = e;
        free(model);
        return 0;
    }

    free(model);
    log_error("rknn: ningun runtime acepto el modelo");
    return -1;
}

int rknn_engine_run_timed(rknn_engine_t *e, const uint8_t *rgb,
                          int width, int height,
                          yolo26_detection_t *out, int max_out,
                          uint64_t *infer_ns, uint64_t *post_ns)
{
    const float *heads[6];
    void *bufs[6];
    uint64_t started;
    uint64_t inferred;
    uint64_t finished;
    int ret;

    if (e == NULL || rgb == NULL || width != 640 || height != 640 ||
        out == NULL || max_out <= 0 || e->in_mem == NULL ||
        e->in_mem->virt_addr == NULL) {
        return -1;
    }

    if (copy_input_rgb(&e->in_attr, e->in_mem->virt_addr,
                       rgb, width, height) != 0) {
        return -1;
    }

    started = cafesort_now_ns();
    if (e->run(e->ctx, NULL) != 0) {
        log_error("rknn: rknn_run fallo");
        return -1;
    }
    inferred = cafesort_now_ns();

    for (int i = 0; i < 6; i++) {
        if (e->out_mems[i] == NULL || e->out_mems[i]->virt_addr == NULL ||
            e->out_floats[i] == NULL) {
            log_error("rknn: memoria persistente de salida %d no lista", i);
            return -1;
        }
        if (native_to_nchw_float(&e->out_attrs[i], e->out_mems[i]->virt_addr,
                                 e->out_floats[i]) != 0) {
            return -1;
        }
        bufs[i] = e->out_floats[i];
    }

    if (map_heads(e->out_attrs, bufs, 6, heads) != 0) {
        return -1;
    }

    if (e->dump_dir[0] != '\0' && dump_outputs(e, heads) != 0) {
        return -1;
    }

    ret = yolo26_post(heads, out, max_out);
    finished = cafesort_now_ns();

    if (infer_ns != NULL) {
        *infer_ns = inferred >= started ? inferred - started : 0;
    }
    if (post_ns != NULL) {
        *post_ns = finished >= inferred ? finished - inferred : 0;
    }
    return ret;
}

int rknn_engine_run(rknn_engine_t *e, const uint8_t *rgb, int width, int height,
                    yolo26_detection_t *out, int max_out)
{
    return rknn_engine_run_timed(e, rgb, width, height, out, max_out,
                                 NULL, NULL);
}

void rknn_engine_close(rknn_engine_t *e)
{
    int mems;
    int ctx = 0;

    if (e == NULL) {
        return;
    }
    mems = release_io(e);
    if (e->ctx != 0 && e->destroy != NULL) {
        e->destroy(e->ctx);
        e->ctx = 0;
        ctx = 1;
    }
    log_info("rknn: close mems=%d ctx=%d fds=%d",
             mems, ctx, count_open_fds());
    if (e->lib != NULL) {
        dlclose(e->lib);
    }
    free(e);
}
