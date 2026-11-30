#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "hal/pwm.h"

#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define PWM_STACK_BYTES (64u * 1024u)
#define PWM_PRIORITY 30

static int64_t now_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static void timespec_add_ns(struct timespec *ts, int64_t ns)
{
    ts->tv_sec += (time_t)(ns / 1000000000LL);
    ts->tv_nsec += (long)(ns % 1000000000LL);
    while (ts->tv_nsec >= 1000000000L) {
        ts->tv_nsec -= 1000000000L;
        ts->tv_sec++;
    }
}

static int64_t timespec_to_ns(const struct timespec *ts)
{
    return (int64_t)ts->tv_sec * 1000000000LL + (int64_t)ts->tv_nsec;
}

static void sleep_until_ns(int64_t deadline_ns)
{
    struct timespec ts;
    int rc;

    ts.tv_sec = (time_t)(deadline_ns / 1000000000LL);
    ts.tv_nsec = (long)(deadline_ns % 1000000000LL);
    do {
        rc = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
    } while (rc == EINTR);
}

static void spin_until_ns(int64_t deadline_ns)
{
    while (now_ns() < deadline_ns) {
        /* Espera activa corta para el borde del pulso. */
    }
}

static void wait_until_ns(int64_t deadline_ns)
{
    const int64_t spin_ns = 200000LL;
    int64_t now = now_ns();
    if (deadline_ns - now > spin_ns) {
        sleep_until_ns(deadline_ns - spin_ns);
    }
    spin_until_ns(deadline_ns);
}

static void *pwm_thread(void *arg)
{
    cafesort_pwm_t *pwm = arg;
    struct timespec next;

    if (clock_gettime(CLOCK_MONOTONIC, &next) != 0) {
        return NULL;
    }
    timespec_add_ns(&next, CAFESORT_PWM_PERIOD_NS);

    for (;;) {
        int pulse0;
        int pulse1;
        int64_t scheduled;
        int64_t before;
        int emit0;
        int emit1;

        pthread_mutex_lock(&pwm->lock);
        if (pwm->stop) {
            pthread_mutex_unlock(&pwm->lock);
            break;
        }
        pulse0 = pwm->pulse_us[0];
        pulse1 = pwm->pulse_us[1];
        {
            int64_t t = now_ns();
            emit0 = pwm->hold_ns == 0 || t < pwm->active_until_ns[0];
            emit1 = pwm->hold_ns == 0 || t < pwm->active_until_ns[1];
        }
        pthread_mutex_unlock(&pwm->lock);

        wait_until_ns(timespec_to_ns(&next));
        scheduled = timespec_to_ns(&next);
        before = now_ns();
        if (before > scheduled) {
            uint64_t late = (uint64_t)(before - scheduled);
            pthread_mutex_lock(&pwm->lock);
            if (late > pwm->max_jitter_ns) {
                pwm->max_jitter_ns = late;
            }
            pthread_mutex_unlock(&pwm->lock);
        }

        if (emit0) {
            (void)cafesort_gpio_write(&pwm->gpio[CAFESORT_PWM_MADURO], 1);
            wait_until_ns(scheduled + (int64_t)pulse0 * 1000LL);
            (void)cafesort_gpio_write(&pwm->gpio[CAFESORT_PWM_MADURO], 0);
        }

        if (emit1) {
            int64_t start1 = scheduled + (int64_t)pulse0 * 1000LL;
            if (!emit0) {
                wait_until_ns(start1);
            }
            (void)cafesort_gpio_write(&pwm->gpio[CAFESORT_PWM_NEGRO], 1);
            wait_until_ns(start1 + (int64_t)pulse1 * 1000LL);
            (void)cafesort_gpio_write(&pwm->gpio[CAFESORT_PWM_NEGRO], 0);
        }

        pthread_mutex_lock(&pwm->lock);
        pwm->periods++;
        pthread_mutex_unlock(&pwm->lock);

        timespec_add_ns(&next, CAFESORT_PWM_PERIOD_NS);
        while (timespec_to_ns(&next) <= now_ns()) {
            timespec_add_ns(&next, CAFESORT_PWM_PERIOD_NS);
        }
    }

    (void)cafesort_gpio_write(&pwm->gpio[CAFESORT_PWM_MADURO], 0);
    (void)cafesort_gpio_write(&pwm->gpio[CAFESORT_PWM_NEGRO], 0);
    return NULL;
}

