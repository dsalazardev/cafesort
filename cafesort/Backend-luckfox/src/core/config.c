#include "core/config.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *trim(char *text)
{
    char *end;

    while (*text != '\0' && isspace((unsigned char)*text)) {
        text++;
    }
    end = text + strlen(text);
    while (end > text && isspace((unsigned char)end[-1])) {
        end--;
    }
    *end = '\0';
    return text;
}

void cafesort_config_defaults(cafesort_config_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->port = 5000;
    cfg->belt_speed_m_s = 0.10;
    cfg->grain_spacing_cm = 12.0;
    cfg->ir_to_gate_cm = 10.0;
    cfg->reaction_ms = 500;
    cfg->frame_max_age_ms = 550;
    cfg->cell_offset_cm = 8.0;
    cfg->weight_ema_tau_s = 5.0;
    cfg->hx711_rate_sps = 80;
    cfg->steps_per_rev = 1600;
    cfg->pulley_mm_rev = 80.0;
    cfg->accel_steps_s2 = 2000;
    cfg->servo_open_us = 2000;
    cfg->servo_closed_us = 1000;
    cfg->gate_dwell_ms = 300;
    cfg->watchdog_ms = 500;
    cfg->fault_hold_max_s = 300;
    cfg->sensor_period_ms = 15;
    cfg->dht_period_ms = 2000;
    cfg->pin_step = 66;
    cfg->pin_dir = 67;
    cfg->pin_ir = 55;
    cfg->pin_hx711_dt = 68;
    cfg->pin_hx711_sck = 69;
    cfg->pin_dht22 = 52;
    cfg->pin_servo_maduro = 58;
    cfg->pin_servo_negro = 59;
    cfg->pin_led_verde = 64;
    cfg->pin_led_amarillo = 65;
    cfg->pin_led_rojo = 70;
    cfg->trigger_camera = 0;
    cfg->camera_trigger_frames = 3;
    cfg->camera_trigger_score = 0.5;
    cfg->camera_trigger_rearm_ms = 5000;
    cfg->camera_trigger_delay_ms = 0;
    cfg->gate_negro_delay_ms = 0;
    cfg->gate_maduro_delay_ms = 0;
    cfg->negro_min_score = 0.0;
    cfg->negro_low_class = 0;
    cfg->stop_go = 0;
    cfg->stop_settle_ms = 500;
    cfg->stop_classify_frames = 3;
    cfg->stop_max_ms = 4000;
    cfg->telemetry_enabled = 1;
    snprintf(cfg->telemetry_host, sizeof(cfg->telemetry_host), "%s",
             "192.168.137.1");
    cfg->telemetry_port = 8000;
    cfg->telemetry_period_ms = 5000;
    cfg->telemetry_queue = 64;
    cfg->pin_buzzer = 48;
}

static int parse_int(const char *value, int *out)
{
    char *end = NULL;
    long parsed;
    const char *tail;

    errno = 0;
    parsed = strtol(value, &end, 10);
    if (errno != 0 || end == value || parsed < -1000000L || parsed > 1000000L) {
        return -1;
    }
    tail = end;
    while (*tail != '\0' && isspace((unsigned char)*tail)) {
        tail++;
    }
    if (*tail != '\0') {
        return -1;
    }
    *out = (int)parsed;
    return 0;
}

static int parse_double(const char *value, double *out)
{
    char *end = NULL;
    double parsed;
    const char *tail;

    errno = 0;
    parsed = strtod(value, &end);
    if (errno != 0 || end == value || !isfinite(parsed)) {
        return -1;
    }
    tail = end;
    while (*tail != '\0' && isspace((unsigned char)*tail)) {
        tail++;
    }
    if (*tail != '\0') {
        return -1;
    }
    *out = parsed;
    return 0;
}

static int parse_port(const char *value, uint16_t *out)
{
    int parsed;
    if (parse_int(value, &parsed) != 0 || parsed < 1 || parsed > 65535) {
        return -1;
    }
    *out = (uint16_t)parsed;
    return 0;
}

