#include "npu/runtime_candidates.h"

#include <stddef.h>

int rknn_runtime_candidates(const char *env_path,
                            const char *out[RKNN_RUNTIME_MAX_CANDIDATES])
{
    int count = 0;

    if (out == NULL) {
        return 0;
    }

    out[0] = NULL;
    out[1] = NULL;
    out[2] = NULL;

    if (env_path != NULL && env_path[0] != '\0') {
        out[count++] = env_path;
    }
    out[count++] = "/root/project/lib/librknnmrt.so";
    out[count++] = "/oem/usr/lib/librknnmrt.so";

    return count;
}
