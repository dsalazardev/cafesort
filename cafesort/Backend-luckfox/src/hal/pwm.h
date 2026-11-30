#ifndef CAFESORT_PWM_H
#define CAFESORT_PWM_H

#include "hal/gpio.h"

#include <pthread.h>
#include <stdint.h>

#define CAFESORT_PWM_MADURO 0
#define CAFESORT_PWM_NEGRO 1
#define CAFESORT_PWM_COUNT 2
#define CAFESORT_PWM_PERIOD_NS 20000000LL
#define CAFESORT_PWM_MIN_US 1000
#define CAFESORT_PWM_MAX_US 2000

typedef struct {
    cafesort_gpio_t gpio[CAFESORT_PWM_COUNT];
    pthread_t thread;
    pthread_mutex_t lock;
    int pulse_us[CAFESORT_PWM_COUNT];
    /* Pulsos solo hasta active_until_ns tras cada orden si hold_ns>0;
     * despues la senal queda en bajo y el servo deja de "buscar". */
    int64_t active_until_ns[CAFESORT_PWM_COUNT];
    int64_t hold_ns;
    int stop;
    int thread_started;
    int ready;
    uint64_t periods;
    uint64_t max_jitter_ns;
} cafesort_pwm_t;

int cafesort_pwm_start(cafesort_pwm_t *pwm, int pin_maduro, int pin_negro);
int cafesort_pwm_set_pulse(cafesort_pwm_t *pwm, int servo, int pulse_us);
int cafesort_pwm_get_pulse(cafesort_pwm_t *pwm, int servo);
/* hold_ms=0: pulsos continuos (io --test). >0: pulsos solo hold_ms tras
 * cada set_pulse; reinicia la ventana de ambos servos al llamarse. */
void cafesort_pwm_set_hold_ms(cafesort_pwm_t *pwm, int hold_ms);
uint64_t cafesort_pwm_periods(cafesort_pwm_t *pwm);
uint64_t cafesort_pwm_max_jitter_ns(cafesort_pwm_t *pwm);
void cafesort_pwm_stop(cafesort_pwm_t *pwm);

#endif
