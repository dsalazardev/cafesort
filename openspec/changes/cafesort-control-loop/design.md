# Design

## Context

Ver `proposal.md` para la motivación. FW-03 dejó TCP 5000, cola con drop-oldest, memoria RKNN persistente, `serve`, `smoke` y métricas. La placa procesa ~4,4 fps (decode 116 ms, inferencia 99 ms, post 9,5 ms, total 227 ms) con RSS 5,2-6,2 MB. La banda se decide a 0,10 m/s, con granos cada 12-15 cm, IR 10 cm antes del desviador y 48 cm de banda útil. El firmware físico se construye sobre ese contrato; no se rediseña la ingesta.

## Goals / Non-Goals

**Goals:**
- Cerrar el pinout, el PWM de servos, el motor, los sensores y la FSM de 50 Hz.
- Correlacionar el frame más reciente con el grano que cruza el IR, con edad máxima explícita.
- Operar `cafesort run` con ingesta + control y conservar `smoke`, `serve`, `io --test`.
- Dejar un failsafe verificable y un despliegue reproducible.

**Non-Goals:**
- Telemetría HTTP/JSON-lines (FW-06), precisión/accuracy (FW-07), Backend/Frontend.
- Encoder, cambios de modelo o assets, PWM hardware, `libgpiod`.
- Usar el peso como criterio de clasificación en esta fase.

## Pinout definitivo

Pinout completo del header: `PINOUT_LUCKFOX_PICO_MAX.md` (raíz del proyecto), transcrito de la imagen oficial.

| Función | GPIO | Pin físico | Fuente/nota |
|---|---:|---:|---|
| STEP | 66 | 26 | `AGENTS.md:346` |
| DIR | 67 | 27 | `AGENTS.md:347` |
| HX711 DT | 68 | 21 | `AGENTS.md:348` |
| HX711 SCK | 69 | 22 | `AGENTS.md:349` |
| IR E18-D80NK | 55 | 4 | imagen oficial; UART4_CTS_M1/PWM11_IR_M1 |
| DHT22 | 52 | 7 | imagen oficial; UART4_RX_M1/PWM8_M1 |
| MG90S (maduro) | 58 | 9 | imagen oficial; I2C3_SDA_M1/PWM0_M1 |
| SG90 (negro) | 59 | 10 | imagen oficial; I2C3_SCL_M1/PWM11_IR_M2 |
| LED verde | 64 | 24 | imagen oficial; UART1_CTS_M1/I2C4_SDA_M0 |
| LED amarillo | 65 | 25 | imagen oficial; UART1_RTS_M1/I2C4_SCL_M0; LED verificado |
| LED rojo | 70 | 29 | imagen oficial; UART0_RTS_M1/I2C3_SCL_M0 |
| Buzzer | 48 | 12 | imagen oficial; SPI0_CS0_M0 |

**Pin 16:** la imagen oficial asigna el pin físico 16 a `GPIO1_C3` (GPIO51), no a GPIO65. `GPIO2_A1` (GPIO65) es el pin 25 y es el LED amarillo; `GPIO2_B0` (GPIO72) es el pin 17. El LED amarillo se verificó en el pin 25 con GPIO65 (2026-11-30). El pin 16/GPIO51 queda libre y no se usa.

**EN:** el A4988 queda con `EN` puenteado a GND, como está hoy. El driver permanece habilitado con torque de retención; en FAULT el firmware deja STEP bajo y DIR sin cambios, y el corte de potencia es manual (interruptor de VMOT). Limitación documentada; no hay GPIO de `EN` ni se añade uno.

**Pinmux:** UART4 (55/52), I2C3 (58/59/70), SPI0 (48) y UART1 (68/69) no se usan en esta fase; el firmware los sacrifica como GPIO. El PWM es por software. PCA9685 queda como fallback documentado, pero exigiría liberar I2C3 o usar otro bus; no se implementa aquí.

## Decisions

