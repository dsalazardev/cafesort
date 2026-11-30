#include "npu/runtime_candidates.h"

#include <stdio.h>
#include <string.h>

int test_runtime(void)
{
    const char *out[RKNN_RUNTIME_MAX_CANDIDATES];
    int count;

    count = rknn_runtime_candidates(NULL, out);
    if (count != 2 ||
        strcmp(out[0], "/root/project/lib/librknnmrt.so") != 0 ||
        strcmp(out[1], "/oem/usr/lib/librknnmrt.so") != 0) {
        fprintf(stderr, "test_runtime: orden por defecto incorrecto\n");
        return 1;
    }

    count = rknn_runtime_candidates("/tmp/librknnmrt.so", out);
    if (count != 3 ||
        strcmp(out[0], "/tmp/librknnmrt.so") != 0 ||
        strcmp(out[1], "/root/project/lib/librknnmrt.so") != 0 ||
        strcmp(out[2], "/oem/usr/lib/librknnmrt.so") != 0) {
        fprintf(stderr, "test_runtime: orden con env incorrecto\n");
        return 1;
    }

    printf("test_runtime: OK (env -> /root -> /oem)\n");
    return 0;
}
