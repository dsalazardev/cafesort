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
    CHECK(cfg.frame_max_age_ms == 550);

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

    /* FW-06: defaults, claves validas y corruptas. */
    cafesort_config_defaults(&cfg);
    CHECK(cfg.telemetry_enabled == 1);
    CHECK(strcmp(cfg.telemetry_host, "192.168.137.1") == 0);
    CHECK(cfg.telemetry_port == 8000);
    CHECK(cfg.telemetry_period_ms == 5000);
    CHECK(cfg.telemetry_queue == 64);
    write_file("/tmp/cafesort-config-tel.conf",
               "telemetry_enabled=0\ntelemetry_host=10.0.0.5\n"
               "telemetry_port=8080\ntelemetry_period_ms=2000\n"
               "telemetry_queue=16\n");
    CHECK(cafesort_config_load("/tmp/cafesort-config-tel.conf", &cfg, error,
                               sizeof(error)) == 0);
    CHECK(cfg.telemetry_enabled == 0);
    CHECK(strcmp(cfg.telemetry_host, "10.0.0.5") == 0);
    CHECK(cfg.telemetry_port == 8080);
    CHECK(cfg.telemetry_period_ms == 2000);
    CHECK(cfg.telemetry_queue == 16);
    {
        static const char *const bad[] = {
            "telemetry_host=pc.local\n", "telemetry_host=300.1.1.1\n",
            "telemetry_host=1.2.3\n", "telemetry_port=0\n",
            "telemetry_period_ms=10\n", "telemetry_queue=65\n",
            "telemetry_queue=0\n", "telemetry_enabled=2\n",
            "telemetry_enabled=si\n"};
        for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
            write_file("/tmp/cafesort-config-tel.conf", bad[i]);
            CHECK(cafesort_config_load("/tmp/cafesort-config-tel.conf", &cfg,
                                       error, sizeof(error)) != 0);
        }
    }
    unlink("/tmp/cafesort-config-tel.conf");

    /* Servos por compuerta, montados en espejo (desvio < reposo permitido). */
    write_file("/tmp/cafesort-config-servo.conf",
               "servo_rechazo_closed_us=1750\nservo_rechazo_open_us=1250\n"
               "servo_maduro_closed_us=1500\nservo_maduro_open_us=2000\n");
    CHECK(cafesort_config_load("/tmp/cafesort-config-servo.conf", &cfg, error,
                               sizeof(error)) == 0);
    CHECK(cafesort_config_servo_us(&cfg, 1, 0) == 1750);
    CHECK(cafesort_config_servo_us(&cfg, 1, 1) == 1250);
    CHECK(cafesort_config_servo_us(&cfg, 0, 0) == 1500);
    CHECK(cafesort_config_servo_us(&cfg, 0, 1) == 2000);
    cafesort_config_defaults(&cfg);
    CHECK(cafesort_config_servo_us(&cfg, 0, 0) == 1000); /* hereda global */
    write_file("/tmp/cafesort-config-servo.conf",
               "servo_negro_closed_us=1500\nservo_negro_open_us=1500\n");
    CHECK(cafesort_config_load("/tmp/cafesort-config-servo.conf", &cfg, error,
                               sizeof(error)) != 0);
    write_file("/tmp/cafesort-config-servo.conf", "servo_negro_open_us=2600\n");
    CHECK(cafesort_config_load("/tmp/cafesort-config-servo.conf", &cfg, error,
                               sizeof(error)) != 0);
    unlink("/tmp/cafesort-config-servo.conf");

    unlink("/tmp/cafesort-config-valid.conf");
    unlink("/tmp/cafesort-config-bad.conf");
    unlink("/tmp/cafesort-config-line.conf");
    unlink("/tmp/cafesort-config-pins.conf");

    if (failures == 0) {
        printf("test_config: PASS\n");
    }
    return failures == 0 ? 0 : 1;
}
