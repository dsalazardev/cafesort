#ifndef CAFESORT_SERVE_H
#define CAFESORT_SERVE_H

#include "core/latest.h"

#include <stdint.h>

int cafesort_serve(const char *model_path, uint16_t port, int max_frames,
                   const char *dump_dir, int json);
int cafesort_serve_with_latest(const char *model_path, uint16_t port,
                               int max_frames, const char *dump_dir, int json,
                               cafesort_latest_t *latest);

#endif