/* IPv4 con puntos, 4 octetos 0..255; sin DNS (la placa no resuelve nombres). */
static int parse_ipv4(const char *value, char *out, size_t out_size)
{
    int octets = 0;
    int current = -1;

    if (strlen(value) >= out_size) {
        return -1;
    }
    for (const char *p = value;; p++) {
        if (*p >= '0' && *p <= '9') {
            current = (current < 0 ? 0 : current) * 10 + (*p - '0');
            if (current > 255) return -1;
        } else if (*p == '.' || *p == '\0') {
            if (current < 0) return -1;
            octets++;
            current = -1;
            if (*p == '\0') break;
        } else {
            return -1;
        }
    }
    if (octets != 4) {
        return -1;
    }
    snprintf(out, out_size, "%s", value);
    return 0;
}

static int apply(cafesort_config_t *cfg, const char *key, const char *value)
{
    if (strcmp(key, "port") == 0) return parse_port(value, &cfg->port);
    if (strcmp(key, "belt_speed_m_s") == 0) return parse_double(value, &cfg->belt_speed_m_s);
    if (strcmp(key, "grain_spacing_cm") == 0) return parse_double(value, &cfg->grain_spacing_cm);
    if (strcmp(key, "ir_to_gate_cm") == 0) return parse_double(value, &cfg->ir_to_gate_cm);
    if (strcmp(key, "reaction_ms") == 0) return parse_int(value, &cfg->reaction_ms);
    if (strcmp(key, "frame_max_age_ms") == 0) return parse_int(value, &cfg->frame_max_age_ms);
    if (strcmp(key, "cell_offset_cm") == 0) return parse_double(value, &cfg->cell_offset_cm);
    if (strcmp(key, "weight_ema_tau_s") == 0) return parse_double(value, &cfg->weight_ema_tau_s);
    if (strcmp(key, "hx711_rate_sps") == 0) return parse_int(value, &cfg->hx711_rate_sps);
    if (strcmp(key, "steps_per_rev") == 0) return parse_int(value, &cfg->steps_per_rev);
    if (strcmp(key, "pulley_mm_rev") == 0) return parse_double(value, &cfg->pulley_mm_rev);
    if (strcmp(key, "accel_steps_s2") == 0) return parse_int(value, &cfg->accel_steps_s2);
    if (strcmp(key, "servo_open_us") == 0) return parse_int(value, &cfg->servo_open_us);
    if (strcmp(key, "servo_closed_us") == 0) return parse_int(value, &cfg->servo_closed_us);
    if (strcmp(key, "servo_maduro_open_us") == 0) return parse_int(value, &cfg->servo_maduro_open_us);
    if (strcmp(key, "servo_maduro_closed_us") == 0) return parse_int(value, &cfg->servo_maduro_closed_us);
    if (strcmp(key, "servo_negro_open_us") == 0) return parse_int(value, &cfg->servo_negro_open_us);
    if (strcmp(key, "servo_negro_closed_us") == 0) return parse_int(value, &cfg->servo_negro_closed_us);
    if (strcmp(key, "servo_rechazo_open_us") == 0) return parse_int(value, &cfg->servo_negro_open_us);
    if (strcmp(key, "servo_rechazo_closed_us") == 0) return parse_int(value, &cfg->servo_negro_closed_us);
    if (strcmp(key, "gate_dwell_ms") == 0) return parse_int(value, &cfg->gate_dwell_ms);
    if (strcmp(key, "watchdog_ms") == 0) return parse_int(value, &cfg->watchdog_ms);
    if (strcmp(key, "fault_hold_max_s") == 0) return parse_int(value, &cfg->fault_hold_max_s);
    if (strcmp(key, "sensor_period_ms") == 0) return parse_int(value, &cfg->sensor_period_ms);
    if (strcmp(key, "dht_period_ms") == 0) return parse_int(value, &cfg->dht_period_ms);
    if (strcmp(key, "pin_step") == 0) return parse_int(value, &cfg->pin_step);
    if (strcmp(key, "pin_dir") == 0) return parse_int(value, &cfg->pin_dir);
    if (strcmp(key, "pin_ir") == 0) return parse_int(value, &cfg->pin_ir);
    if (strcmp(key, "pin_hx711_dt") == 0) return parse_int(value, &cfg->pin_hx711_dt);
    if (strcmp(key, "pin_hx711_sck") == 0) return parse_int(value, &cfg->pin_hx711_sck);
    if (strcmp(key, "pin_dht22") == 0) return parse_int(value, &cfg->pin_dht22);
    if (strcmp(key, "pin_servo_maduro") == 0) return parse_int(value, &cfg->pin_servo_maduro);
    if (strcmp(key, "pin_servo_negro") == 0) return parse_int(value, &cfg->pin_servo_negro);
    if (strcmp(key, "pin_led_verde") == 0) return parse_int(value, &cfg->pin_led_verde);
    if (strcmp(key, "pin_led_amarillo") == 0) return parse_int(value, &cfg->pin_led_amarillo);
    if (strcmp(key, "pin_led_rojo") == 0) return parse_int(value, &cfg->pin_led_rojo);
    if (strcmp(key, "pin_buzzer") == 0) return parse_int(value, &cfg->pin_buzzer);
    /* Nombres canonicos del contrato de pines. */
    if (strcmp(key, "step_gpio") == 0) return parse_int(value, &cfg->pin_step);
    if (strcmp(key, "dir_gpio") == 0) return parse_int(value, &cfg->pin_dir);
    if (strcmp(key, "hx711_dt_gpio") == 0) return parse_int(value, &cfg->pin_hx711_dt);
    if (strcmp(key, "hx711_sck_gpio") == 0) return parse_int(value, &cfg->pin_hx711_sck);
    if (strcmp(key, "ir_gpio") == 0) return parse_int(value, &cfg->pin_ir);
    if (strcmp(key, "dht_gpio") == 0) return parse_int(value, &cfg->pin_dht22);
    if (strcmp(key, "servo_maduro_gpio") == 0) return parse_int(value, &cfg->pin_servo_maduro);
    if (strcmp(key, "servo_rechazo_gpio") == 0) return parse_int(value, &cfg->pin_servo_negro);
    if (strcmp(key, "led_verde_gpio") == 0) return parse_int(value, &cfg->pin_led_verde);
    if (strcmp(key, "led_amarillo_gpio") == 0) return parse_int(value, &cfg->pin_led_amarillo);
    if (strcmp(key, "led_rojo_gpio") == 0) return parse_int(value, &cfg->pin_led_rojo);
    if (strcmp(key, "buzzer_gpio") == 0) return parse_int(value, &cfg->pin_buzzer);
    if (strcmp(key, "trigger") == 0) {
        if (strcmp(value, "ir") == 0) { cfg->trigger_camera = 0; return 0; }
        if (strcmp(value, "camera") == 0) { cfg->trigger_camera = 1; return 0; }
        return -1;
    }
    if (strcmp(key, "camera_trigger_frames") == 0) return parse_int(value, &cfg->camera_trigger_frames);
    if (strcmp(key, "camera_trigger_score") == 0) return parse_double(value, &cfg->camera_trigger_score);
    if (strcmp(key, "camera_trigger_rearm_ms") == 0) return parse_int(value, &cfg->camera_trigger_rearm_ms);
    if (strcmp(key, "camera_trigger_delay_ms") == 0) return parse_int(value, &cfg->camera_trigger_delay_ms);
    if (strcmp(key, "gate_negro_delay_ms") == 0) return parse_int(value, &cfg->gate_negro_delay_ms);
    if (strcmp(key, "gate_rechazo_delay_ms") == 0) return parse_int(value, &cfg->gate_negro_delay_ms);
    if (strcmp(key, "gate_maduro_delay_ms") == 0) return parse_int(value, &cfg->gate_maduro_delay_ms);
    if (strcmp(key, "negro_min_score") == 0) return parse_double(value, &cfg->negro_min_score);
    if (strcmp(key, "negro_low_as") == 0) {
        if (strcmp(value, "maduro") == 0) { cfg->negro_low_class = 0; return 0; }
        if (strcmp(value, "none") == 0) { cfg->negro_low_class = -1; return 0; }
        return -1;
    }
    if (strcmp(key, "belt_mode") == 0) {
        if (strcmp(value, "continuous") == 0) { cfg->stop_go = 0; return 0; }
        if (strcmp(value, "stop_go") == 0) { cfg->stop_go = 1; return 0; }
        return -1;
    }
    if (strcmp(key, "stop_settle_ms") == 0) return parse_int(value, &cfg->stop_settle_ms);
    if (strcmp(key, "stop_classify_frames") == 0) return parse_int(value, &cfg->stop_classify_frames);
    if (strcmp(key, "stop_max_ms") == 0) return parse_int(value, &cfg->stop_max_ms);
    if (strcmp(key, "telemetry_enabled") == 0) return parse_int(value, &cfg->telemetry_enabled);
    if (strcmp(key, "telemetry_host") == 0) return parse_ipv4(value, cfg->telemetry_host, sizeof(cfg->telemetry_host));
    if (strcmp(key, "telemetry_port") == 0) return parse_port(value, &cfg->telemetry_port);
    if (strcmp(key, "telemetry_period_ms") == 0) return parse_int(value, &cfg->telemetry_period_ms);
    if (strcmp(key, "telemetry_queue") == 0) return parse_int(value, &cfg->telemetry_queue);
    /* Claves desconocidas se ignoran para permitir configuraciones futuras. */
    return 0;
}

