/*
 * pwm_spike.c - diagnóstico desechable de PWM por software.
 *
 * NO forma parte del firmware CafeSort: no se enlaza en `cafesort` y no se
 * instala como servicio. Sirve solo para cerrar 0.2/0.3 de Fase 0.
 *
 * Modos:
 *   pwm_spike jitter [periodos] [pulse_us]
 *       GPIO58 (pin 9) como salida, GPIO55 (pin 4) como loopback.
 *       Genera 50 Hz, pulso de 1,5 ms por defecto, y mide 1.000 periodos.
 *
 *   pwm_spike servo <58|59> <pulse_us> <segundos>
 *       Pulso fijo de 1,0/1,5/2,0 ms para que Daner observe el servo.
 *
 *   pwm_spike sweep <58|59> <segundos>
 *       Cicla 1,0 -> 1,5 -> 2,0 ms cada 2 s.
 *
 * Compilar para la placa:
 *   arm-rockchip830-linux-uclibcgnueabihf-gcc -std=c11 -O2 -Wall -Wextra \
 *       -D_POSIX_C_SOURCE=200809L tools/pwm_spike.c -o pwm_spike -lrt
 */

#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <time.h>
#include <unistd.h>

#define GPIO_SYSFS "/sys/class/gpio"
#define PATH_MAX_LEN 96
#define MAX_SAMPLES 2000
#define PERIOD_NS 20000000LL
#define PULSE_MIN_US 1000
#define PULSE_MAX_US 2000
#define DEFAULT_PULSE_US 1500
#define DEFAULT_SAMPLES 1000
#define JITTER_LIMIT_US 50.0

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static int64_t now_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return -1;
    }
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static void sleep_until_ns(int64_t deadline_ns)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(deadline_ns / 1000000000LL);
    ts.tv_nsec = (long)(deadline_ns % 1000000000LL);
    while (!g_stop &&
           clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
        /* Reintentar si una señal interrumpió la espera. */
    }
}

static void spin_until_ns(int64_t deadline_ns)
{
    while (!g_stop && now_ns() < deadline_ns) {
        /* Espera activa corta para medir el borde sin jitter de nanosleep. */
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

static void sleep_ms(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
        /* Reintentar. */
    }
}

static void setup_realtime(void)
{
    if (prctl(PR_SET_TIMERSLACK, 1UL, 0UL, 0UL, 0UL) != 0) {
        fprintf(stderr, "prctl(PR_SET_TIMERSLACK): %s\n", strerror(errno));
    }

    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = 30;
    if (sched_setscheduler(0, SCHED_FIFO, &sp) != 0) {
        fprintf(stderr, "sched_setscheduler(SCHED_FIFO,30): %s\n",
                strerror(errno));
    }
}

static uint64_t late_ns(int64_t actual_ns, int64_t deadline_ns)
{
    return actual_ns > deadline_ns ? (uint64_t)(actual_ns - deadline_ns) : 0;
}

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

/*
 * Exporta el GPIO y fija su dirección.
 * Devuelve 1 si lo exportamos nosotros, 0 si ya estaba exportado, -1 si error.
 */
static int gpio_export(int gpio, int output)
{
    char text[16];
    char path[PATH_MAX_LEN];
    int newly_exported = 0;

    snprintf(text, sizeof(text), "%d", gpio);
    if (write_text(GPIO_SYSFS "/export", text) == 0) {
        newly_exported = 1;
    } else if (errno != EBUSY) {
        return -1;
    }

    snprintf(path, sizeof(path), GPIO_SYSFS "/gpio%d/direction", gpio);
    for (int i = 0; i < 50; i++) {
        if (write_text(path, output ? "out" : "in") == 0) {
            return newly_exported;
        }
        if (errno != ENOENT) {
            return -1;
        }
        sleep_ms(5);
    }
    return -1;
}

static void gpio_unexport(int gpio)
{
    char text[16];
    snprintf(text, sizeof(text), "%d", gpio);
    (void)write_text(GPIO_SYSFS "/unexport", text);
}

static int gpio_open_value(int gpio, int write_mode)
{
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), GPIO_SYSFS "/gpio%d/value", gpio);
    return open(path, write_mode ? O_WRONLY : O_RDONLY);
}

static int gpio_write_value(int fd, int value)
{
    const char *s = value ? "1" : "0";
    return write(fd, s, 1) == 1 ? 0 : -1;
}

static int gpio_read_value(int fd)
{
    char c = '0';
    if (lseek(fd, 0, SEEK_SET) < 0) {
        return -1;
    }
    if (read(fd, &c, 1) != 1) {
        return -1;
    }
    return c == '1';
}

