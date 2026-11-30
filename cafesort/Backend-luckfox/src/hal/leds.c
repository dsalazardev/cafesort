#include "hal/leds.h"

#include <string.h>

int cafesort_leds_open(cafesort_leds_t *leds, int pin_verde, int pin_amarillo,
                       int pin_rojo)
{
    if (leds == NULL) {
        return -1;
    }
    memset(leds, 0, sizeof(*leds));

    if (cafesort_gpio_open(&leds->gpio[CAFESORT_LED_VERDE], pin_verde, 1) !=
        CAFESORT_GPIO_OK) {
        return -1;
    }
    if (cafesort_gpio_open(&leds->gpio[CAFESORT_LED_AMARILLO], pin_amarillo, 1) !=
        CAFESORT_GPIO_OK) {
        cafesort_gpio_close(&leds->gpio[CAFESORT_LED_VERDE]);
        return -1;
    }
    if (cafesort_gpio_open(&leds->gpio[CAFESORT_LED_ROJO], pin_rojo, 1) !=
        CAFESORT_GPIO_OK) {
        cafesort_gpio_close(&leds->gpio[CAFESORT_LED_VERDE]);
        cafesort_gpio_close(&leds->gpio[CAFESORT_LED_AMARILLO]);
        return -1;
    }

    leds->ready = 1;
    if (cafesort_leds_all_off(leds) != 0) {
        cafesort_leds_close(leds);
        return -1;
    }
    return 0;
}

int cafesort_leds_set(cafesort_leds_t *leds, cafesort_led_t led, int on)
{
    if (leds == NULL || !leds->ready || led < 0 || led >= CAFESORT_LED_COUNT) {
        return -1;
    }
    return cafesort_gpio_write(&leds->gpio[led], on);
}

int cafesort_leds_all_off(cafesort_leds_t *leds)
{
    int rc = 0;

    if (leds == NULL || !leds->ready) {
        return -1;
    }
    for (int i = 0; i < CAFESORT_LED_COUNT; i++) {
        if (cafesort_gpio_write(&leds->gpio[i], 0) != CAFESORT_GPIO_OK) {
            rc = -1;
        }
    }
    return rc;
}

int cafesort_leds_apply_class(cafesort_leds_t *leds, const char *class_name)
{
    cafesort_led_t target;
    int has_target = 1;

    if (leds == NULL || !leds->ready) {
        return -1;
    }

    if (class_name == NULL) {
        has_target = 0;
        target = CAFESORT_LED_VERDE;
    } else if (strcmp(class_name, "maduro") == 0) {
        target = CAFESORT_LED_VERDE;
    } else if (strcmp(class_name, "pinton") == 0 ||
               strcmp(class_name, "verde") == 0) {
        target = CAFESORT_LED_AMARILLO;
    } else if (strcmp(class_name, "negro") == 0) {
        target = CAFESORT_LED_ROJO;
    } else {
        has_target = 0;
        target = CAFESORT_LED_VERDE;
    }

    if (cafesort_leds_all_off(leds) != 0) {
        return -1;
    }
    if (has_target) {
        return cafesort_leds_set(leds, target, 1);
    }
    return 0;
}

void cafesort_leds_close(cafesort_leds_t *leds)
{
    if (leds == NULL) {
        return;
    }
    if (leds->ready) {
        (void)cafesort_leds_all_off(leds);
    }
    for (int i = 0; i < CAFESORT_LED_COUNT; i++) {
        cafesort_gpio_close(&leds->gpio[i]);
    }
    memset(leds, 0, sizeof(*leds));
}
