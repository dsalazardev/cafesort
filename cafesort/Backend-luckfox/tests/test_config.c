#include "core/config.h"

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
    cafesort_config_t cfg;
    char error[128];

    cafesort_config_defaults(&cfg);
    CHECK(cfg.port == 5000);
    CHECK(cfg.pin_step == 66);
    CHECK(cfg.pin_ir == 55);
    CHECK(cfg.frame_max_age_ms == 250);

    CHECK(cafesort_config_load("/tmp/cafesort-no-such.conf", &cfg, error,
                               sizeof(error)) == 0);
    CHECK(cfg.port == 5000);

    write_file("/tmp/cafesort-config-valid.conf",
               "port=6000\nbelt_speed_m_s=0.08\nservo_closed_us=1100\n"
               "servo_open_us=1900\nreaction_ms=450\n"
               "step_gpio=66\ndir_gpio=67\nservo_rechazo_gpio=59\n");
    CHECK(cafesort_config_load("/tmp/cafesort-config-valid.conf", &cfg, error,
                               sizeof(error)) == 0);
    CHECK(cfg.port == 6000);
    CHECK(cfg.belt_speed_m_s > 0.079 && cfg.belt_speed_m_s < 0.081);
    CHECK(cfg.servo_closed_us == 1100);
    CHECK(cfg.servo_open_us == 1900);
    CHECK(cfg.pin_step == 66);
    CHECK(cfg.pin_servo_negro == 59);

    write_file("/tmp/cafesort-config-bad.conf", "port=6000\nbelt_speed_m_s=5\n");
    CHECK(cafesort_config_load("/tmp/cafesort-config-bad.conf", &cfg, error,
                               sizeof(error)) != 0);

    write_file("/tmp/cafesort-config-line.conf", "port=6000\nesto-no-va\n");
    CHECK(cafesort_config_load("/tmp/cafesort-config-line.conf", &cfg, error,
                               sizeof(error)) != 0);

    write_file("/tmp/cafesort-config-pins.conf",
               "pin_step=66\npin_dir=66\n");
    CHECK(cafesort_config_load("/tmp/cafesort-config-pins.conf", &cfg, error,
                               sizeof(error)) != 0);

    unlink("/tmp/cafesort-config-valid.conf");
    unlink("/tmp/cafesort-config-bad.conf");
    unlink("/tmp/cafesort-config-line.conf");
    unlink("/tmp/cafesort-config-pins.conf");

    if (failures == 0) {
        printf("test_config: PASS\n");
    }
    return failures == 0 ? 0 : 1;
}
