#include "hal/ir.h"

#include <string.h>

int cafesort_ir_open(cafesort_ir_t *ir, int pin, int active_low)
{
    int raw;
    int active;

    if (ir == NULL) {
        return -1;
    }
    memset(ir, 0, sizeof(*ir));
    ir->active_low = active_low;

    if (cafesort_gpio_open(&ir->gpio, pin, 0) != CAFESORT_GPIO_OK) {
        return -1;
    }

    raw = cafesort_gpio_read(&ir->gpio);
    if (raw < 0) {
        cafesort_gpio_close(&ir->gpio);
        return -1;
    }

    active = active_low ? !raw : raw;
    ir->raw_last = active;
    ir->stable = active;
    ir->raw_change_ns = 0;
    ir->ready = 1;
    return 0;
}

int cafesort_ir_poll(cafesort_ir_t *ir, uint64_t now_ns, cafesort_ir_event_t *event)
{
    int raw;
    int active;

    if (ir == NULL || !ir->ready) {
        return -1;
    }

    raw = cafesort_gpio_read(&ir->gpio);
    if (raw < 0) {
        return -1;
    }

    active = ir->active_low ? !raw : raw;
    if (active != ir->raw_last) {
        ir->raw_last = active;
        ir->raw_change_ns = now_ns;
    }

    if (active != ir->stable &&
        now_ns >= ir->raw_change_ns &&
        now_ns - ir->raw_change_ns >= CAFESORT_IR_DEBOUNCE_NS) {
        ir->stable = active;
        if (event != NULL) {
            event->timestamp_ns = ir->raw_change_ns;
            event->active = active;
        }
        return 1;
    }

    return 0;
}

void cafesort_ir_close(cafesort_ir_t *ir)
{
    if (ir == NULL) {
        return;
    }
    cafesort_gpio_close(&ir->gpio);
    memset(ir, 0, sizeof(*ir));
}