static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a;
    uint64_t y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

struct stats {
    uint64_t min_ns;
    uint64_t p50_ns;
    uint64_t p95_ns;
    uint64_t max_ns;
    double mean_ns;
};

static struct stats compute_stats(uint64_t *values, int count)
{
    struct stats s = {0, 0, 0, 0, 0.0};
    uint64_t sum = 0;

    if (count <= 0) {
        return s;
    }

    qsort(values, (size_t)count, sizeof(values[0]), cmp_u64);

    for (int i = 0; i < count; i++) {
        sum += values[i];
    }

    int p50_idx = (50 * count + 99) / 100 - 1;
    int p95_idx = (95 * count + 99) / 100 - 1;
    if (p50_idx < 0) {
        p50_idx = 0;
    }
    if (p95_idx < 0) {
        p95_idx = 0;
    }
    if (p50_idx >= count) {
        p50_idx = count - 1;
    }
    if (p95_idx >= count) {
        p95_idx = count - 1;
    }

    s.min_ns = values[0];
    s.p50_ns = values[p50_idx];
    s.p95_ns = values[p95_idx];
    s.max_ns = values[count - 1];
    s.mean_ns = (double)sum / (double)count;
    return s;
}

static void print_stats(const char *label, const struct stats *s)
{
    printf("%s min=%.3f p50=%.3f p95=%.3f max=%.3f mean=%.3f us\n",
           label,
           (double)s->min_ns / 1000.0,
           (double)s->p50_ns / 1000.0,
           (double)s->p95_ns / 1000.0,
           (double)s->max_ns / 1000.0,
           s->mean_ns / 1000.0);
}

