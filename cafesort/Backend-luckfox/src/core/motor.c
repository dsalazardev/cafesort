#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "core/motor.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define STEP_HIGH_NS 10000L
#define STEP_LOW_GAP_NS 10000L

static uint64_t now_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void sleep_until_ns(uint64_t deadline_ns)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(deadline_ns / 1000000000ULL);
    ts.tv_nsec = (long)(deadline_ns % 1000000000ULL);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
        /* Reintentar. */
    }
}

static void pulse_high(void)
{
    uint64_t deadline = now_ns() + (uint64_t)STEP_HIGH_NS;
    while (now_ns() < deadline) {
        /* Espera activa: nanosleep de 100 us en esta placa se pasa de 500 us. */
    }
}

static void pulse_low_gap(void)
{
    uint64_t deadline = now_ns() + (uint64_t)STEP_LOW_GAP_NS;
    while (now_ns() < deadline) {
        /* A4988 exige >=1 us en bajo entre flancos; se deja margen. */
    }
}

double cafesort_motor_ramp_next(double speed, double target, double accel,
                                double dt_s)
{
    double delta;

    if (dt_s <= 0.0 || accel <= 0.0) {
        return speed;
    }
    if (speed < 0.0) {
        speed = 0.0;
    }
    delta = accel * dt_s;
    if (speed < target) {
        speed += delta;
        if (speed > target) {
            speed = target;
        }
    } else if (speed > target) {
        speed -= delta;
        if (speed < target) {
            speed = target;
        }
    }
    if (speed < 0.5 && target <= 0.0) {
        speed = 0.0;
    }
    return speed;
}

int cafesort_motor_open(cafesort_motor_t *motor, int step_pin, int dir_pin)
{
    if (motor == NULL || step_pin == dir_pin) {
        return -1;
    }
    memset(motor, 0, sizeof(*motor));
    motor->direction = 1;
    if (cafesort_gpio_open(&motor->step, step_pin, 1) != CAFESORT_GPIO_OK) {
        return -1;
    }
    if (cafesort_gpio_open(&motor->dir, dir_pin, 1) != CAFESORT_GPIO_OK) {
        cafesort_gpio_close(&motor->step);
        return -1;
    }
    (void)cafesort_gpio_write(&motor->step, 0);
    (void)cafesort_gpio_write(&motor->dir, 1);
    motor->ready = 1;
    return 0;
}

void cafesort_motor_set_direction(cafesort_motor_t *motor, int direction)
{
    if (motor == NULL || !motor->ready) {
        return;
    }
    direction = direction ? 1 : 0;
    if (motor->direction != direction) {
        motor->direction = direction;
        (void)cafesort_gpio_write(&motor->dir, direction);
    }
}

void cafesort_motor_start(cafesort_motor_t *motor, double speed_steps_s,
                          double accel_steps_s2)
{
    if (motor == NULL || !motor->ready) {
        return;
    }
    motor->target_steps_s = speed_steps_s;
    motor->accel_steps_s2 = accel_steps_s2;
}

void cafesort_motor_set_target(cafesort_motor_t *motor, double speed_steps_s)
{
    if (motor == NULL || !motor->ready) {
        return;
    }
    motor->target_steps_s = speed_steps_s;
}

void cafesort_motor_tick(cafesort_motor_t *motor, double dt_s)
{
    if (motor == NULL || !motor->ready) {
        return;
    }
    motor->speed_steps_s = cafesort_motor_ramp_next(
        motor->speed_steps_s, motor->target_steps_s,
        motor->accel_steps_s2, dt_s);
    if (motor->speed_steps_s <= 0.0) {
        return;
    }
    motor->accum += motor->speed_steps_s * dt_s;
    /* Recuperacion acotada: si el tick llego tarde (sleep de uClibc se pasa
     * 50-150 us), se emiten hasta CAFESORT_MOTOR_MAX_STEPS_PER_TICK pasos para
     * no perder el ritmo; lo que exceda se descarta para no acelerar de golpe. */
    for (int emitted = 0;
         motor->accum >= 1.0 && emitted < CAFESORT_MOTOR_MAX_STEPS_PER_TICK;
         emitted++) {
        uint64_t high_start;
        uint64_t high_end;
        uint64_t interval;

        if (emitted > 0) {
            pulse_low_gap();
            motor->stats_double_steps++;
        }
        motor->accum -= 1.0;
        high_start = now_ns();
        (void)cafesort_gpio_write(&motor->step, 1);
        pulse_high();
        high_end = now_ns();
        (void)cafesort_gpio_write(&motor->step, 0);
        motor->steps++;
        if (motor->stats_enabled) {
            uint64_t high_ns = high_end - high_start;
            if (high_ns > motor->stats_max_high_ns) {
                motor->stats_max_high_ns = high_ns;
            }
            interval = motor->stats_last_step_ns == 0
                           ? 0
                           : high_start - motor->stats_last_step_ns;
            if (interval > 0 &&
                (motor->stats_min_interval_ns == 0 ||
                 interval < motor->stats_min_interval_ns)) {
                motor->stats_min_interval_ns = interval;
            }
            if (interval > motor->stats_max_interval_ns) {
                motor->stats_max_interval_ns = interval;
            }
            motor->stats_last_step_ns = high_start;
        }
    }
    if (motor->accum > 1.0) {
        motor->accum = 1.0;
    }
}

