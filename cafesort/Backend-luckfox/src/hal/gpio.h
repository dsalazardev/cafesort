#ifndef CAFESORT_GPIO_H
#define CAFESORT_GPIO_H

typedef enum {
    CAFESORT_GPIO_OK = 0,
    CAFESORT_GPIO_ERR_INVALID = -1,
    CAFESORT_GPIO_ERR_EXPORT = -2,
    CAFESORT_GPIO_ERR_DIRECTION = -3,
    CAFESORT_GPIO_ERR_OPEN = -4,
    CAFESORT_GPIO_ERR_IO = -5
} cafesort_gpio_status_t;

typedef struct {
    int pin;
    int fd;
    int output;
    int exported_by_us;
    int ready;
} cafesort_gpio_t;

int cafesort_gpio_open(cafesort_gpio_t *gpio, int pin, int output);
int cafesort_gpio_write(cafesort_gpio_t *gpio, int value);
int cafesort_gpio_read(cafesort_gpio_t *gpio);
void cafesort_gpio_close(cafesort_gpio_t *gpio);
const char *cafesort_gpio_strerror(int status);

#endif
