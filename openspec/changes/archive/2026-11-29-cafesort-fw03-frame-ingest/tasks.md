# Tasks

## 1. Runtime y regresión

- [x] 1.1 Extraer la lista de candidatos de runtime a una función pura y corregir el orden a `CAFESORT_RKNN_LIB` → `/root/project/lib` → `/oem/usr/lib`; verificar con un test host que el índice de `/root` sea menor que el de `/oem`.
- [x] 1.2 Añadir una regresión que falle si `/oem` vuelve a preceder a `/root` y ejecutarla con `ctest`; documentar el orden esperado en el README del firmware.

## 2. Parser y framing

- [x] 2.1 Definir las constantes `FRAME_VERSION=1`, `FRAME_HEADER_POST_LENGTH=17`, `JPEG_MAX=524288` y `LENGTH_MAX=524305`; verificar con un test de compilación que `17 + 524288 == 524305`.
- [x] 2.2 Implementar lectura/escritura big-endian y la máquina de estados del parser para cabecera parcial, cuerpo parcial y frame completo, sin asignar memoria; verificar que un frame de 48.537 B produce `length=48.554`, total de 48.558 B y que los vectores de 1 byte/cabecera partida/cuerpo partido se procesan.
- [x] 2.3 Añadir tests host de versión distinta de 1, `length<17`, `length>524305` y frame truncado; verificar que cada caso devuelve error tipado, incrementa el contador correcto y no rompe el parser.
- [x] 2.4 Documentar en el README el framing exacto y el ejemplo numérico; verificar que el ejemplo coincide con el test de 2.2.

## 3. Servidor TCP

- [x] 3.1 Implementar `bind`/`listen` en `0.0.0.0:5000`, `SO_REUSEADDR`, backlog 1 y una sola conexión activa; verificar con un cliente local que una segunda conexión espera hasta cerrar la primera.
- [x] 3.2 Implementar lectura con deadline por frame (`poll()` con tiempo restante, 2 s desde el primer byte) y cierre solo de la conexión activa ante timeout o EOF; verificar con dos clientes: uno que deja de enviar a mitad de frame y otro que envía 1 byte cada 1,5 s; ambos deben cerrarse a los 2 s con `timeout` incrementado.
- [x] 3.3 Integrar el parser en el servidor y publicar cada frame completo en la cola; verificar con un cliente loopback que 10 frames válidos llegan completos y en orden.
- [x] 3.4 Añadir logs y contadores de conexión, cierre, timeout y bytes recibidos; verificar que un corte y una reconexión no reinician el proceso ni los contadores acumulados.

## 4. Doble buffer y descarte

- [x] 4.1 Implementar la cola de un frame en vuelo y uno pendiente con mutex/condición; verificar con un test que el productor no bloquea al consumidor.
- [x] 4.2 Implementar drop-oldest: al llegar un tercer frame, descartar el pendiente anterior e incrementar `dropped_old`; verificar que el in-flight nunca se sobrescribe.
- [x] 4.3 Detectar saltos de `frame_id` en el hilo receptor y contar `frame_gap`; verificar con secuencias 1,2,3,5 y 10,11 que el conteo es 1 en ambos casos. Añadir un test de integración con inferencia artificialmente lenta (10 frames): verificar `processed + dropped_old = received` y `frame_gap = 0`.
- [x] 4.4 Añadir tests host de cola llena, cola libre, descarte y cuadratura de contadores; verificar `received == processed + dropped_old + invalid_version + invalid_length + invalid_jpeg + in_flight` y `accepted == closed + timeouts + active`, incluyendo parada con un frame en vuelo y parada con un frame pendiente.

## 5. Memoria RKNN y JPEG

