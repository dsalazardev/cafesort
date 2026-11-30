#ifndef CAFESORT_MOTOR_H
#define CAFESORT_MOTOR_H

#include "hal/gpio.h"

#include <stdint.h>

#define CAFESORT_MOTOR_MAX_STEPS_PER_TICK 2

typedef struct {
    cafesort_gpio_t step;
    cafesort_gpio_t dir;
    double speed_steps_s;
    double target_steps_s;
    double accel_steps_s2;
    double accum;
    uint64_t steps;
    uint64_t stats_last_step_ns;
    uint64_t stats_min_interval_ns;
    uint64_t stats_max_interval_ns;
    uint64_t stats_max_high_ns;
    uint64_t stats_double_steps;
    int stats_enabled;
    int direction;
    int ready;
} cafesort_motor_t;

double cafesort_motor_ramp_next(double speed, double target, double accel,
                                double dt_s);
int cafesort_motor_open(cafesort_motor_t *motor, int step_pin, int dir_pin);
void cafesort_motor_set_direction(cafesort_motor_t *motor, int direction);
void cafesort_motor_start(cafesort_motor_t *motor, double speed_steps_s,
                          double accel_steps_s2);
void cafesort_motor_set_target(cafesort_motor_t *motor, double speed_steps_s);
void cafesort_motor_tick(cafesort_motor_t *motor, double dt_s);
void cafesort_motor_stop(cafesort_motor_t *motor);
void cafesort_motor_estop(cafesort_motor_t *motor);
uint64_t cafesort_motor_steps(const cafesort_motor_t *motor);
int cafesort_motor_running(const cafesort_motor_t *motor);
void cafesort_motor_close(cafesort_motor_t *motor);
int cafesort_motor_bench(int step_pin, int dir_pin, double target_steps_s,
                         double accel_steps_s2, double seconds);

#endif
