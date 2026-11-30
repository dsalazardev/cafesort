#include "gpio_sim.h"

#include "hal/gpio.h"

#include <string.h>

#ifdef CAFESORT_SIM_PTHREAD
#include <pthread.h>
static pthread_mutex_t sim_lock = PTHREAD_MUTEX_INITIALIZER;
#define SIM_LOCK() pthread_mutex_lock(&sim_lock)
#define SIM_UNLOCK() pthread_mutex_unlock(&sim_lock)
#else
#define SIM_LOCK() ((void)0)
#define SIM_UNLOCK() ((void)0)
#endif

#define SIM_MAX_PINS 256

static int sim_exported[SIM_MAX_PINS];
static int sim_output[SIM_MAX_PINS];
static int sim_value[SIM_MAX_PINS];
static int sim_export_count;
static int sim_open_count;
static int sim_write_count;
static int sim_write_count_pin[SIM_MAX_PINS];
static int sim_read_count;

void gpio_sim_reset(void)
{
    SIM_LOCK();
    memset(sim_exported, 0, sizeof(sim_exported));
    memset(sim_output, 0, sizeof(sim_output));
    memset(sim_value, 0, sizeof(sim_value));
    memset(sim_write_count_pin, 0, sizeof(sim_write_count_pin));
    sim_export_count = 0;
    sim_open_count = 0;
    sim_write_count = 0;
    sim_read_count = 0;
    SIM_UNLOCK();
}

void gpio_sim_set_input(int pin, int value)
{
    if (pin < 0 || pin >= SIM_MAX_PINS) {
        return;
    }
    SIM_LOCK();
    sim_value[pin] = value ? 1 : 0;
    SIM_UNLOCK();
}

int cafesort_gpio_open(cafesort_gpio_t *gpio, int pin, int output)
{
    if (gpio == NULL || pin < 0 || pin >= SIM_MAX_PINS) {
        return CAFESORT_GPIO_ERR_INVALID;
    }

    SIM_LOCK();
    memset(gpio, 0, sizeof(*gpio));
    gpio->pin = pin;
    gpio->fd = pin;
    gpio->output = output;
    gpio->exported_by_us = !sim_exported[pin];
    if (gpio->exported_by_us) {
        sim_exported[pin] = 1;
        sim_export_count++;
    }
    sim_output[pin] = output;
    gpio->ready = 1;
    sim_open_count++;
    SIM_UNLOCK();
    return CAFESORT_GPIO_OK;
}

int cafesort_gpio_write(cafesort_gpio_t *gpio, int value)
{
    if (gpio == NULL || !gpio->ready || !gpio->output ||
        gpio->pin < 0 || gpio->pin >= SIM_MAX_PINS) {
        return CAFESORT_GPIO_ERR_INVALID;
    }

    SIM_LOCK();
    sim_value[gpio->pin] = value ? 1 : 0;
    sim_write_count++;
    sim_write_count_pin[gpio->pin]++;
    SIM_UNLOCK();
    return CAFESORT_GPIO_OK;
}

int cafesort_gpio_read(cafesort_gpio_t *gpio)
{
    int value;

    if (gpio == NULL || !gpio->ready ||
        gpio->pin < 0 || gpio->pin >= SIM_MAX_PINS) {
        return CAFESORT_GPIO_ERR_INVALID;
    }

    SIM_LOCK();
    value = sim_value[gpio->pin];
    sim_read_count++;
    SIM_UNLOCK();
    return value;
}

void cafesort_gpio_close(cafesort_gpio_t *gpio)
{
    if (gpio == NULL) {
        return;
    }

    SIM_LOCK();
    if (gpio->ready && gpio->output && gpio->pin >= 0 &&
        gpio->pin < SIM_MAX_PINS) {
        sim_value[gpio->pin] = 0;
    }
    if (gpio->exported_by_us && gpio->pin >= 0 && gpio->pin < SIM_MAX_PINS) {
        sim_exported[gpio->pin] = 0;
    }
    gpio->ready = 0;
    gpio->fd = -1;
    SIM_UNLOCK();
}

const char *cafesort_gpio_strerror(int status)
{
    switch (status) {
    case CAFESORT_GPIO_OK:
        return "ok";
    case CAFESORT_GPIO_ERR_INVALID:
        return "invalid";
    case CAFESORT_GPIO_ERR_EXPORT:
        return "export";
    case CAFESORT_GPIO_ERR_DIRECTION:
        return "direction";
    case CAFESORT_GPIO_ERR_OPEN:
        return "open";
    case CAFESORT_GPIO_ERR_IO:
        return "io";
    default:
        return "unknown";
    }
}

int gpio_sim_get_value(int pin)
{
    int value = -1;

    if (pin < 0 || pin >= SIM_MAX_PINS) {
        return -1;
    }
    SIM_LOCK();
    value = sim_value[pin];
    SIM_UNLOCK();
    return value;
}

int gpio_sim_is_exported(int pin)
{
    int exported = 0;

    if (pin < 0 || pin >= SIM_MAX_PINS) {
        return 0;
    }
    SIM_LOCK();
    exported = sim_exported[pin];
    SIM_UNLOCK();
    return exported;
}

int gpio_sim_export_count(void)
{
    int count;
    SIM_LOCK();
    count = sim_export_count;
    SIM_UNLOCK();
    return count;
}

int gpio_sim_open_count(void)
{
    int count;
    SIM_LOCK();
    count = sim_open_count;
    SIM_UNLOCK();
    return count;
}

int gpio_sim_write_count(void)
{
    int count;
    SIM_LOCK();
    count = sim_write_count;
    SIM_UNLOCK();
    return count;
}

int gpio_sim_write_count_pin(int pin)
{
    int count = 0;

    if (pin < 0 || pin >= SIM_MAX_PINS) {
        return 0;
    }
    SIM_LOCK();
    count = sim_write_count_pin[pin];
    SIM_UNLOCK();
    return count;
}

int gpio_sim_read_count(void)
{
    int count;
    SIM_LOCK();
    count = sim_read_count;
    SIM_UNLOCK();
    return count;
}
