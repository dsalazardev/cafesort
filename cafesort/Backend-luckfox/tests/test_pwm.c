#include "gpio_sim.h"

#include "hal/pwm.h"

#include <errno.h>
#include <stdio.h>
#include <time.h>

static int failures;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            failures++;                                                    \
        }                                                                  \
    } while (0)

static void sleep_ms(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
        /* Reintentar. */
    }
}

int main(void)
{
    cafesort_pwm_t pwm;

    gpio_sim_reset();
    CHECK(cafesort_pwm_start(&pwm, 58, 59) == 0);
    CHECK(cafesort_pwm_set_pulse(&pwm, CAFESORT_PWM_MADURO, 1000) == 0);
    CHECK(cafesort_pwm_set_pulse(&pwm, CAFESORT_PWM_NEGRO, 2000) == 0);
    CHECK(cafesort_pwm_get_pulse(&pwm, CAFESORT_PWM_MADURO) == 1000);
    CHECK(cafesort_pwm_get_pulse(&pwm, CAFESORT_PWM_NEGRO) == 2000);

    sleep_ms(80);

    CHECK(cafesort_pwm_periods(&pwm) > 0);
    CHECK(gpio_sim_write_count_pin(58) > 0);
    CHECK(gpio_sim_write_count_pin(59) > 0);
    CHECK(gpio_sim_is_exported(58) == 1);
    CHECK(gpio_sim_is_exported(59) == 1);

    cafesort_pwm_stop(&pwm);
    CHECK(gpio_sim_get_value(58) == 0);
    CHECK(gpio_sim_get_value(59) == 0);
    CHECK(gpio_sim_is_exported(58) == 0);
    CHECK(gpio_sim_is_exported(59) == 0);

    gpio_sim_reset();
    CHECK(cafesort_pwm_start(&pwm, 58, 59) == 0);
    CHECK(cafesort_pwm_set_pulse(&pwm, CAFESORT_PWM_MADURO, 999) != 0);
    CHECK(cafesort_pwm_set_pulse(&pwm, CAFESORT_PWM_NEGRO, 2001) != 0);
    CHECK(cafesort_pwm_set_pulse(&pwm, 2, 1500) != 0);
    cafesort_pwm_stop(&pwm);

    /* Ventana de pulsos: tras hold_ms la senal queda baja; una orden nueva
     * reactiva los pulsos solo de ese servo. */
    gpio_sim_reset();
    CHECK(cafesort_pwm_start(&pwm, 58, 59) == 0);
    cafesort_pwm_set_hold_ms(&pwm, 100);
    sleep_ms(250);
    {
        int w58 = gpio_sim_write_count_pin(58);
        int w59 = gpio_sim_write_count_pin(59);
        sleep_ms(120);
        CHECK(gpio_sim_write_count_pin(58) == w58);
        CHECK(gpio_sim_write_count_pin(59) == w59);
        CHECK(gpio_sim_get_value(58) == 0);
        CHECK(cafesort_pwm_set_pulse(&pwm, CAFESORT_PWM_MADURO, 2000) == 0);
        sleep_ms(80);
        CHECK(gpio_sim_write_count_pin(58) > w58);
        CHECK(gpio_sim_write_count_pin(59) == w59);
    }
    cafesort_pwm_stop(&pwm);

    printf("test_pwm: %d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