### D1. Servos de 180°

Se asumen MG90S y SG90 de 180°. `io --test` aplica 1,0 ms, 1,5 ms y 2,0 ms; si el servo gira continuamente o no sostiene posición, se marca como 360° y el change se bloquea. El neutro es 1,5 ms; la banda muerta se verifica observando que 1,5 ms no mueve la compuerta.

### D2. PWM software a 50 Hz

Un solo hilo `pwm` genera 50 Hz con `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)`. En cada periodo de 20 ms emite dos pulsos secuenciales (servo maduro y servo rechazo), de 1,0-2,0 ms; el resto del periodo queda idle. Objetivo de jitter **≤20 µs**; criterio de aceptación para compuertas **p95 ≤50 µs**; por debajo de eso el temblor es invisible y 20 µs se persigue solo si el MVP funciona. Sin osciloscopio se mide con un jumper de loopback: salida PWM a GPIO de entrada IR 55 (IR desconectado), timestamp de flanco en el hilo de control y diferencia contra el periodo absoluto; se registran p50/p95/máx. Si el jitter supera 50 µs, se detiene la fase y se evalúa PCA9685; no se acepta “se ve estable”.

**Revisión 2026-11-30 (observado en placa):** con pulsos continuos, el jitter del PWM por software hacía que el SG90 "buscara" sin parar en reposo. En `run`, cada servo recibe pulsos solo durante **700 ms** tras cada orden (≈180 ms de recorrido + 300 ms de dwell + margen); después la señal queda en bajo y el servo conserva la posición por la fricción del tren de engranajes (sin carga en la compuerta). `io --test` y `pwm_spike` siguen con pulsos continuos. Esto no sustituye la medición de 0.3.

### D3. Correlación frame↔grano

En el flanco IR se toma el frame más reciente de la cola de FW-03. La edad se mide con `CLOCK_MONOTONIC`: `now_ns - slot.recv_ns`. Se acepta **≤550 ms** (`frame_max_age_ms`); si es mayor, el grano se descarta, se incrementa `stale_frame` y **no se actúa** con la clase del grano anterior. No hay canal inverso: el PC envía en continuo, el drop-oldest deja el frame más nuevo y la separación de 1,2-1,5 s permite que el frame de 227 ms corresponda al grano que llega; el timestamp y `frame_id` se guardan en la traza. La edad se verifica provocando un frame viejo y comprobando que la compuerta no se mueve.

**Revisión 2026-11-30 (medido en placa):** la edad se cuenta desde `recv_ns`, antes del decode; el pipeline real (decode ~120 ms + inferencia ~99 ms + post 9-30 ms) deja el frame publicado con **≥255 ms** de edad y, a ~4 fps, entre 255 y 500 ms en el flanco IR. Con 250 ms se descartaba el 100 % de los granos (`c8_noframe`: 7/7 `stale_frame`). Decisión del dueño: **550 ms** = pipeline + un intervalo entre frames + margen. A 0,10 m/s el grano avanza 5,5 cm en ese tiempo; con separación de 12-15 cm la correlación sigue sin ambigüedad. Bajar la latencia del decode permitiría volver a un límite menor.

### D4. Retardo IR→compuerta

Fórmula: `delay = (10 cm − v · t_reaction) / v`, con `v=0,10 m/s` y `t_reaction=0,5 s` como valor inicial medido. Resultado: `(100 mm − 100 mm/s · 0,5 s) / 100 mm/s = 0,5 s`. `v` y `t_reaction` son claves de `cafesort.conf`; la calibración se hace primero con banda vacía (medir tiempo IR→compuerta con un objeto de prueba) y después con 10 granos por clase, ajustando el retardo hasta que el grano caiga en la tolva correcta. Sin encoder, el retardo es por tiempo y se revalida con la banda a la velocidad nominal.

### D5. Dos compuertas

