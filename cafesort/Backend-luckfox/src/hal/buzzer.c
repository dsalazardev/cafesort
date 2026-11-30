#include "hal/buzzer.h"

#include <string.h>

int cafesort_buzzer_open(cafesort_buzzer_t *buzzer, int pin)
{
    if (buzzer == NULL) {
        return -1;
    }
    memset(buzzer, 0, sizeof(*buzzer));
    if (cafesort_gpio_open(&buzzer->gpio, pin, 1) != CAFESORT_GPIO_OK) {
        return -1;
    }
    buzzer->ready = 1;
    if (cafesort_gpio_write(&buzzer->gpio, 0) != CAFESORT_GPIO_OK) {
        cafesort_gpio_close(&buzzer->gpio);
        memset(buzzer, 0, sizeof(*buzzer));
        return -1;
    }
    return 0;
}

int cafesort_buzzer_set(cafesort_buzzer_t *buzzer, int on)
{
    if (buzzer == NULL || !buzzer->ready) {
        return -1;
    }
    return cafesort_gpio_write(&buzzer->gpio, on);
}

void cafesort_buzzer_close(cafesort_buzzer_t *buzzer)
{
    if (buzzer == NULL) {
        return;
    }
    if (buzzer->ready) {
        (void)cafesort_gpio_write(&buzzer->gpio, 0);
    }
    cafesort_gpio_close(&buzzer->gpio);
    memset(buzzer, 0, sizeof(*buzzer));
}
