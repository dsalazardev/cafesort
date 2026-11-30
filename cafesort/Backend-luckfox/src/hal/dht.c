#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "hal/dht.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define GPIO_SYSFS "/sys/class/gpio"
#define PATH_LEN 96

static int write_text(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY);
    ssize_t n;
    if (fd < 0) {
        return -1;
    }
    n = write(fd, text, strlen(text));
    close(fd);
    return n == (ssize_t)strlen(text) ? 0 : -1;
}

static int set_direction_fd(int fd, const char *direction)
{
    if (fd < 0) {
        return -1;
    }
    if (lseek(fd, 0, SEEK_SET) < 0) {
        return -1;
    }
    return write(fd, direction, strlen(direction)) ==
                   (ssize_t)strlen(direction)
               ? 0
               : -1;
}

static int value_path(int pin, char *path, size_t size)
{
    return snprintf(path, size, GPIO_SYSFS "/gpio%d/value", pin) < (int)size
               ? 0
               : -1;
}

static int read_value(int fd)
{
    char c = '0';
    ssize_t n = pread(fd, &c, 1, 0);
    if (n != 1) {
        if (errno != ESPIPE || lseek(fd, 0, SEEK_SET) < 0 ||
            read(fd, &c, 1) != 1) {
            return -1;
        }
    }
    return c == '1';
}

static int write_value(int fd, int value)
{
    char c = value ? '1' : '0';
    ssize_t n = pwrite(fd, &c, 1, 0);
    if (n != 1) {
        if (errno != ESPIPE || lseek(fd, 0, SEEK_SET) < 0 ||
            write(fd, &c, 1) != 1) {
            return -1;
        }
    }
    return 0;
}

static int64_t now_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void sleep_us(long us)
{
    struct timespec ts;
    ts.tv_sec = us / 1000000;
    ts.tv_nsec = (us % 1000000) * 1000;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
        /* Reintentar. */
    }
}

static void busy_wait_us(long us)
{
    struct timespec start;
    struct timespec now;
    int64_t deadline;

    if (us <= 0) {
        return;
    }
    clock_gettime(CLOCK_MONOTONIC, &start);
    deadline = (int64_t)start.tv_sec * 1000000000LL + start.tv_nsec +
               (int64_t)us * 1000LL;
    do {
        clock_gettime(CLOCK_MONOTONIC, &now);
    } while ((int64_t)now.tv_sec * 1000000000LL + now.tv_nsec < deadline);
}

int cafesort_dht_open(cafesort_dht_t *dht, int pin)
{
    char text[16];
    int fd;

    if (dht == NULL || pin < 0 || pin > 255) {
        return -1;
    }
    memset(dht, 0, sizeof(*dht));
    dht->pin = pin;
    dht->fd = -1;
    dht->direction_fd = -1;
    snprintf(text, sizeof(text), "%d", pin);
    (void)write_text(GPIO_SYSFS "/export", text);
    sleep_us(5000);
    {
        char path[PATH_LEN];
        snprintf(path, sizeof(path), GPIO_SYSFS "/gpio%d/direction", pin);
        dht->direction_fd = open(path, O_WRONLY);
        if (dht->direction_fd < 0) {
            return -1;
        }
    }
    if (set_direction_fd(dht->direction_fd, "out") != 0) {
        return -1;
    }
    {
        char path[PATH_LEN];
        if (value_path(pin, path, sizeof(path)) != 0) {
            return -1;
        }
        fd = open(path, O_RDWR);
    }
    if (fd < 0) {
        return -1;
    }
    dht->fd = fd;
    dht->ready = 1;
    return 0;
}

int cafesort_dht_read(cafesort_dht_t *dht, double *temperature_c,
                      double *humidity)
{
    uint8_t bytes[5] = {0, 0, 0, 0, 0};
    int64_t deadline;

    if (dht == NULL || !dht->ready || temperature_c == NULL ||
        humidity == NULL) {
        return -1;
    }
    if (set_direction_fd(dht->direction_fd, "out") != 0) {
        return -1;
    }
    if (write_value(dht->fd, 0) != 0) {
        return -1;
    }
    sleep_us(20000);
    if (write_value(dht->fd, 1) != 0) {
        return -1;
    }
    busy_wait_us(40);
    if (set_direction_fd(dht->direction_fd, "in") != 0) {
        return -1;
    }

    /* Respuesta: 80 us bajo + 80 us alto; luego 40 bits. */
    deadline = now_ns() + 2000000LL;
    while (read_value(dht->fd) != 0) {
        if (now_ns() >= deadline) return -1;
    }
    deadline = now_ns() + 2000000LL;
    while (read_value(dht->fd) == 0) {
        if (now_ns() >= deadline) return -1;
    }
    deadline = now_ns() + 2000000LL;
    while (read_value(dht->fd) != 0) {
        if (now_ns() >= deadline) return -1;
    }

    for (int i = 0; i < 40; i++) {
        int bit;

        deadline = now_ns() + 2000000LL;
        while (read_value(dht->fd) == 0) {
            if (now_ns() >= deadline) return -1;
        }
        busy_wait_us(40);
        bit = read_value(dht->fd);
        if (bit < 0) {
            return -1;
        }
        bytes[i / 8] = (uint8_t)((bytes[i / 8] << 1) | (uint8_t)bit);
        if (bit) {
            deadline = now_ns() + 2000000LL;
            while (read_value(dht->fd) != 0) {
                if (now_ns() >= deadline) return -1;
            }
        }
    }

    if ((uint8_t)(bytes[0] + bytes[1] + bytes[2] + bytes[3]) != bytes[4]) {
        return -1;
    }
    if (bytes[0] <= 100 && bytes[2] <= 80 && bytes[1] <= 9 &&
        bytes[3] <= 9) {
        *humidity = (double)bytes[0] + (double)bytes[1] / 10.0;
        *temperature_c = (double)bytes[2] + (double)bytes[3] / 10.0;
    } else {
        int16_t raw_h = (int16_t)(((uint16_t)bytes[0] << 8) | bytes[1]);
        int16_t raw_t = (int16_t)(((uint16_t)bytes[2] << 8) | bytes[3]);
        *humidity = (double)raw_h / 10.0;
        *temperature_c = (double)raw_t / 10.0;
    }
    return 0;
}

void cafesort_dht_close(cafesort_dht_t *dht)
{
    char text[16];

    if (dht == NULL) {
        return;
    }
    if (dht->fd >= 0) {
        close(dht->fd);
    }
    if (dht->direction_fd >= 0) {
        close(dht->direction_fd);
    }
    snprintf(text, sizeof(text), "%d", dht->pin);
    (void)write_text(GPIO_SYSFS "/unexport", text);
    memset(dht, 0, sizeof(*dht));
    dht->fd = -1;
    dht->direction_fd = -1;
}