int cafesort_config_servo_us(const cafesort_config_t *cfg, int servo,
                             int open)
{
    int value;

    if (cfg == NULL) {
        return 1500;
    }
    if (servo == 0) {
        value = open ? cfg->servo_maduro_open_us : cfg->servo_maduro_closed_us;
    } else {
        value = open ? cfg->servo_negro_open_us : cfg->servo_negro_closed_us;
    }
    if (value == 0) {
        value = open ? cfg->servo_open_us : cfg->servo_closed_us;
    }
    return value;
}

static int validate(const cafesort_config_t *cfg, const char *key,
                    char *error, size_t error_size)
{
#define INVALID(cond, msg)                                                     \
    do {                                                                       \
        if (cond) {                                                            \
            if (error != NULL && error_size > 0) {                             \
                snprintf(error, error_size, "%s: %s", key, msg);               \
            }                                                                  \
            return -1;                                                         \
        }                                                                      \
    } while (0)

    if (cfg->belt_speed_m_s < 0.002 || cfg->belt_speed_m_s > 1.0) {
        INVALID(1, "belt_speed_m_s fuera de 0.002..1.0");
    }
    if (cfg->grain_spacing_cm < 1.0 || cfg->grain_spacing_cm > 100.0) {
        INVALID(1, "grain_spacing_cm fuera de 1..100");
    }
    if (cfg->ir_to_gate_cm < 1.0 || cfg->ir_to_gate_cm > 100.0) {
        INVALID(1, "ir_to_gate_cm fuera de 1..100");
    }
    if (cfg->reaction_ms < 0 || cfg->reaction_ms > 5000) {
        INVALID(1, "reaction_ms fuera de 0..5000");
    }
    if (cfg->frame_max_age_ms < 50 || cfg->frame_max_age_ms > 2000) {
        INVALID(1, "frame_max_age_ms fuera de 50..2000");
    }
    if (cfg->cell_offset_cm < -50.0 || cfg->cell_offset_cm > 50.0) {
        INVALID(1, "cell_offset_cm fuera de -50..50");
    }
    if (cfg->weight_ema_tau_s < 0.1 || cfg->weight_ema_tau_s > 60.0) {
        INVALID(1, "weight_ema_tau_s fuera de 0.1..60");
    }
    if (cfg->hx711_rate_sps != 10 && cfg->hx711_rate_sps != 80) {
        INVALID(1, "hx711_rate_sps debe ser 10 u 80");
    }
    if (cfg->steps_per_rev < 200 || cfg->steps_per_rev > 10000) {
        INVALID(1, "steps_per_rev fuera de 200..10000");
    }
    if (cfg->pulley_mm_rev < 10.0 || cfg->pulley_mm_rev > 500.0) {
        INVALID(1, "pulley_mm_rev fuera de 10..500");
    }
    if (cfg->accel_steps_s2 < 100 || cfg->accel_steps_s2 > 100000) {
        INVALID(1, "accel_steps_s2 fuera de 100..100000");
    }
    if (cfg->servo_closed_us < 500 || cfg->servo_closed_us > 2500 ||
        cfg->servo_open_us < 500 || cfg->servo_open_us > 2500 ||
        cfg->servo_closed_us == cfg->servo_open_us) {
        INVALID(1, "servo_closed_us/open_us invalidos");
    }
    {
        const int per_servo[] = {cfg->servo_maduro_open_us,
                                 cfg->servo_maduro_closed_us,
                                 cfg->servo_negro_open_us,
                                 cfg->servo_negro_closed_us};
        for (int i = 0; i < 4; i++) {
            if (per_servo[i] != 0 &&
                (per_servo[i] < 500 || per_servo[i] > 2500)) {
                INVALID(1, "servo por compuerta fuera de 500..2500");
            }
        }
        for (int servo = 0; servo < 2; servo++) {
            if (cafesort_config_servo_us(cfg, servo, 1) ==
                cafesort_config_servo_us(cfg, servo, 0)) {
                INVALID(1, "servo con desvio igual al reposo");
            }
        }
    }
    if (cfg->gate_dwell_ms < 50 || cfg->gate_dwell_ms > 30000) {
        INVALID(1, "gate_dwell_ms fuera de 50..30000");
    }
    if (cfg->watchdog_ms < 100 || cfg->watchdog_ms > 5000) {
        INVALID(1, "watchdog_ms fuera de 100..5000");
    }
    if (cfg->fault_hold_max_s < 10 || cfg->fault_hold_max_s > 3600) {
        INVALID(1, "fault_hold_max_s fuera de 10..3600");
    }
    if (cfg->sensor_period_ms < 5 || cfg->sensor_period_ms > 1000) {
        INVALID(1, "sensor_period_ms fuera de 5..1000");
    }
    if (cfg->dht_period_ms < 500 || cfg->dht_period_ms > 10000) {
        INVALID(1, "dht_period_ms fuera de 500..10000");
    }
    if (cfg->pin_step < 0 || cfg->pin_step > 255 ||
        cfg->pin_dir < 0 || cfg->pin_dir > 255 ||
        cfg->pin_ir < 0 || cfg->pin_ir > 255 ||
        cfg->pin_hx711_dt < 0 || cfg->pin_hx711_dt > 255 ||
        cfg->pin_hx711_sck < 0 || cfg->pin_hx711_sck > 255 ||
        cfg->pin_dht22 < 0 || cfg->pin_dht22 > 255 ||
        cfg->pin_servo_maduro < 0 || cfg->pin_servo_maduro > 255 ||
        cfg->pin_servo_negro < 0 || cfg->pin_servo_negro > 255 ||
        cfg->pin_led_verde < 0 || cfg->pin_led_verde > 255 ||
        cfg->pin_led_amarillo < 0 || cfg->pin_led_amarillo > 255 ||
        cfg->pin_led_rojo < 0 || cfg->pin_led_rojo > 255 ||
        cfg->pin_buzzer < 0 || cfg->pin_buzzer > 255) {
        INVALID(1, "pin GPIO fuera de 0..255");
    }
    if (cfg->camera_trigger_frames < 1 || cfg->camera_trigger_frames > 30) {
        INVALID(1, "camera_trigger_frames fuera de 1..30");
    }
    if (cfg->camera_trigger_score < 0.05 || cfg->camera_trigger_score > 1.0) {
        INVALID(1, "camera_trigger_score fuera de 0.05..1.0");
    }
    if (cfg->camera_trigger_rearm_ms < 500 || cfg->camera_trigger_rearm_ms > 60000) {
        INVALID(1, "camera_trigger_rearm_ms fuera de 500..60000");
    }
    if (cfg->camera_trigger_delay_ms < 0 || cfg->camera_trigger_delay_ms > 30000) {
        INVALID(1, "camera_trigger_delay_ms fuera de 0..30000");
    }
    if (cfg->gate_negro_delay_ms < 0 || cfg->gate_negro_delay_ms > 30000 ||
        cfg->gate_maduro_delay_ms < 0 || cfg->gate_maduro_delay_ms > 30000) {
        INVALID(1, "gate_*_delay_ms fuera de 0..30000");
    }
    if (cfg->negro_min_score < 0.0 || cfg->negro_min_score > 1.0) {
        INVALID(1, "negro_min_score fuera de 0..1");
    }
    if (cfg->stop_settle_ms < 0 || cfg->stop_settle_ms > 5000) {
        INVALID(1, "stop_settle_ms fuera de 0..5000");
    }
    if (cfg->stop_classify_frames < 1 || cfg->stop_classify_frames > 20) {
        INVALID(1, "stop_classify_frames fuera de 1..20");
    }
    if (cfg->stop_max_ms < 500 || cfg->stop_max_ms > 30000) {
        INVALID(1, "stop_max_ms fuera de 500..30000");
    }
    if (cfg->telemetry_enabled != 0 && cfg->telemetry_enabled != 1) {
        INVALID(1, "telemetry_enabled debe ser 0 o 1");
    }
    if (cfg->telemetry_period_ms < 1000 || cfg->telemetry_period_ms > 60000) {
        INVALID(1, "telemetry_period_ms fuera de 1000..60000");
    }
    if (cfg->telemetry_queue < 1 || cfg->telemetry_queue > 64) {
        INVALID(1, "telemetry_queue fuera de 1..64");
    }
    if (cfg->pin_step == cfg->pin_dir ||
        cfg->pin_servo_maduro == cfg->pin_servo_negro) {
        INVALID(1, "pines de motor/servo duplicados");
    }
#undef INVALID
    return 0;
}

