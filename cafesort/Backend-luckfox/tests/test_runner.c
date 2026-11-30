#include <stdio.h>

int test_runtime(void);
int test_proto(void);
int test_queue(void);
int test_postprocess(const char *reference_path);
int test_nms(void);
int test_jpeg(const char *valid_path, const char *wrong_path);

int main(int argc, char **argv)
{
    const char *reference = argc > 1 ? argv[1] : NULL;
    const char *valid_jpeg = argc > 2 ? argv[2] : NULL;
    const char *wrong_jpeg = argc > 3 ? argv[3] : NULL;

    if (test_runtime() != 0) {
        return 1;
    }
    if (test_proto() != 0) {
        return 1;
    }
    if (test_queue() != 0) {
        return 1;
    }
    if (test_postprocess(reference) != 0) {
        return 1;
    }
    if (test_nms() != 0) {
        return 1;
    }
    if (test_jpeg(valid_jpeg, wrong_jpeg) != 0) {
        return 1;
    }
    printf("cafesort_tests: ALL OK\n");
    return 0;
}
