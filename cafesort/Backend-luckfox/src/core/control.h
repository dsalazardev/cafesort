#ifndef CAFESORT_CONTROL_H
#define CAFESORT_CONTROL_H

#include "core/config.h"
#include "core/latest.h"

#include <stdint.h>

typedef struct cafesort_control cafesort_control_t;

int cafesort_control_start(cafesort_control_t **control,
                           const cafesort_config_t *cfg,
                           cafesort_latest_t *latest,
                           const char *inject_class,
                           const char *trace_path);
void cafesort_control_request_stop(cafesort_control_t *control);
int cafesort_control_stop_requested(const cafesort_control_t *control);
void cafesort_control_stop(cafesort_control_t *control);

#endif