int cafesort_config_load(const char *path, cafesort_config_t *cfg,
                         char *error, size_t error_size)
{
    FILE *file;
    char line[256];
    int line_number = 0;

    if (cfg == NULL) {
        return -1;
    }
    cafesort_config_defaults(cfg);
    if (path == NULL) {
        return 0;
    }
    file = fopen(path, "r");
    if (file == NULL) {
        if (errno == ENOENT) {
            return 0;
        }
        if (error != NULL && error_size > 0) {
            snprintf(error, error_size, "no pude abrir %s", path);
        }
        return -1;
    }

    while (fgets(line, sizeof(line), file) != NULL) {
        char *text;
        char *eq;
        char *key;
        char *value;

        line_number++;
        text = trim(line);
        if (*text == '\0' || *text == '#') {
            continue;
        }
        eq = strchr(text, '=');
        if (eq == NULL) {
            if (error != NULL && error_size > 0) {
                snprintf(error, error_size, "%s:%d sin '='", path, line_number);
            }
            fclose(file);
            return -1;
        }
        *eq = '\0';
        key = trim(text);
        value = trim(eq + 1);
        if (*key == '\0' || *value == '\0') {
            if (error != NULL && error_size > 0) {
                snprintf(error, error_size, "%s:%d clave/valor vacio",
                         path, line_number);
            }
            fclose(file);
            return -1;
        }
        if (apply(cfg, key, value) != 0) {
            if (error != NULL && error_size > 0) {
                snprintf(error, error_size, "%s:%d valor invalido para %s",
                         path, line_number, key);
            }
            fclose(file);
            return -1;
        }
    }
    fclose(file);
    if (validate(cfg, "config", error, error_size) != 0) {
        return -1;
    }
    return 0;
}
