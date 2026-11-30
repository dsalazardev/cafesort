#ifndef CAFESORT_RUNTIME_CANDIDATES_H
#define CAFESORT_RUNTIME_CANDIDATES_H

#define RKNN_RUNTIME_MAX_CANDIDATES 3

/* Build the ordered runtime candidate list. The returned pointers are
 * either the caller's env string or static string literals. */
int rknn_runtime_candidates(const char *env_path,
                            const char *out[RKNN_RUNTIME_MAX_CANDIDATES]);

#endif
