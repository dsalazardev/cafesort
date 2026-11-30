#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "hal/gpio.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define GPIO_SYSFS "/sys/class/gpio"
#define GPIO_PATH_LEN 96

static int write_text(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY);
    if (fd < 0) {
        return -1;
    }
    ssize_t n = write(fd, text, strlen(text));
    int rc = (n == (ssize_t)strlen(text)) ? 0 : -1;
    close(fd);
    return rc;
}

static int gpio_path_exists(int pin)
{
    char path[GPIO_PATH_LEN];
    snprintf(path, sizeof(path), GPIO_SYSFS "/gpio%d", pin);
    return access(path, F_OK) == 0;
}

static void wait_5ms(void)
{
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 5 * 1000 * 1000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
        /* Reintentar. */
    }
}

/*
 * Devuelve 1 si lo exportamos nosotros, 0 si ya estaba exportado, -1 si error.
 */
static int export_pin(int pin)
{
    char text[16];

    if (gpio_path_exists(pin)) {
        return 0;
    }

    snprintf(text, sizeof(text), "%d", pin);
    if (write_text(GPIO_SYSFS "/export", text) != 0) {
        if (errno == EBUSY && gpio_path_exists(pin)) {
            return 0;
        }
        return -1;
    }

    for (int i = 0; i < 40; i++) {
        if (gpio_path_exists(pin)) {
            return 1;
        }
        wait_5ms();
    }
    return -1;
}

static int set_direction(int pin, int output)
{
    char path[GPIO_PATH_LEN];
    snprintf(path, sizeof(path), GPIO_SYSFS "/gpio%d/direction", pin);
    return write_text(path, output ? "out" : "in");
}

static int open_value(int pin, int output)
{
    char path[GPIO_PATH_LEN];
    snprintf(path, sizeof(path), GPIO_SYSFS "/gpio%d/value", pin);
    return open(path, output ? O_WRONLY : O_RDONLY);
}

static void unexport_pin(int pin)
{
    char text[16];
    snprintf(text, sizeof(text), "%d", pin);
    (void)write_text(GPIO_SYSFS "/unexport", text);
}

int cafesort_gpio_open(cafesort_gpio_t *gpio, int pin, int output)
{
    int newly_exported;

    if (gpio == NULL || pin < 0 || pin > 255) {
        return CAFESORT_GPIO_ERR_INVALID;
    }

    memset(gpio, 0, sizeof(*gpio));
    gpio->pin = pin;
    gpio->fd = -1;
    gpio->output = output;
    gpio->ready = 0;

    newly_exported = export_pin(pin);
    if (newly_exported < 0) {
        return CAFESORT_GPIO_ERR_EXPORT;
    }
    gpio->exported_by_us = newly_exported;

    if (set_direction(pin, output) != 0) {
        if (gpio->exported_by_us) {
            unexport_pin(pin);
        }
        return CAFESORT_GPIO_ERR_DIRECTION;
    }

    gpio->fd = open_value(pin, output);
    if (gpio->fd < 0) {
        if (gpio->exported_by_us) {
            unexport_pin(pin);
        }
        return CAFESORT_GPIO_ERR_OPEN;
    }

    gpio->ready = 1;
    return CAFESORT_GPIO_OK;
}

int cafesort_gpio_write(cafesort_gpio_t *gpio, int value)
{
    char c;
    ssize_t n;

    if (gpio == NULL || !gpio->ready || !gpio->output) {
        return CAFESORT_GPIO_ERR_INVALID;
    }

    c = value ? '1' : '0';
    n = pwrite(gpio->fd, &c, 1, 0);
    if (n != 1 && errno == ESPIPE) {
        if (lseek(gpio->fd, 0, SEEK_SET) < 0) {
            return CAFESORT_GPIO_ERR_IO;
        }
        n = write(gpio->fd, &c, 1);
    }
    return n == 1 ? CAFESORT_GPIO_OK : CAFESORT_GPIO_ERR_IO;
}

int cafesort_gpio_read(cafesort_gpio_t *gpio)
{
    char c = '0';
    ssize_t n;

    if (gpio == NULL || !gpio->ready) {
        return CAFESORT_GPIO_ERR_INVALID;
    }

    n = pread(gpio->fd, &c, 1, 0);
    if (n != 1 && errno == ESPIPE) {
        if (lseek(gpio->fd, 0, SEEK_SET) < 0) {
            return CAFESORT_GPIO_ERR_IO;
        }
        n = read(gpio->fd, &c, 1);
    }
    if (n != 1) {
        return CAFESORT_GPIO_ERR_IO;
    }
    return c == '1';
}

void cafesort_gpio_close(cafesort_gpio_t *gpio)
{
    if (gpio == NULL) {
        return;
    }
    if (gpio->ready && gpio->output) {
        (void)cafesort_gpio_write(gpio, 0);
    }
    if (gpio->fd >= 0) {
        close(gpio->fd);
    }
    if (gpio->exported_by_us) {
        unexport_pin(gpio->pin);
    }
    memset(gpio, 0, sizeof(*gpio));
    gpio->fd = -1;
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