void cafesort_motor_stop(cafesort_motor_t *motor)
{
    if (motor == NULL || !motor->ready) {
        return;
    }
    motor->target_steps_s = 0.0;
}

void cafesort_motor_estop(cafesort_motor_t *motor)
{
    if (motor == NULL || !motor->ready) {
        return;
    }
    motor->target_steps_s = 0.0;
    motor->speed_steps_s = 0.0;
    motor->accum = 0.0;
    (void)cafesort_gpio_write(&motor->step, 0);
}

uint64_t cafesort_motor_steps(const cafesort_motor_t *motor)
{
    return motor == NULL ? 0 : motor->steps;
}

int cafesort_motor_running(const cafesort_motor_t *motor)
{
    return motor != NULL && motor->ready &&
           (motor->speed_steps_s > 0.0 || motor->target_steps_s > 0.0);
}

int cafesort_motor_bench(int step_pin, int dir_pin, double target_steps_s,
                         double accel_steps_s2, double seconds)
{
    cafesort_motor_t motor;
    uint64_t start;
    uint64_t next;
    uint64_t last;
    uint64_t last_log;
    uint64_t duration_ns;
    uint64_t elapsed_ns;
    uint64_t steps;

    if (target_steps_s <= 0.0 || accel_steps_s2 <= 0.0 || seconds <= 0.0) {
        return -1;
    }
    if (cafesort_motor_open(&motor, step_pin, dir_pin) != 0) {
        fprintf(stderr, "motor: no pude abrir STEP=%d DIR=%d\n",
                step_pin, dir_pin);
        return -1;
    }
    motor.stats_enabled = 1;
    cafesort_motor_set_direction(&motor, 1);
    cafesort_motor_start(&motor, target_steps_s, accel_steps_s2);

    duration_ns = (uint64_t)(seconds * 1e9);
    start = now_ns();
    next = start;
    last = start;
    last_log = start;
    printf("motor: step_gpio=%d dir_gpio=%d target=%.1f accel=%.1f "
           "seconds=%.1f\n",
           step_pin, dir_pin, target_steps_s, accel_steps_s2, seconds);
    fflush(stdout);

    while (now_ns() - start < duration_ns) {
        uint64_t now;
        double dt;

        sleep_until_ns(next);
        now = now_ns();
        dt = (double)(now - last) / 1e9;
        if (dt <= 0.0 || dt > 0.01) {
            dt = 0.0005;
        }
        last = now;
        cafesort_motor_tick(&motor, dt);

        if (now - last_log >= 1000000000ULL) {
            printf("motor: t=%.1f speed=%.1f target=%.1f steps=%llu\n",
                   (double)(now - start) / 1e9, motor.speed_steps_s,
                   motor.target_steps_s,
                   (unsigned long long)cafesort_motor_steps(&motor));
            fflush(stdout);
            last_log = now;
        }
        next += 500000ULL;
        if (next < now) {
            next = now + 500000ULL;
        }
    }

    cafesort_motor_estop(&motor);
    elapsed_ns = now_ns() - start;
    steps = cafesort_motor_steps(&motor);
    printf("motor: resumen steps=%llu elapsed_ms=%.1f avg_steps_s=%.1f "
           "min_interval_us=%.1f max_interval_us=%.1f max_high_us=%.1f\n",
           (unsigned long long)steps, (double)elapsed_ns / 1e6,
           elapsed_ns == 0 ? 0.0 : (double)steps * 1e9 / (double)elapsed_ns,
           (double)motor.stats_min_interval_ns / 1000.0,
           (double)motor.stats_max_interval_ns / 1000.0,
           (double)motor.stats_max_high_ns / 1000.0);
    fflush(stdout);
    cafesort_motor_close(&motor);
    return 0;
}

void cafesort_motor_close(cafesort_motor_t *motor)
{
    if (motor == NULL) {
        return;
    }
    if (motor->ready) {
        cafesort_motor_estop(motor);
    }
    cafesort_gpio_close(&motor->step);
    cafesort_gpio_close(&motor->dir);
    memset(motor, 0, sizeof(*motor));
}
