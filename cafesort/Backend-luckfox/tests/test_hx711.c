#include "hal/hx711.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static void write_file(const char *path, const char *text)
{
    FILE *file = fopen(path, "w");
    if (file != NULL) {
        fputs(text, file);
        fclose(file);
    }
}

int main(void)
{
    const char *cal_path = "/tmp/cafesort-hx711-cal.txt";
    const char *bad_path = "/tmp/cafesort-hx711-bad.txt";
    cafesort_hx711_t hx;

    memset(&hx, 0, sizeof(hx));

    /* Sin abrir ni calibrar, el peso no es válido. */
    CHECK(isnan(cafesort_hx711_weight(&hx, 1000)));
    hx.ready = 1;
    CHECK(isnan(cafesort_hx711_weight(&hx, 1000)));

    /* Calibración válida: offset 1000, 500 counts/g. */
    write_file(cal_path, "1000 500\n");
    CHECK(cafesort_hx711_load_cal(&hx, cal_path) == 0);
    CHECK(hx.calibrated == 1);
    CHECK(hx.offset == 1000);
    CHECK(fabs(hx.scale_counts_per_g - 500.0) < 0.001);
    CHECK(fabs(cafesort_hx711_weight(&hx, 6000) - 10.0) < 0.001);
    CHECK(fabs(cafesort_hx711_weight(&hx, 500) + 1.0) < 0.001);

    /* Escala cero o archivo incompleto: no se acepta. */
    write_file(bad_path, "1000 0\n");
    CHECK(cafesort_hx711_load_cal(&hx, bad_path) != 0);
    write_file(bad_path, "1000\n");
    CHECK(cafesort_hx711_load_cal(&hx, bad_path) != 0);
    CHECK(cafesort_hx711_load_cal(&hx, "/tmp/cafesort-hx711-missing.txt") != 0);

    /* Guardar y volver a cargar conserva offset y escala. */
    hx.offset = 1234;
    hx.scale_counts_per_g = 321.5;
    CHECK(cafesort_hx711_save_cal(&hx, cal_path) == 0);
    memset(&hx, 0, sizeof(hx));
    CHECK(cafesort_hx711_load_cal(&hx, cal_path) == 0);
    CHECK(hx.offset == 1234);
    CHECK(fabs(hx.scale_counts_per_g - 321.5) < 0.001);

    unlink(cal_path);
    unlink(bad_path);

    if (failures == 0) {
        printf("test_hx711: PASS\n");
    }
    return failures == 0 ? 0 : 1;
}