static int run_jitter(int samples, int pulse_us)
{
    static uint64_t pulses[MAX_SAMPLES];
    static uint64_t periods[MAX_SAMPLES];
    static uint64_t high_pre_jitter[MAX_SAMPLES];
    static uint64_t low_pre_jitter[MAX_SAMPLES];
    static uint64_t high_post_jitter[MAX_SAMPLES];
    static uint64_t low_post_jitter[MAX_SAMPLES];
    static const int out_gpio = 58;
    static const int in_gpio = 55;
    int out_new;
    int in_new;
    int out_fd = -1;
    int in_fd = -1;
    int rc = 1;
    int period_count = 0;
    int measured = 0;
    int mismatches = 0;
    int reads = 0;
    int64_t previous_high = 0;

    if (samples < 1 || samples > MAX_SAMPLES) {
        fprintf(stderr, "periodos fuera de rango: 1..%d\n", MAX_SAMPLES);
        return 2;
    }
    if (pulse_us < PULSE_MIN_US || pulse_us > PULSE_MAX_US) {
        fprintf(stderr, "pulso fuera de rango: %d..%d us\n",
                PULSE_MIN_US, PULSE_MAX_US);
        return 2;
    }

    out_new = gpio_export(out_gpio, 1);
    if (out_new < 0) {
        fprintf(stderr, "no se pudo exportar GPIO%d: %s\n",
                out_gpio, strerror(errno));
        return 1;
    }
    in_new = gpio_export(in_gpio, 0);
    if (in_new < 0) {
        fprintf(stderr, "no se pudo exportar GPIO%d: %s\n",
                in_gpio, strerror(errno));
        if (out_new) {
            gpio_unexport(out_gpio);
        }
        return 1;
    }

    out_fd = gpio_open_value(out_gpio, 1);
    in_fd = gpio_open_value(in_gpio, 0);
    if (out_fd < 0 || in_fd < 0) {
        fprintf(stderr, "no se pudo abrir value: %s\n", strerror(errno));
        goto cleanup;
    }

    printf("MODE jitter gpio_out=%d gpio_in=%d samples=%d pulse_us=%d period_us=20000\n",
           out_gpio, in_gpio, samples, pulse_us);
    printf("RT policy=%d timerslack_ns=%ld\n",
           sched_getscheduler(0),
           (long)prctl(PR_GET_TIMERSLACK, 0, 0, 0, 0));
    fflush(stdout);

    int64_t next = now_ns() + PERIOD_NS;
    for (int i = 0; i < samples && !g_stop; i++) {
        int64_t pre_high;
        int64_t post_high;
        int64_t pre_low;
        int64_t post_low;
        int64_t low_deadline;
        int loop_high;
        int loop_low;

        wait_until_ns(next);
        pre_high = now_ns();
        if (gpio_write_value(out_fd, 1) != 0) {
            fprintf(stderr, "write high GPIO%d: %s\n",
                    out_gpio, strerror(errno));
            goto cleanup;
        }
        post_high = now_ns();
        (void)pre_high;

        loop_high = gpio_read_value(in_fd);
        reads++;
        if (loop_high != 1) {
            mismatches++;
        }

        low_deadline = next + (int64_t)pulse_us * 1000LL;
        wait_until_ns(low_deadline);
        pre_low = now_ns();
        if (gpio_write_value(out_fd, 0) != 0) {
            fprintf(stderr, "write low GPIO%d: %s\n",
                    out_gpio, strerror(errno));
            goto cleanup;
        }
        post_low = now_ns();
        (void)pre_low;

        loop_low = gpio_read_value(in_fd);
        reads++;
        if (loop_low != 0) {
            mismatches++;
        }

        pulses[i] = (uint64_t)(post_low - post_high);
        high_pre_jitter[i] = late_ns(pre_high, next);
        low_pre_jitter[i] = late_ns(pre_low, low_deadline);
        high_post_jitter[i] = late_ns(post_high, next);
        low_post_jitter[i] = late_ns(post_low, low_deadline);
        if (previous_high != 0) {
            periods[period_count++] = (uint64_t)(post_high - previous_high);
        }
        previous_high = post_high;
        next += PERIOD_NS;
        measured++;
    }

    (void)gpio_write_value(out_fd, 0);

    if (g_stop) {
        printf("STOP signal; muestras=%d\n", measured);
    }

    struct stats pulse_stats = compute_stats(pulses, measured);
    struct stats period_stats = compute_stats(periods, period_count);
    struct stats high_pre_stats = compute_stats(high_pre_jitter, measured);
    struct stats low_pre_stats = compute_stats(low_pre_jitter, measured);
    struct stats high_post_stats = compute_stats(high_post_jitter, measured);
    struct stats low_post_stats = compute_stats(low_post_jitter, measured);

    printf("LOOPBACK mismatches=%d reads=%d\n", mismatches, reads);
    print_stats("PULSE_US", &pulse_stats);
    print_stats("PERIOD_US", &period_stats);
    print_stats("HIGH_EDGE_PRE_JITTER_US", &high_pre_stats);
    print_stats("LOW_EDGE_PRE_JITTER_US", &low_pre_stats);
    print_stats("HIGH_EDGE_POST_JITTER_US", &high_post_stats);
    print_stats("LOW_EDGE_POST_JITTER_US", &low_post_stats);

    double worst_p95 = (double)high_post_stats.p95_ns / 1000.0;
    if ((double)low_post_stats.p95_ns / 1000.0 > worst_p95) {
        worst_p95 = (double)low_post_stats.p95_ns / 1000.0;
    }

    int pass = (mismatches == 0) && (worst_p95 <= JITTER_LIMIT_US);
    printf("RESULT %s p95_edge=%.3f us limit=%.3f us\n",
           pass ? "PASS" : "FAIL", worst_p95, JITTER_LIMIT_US);
    if (mismatches != 0) {
        printf("WARNING loopback con %d discrepancias: revisar jumper GPIO58(pin 9) -> GPIO55(pin 4)\n",
               mismatches);
    }

    rc = pass ? 0 : 1;

cleanup:
    if (out_fd >= 0) {
        (void)gpio_write_value(out_fd, 0);
        close(out_fd);
    }
    if (in_fd >= 0) {
        close(in_fd);
    }
    if (out_new) {
        gpio_unexport(out_gpio);
    }
    if (in_new) {
        gpio_unexport(in_gpio);
    }
    return rc;
}

static int run_servo(int gpio, int pulse_us, int seconds)
{
    int newly;
    int fd = -1;
    int rc = 1;

    if (gpio != 58 && gpio != 59) {
        fprintf(stderr, "servo solo admite GPIO58 (MG90S) o GPIO59 (SG90)\n");
        return 2;
    }
    if (pulse_us < PULSE_MIN_US || pulse_us > PULSE_MAX_US) {
        fprintf(stderr, "pulso fuera de rango: %d..%d us\n",
                PULSE_MIN_US, PULSE_MAX_US);
        return 2;
    }
    if (seconds < 1 || seconds > 300) {
        fprintf(stderr, "segundos fuera de rango: 1..300\n");
        return 2;
    }

    newly = gpio_export(gpio, 1);
    if (newly < 0) {
        fprintf(stderr, "no se pudo exportar GPIO%d: %s\n",
                gpio, strerror(errno));
        return 1;
    }
    fd = gpio_open_value(gpio, 1);
    if (fd < 0) {
        fprintf(stderr, "no se pudo abrir GPIO%d/value: %s\n",
                gpio, strerror(errno));
        if (newly) {
            gpio_unexport(gpio);
        }
        return 1;
    }

    printf("MODE servo gpio=%d pulse_us=%d seconds=%d\n",
           gpio, pulse_us, seconds);
    fflush(stdout);

    int64_t end = now_ns() + (int64_t)seconds * 1000000000LL;
    int64_t next = now_ns() + PERIOD_NS;
    while (!g_stop && now_ns() < end) {
        sleep_until_ns(next);
        if (gpio_write_value(fd, 1) != 0) {
            break;
        }
        sleep_until_ns(next + (int64_t)pulse_us * 1000LL);
        if (gpio_write_value(fd, 0) != 0) {
            break;
        }
        next += PERIOD_NS;
    }

    (void)gpio_write_value(fd, 0);
    close(fd);
    if (newly) {
        gpio_unexport(gpio);
    }
    printf("DONE servo gpio=%d\n", gpio);
    rc = 0;
    return rc;
}