Orden físico: **rechazo primero, maduro después**. La compuerta de rechazo (SG90) desvía `negro`; la de maduro (MG90S) desvía `maduro`; `pinton` y `verde` pasan ambas. Recorrido de 90°: 1,0 ms cerrado, 2,0 ms abierto; transición ~180 ms; dwell mínimo 300 ms. **Revisión 2026-11-30 (placa):** las paletas están montadas con el reposo en 1,5 ms (posición de arranque y de FAULT); con cerrado = 1,0 ms no volvían a su lugar tras actuar. En `/root/project/cafesort.conf` queda `servo_closed_us=1500` (recorrido 1,5→2,0 ms ≈45°); si no alcanza para desviar, se recoloca el brazo del servo para que el reposo sea 1,0 ms y se restituye el default. Si un segundo grano llega antes de que la compuerta esté cerrada, se marca `gate_conflict`, se descarta el grano y se cuenta; no se intenta adivinar el destino. Si ocurren 3 conflictos en 30 s, se para el motor, servos a neutro y FAULT. La separación de 12-15 cm (1,2-1,5 s) deja margen suficiente.

### D6. Motor

NEMA17 con A4988 en **1/8 de micropaso** (1600 pasos/rev) y polea GT2 de 40 dientes (80 mm/rev): a 0,10 m/s son 1,25 rev/s = **2000 pasos/s**, por debajo de 2,5 kHz. Rampa de aceleración 2000 pasos/s² (0→2000 en 1 s), deceleración igual. `EN` queda puenteado a GND; en FAULT el firmware deja STEP bajo, DIR sin cambios y servos a neutro, con torque de retención y corte manual de VMOT. Watchdog de progreso por **cadencia de pulsos STEP**: si no hay flanco de STEP dentro de 500 ms en RUN, se para y se marca `motor_stall`.

**Revisión 2026-11-30 (medido en placa):** el tick de 2 kHz con 1 STEP máximo por tick perdía el 17 % del ritmo (2000→1665); se permite recuperar hasta 2 STEP por tick y el banco da 18.998/19.000 pasos en 10 s. En el banco la banda avanza a 2000 pasos/s, pero **dentro de `run` 2000 pasos/s no mueve la banda** (vibra en sitio) con Vref 0,32 V; 500, 1000 y 1500 sí avanzan. Velocidad operativa elegida por el dueño: **0,0125 m/s = 250 pasos/s** (`belt_speed_m_s=0.0125`; 1000 y 500 pasos/s le parecieron demasiado rápidas). Retardo IR→compuerta (10 cm − 1,25 cm/s·0,5 s)/1,25 cm/s = 7,5 s; con separación de 12 cm, un grano cada 9,6 s. Límite inferior práctico: un grano de 1,5 cm tapa el IR 1,2 s a esta velocidad; por debajo de ~0,0075 m/s superaría los 2 s y dispararía `IR activo >2s`. Volver a 0,10 m/s exige subir Vref de forma controlada (sin exceder la corriente nominal del motor) y repetir B7.

### D7. HX711

La celda de barra se monta **bajo un soporte de la banda** (rodillo o placa de apoyo), no bajo una tolva; el peso se obtiene como **delta de carga del soporte** cuando pasa el grano. Muestreo a **80 SPS** con `RATE` a DVDD; antes de implementar hay que verificar el pin `RATE` del módulo: si está fijo a GND (10 SPS), no se puede pesar por grano y el diseño degrada a **registro agregado**, declarado explícitamente, sin prometer peso por grano.

**Posición de la celda:** el soporte está a `cell_offset_cm` del IR, positivo aguas abajo (clave de `cafesort.conf`, por defecto `+8`). El grano llega al soporte `t_cell = cell_offset_cm / (v·100)` segundos después del flanco IR. **Ventana de captura:** `[t_cell − 100 ms, t_cell + 400 ms]`, no una ventana fija sobre el IR. Si `cell_offset_cm` es 0, la celda está en el IR y la ventana coincide con la anterior.

