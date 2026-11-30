#ifndef CAFESORT_BUZZER_H
#define CAFESORT_BUZZER_H

#include "hal/gpio.h"

typedef struct {
    cafesort_gpio_t gpio;
    int ready;
} cafesort_buzzer_t;

int cafesort_buzzer_open(cafesort_buzzer_t *buzzer, int pin);
int cafesort_buzzer_set(cafesort_buzzer_t *buzzer, int on);
void cafesort_buzzer_close(cafesort_buzzer_t *buzzer);

#endif
