#include "gpio_sim.h"

#include "hal/buzzer.h"
#include "hal/gpio.h"
#include "hal/ir.h"
#include "hal/leds.h"

#include <stdio.h>

static int failures;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            failures++;                                                    \
        }                                                                  \
    } while (0)

static void test_gpio(void)
{
    cafesort_gpio_t gpio;

    gpio_sim_reset();

    CHECK(cafesort_gpio_open(&gpio, 58, 1) == CAFESORT_GPIO_OK);
    CHECK(gpio_sim_is_exported(58) == 1);
    CHECK(cafesort_gpio_write(&gpio, 1) == CAFESORT_GPIO_OK);
    CHECK(gpio_sim_get_value(58) == 1);
    cafesort_gpio_close(&gpio);
    CHECK(gpio_sim_is_exported(58) == 0);

    CHECK(cafesort_gpio_open(&gpio, -1, 1) == CAFESORT_GPIO_ERR_INVALID);

    CHECK(cafesort_gpio_open(&gpio, 55, 0) == CAFESORT_GPIO_OK);
    gpio_sim_set_input(55, 0);
    CHECK(cafesort_gpio_read(&gpio) == 0);
    gpio_sim_set_input(55, 1);
    CHECK(cafesort_gpio_read(&gpio) == 1);
    CHECK(cafesort_gpio_write(&gpio, 1) == CAFESORT_GPIO_ERR_INVALID);
    cafesort_gpio_close(&gpio);
    CHECK(gpio_sim_is_exported(55) == 0);
}

static void test_ir_debounce(void)
{
    cafesort_ir_t ir;
    cafesort_ir_event_t event;

    gpio_sim_reset();
    gpio_sim_set_input(55, 1);

    CHECK(cafesort_ir_open(&ir, 55, 1) == 0);
    int opens_after_open = gpio_sim_open_count();
    CHECK(cafesort_ir_poll(&ir, 0, &event) == 0);

    gpio_sim_set_input(55, 0);
    CHECK(cafesort_ir_poll(&ir, 1000000ULL, &event) == 0);
    gpio_sim_set_input(55, 1);
    CHECK(cafesort_ir_poll(&ir, 3000000ULL, &event) == 0);
    gpio_sim_set_input(55, 0);
    CHECK(cafesort_ir_poll(&ir, 5000000ULL, &event) == 0);
    gpio_sim_set_input(55, 1);
    CHECK(cafesort_ir_poll(&ir, 7000000ULL, &event) == 0);
    gpio_sim_set_input(55, 0);
    CHECK(cafesort_ir_poll(&ir, 9000000ULL, &event) == 0);

    CHECK(cafesort_ir_poll(&ir, 29000000ULL, &event) == 1);
    CHECK(event.active == 1);
    CHECK(event.timestamp_ns == 9000000ULL);

    CHECK(cafesort_ir_poll(&ir, 30000000ULL, &event) == 0);

    gpio_sim_set_input(55, 1);
    CHECK(cafesort_ir_poll(&ir, 31000000ULL, &event) == 0);
    CHECK(cafesort_ir_poll(&ir, 51000000ULL, &event) == 1);
    CHECK(event.active == 0);
    CHECK(gpio_sim_open_count() == opens_after_open);

    cafesort_ir_close(&ir);
    CHECK(gpio_sim_is_exported(55) == 0);
}

static void test_leds(void)
{
    cafesort_leds_t leds;

    gpio_sim_reset();
    CHECK(cafesort_leds_open(&leds, 64, 65, 70) == 0);

    CHECK(cafesort_leds_apply_class(&leds, "maduro") == 0);
    CHECK(gpio_sim_get_value(64) == 1);
    CHECK(gpio_sim_get_value(65) == 0);
    CHECK(gpio_sim_get_value(70) == 0);

    CHECK(cafesort_leds_apply_class(&leds, "pinton") == 0);
    CHECK(gpio_sim_get_value(64) == 0);
    CHECK(gpio_sim_get_value(65) == 1);
    CHECK(gpio_sim_get_value(70) == 0);

    CHECK(cafesort_leds_apply_class(&leds, "verde") == 0);
    CHECK(gpio_sim_get_value(64) == 0);
    CHECK(gpio_sim_get_value(65) == 1);
    CHECK(gpio_sim_get_value(70) == 0);

    CHECK(cafesort_leds_apply_class(&leds, "negro") == 0);
    CHECK(gpio_sim_get_value(64) == 0);
    CHECK(gpio_sim_get_value(65) == 0);
    CHECK(gpio_sim_get_value(70) == 1);

    CHECK(cafesort_leds_apply_class(&leds, "otro") == 0);
    CHECK(gpio_sim_get_value(64) == 0);
    CHECK(gpio_sim_get_value(65) == 0);
    CHECK(gpio_sim_get_value(70) == 0);

    cafesort_leds_close(&leds);
    CHECK(gpio_sim_is_exported(64) == 0);
    CHECK(gpio_sim_is_exported(65) == 0);
    CHECK(gpio_sim_is_exported(70) == 0);
}

static void test_buzzer(void)
{
    cafesort_buzzer_t buzzer;

    gpio_sim_reset();
    CHECK(cafesort_buzzer_open(&buzzer, 48) == 0);
    CHECK(cafesort_buzzer_set(&buzzer, 1) == 0);
    CHECK(gpio_sim_get_value(48) == 1);
    cafesort_buzzer_close(&buzzer);
    CHECK(gpio_sim_get_value(48) == 0);
    CHECK(gpio_sim_is_exported(48) == 0);
}

int main(void)
{
    test_gpio();
    test_ir_debounce();
    test_leds();
    test_buzzer();

    CHECK(gpio_sim_is_exported(66) == 0);
    CHECK(gpio_sim_is_exported(67) == 0);

    printf("test_hal: %d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