**Línea base:** `baseline` por media exponencial (τ = `weight_ema_tau_s`, 5 s por defecto) actualizada solo fuera de la ventana; `delta = muestra − baseline`. Sin esto la deriva térmica del soporte se come una joroba de 1,5 g.

La celda de 5 kg está sobredimensionada para granos de 1,2-1,8 g: el piso de ruido manda. No se promete error de 0,3 g hasta medirlo en B8.

Detección de joroba por umbral de derivada; peso = mediana de la meseta, con tara y calibración de 1 kg persistidas en `/root/project/hx711_cal.txt`. El motor y la banda cargan la celda: se registra el piso de ruido en reposo y con banda vacía. Si el piso supera el peso típico de un grano, `weight_g=null` (`hx711_miss`); si no hay calibración, `weight_g=null` (`hx711_uncal`). Sigue siendo **solo registro**: no decide clase ni compuerta. Cambiar a criterio de actuación requiere otro change.

### D8. DHT22

Hilo de sensores de baja prioridad, lectura cada 2 s, solo registro ambiental. Si falla o tarda más de 2 s, `dht_fail++`, se conserva el último valor válido y no se bloquea el control. No participa en la decisión.

### D9. Hilos, stacks y memoria

Se suman tres hilos a los dos de FW-03:

| Hilo | Stack | Prioridad | Función |
|---|---:|---:|---|
| `pwm` | 64 KiB | 30 | 50 Hz, dos pulsos |
| `control` | 128 KiB | 25 | FSM 50 Hz, IR, watchdog |
| `sensors` | 128 KiB | 5 | HX711/DHT22 |
| `inference` | 256 KiB | 20 | RKNN/NMS existente |
| `frame_rx` | 64 KiB | 10 | TCP existente |

Total de stacks: 640 KiB. No hay `malloc` en el lazo: buffers, colas, configuración y estado son estáticos; `rknn_tensor_mem` sigue siendo persistente. El control usa `clock_nanosleep` absoluto y no hace sysfs por bit.

### D10. Failsafe

| Condición | Detección | Acción |
|---|---|---|
| Sin frame >500 ms | `now - last_frame_ns` | FAULT: STEP bajo, DIR sin cambios, servos neutro, LED rojo, buzzer; torque retenido y corte manual de VMOT |
| Frame viejo en IR (>550 ms) | edad en el flanco | descartar grano, `stale_frame++`, no actuar |
| Sin IR >2 s en RUN | temporizador | FAULT: STEP bajo, servos neutro |
| Servo fuera de rango | `io --test`/FSM | FAULT, STEP bajo, servos neutro |
| Motor sin progreso 500 ms | cadencia de STEP | FAULT, STEP bajo, DIR sin cambios, torque retenido |
| `gate_conflict` 3 veces en 30 s | contador con ventana | descartar granos afectados; al tercero, FAULT |
| HX711/DHT22 caídos | timeout de sensor | solo log/contador; no FAULT |
| Backend/telemetría | fuera de alcance | no aplica |

Recuperación: solo por comando explícito `run`/reinicio; no auto-reset silencioso. En FAULT el motor no recibe pasos y queda con torque de retención; el corte de VMOT es manual y los servos quedan en neutro.

**Retención térmica:** en FAULT el driver conserva torque con EN a GND. Tras `fault_hold_max_s` (300 s) el firmware SHALL emitir un aviso explícito ("requiere corte manual de VMOT") con patrón de buzzer y LED rojo, y SHALL mantener STEP bajo. No puede desenergizar por firmware; la limitación se documenta en README y en el procedimiento de operación.

### D11. Configuración

`/root/project/cafesort.conf`, formato `clave=valor`, leído al arrancar. Claves mínimas:

```text
port=5000
belt_speed_m_s=0.10
grain_spacing_cm=12
ir_to_gate_cm=10
reaction_ms=500
frame_max_age_ms=550
cell_offset_cm=8
weight_ema_tau_s=5
hx711_rate_sps=80
steps_per_rev=1600
pulley_mm_rev=80
accel_steps_s2=2000
servo_open_us=2000
servo_closed_us=1000
gate_dwell_ms=300
watchdog_ms=500
fault_hold_max_s=300
sensor_period_ms=200
dht_period_ms=2000
pin_step=66
pin_dir=67
pin_ir=55
pin_hx711_dt=68
pin_hx711_sck=69
pin_dht22=52
pin_servo_maduro=58
pin_servo_negro=59
pin_led_verde=64
pin_led_amarillo=65
pin_led_rojo=70
pin_buzzer=48
```

Si falta una clave se usa el default; si está corrupta o fuera de rango, el proceso no arranca y no energiza nada. `cell_offset_cm` es positivo aguas abajo del IR y `hx711_rate_sps` es informativa: el estado físico de `RATE` manda. `EN` no es configurable: queda puenteado a GND; el firmware solo controla STEP y DIR.

### D12. Modos y despliegue

`cafesort io --test` prueba cada salida sin FSM; `cafesort run` inicia ingesta + control; `serve` y `smoke` se conservan. El script de despliegue copia binario/modelo/config, verifica sha256 y deja un servicio de arranque **desactivado por defecto**; Daner decide si se habilita. Sin telemetría HTTP en esta fase.

## Risks / Trade-offs

- **EN a GND** → el driver conserva torque de retención en FAULT; el corte real de VMOT es manual. Limitación documentada.
- **Pin 16 resuelto** → `GPIO1_C3` (GPIO51); `GPIO65` es el pin 25 y se verificó con LED. No hay pin 16 ambiguo.
- **Jitter >50 µs** → se detiene la fase y se evalúa PCA9685; no se ignora. 20 µs es objetivo, no puerta.
- **Pipeline de ~255 ms y grano cada 1,2-1,5 s** → 550 ms (medido; 250 ms descartaba todo); se mide con `stale_frame` y traza.
- **Dos compuertas con granos solapados** → descartar y contar `gate_conflict`; 3 en 30 s → FAULT.
- **HX711 con celda de 5 kg** → solo registro; no se usa para clasificar; si el ruido tapa la joroba, `weight_g=null`.
- **DHT22 bit-bang** → baja prioridad y timeout; nunca bloquea el control.
- **RAM 181 MB** → 640 KiB de stacks y buffers estáticos; se mide RSS en soak.

## Migration Plan

1. Fase 0: pinout y pinmux cerrados (0.1/0.5); faltan servo 180° y jitter; sin estos dos no se escribe código.
   **Excepción 2026-11-30:** por instrucción del usuario se implementó Fase A (A1-A6) con tests host antes de cerrar 0.2/0.3; 0.2/0.3/0.4 y A7 siguen abiertos y el PWM no está validado en placa.
2. Fase A: HAL, IR, PWM, LEDs/buzzer, `io --test`, tests host.
3. Fase B: motor, HX711, DHT22, config, tests con reloj simulado.
4. Fase C: FSM, correlación, watchdog, failsafe, `run`, soak 30 min, despliegue.
5. Rollback: `smoke` y `serve` permanecen; si falla el control, se restaura el binario FW-03 y no se energiza el motor.

## Decisiones del dueño

- **Peso:** solo registro; por grano si `RATE=80`, nunca criterio de clase ni compuerta.
- **Compuertas:** rechazo primero, maduro después; confirmado.
- **Arranque automático:** desactivado por defecto.
- **EN:** A4988 con `EN` a GND; torque de retención en FAULT y corte manual de VMOT.
- **Pin 16:** `GPIO1_C3` (GPIO51), libre; GPIO65 es el pin 25 (LED amarillo, verificado).

No hay preguntas abiertas de diseño. El único dato pendiente es físico: verificar el pin `RATE` del módulo HX711 (80 SPS vs 10 SPS) antes de prometer peso por grano.