- [x] 5.1 Refactorizar `rknn_engine_open` para crear una vez el `rknn_tensor_mem` de entrada y los seis de salida, y llamar una vez a `rknn_set_io_mem`; verificar con instrumentación que no hay creación en `run`. [host test_serve: create=1, set=6 tras 100 frames]
- [x] 5.2 Refactorizar `rknn_engine_run` para copiar RGB a la memoria persistente, reutilizar los buffers float y no llamar a `malloc`/`free`; verificar con un contador de asignaciones en host/placa. [host test_serve: run=100, malloc=0; arena 1.882.528 B]
- [x] 5.3 Sustituir la asignación interna de `stb_image` por una arena estática de 4 MiB con `STBI_MALLOC`/`STBI_REALLOC`/`STBI_FREE` y reset tras copiar a RGB; verificar que el JPEG fixture sigue decodificando igual.
- [x] 5.4 Medir el pico de la arena y el número de asignaciones del lazo con 1.000 frames; verificar que el pico no supera 4 MiB y que el contador de `malloc` del lazo es cero.
- [x] 5.5 Verificar que `rknn_engine_close` destruye una sola vez la memoria RKNN y que una salida por señal no deja `rknn_tensor_mem` ni descriptores abiertos. [fake runtime: 1 cierre + 20 ciclos, mems=21x7, ctx=21x1, dlclose=21; ASan OK; placa: `close mems=7 ctx=1 fds=4`, resumen 5/5 `counters_ok`]
- [x] 5.6 Verificar que el modo `smoke` de una imagen sigue funcionando tras el refactor del engine: en host debe compilar y decodificar el fixture; en placa `cafesort smoke --model ... --image ...` debe salir con código 0 y detecciones (o quedar marcado "pendiente: requiere aprobación" si no hay acceso). No dar por buena la refactorización sin esta regresión. [placa: smoke exit 0, 11 detecciones, runtime /root/project/lib sin CAFESORT_RKNN_LIB]

## 6. Lazo continuo y CLI

- [x] 6.1 Añadir `cafesort serve --model ... --port 5000 [--frames N] [--dump-dir D] [--json]`; verificar que argumentos inválidos salen con código 2 y que `--port` fuera de rango se rechaza. `test_cli` verifica puerto 0/70000, frames -1 y argumento desconocido; build ARM compila el CLI.
- [x] 6.2 Implementar el lazo recepción → decodificación → inferencia → postproceso → siguiente frame con dos hilos y stacks explícitos; verificar 100 frames seguidos sin deadlock. [host test_serve: 100 frames, processed=100, dropped=0, counters_ok]
- [x] 6.3 Implementar métricas con `CLOCK_MONOTONIC` y salida texto/JSON por frame; verificar que cada línea contiene `frame_id`, `ts_ms`, detecciones y las cuatro latencias. [host test_serve --json: frame_id, ts_ms, detecciones y 4 latencias]
- [x] 6.4 Implementar parada por `SIGINT`/`SIGTERM`, `--frames N` y `join` de ambos hilos, y verificar el aislamiento del modo `serve` (sin GPIO, PWM, telemetría HTTP ni backend); comprobar salida con código 0, sin hilos vivos y con `strace`/grep de sockets. [host test_serve --listen + SIGTERM: rc 0, sin socket/proc, 3 hilos antes]

## 7. Integración host

- [x] 7.1 Crear un generador Python que lea un JPEG 640x640, construya el framing y lo envíe por TCP; verificar que el servidor recibe el `frame_id` y `ts_ms` esperados.
- [x] 7.2 Ejecutar 1.000 frames en host con una inferencia simulada y el parser/cola reales; verificar 0 crashes, las dos cuadraturas de la sección 3 se cumplen y RSS final ≤ RSS inicial + 1 MiB tras el calentamiento.
- [x] 7.3 Probar reconexión del generador a mitad de secuencia; verificar que el proceso sigue, que `frame_gap` detecta el salto y que no se reinicia el modelo.

## 8. Placa y documentación

- [x] 8.1 [requiere aprobación explícita] Compilar ARM, copiar binario/modelo/runtime y ejecutar `serve` con el generador Python durante 1.000 frames; verificar código 0, 0 crashes y contadores cuadrados. [placa: corrida principal 1000/335/665 y repetición 1000/334/666, `rc=0`, `counters_ok=true`, 0 crashes]
- [x] 8.2 [requiere aprobación explícita] Medir RSS inicial/máximo/final, latencias decode/inferencia/post/total y pico de la arena JPEG en la placa; verificar RSS final ≤ inicial + 1 MiB tras el calentamiento y documentar los valores. [placa: 1000 frames, RSS 5248/6236/5496 KB, p50 total 226.6 ms, p95 244.5 ms]
- [x] 8.3 Actualizar `cafesort/Backend-luckfox/README.md` con framing, `serve`, métricas, límites y el ejemplo numérico; verificar que los comandos documentados existen y son copiables.
- [x] 8.4 Revisar que el change no incluye GPIO, PWM, actuadores, telemetría ni promesas de precisión/FPS; verificar con `rg` y con una lectura de proposal/design/specs.

## Workflow follow-up

- Archivar el change después de la revisión y de que las pruebas de host y placa estén registradas.
- No iniciar FW-04 (GPIO/actuadores/sensores) hasta que FW-03 esté archivado y el RSS/latencia estén documentados.
