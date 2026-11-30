# Design

## Context

Ver `proposal.md` para la motivación. El firmware actual es un CLI de una imagen (`src/main.c:58-125`); `rknn_engine_run` crea y destruye `rknn_tensor_mem` y hace `malloc` de las seis salidas en cada frame (`src/npu/rknn_engine.c:547-615`). El runtime se busca hoy `/oem` antes de `/root` (`:483-484`), aunque el spec vigente exige lo contrario (`openspec/specs/firmware-inference/spec.md:20-33`). La placa tiene 181 MB, driver rknpu v0.8.2, uClibc y Ethernet directa; no hay PWM hardware ni libgpiod.

Decisiones ya tomadas para fases posteriores, **no implementadas aquí**: servos de 180° (MG90S 500-2500 µs, neutro 1500 µs, banda muerta 5 µs, 0,12 s/60° a 4,8 V, 750 mA en bloqueo), banda 0,10 m/s inicial, separación entre granos 15 cm, IR 10 cm antes del desviador y retardo IR→desviador ~0,5 s. El pinout de IR/DHT22/servos/LEDs/buzzer sigue **A CONFIRMAR** y no bloquea FW-03 porque no se usa GPIO.

## Goals / Non-Goals

**Goals:**
- Recibir frames JPEG 640x640 por TCP 5000 con framing determinista y reconexión.
- Sostener un lazo decodifica→infiere→postprocesa con un frame en vuelo y uno pendiente.
- Reutilizar memoria RKNN y buffers de salida; no asignar memoria en el lazo de inferencia.
- Medir latencias con `CLOCK_MONOTONIC` y contadores verificables.

**Non-Goals:**
- GPIO, IR, HX711, DHT22, motor, servos, LEDs, buzzer, PWM.
- Máquina de estados de actuación, telemetría HTTP/JSON-lines y precisión.
- Cambiar el modelo, el pinout, `AGENTS.md` o los assets.

## Decisions

### D1. Framing exacto

El campo `length` cuenta **todos los bytes posteriores al propio campo length**:

```text
uint32_be length
uint8     version = 1
uint64_be frame_id
uint64_be ts_ms
uint8     jpeg[length - 17]
```

Por tanto `length = 17 + jpeg_len`. Ejemplo con el fixture de 48.537 B: `length = 48.554 = 0x0000BDAA`; en el cable hay `4 + 48.554 = 48.558` bytes. `length` máximo = `17 + 524.288 = 524.305` (512 KiB de JPEG). Todos los enteros son big-endian.

**Alternativa descartada:** que `length` incluya la cabecera completa. obliga a restar 4 en cada lectura y hace ambiguo el límite; se descarta por claridad y por el contrato de `AGENTS.md:124-126`.

### D2. Frame máximo y longitud inválida

Si `length < 17` o `length > 524.305`, se cierra la conexión, se registra `invalid_length` y se espera una conexión nueva. No se intenta leer ni descartar el cuerpo: con una longitud corrupta no hay forma fiable de resincronizar el stream y solo hay un cliente. Un frame truncado o sin datos durante 2 s se trata igual (`timeout`).

**Alternativa descartada:** leer y descartar hasta `length`; un valor corrupto podría bloquear el receptor o consumir memoria. Cerrar es más seguro y acota el daño.

### D3. Concurrencia de FW-03: dos hilos

- `frame_rx`: acepta, lee, valida y publica el frame. Stack 64 KiB; `SCHED_FIFO` prioridad 10.
- `inference`: decodifica, infiere, postprocesa y actualiza métricas. Stack 256 KiB; `SCHED_FIFO` prioridad 20.
- El hilo principal solo orquesta, atiende señales y hace `join`.

No se usan cuatro hilos porque todavía no hay control 50 Hz, sensores ni telemetría; añadirlos ahora multiplicaría stacks y contención sin validar nada. Si `SCHED_FIFO` falla por permisos, se usa `SCHED_OTHER` y se registra el fallback. El receptor nunca bloquea al inferidor: publica en la cola y vuelve a leer.

### D4. Drop-oldest con un frame en vuelo y uno pendiente

El inferidor posee el frame **in-flight**. El receptor copia el frame completo al slot **pending** bajo mutex. Si pending ya está ocupado, libera el pending anterior, incrementa `dropped_old` e instala el nuevo; el in-flight no se toca. Cada slot guarda JPEG, `frame_id` y `ts_ms`. El hilo receptor compara `frame_id` con el último **recibido** y, si no es `last_received_id + 1`, incrementa `frame_gap` (el primero no cuenta). La inferencia no calcula saltos: como el pendiente se sobrescribe con drop-oldest, contarlos allí convertiría cada descarte en un falso salto de red. `dropped_old` y `frame_gap` son contadores independientes. El productor nunca espera a que el inferidor termine.

**Alternativa descartada:** bloquear al receptor hasta que haya hueco; añade latencia y puede perder la conexión. **Alternativa descartada:** cola ilimitada; crece sin control y retrasa la decisión.

### D5. Memoria estática, arena JPEG y RKNN persistente

Presupuesto de buffers del firmware:

