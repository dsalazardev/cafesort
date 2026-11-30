#ifndef CAFESORT_LEDS_H
#define CAFESORT_LEDS_H

#include "hal/gpio.h"

typedef enum {
    CAFESORT_LED_VERDE = 0,
    CAFESORT_LED_AMARILLO = 1,
    CAFESORT_LED_ROJO = 2,
    CAFESORT_LED_COUNT = 3
} cafesort_led_t;

typedef struct {
    cafesort_gpio_t gpio[CAFESORT_LED_COUNT];
    int ready;
} cafesort_leds_t;

int cafesort_leds_open(cafesort_leds_t *leds, int pin_verde, int pin_amarillo,
                       int pin_rojo);
int cafesort_leds_set(cafesort_leds_t *leds, cafesort_led_t led, int on);
int cafesort_leds_all_off(cafesort_leds_t *leds);
int cafesort_leds_apply_class(cafesort_leds_t *leds, const char *class_name);
void cafesort_leds_close(cafesort_leds_t *leds);

#endif
