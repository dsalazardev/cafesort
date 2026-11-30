#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "core/motor.h"

#include <errno.h>
#include <string.h>
#include <time.h>

#define STEP_HIGH_NS 100000L

static void sleep_ns(long ns)
{
    struct timespec ts;
    ts.tv_sec = ns / 1000000000L;
    ts.tv_nsec = ns % 1000000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
        /* Reintentar. */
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
    while (motor->accum >= 1.0) {
        motor->accum -= 1.0;
        (void)cafesort_gpio_write(&motor->step, 1);
        sleep_ns(STEP_HIGH_NS);
        (void)cafesort_gpio_write(&motor->step, 0);
        motor->steps++;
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
