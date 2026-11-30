#include "npu/rknn_engine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    unsigned init;
    unsigned destroy;
    unsigned create;
    unsigned destroy_mem;
    unsigned set_io;
    unsigned run;
    unsigned dlclose;
} fake_counts_t;

static int read_counts(const char *path, fake_counts_t *c)
{
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        return -1;
    }
    memset(c, 0, sizeof(*c));
    if (fscanf(f, "init=%u\n", &c->init) != 1 ||
        fscanf(f, "destroy=%u\n", &c->destroy) != 1 ||
        fscanf(f, "create=%u\n", &c->create) != 1 ||
        fscanf(f, "destroy_mem=%u\n", &c->destroy_mem) != 1 ||
        fscanf(f, "set_io=%u\n", &c->set_io) != 1 ||
        fscanf(f, "run=%u\n", &c->run) != 1 ||
        fscanf(f, "dlclose=%u\n", &c->dlclose) != 1) {
        fclose(f);
        return -1;
    }
    fclose(f);
    return 0;
}

static int open_close_once(const char *model, const char *fake)
{
    rknn_engine_t *engine = NULL;
    (void)fake;
    if (rknn_engine_open(&engine, model) != 0) {
        fprintf(stderr, "test_close: open fallo\n");
        return -1;
    }
    rknn_engine_close(engine);
    return 0;
}

int main(int argc, char **argv)
{
    char state[256];
    fake_counts_t first;
    fake_counts_t after;
    const char *fake = argc > 1 ? argv[1] : NULL;
    const char *model = argc > 2 ? argv[2] : NULL;

    if (fake == NULL || model == NULL) {
        fprintf(stderr, "test_close: faltan fake.so/model\n");
        return 2;
    }
    snprintf(state, sizeof(state), "/tmp/cafesort_fake_state_%ld.txt",
             (long)getpid());
    unlink(state);
    if (setenv("CAFESORT_RKNN_LIB", fake, 1) != 0 ||
        setenv("FAKE_RKNN_STATE", state, 1) != 0) {
        fprintf(stderr, "test_close: setenv fallo\n");
        return 1;
    }

    if (open_close_once(model, fake) != 0 ||
        read_counts(state, &first) != 0) {
        fprintf(stderr, "test_close: no pude leer el primer cierre\n");
        return 1;
    }
    if (first.create != 7 || first.set_io != 7 ||
        first.destroy_mem != 7 || first.destroy != 1 ||
        first.dlclose != 1) {
        fprintf(stderr,
                "test_close: primer cierre create=%u set=%u dmem=%u destroy=%u dlclose=%u\n",
                first.create, first.set_io, first.destroy_mem,
                first.destroy, first.dlclose);
        return 1;
    }

    for (int i = 0; i < 20; i++) {
        if (open_close_once(model, fake) != 0) {
            return 1;
        }
    }
    if (read_counts(state, &after) != 0) {
        fprintf(stderr, "test_close: no pude leer el cierre 21\n");
        return 1;
    }
    if (after.create - first.create != 20 * 7 ||
        after.set_io - first.set_io != 20 * 7 ||
        after.destroy_mem - first.destroy_mem != 20 * 7 ||
        after.destroy - first.destroy != 20 ||
        after.dlclose - first.dlclose != 20) {
        fprintf(stderr,
                "test_close: deriva create=%u set=%u dmem=%u destroy=%u dlclose=%u\n",
                after.create - first.create,
                after.set_io - first.set_io,
                after.destroy_mem - first.destroy_mem,
                after.destroy - first.destroy,
                after.dlclose - first.dlclose);
        return 1;
    }

    printf("test_close: OK (1 cierre + 20 ciclos; mems=21x7, ctx=21x1, dlclose=21)\n");
    return 0;
}
