#ifndef CAFESORT_IR_H
#define CAFESORT_IR_H

#include "hal/gpio.h"

#include <stdint.h>

#define CAFESORT_IR_DEBOUNCE_NS 20000000ULL

typedef struct {
    cafesort_gpio_t gpio;
    int active_low;
    int raw_last;
    int stable;
    uint64_t raw_change_ns;
    int ready;
} cafesort_ir_t;

typedef struct {
    uint64_t timestamp_ns;
    int active;
} cafesort_ir_event_t;

int cafesort_ir_open(cafesort_ir_t *ir, int pin, int active_low);
int cafesort_ir_poll(cafesort_ir_t *ir, uint64_t now_ns, cafesort_ir_event_t *event);
void cafesort_ir_close(cafesort_ir_t *ir);

#endif