static int run_sweep(int gpio, int seconds)
{
    static const int pulses[] = {1000, 1500, 2000};
    int newly;
    int fd = -1;
    int rc = 1;
    int step = 0;

    if (gpio != 58 && gpio != 59) {
        fprintf(stderr, "sweep solo admite GPIO58 (MG90S) o GPIO59 (SG90)\n");
        return 2;
    }
    if (seconds < 1 || seconds > 300) {
        fprintf(stderr, "segundos fuera de rango: 1..300\n");
        return 2;
    }

    newly = gpio_export(gpio, 1);
    if (newly < 0) {
        fprintf(stderr, "no se pudo exportar GPIO%d: %s\n",
                gpio, strerror(errno));
        return 1;
    }
    fd = gpio_open_value(gpio, 1);
    if (fd < 0) {
        fprintf(stderr, "no se pudo abrir GPIO%d/value: %s\n",
                gpio, strerror(errno));
        if (newly) {
            gpio_unexport(gpio);
        }
        return 1;
    }

    printf("MODE sweep gpio=%d seconds=%d\n", gpio, seconds);
    printf("STEP pulse_us=%d\n", pulses[step]);
    fflush(stdout);

    int64_t end = now_ns() + (int64_t)seconds * 1000000000LL;
    int64_t step_end = now_ns() + 2000000000LL;
    int64_t next = now_ns() + PERIOD_NS;
    while (!g_stop && now_ns() < end) {
        int64_t t = now_ns();
        if (t >= step_end) {
            step = (step + 1) % 3;
            step_end += 2000000000LL;
            printf("STEP pulse_us=%d\n", pulses[step]);
            fflush(stdout);
        }
        sleep_until_ns(next);
        if (gpio_write_value(fd, 1) != 0) {
            break;
        }
        sleep_until_ns(next + (int64_t)pulses[step] * 1000LL);
        if (gpio_write_value(fd, 0) != 0) {
            break;
        }
        next += PERIOD_NS;
    }

    (void)gpio_write_value(fd, 0);
    close(fd);
    if (newly) {
        gpio_unexport(gpio);
    }
    printf("DONE sweep gpio=%d\n", gpio);
    rc = 0;
    return rc;
}

static void usage(const char *argv0)
{
    fprintf(stderr,
            "uso:\n"
            "  %s jitter [periodos] [pulse_us]\n"
            "  %s servo <58|59> <pulse_us> <segundos>\n"
            "  %s sweep <58|59> <segundos>\n",
            argv0, argv0, argv0);
}

int main(int argc, char **argv)
{
    struct sigaction sa;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    (void)sigaction(SIGINT, &sa, NULL);
    (void)sigaction(SIGTERM, &sa, NULL);

    if (argc < 2) {
        usage(argv[0]);
        return 2;
    }

    setup_realtime();

    if (strcmp(argv[1], "jitter") == 0) {
        int samples = (argc > 2) ? atoi(argv[2]) : DEFAULT_SAMPLES;
        int pulse_us = (argc > 3) ? atoi(argv[3]) : DEFAULT_PULSE_US;
        return run_jitter(samples, pulse_us);
    }

    if (strcmp(argv[1], "servo") == 0) {
        if (argc != 5) {
            usage(argv[0]);
            return 2;
        }
        return run_servo(atoi(argv[2]), atoi(argv[3]), atoi(argv[4]));
    }

    if (strcmp(argv[1], "sweep") == 0) {
        if (argc != 4) {
            usage(argv[0]);
            return 2;
        }
        return run_sweep(atoi(argv[2]), atoi(argv[3]));
    }

    usage(argv[0]);
    return 2;
}
