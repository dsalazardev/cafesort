# Proposal

## Why

FW-00..FW-02 validó una sola imagen, pero el firmware todavía no recibe frames del PC ni sostiene un lazo continuo. Sin ingesta TCP, validación de frames, buffer con descarte y memoria RKNN reutilizada no se puede medir latencia sostenida, RSS ni pérdida de frames, y no existe una base segura para actuadores o telemetría. Además, el código todavía prueba `/oem/usr/lib` antes de `/root/project/lib`, aunque el runtime de `/oem` aborta con el modelo 2.3.2; el orden debe coincidir con el spec antes de operar en continuo.

## What Changes

- Alinear el orden de búsqueda del runtime con `CAFESORT_RKNN_LIB` → `/root/project/lib` → `/oem/usr/lib`.
- Añadir un servidor TCP en el puerto 5000, una conexión a la vez, con framing `uint32_be length | uint8 version | uint64_be frame_id | uint64_be ts_ms | JPEG`.
- Validar versión, longitud máxima de 512 KB y JPEG 640x640 RGB de 3 canales antes de inferir; contar y registrar frames rechazados.
- Añadir doble buffer con un frame en vuelo y uno pendiente; descartar el pendiente más viejo cuando llegue otro y contar `dropped_old`.
- Crear `rknn_tensor_mem` y configurar `rknn_set_io_mem` una sola vez; reutilizar buffers de salida y no hacer `malloc` por frame en el lazo.
- Añadir el modo `cafesort serve --model ... --port 5000 [--frames N] [--dump-dir D] [--json]` con decodificación, inferencia, postproceso, `frame_id`, `ts_ms`, número de detecciones y latencias.
- Añadir tests host de parser, validación, cola y descarte, más un generador Python de frames para la prueba en placa.
- **Fuera de alcance:** GPIO, IR, HX711, DHT22, motor, servos, LEDs, buzzer, máquina de estados de actuación, PWM, telemetría HTTP y precisión (FW-04..FW-07). Este change no toca la placa durante la planificación.

## Capabilities

### New Capabilities

- `firmware-frame-ingest`: recepción TCP 5000, framing y validación de frames, doble buffer con drop-oldest, lazo continuo de inferencia, métricas por frame y reconexión sin reiniciar el proceso.

### Modified Capabilities

- `firmware-inference`: el orden de runtime cambia a `CAFESORT_RKNN_LIB` → `/root/project/lib` → `/oem/usr/lib` y la memoria RKNN debe ser persistente y reutilizada, sin `malloc` por frame.

## Impact

- Código: `cafesort/Backend-luckfox/src/npu/rknn_engine.c`, `src/main.c`, nuevos módulos de red/cola en `src/`, tests host y generador Python.
- Contratos: protocolo TCP 5000 de `AGENTS.md`; salida de detecciones y métricas del modo `serve`.
- Sin cambios en `cafesort/Backend/`, `cafesort/Frontend/`, `assets/luckfox_rv1106/` ni en el modelo.
- Sin cambios de hardware, pinout, actuadores ni telemetría en esta fase.
