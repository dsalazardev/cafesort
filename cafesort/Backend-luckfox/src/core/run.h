#ifndef CAFESORT_RUN_H
#define CAFESORT_RUN_H

#include "core/control.h"

int cafesort_run(const char *model_path, const char *config_path,
                 const char *inject_class, const char *trace_path);
/* synthetic_ir_ms y fault son ayudas de banco (C8/C9); 0/NONE en operacion. */
int cafesort_run_ex(const char *model_path, const char *config_path,
                    const char *inject_class, const char *trace_path,
                    int synthetic_ir_ms, cafesort_fault_inject_t fault);

#endif