int cafesort_pwm_start(cafesort_pwm_t *pwm, int pin_maduro, int pin_negro)
{
    pthread_attr_t attr;
    struct sched_param sp;
    int rc;

    if (pwm == NULL || pin_maduro == pin_negro) {
        return -1;
    }

    memset(pwm, 0, sizeof(*pwm));
    pwm->pulse_us[CAFESORT_PWM_MADURO] = 1500;
    pwm->pulse_us[CAFESORT_PWM_NEGRO] = 1500;

    if (pthread_mutex_init(&pwm->lock, NULL) != 0) {
        return -1;
    }

    if (cafesort_gpio_open(&pwm->gpio[CAFESORT_PWM_MADURO], pin_maduro, 1) !=
        CAFESORT_GPIO_OK) {
        pthread_mutex_destroy(&pwm->lock);
        return -1;
    }
    if (cafesort_gpio_open(&pwm->gpio[CAFESORT_PWM_NEGRO], pin_negro, 1) !=
        CAFESORT_GPIO_OK) {
        cafesort_gpio_close(&pwm->gpio[CAFESORT_PWM_MADURO]);
        pthread_mutex_destroy(&pwm->lock);
        return -1;
    }

    pwm->ready = 1;

    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, PWM_STACK_BYTES);
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = PWM_PRIORITY;
    pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
    pthread_attr_setschedparam(&attr, &sp);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);

    rc = pthread_create(&pwm->thread, &attr, pwm_thread, pwm);
    pthread_attr_destroy(&attr);

    if (rc != 0) {
        /* En host sin CAP_SYS_NICE, SCHED_FIFO falla con EPERM. */
        fprintf(stderr,
                "PWM: SCHED_FIFO no disponible (%s); usando SCHED_OTHER\n",
                strerror(rc));
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, PWM_STACK_BYTES);
        rc = pthread_create(&pwm->thread, &attr, pwm_thread, pwm);
        pthread_attr_destroy(&attr);
    }

    if (rc != 0) {
        cafesort_gpio_close(&pwm->gpio[CAFESORT_PWM_MADURO]);
        cafesort_gpio_close(&pwm->gpio[CAFESORT_PWM_NEGRO]);
        pthread_mutex_destroy(&pwm->lock);
        pwm->ready = 0;
        return -1;
    }

    pwm->thread_started = 1;
    return 0;
}

int cafesort_pwm_set_pulse(cafesort_pwm_t *pwm, int servo, int pulse_us)
{
    if (pwm == NULL || !pwm->ready || servo < 0 ||
        servo >= CAFESORT_PWM_COUNT ||
        pulse_us < CAFESORT_PWM_MIN_US || pulse_us > CAFESORT_PWM_MAX_US) {
        return -1;
    }

    pthread_mutex_lock(&pwm->lock);
    pwm->pulse_us[servo] = pulse_us;
    pwm->active_until_ns[servo] = now_ns() + pwm->hold_ns;
    pthread_mutex_unlock(&pwm->lock);
    return 0;
}

void cafesort_pwm_set_hold_ms(cafesort_pwm_t *pwm, int hold_ms)
{
    int64_t until;

    if (pwm == NULL || !pwm->ready) {
        return;
    }
    pthread_mutex_lock(&pwm->lock);
    pwm->hold_ns = hold_ms > 0 ? (int64_t)hold_ms * 1000000LL : 0;
    until = now_ns() + pwm->hold_ns;
    for (int i = 0; i < CAFESORT_PWM_COUNT; i++) {
        pwm->active_until_ns[i] = until;
    }
    pthread_mutex_unlock(&pwm->lock);
}

int cafesort_pwm_get_pulse(cafesort_pwm_t *pwm, int servo)
{
    int pulse;

    if (pwm == NULL || !pwm->ready || servo < 0 ||
        servo >= CAFESORT_PWM_COUNT) {
        return -1;
    }

    pthread_mutex_lock(&pwm->lock);
    pulse = pwm->pulse_us[servo];
    pthread_mutex_unlock(&pwm->lock);
    return pulse;
}

uint64_t cafesort_pwm_periods(cafesort_pwm_t *pwm)
{
    uint64_t periods;

    if (pwm == NULL || !pwm->ready) {
        return 0;
    }
    pthread_mutex_lock(&pwm->lock);
    periods = pwm->periods;
    pthread_mutex_unlock(&pwm->lock);
    return periods;
}

uint64_t cafesort_pwm_max_jitter_ns(cafesort_pwm_t *pwm)
{
    uint64_t jitter;

    if (pwm == NULL || !pwm->ready) {
        return 0;
    }
    pthread_mutex_lock(&pwm->lock);
    jitter = pwm->max_jitter_ns;
    pthread_mutex_unlock(&pwm->lock);
    return jitter;
}

void cafesort_pwm_stop(cafesort_pwm_t *pwm)
{
    if (pwm == NULL) {
        return;
    }
    if (pwm->ready) {
        pthread_mutex_lock(&pwm->lock);
        pwm->stop = 1;
        pthread_mutex_unlock(&pwm->lock);

        if (pwm->thread_started) {
            pthread_join(pwm->thread, NULL);
            pwm->thread_started = 0;
        }

        (void)cafesort_gpio_write(&pwm->gpio[CAFESORT_PWM_MADURO], 0);
        (void)cafesort_gpio_write(&pwm->gpio[CAFESORT_PWM_NEGRO], 0);
        cafesort_gpio_close(&pwm->gpio[CAFESORT_PWM_MADURO]);
        cafesort_gpio_close(&pwm->gpio[CAFESORT_PWM_NEGRO]);
        pthread_mutex_destroy(&pwm->lock);
        pwm->ready = 0;
    }
}
