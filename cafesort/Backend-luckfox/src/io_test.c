#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "io_test.h"

#include "hal/buzzer.h"
#include "hal/ir.h"
#include "hal/leds.h"
#include "hal/pwm.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define IO_PIN_SERVO_MADURO 58
#define IO_PIN_SERVO_NEGRO 59
#define IO_PIN_LED_VERDE 64
#define IO_PIN_LED_AMARILLO 65
#define IO_PIN_LED_ROJO 70
#define IO_PIN_BUZZER 48
#define IO_PIN_IR 55

static int64_t now_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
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

int cafesort_io_test(void)
{
    cafesort_pwm_t pwm;
    cafesort_leds_t leds;
    cafesort_buzzer_t buzzer;
    cafesort_ir_t ir;
    int pwm_started = 0;
    int leds_open = 0;
    int buzzer_open = 0;
    int ir_open = 0;
    int rc = 0;

    memset(&pwm, 0, sizeof(pwm));
    memset(&leds, 0, sizeof(leds));
    memset(&buzzer, 0, sizeof(buzzer));
    memset(&ir, 0, sizeof(ir));

    printf("IO TEST: servos GPIO%d/GPIO%d, LEDs GPIO%d/GPIO%d/GPIO%d, "
           "buzzer GPIO%d, IR GPIO%d\n",
           IO_PIN_SERVO_MADURO, IO_PIN_SERVO_NEGRO,
           IO_PIN_LED_VERDE, IO_PIN_LED_AMARILLO, IO_PIN_LED_ROJO,
           IO_PIN_BUZZER, IO_PIN_IR);

    if (cafesort_pwm_start(&pwm, IO_PIN_SERVO_MADURO, IO_PIN_SERVO_NEGRO) != 0) {
        printf("IO TEST: PWM no disponible\n");
        rc = 1;
    } else {
        pwm_started = 1;
    }

    if (cafesort_leds_open(&leds, IO_PIN_LED_VERDE, IO_PIN_LED_AMARILLO,
                           IO_PIN_LED_ROJO) != 0) {
        printf("IO TEST: LEDs no disponibles\n");
        rc = 1;
    } else {
        leds_open = 1;
    }

    if (cafesort_buzzer_open(&buzzer, IO_PIN_BUZZER) != 0) {
        printf("IO TEST: buzzer no disponible\n");
        rc = 1;
    } else {
        buzzer_open = 1;
    }

    if (cafesort_ir_open(&ir, IO_PIN_IR, 1) != 0) {
        printf("IO TEST: IR no disponible\n");
        rc = 1;
    } else {
        ir_open = 1;
    }

    if (pwm_started) {
        static const int pulses[] = {1000, 1500, 2000};

        for (int servo = 0; servo < CAFESORT_PWM_COUNT; servo++) {
            const char *name = servo == CAFESORT_PWM_MADURO
                                   ? "MG90S (maduro)"
                                   : "SG90 (rechazo)";
            for (size_t i = 0; i < sizeof(pulses) / sizeof(pulses[0]); i++) {
                if (cafesort_pwm_set_pulse(&pwm, servo, pulses[i]) != 0) {
                    printf("IO TEST: pulso invalido %s %d us\n", name, pulses[i]);
                    rc = 1;
                    continue;
                }
                printf("IO TEST: servo %s pulso %d us\n", name, pulses[i]);
                fflush(stdout);
                sleep_ms(1000);
            }
            (void)cafesort_pwm_set_pulse(&pwm, servo, 1500);
            sleep_ms(300);
        }
        printf("IO TEST: servos a neutro (1500 us)\n");
        fflush(stdout);
    }

    if (leds_open) {
        static const cafesort_led_t sequence[] = {
            CAFESORT_LED_VERDE,
            CAFESORT_LED_AMARILLO,
            CAFESORT_LED_ROJO,
        };
        static const char *names[] = {"verde", "amarillo", "rojo"};

        for (size_t i = 0; i < sizeof(sequence) / sizeof(sequence[0]); i++) {
            (void)cafesort_leds_all_off(&leds);
            if (cafesort_leds_set(&leds, sequence[i], 1) != 0) {
                printf("IO TEST: LED %s fallo\n", names[i]);
                rc = 1;
                continue;
            }
            printf("IO TEST: LED %s encendido\n", names[i]);
            fflush(stdout);
            sleep_ms(800);
            (void)cafesort_leds_set(&leds, sequence[i], 0);
            sleep_ms(200);
        }
        (void)cafesort_leds_all_off(&leds);
    }

    if (buzzer_open) {
        printf("IO TEST: buzzer 500 ms\n");
        fflush(stdout);
        if (cafesort_buzzer_set(&buzzer, 1) != 0) {
            printf("IO TEST: buzzer fallo\n");
            rc = 1;
        } else {
            sleep_ms(500);
            (void)cafesort_buzzer_set(&buzzer, 0);
        }
    }

    if (ir_open) {
        int64_t end = now_ns() + 5000000000LL;
        int64_t next_print = now_ns();

        printf("IO TEST: IR 5 s (activo=objeto, active_low)\n");
        fflush(stdout);
        while (now_ns() < end) {
            cafesort_ir_event_t event;
            int polled = cafesort_ir_poll(&ir, (uint64_t)now_ns(), &event);

            if (polled > 0) {
                printf("IO TEST: IR evento active=%d ts=%llu\n",
                       event.active, (unsigned long long)event.timestamp_ns);
                fflush(stdout);
            } else if (polled < 0) {
                printf("IO TEST: IR lectura fallida\n");
                rc = 1;
                break;
            }

            if (now_ns() >= next_print) {
                int raw = cafesort_gpio_read(&ir.gpio);
                if (raw < 0) {
                    printf("IO TEST: IR raw fallido\n");
                    rc = 1;
                    break;
                }
                printf("IO TEST: IR raw=%d active=%d\n",
                       raw, ir.active_low ? !raw : raw);
                fflush(stdout);
                next_print += 250000000LL;
            }
            sleep_ms(20);
        }
    }

    if (buzzer_open) {
        (void)cafesort_buzzer_set(&buzzer, 0);
        cafesort_buzzer_close(&buzzer);
    }
    if (leds_open) {
        (void)cafesort_leds_all_off(&leds);
        cafesort_leds_close(&leds);
    }
    if (pwm_started) {
        cafesort_pwm_stop(&pwm);
    }
    if (ir_open) {
        cafesort_ir_close(&ir);
    }

    printf("IO TEST: %s\n", rc == 0 ? "PASS" : "FAIL");
    return rc;
}