| Buffer | Bytes |
|---|---:|
| 2 × JPEG (máximo) | 1.048.576 |
| RGB 640x640x3 | 1.228.800 |
| 6 salidas float (67.200 floats) | 268.800 |
| `decoded` 8.400 × 24 B | 201.600 |
| 32 detecciones | 768 |
| Arena interna de `stb_image` | 4.194.304 |
| **Total buffers estáticos** | **6.942.848** |

El modelo (4.142.343 B) y la memoria interna de RKNN se contabilizan aparte; el RSS real se mide en la prueba de 1.000 frames, no se promete aquí.

`jpeg_decode.c` define `STBI_MALLOC`/`STBI_REALLOC`/`STBI_FREE` sobre una arena estática de 4 MiB con reset después de copiar a RGB. Así `stbi_load_from_memory` no llama a `malloc` y el lazo no asigna memoria. La arena es un presupuesto inicial: la tarea de 1.000 frames mide su pico; si lo supera, la tarea falla y se revisa el diseño, no se ignora.

`rknn_engine_open` crea una vez el `rknn_tensor_mem` de entrada y los seis de salida, y llama una vez a `rknn_set_io_mem`. `rknn_engine_run` solo copia RGB a la memoria existente, ejecuta, de-cuantiza en los buffers float persistentes y postprocesa. `rknn_engine_close` destruye la memoria. No hay `create_mem`, `destroy_mem`, `malloc` ni `free` por frame.

**Alternativa descartada:** dejar la asignación interna de `stb_image`; incumple el contrato de “sin malloc en el lazo”. **Alternativa descartada:** `want_float=1`; RV1106 no lo soporta en este caso y ya se usa de-cuantización manual.

### D6. Timeout, reconexión y señales

El socket aceptado usa `TCP_NODELAY`. El timeout se mide **por frame**: al leer el primer byte de un frame se fija `deadline = ahora + 2 s`, y antes de cada lectura se usa `poll()` con el tiempo restante; si expira, se cierra solo esa conexión, se incrementa `timeout` y el proceso vuelve a `accept()` sin reiniciar. `SO_RCVTIMEO` no se usa como mecanismo: aplica por `recv()` y un cliente que envíe 1 byte cada 1,5 s nunca lo dispararía. Solo se atiende una conexión a la vez; el `listen` tiene backlog 1. `SIGINT`/`SIGTERM` activan un flag `volatile sig_atomic_t`, cierran el listener, despiertan a los hilos y esperan `join`. `frame_id` continúa entre conexiones para detectar saltos.

**Alternativa descartada:** reiniciar el proceso al desconectarse; pierde el modelo y las métricas.

### D7. Latencias y métricas

Se usa `clock_gettime(CLOCK_MONOTONIC)` en nanosegundos. Por frame se registran:

- `recv_complete_ns`: cabecera y JPEG completos.
- `decode_ns`: fin de JPEG - recv_complete.
- `infer_ns`: fin de `rknn_run` - fin de decode.
- `post_ns`: fin de NMS - fin de infer.
- `total_ns`: fin de post - recv_complete.
- `frame_id`, `ts_ms` del productor, `detections`.
- Contadores de frame: `received`, `processed`, `dropped_old`, `invalid_version`, `invalid_length`, `invalid_jpeg`, `frame_gap`, `in_flight` (en vuelo **o** pendiente).
- Contadores de conexión: `accepted`, `closed` (cerrada por el cliente o por error, **sin contar** timeouts), `timeouts`, `active`.

`ts_ms` es del productor y no se usa para latencia local; mezclar relojes daría cifras falsas. La salida por defecto es texto; `--json` emite una línea JSON por frame. `--frames N` termina tras N frames procesados y muestra el resumen. No se promete FPS.

## Risks / Trade-offs

- **Arena de 4 MiB insuficiente** → la prueba de 1.000 frames mide el pico; si falla, se revisa el tamaño o el decoder antes de continuar.
- **`SCHED_FIFO` no disponible o produce inanición** → fallback a `SCHED_OTHER`, prioridad observada y watchdog de progreso.
- **Frame corrupto o cliente malicioso** → límite de 512 KiB, deadline de 2 s por frame (incluido goteo lento), cierre de conexión y contadores.
- **Drop-oldest oculta pérdida** → `dropped_old`, `frame_gap` y resumen por ejecución; no se presenta como éxito silencioso.
- **Crecimiento de RSS por RKNN o fragmentación** → prueba de 1.000 frames con RSS inicial/final y contadores que cuadren.
- **El modelo sigue sin validar** → FW-03 valida transporte y reutilización, no precisión; `not_hardware_validated` sigue vigente.

## Migration Plan

1. Corregir el orden de runtime y añadir regresión.
2. Implementar parser y validación puros con tests host.
3. Añadir servidor TCP y reconexión.
4. Añadir doble buffer y drop-oldest.
5. Refactorizar el engine a memoria RKNN persistente y arena JPEG.
6. Integrar `serve`, métricas y `--json`.
7. Probar 1.000 frames en host y en placa con el generador Python; medir RSS y latencias.
8. Actualizar README y spec; el modo `smoke` se conserva como rollback.

## Open Questions

Ninguna que bloquee FW-03. El pinout y las decisiones de actuación quedan para FW-04; no cambian el framing, la cola ni la memoria de este change.
