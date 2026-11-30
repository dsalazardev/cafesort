# Proposal

## Why

FW-03 ya recibe frames, infiere y mide, pero el firmware no puede mover la banda, leer el IR, posicionar servos, pesar ni apagar el motor de forma segura. Sin esa capa física el sistema no clasifica ni enruta granos reales. Este change cubre todo el control físico que falta, en tres fases internas, sin telemetría ni validación de precisión.

**Estado del pinout:** el pin físico 16 es `GPIO1_C3` (GPIO51), no GPIO65/`GPIO2_B0`; `GPIO2_A1` (GPIO65) es el pin 25 y el LED amarillo, verificado con LED el 2026-11-30. El pinmux de los pines usados está libre. `A4988 EN` queda puenteado a GND: el driver conserva torque de retención en FAULT y el corte de VMOT es manual; es una limitación documentada, no un pin pendiente. No queda pin bloqueante; la Fase 0 continúa con servos y jitter.

## What Changes

- **Fase 0:** pinout y pinmux cerrados en `AGENTS.md` (2026-11-30); verificar servos de 180° y medir el jitter del PWM por software.
- **Fase A, entradas/salidas:** HAL GPIO con export/unexport, IR E18-D80NK con antirrebote y timestamp, dos servos de 180° por PWM software a 50 Hz, tres LEDs, buzzer y `cafesort io --test`.
- **Fase B, movimiento/sensores:** NEMA17 + A4988 con micropaso, rampa, parada segura y watchdog; HX711 con tara/calibración; DHT22 no bloqueante; `cafesort.conf` con defaults y validación.
- **Fase C, lazo:** FSM de 8 estados a 50 Hz, correlación frame↔grano con edad máxima, watchdog, matriz de failsafe, modo `cafesort run` y despliegue reproducible con script y arranque automático opcional.
- **Compatibilidad:** `cafesort smoke`, `serve`, la ingesta TCP 5000 y la memoria RKNN persistente siguen funcionando.
- **Fuera de alcance:** telemetría HTTP/JSON-lines (FW-06), precisión/accuracy (FW-07), `cafesort/Backend/`, `cafesort/Frontend/`, cambios de modelo o assets.

## Capabilities

### New Capabilities

- `firmware-control`: HAL GPIO, IR, PWM de servos, LEDs/buzzer, motor, HX711/DHT22, configuración, FSM, correlación frame↔grano, failsafe, modos `io --test` y `run`, y despliegue.

### Modified Capabilities

Ninguna. `firmware-inference` y `firmware-frame-ingest` no cambian sus requisitos; este change consume su contrato existente.

## Impact

- Código futuro: `cafesort/Backend-luckfox/src/` (HAL, io, control, sensores, configuración, CLI), `tests/`, `tools/`, `README.md` y scripts de despliegue.
- Hardware: placa Luckfox, A4988/NEMA17, HX711, DHT22, IR, MG90S, SG90, LEDs y buzzer.
- Dependencias: ninguna nueva de terceros; PWM por software sobre GPIO; sin `libgpiod` ni `libjpeg`.
- Sin cambios en `cafesort/Backend/`, `cafesort/Frontend/`, `assets/` ni en los specs ya existentes.
- **Riesgo de alcance:** si los servos de 180° o el jitter no se cierran, la implementación no comienza y el change queda en planificación.
