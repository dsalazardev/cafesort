#include "core/motor.h"
#include "gpio_sim.h"

#include <math.h>
#include <stdio.h>

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            failures++;                                                        \
        }                                                                      \
    } while (0)

int main(void)
{
    double speed = 0.0;
    double early;

    early = cafesort_motor_ramp_next(0.0, 2000.0, 2000.0, 0.0005);
    CHECK(early > 0.0 && early < 2.0);

    for (int i = 0; i < 2000; i++) {
        speed = cafesort_motor_ramp_next(speed, 2000.0, 2000.0, 0.0005);
    }
    CHECK(fabs(speed - 2000.0) < 0.01);

    for (int i = 0; i < 2000; i++) {
        speed = cafesort_motor_ramp_next(speed, 0.0, 2000.0, 0.0005);
    }
    CHECK(speed == 0.0);

    gpio_sim_reset();
    cafesort_motor_t motor;
    CHECK(cafesort_motor_open(&motor, 66, 67) == 0);
    cafesort_motor_set_direction(&motor, 1);
    cafesort_motor_start(&motor, 2000.0, 2000.0);
    for (int i = 0; i < 80; i++) {
        cafesort_motor_tick(&motor, 0.0005);
    }
    CHECK(cafesort_motor_steps(&motor) > 0);
    CHECK(cafesort_motor_steps(&motor) <= 80);
    cafesort_motor_estop(&motor);
    CHECK(gpio_sim_get_value(66) == 0);
    CHECK(gpio_sim_get_value(67) == 1);
    cafesort_motor_close(&motor);
    CHECK(gpio_sim_is_exported(66) == 0);
    CHECK(gpio_sim_is_exported(67) == 0);

    if (failures == 0) {
        printf("test_motor: PASS\n");
    }
    return failures == 0 ? 0 : 1;
}
