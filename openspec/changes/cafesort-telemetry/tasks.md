# Tasks

## 1. Contrato y configuración

- [x] 1.1 Definir `telemetry_event_t` y `telemetry_snapshot_t` con campos fijos, `schema_version=1` y límites de tamaño; verificar con un test de compilación que `sizeof` es estable y que no hay punteros dinámicos. Evidencia 2026-11-30: `src/telemetry/telemetry.h`; `_Static_assert` en `test_telemetry` (evento 144 B, snapshot 912 B, cola 9.304 B; sin punteros, `class_name[8]`).
- [x] 1.2 Añadir a `cafesort.conf` `telemetry_enabled`, `telemetry_host`, `telemetry_port`, `telemetry_period_ms` y `telemetry_queue`; verificar defaults, valores corruptos y que `telemetry_enabled=0` no crea hilo. Evidencia: `test_config` PASS (defaults 1/192.168.137.1/8000/5000/64; IPv4 sin DNS; 9 valores corruptos rechazados); `telemetry_enabled=0` → `cafesort_telemetry_start` no crea hilo y `push` devuelve -1 (`test_telemetry`).
- [x] 1.3 Implementar `boot_id` (4 bytes de `/dev/urandom`, fallback monótono+PID) y `seq` monótono; verificar que dos arranques no colisionan y que `event_id` es `<boot_id>:<seq>`. Evidencia: `/dev/urandom` con fallback monótono+PID; dos `boot_id` distintos; `event_id`=`b7c3f1a2:7`; `seq` 0..4 monótono; en placa `a5b466ed:0..2`, `fcb031dd:0..9`.

## 2. Cliente HTTP/1.1

- [x] 2.1 Implementar serialización del request `POST /api/v1/events` con `Host`, `Content-Type`, `Content-Length` y `Connection: close`; verificar contra un servidor HTTP local que el cuerpo y la cabecera son correctos. Evidencia: servidor local recibe `POST /api/v1/events HTTP/1.1`, `Host`, `Content-Type`, `Content-Length: 7`, `Connection: close` y el cuerpo exacto.
- [x] 2.2 Implementar `send_all` para escrituras parciales y lectura de status/`Content-Length`; verificar 200, 201, 409, 400, 500 y respuesta truncada. Evidencia: `send_all` con `MSG_NOSIGNAL`; 200/201/409 → OK, 400/422 → descarte, 500 → reintento, respuesta truncada (Content-Length 50, llegan 2) y basura → reintento.
- [x] 2.3 Implementar timeouts de conexión 500 ms y envío/recepción 1 s con `poll`/`SO_*TIMEO`; verificar contra un servidor lento que el hilo no queda colgado. Evidencia: servidor lento → RETRY en 1.011 ms (recv 1 s); connect a 192.0.2.1 → RETRY en 501 ms; el hilo no queda colgado.
- [x] 2.4 Serializar el evento con `snprintf` en un buffer estático de 2 KiB; verificar `weight_g=null`, `fault=null`, bbox y latencias, y que un campo excesivo se rechaza sin desbordar. Evidencia: buffer estático de 2 KiB; `weight_g`/`fault` null, bbox y latencias verificados; buffer de 32 B → -1 sin escribir fuera; clase/gate/result fuera de contrato o sin terminador → -1. Los JSON validan contra `EventIn`/`TelemetryIn` reales de `app/models.py`.

## 3. Cola y backoff

- [x] 3.1 Implementar la cola estática de 64 eventos con `pthread_mutex_trylock` en el productor, drop-oldest y `telemetry_dropped`; verificar que el evento 65 descarta el más viejo y el control no espera. Evidencia: evento 65 descarta el `seq` 0 (`dropped=1`); con el lock tomado por otro hilo `push` vuelve en <1 ms con `busy=1`.
- [x] 3.2 Implementar backoff 1→2→4→8→16→30 s con jitter ±20% y reloj falso; verificar la secuencia, el límite y que no hay `sleep` real en tests. Evidencia: `backoff_ms` 1/2/4/8/16/30/30 s, extremos 800 ms y 36 s (±20 %); `cafesort_telemetry_step` con reloj falso respeta el plazo sin `sleep`.
- [x] 3.3 Implementar el hilo `telemetry` de 64 KiB y prioridad 5; verificar start/stop, drenaje de cola y que no bloquea al hilo de control. Evidencia: hilo 64 KiB prioridad 5; 10 eventos drenados en orden `seq`, ≥1 snapshot, `stop` <2,5 s; productor <2 ms por evento.

## 4. Integración con control

- [x] 4.1 Encolar un evento desde la traza C5 en `cafesort run`; verificar con un evento sintético que se copia completo y que el camino de control no llama `malloc`. Evidencia: `test_control` (reloj falso) encola maduro→mg90s, negro→sg90 y frame viejo→paso/none/`stale_frame`; sin detección no genera evento; ráfaga de 70 granos → 64 en cola, `dropped=6`, sin FAULT; `malloc_in_tick=0` (187 checks).
- [x] 4.2 Enviar `/api/v1/telemetry` cada 5 s con `frame_queue_get_stats`, contadores de control, RSS, DHT22 y estado de FSM; verificar que los contadores cuadran con una corrida de 100 frames. Evidencia placa (`boot_id=34dfb17e`, 90 s, inferencia real sobre DroidCam): 18 snapshots en SQLite con RSS 5.560 kB, temp 23,9 °C, estado FSM y contadores; `frames_received`=`frames_processed`+`frames_dropped_old` en cada snapshot (1722=349+1373) igual que el resumen de `serve` (1808=366+1442). No se usó un corte exacto de 100 frames: la cuenta se verificó sobre 1.808.
- [x] 4.3 Verificar que `serve` y `smoke` no inician telemetría; ejecutar ambos y comprobar que no hay socket 8000 ni hilo `telemetry`. Evidencia placa: `smoke` → 11 detecciones sin telemetría; `serve` 8 s → 3 hilos, 0 conexiones al 8000, 0 líneas de telemetría.
- [x] 4.4 Verificar aislamiento: backend con 500/timeout no cambia clasificación, actuación ni FSM; comprobar `telemetry_failed` y ausencia de FAULT. Evidencia: host (`test_outage`: 500 → reintento sin bloquear); placa con backend apagado 30 s → `failed=12`, control siguió (11 granos), sin FAULT; la traza conserva clase/actuación.

## 5. Backend FastAPI + SQLite

- [x] 5.1 Fijar versiones con Context7/PyPI y crear `Backend/pyproject.toml` con FastAPI, Uvicorn, Pydantic y `sqlite3` de la stdlib (sin ORM); verificar `uv pip install` y arranque vacío.
- [x] 5.2 Crear el esquema SQLite `events`/`telemetry` al arrancar, con `event_id` único e índices; verificar base nueva, reinicio y ausencia de migraciones manuales.
- [x] 5.3 Implementar `POST /api/v1/events` con validación Pydantic e `INSERT ... ON CONFLICT DO NOTHING`; verificar evento nuevo, duplicado e inválido.
- [x] 5.4 Implementar `POST /api/v1/telemetry` y `GET /api/v1/telemetry/latest`; verificar snapshot válido, inválido y último por `received_at`.
- [x] 5.5 Implementar `GET /api/v1/stats?window=1h|24h|all` con totales por clase/resultado/fault y throughput; verificar con fixture que los números cuadran.
- [x] 5.6 Implementar `GET /api/v1/health` con estado de DB y edades; verificar 200 sano y 503 con DB no disponible.
- [x] 5.7 Añadir límite de payload 64 KiB y manejo de errores 4xx/5xx; verificar que un POST excesivo no escribe y que el proceso sigue.

## 6. Integración, placa y documentación

- [x] 6.1 Prueba host end-to-end: cliente/simulador → FastAPI → SQLite; verificar un evento persistido una vez, stats correctas y duplicado ignorado.
- [x] 6.2 [requiere aprobación explícita] Placa con backend arriba: `run` con 10 granos, verificar eventos en SQLite, RSS/CPU y que `serve` sigue funcionando. Evidencia placa: `run --inject` → 3 eventos + 5 snapshots en SQLite (RSS 620 kB, 5 hilos); `run` real 90 s → 2 eventos + 18 snapshots, RSS 5,5 MB, CPU ~80 % (inferencia); `serve`/`smoke` siguen funcionando (4.3). Nota: `ts_ms` de la placa es de 2021 (sin RTC/NTP); el orden usa `boot_id`+`seq`.
- [x] 6.3 [requiere aprobación explícita] Placa con backend abajo y luego arriba: verificar cola, backoff, drenaje, descartes contados y control sin bloqueo. Evidencia placa (`boot_id=fcb031dd`): backend apagado 6:02:12 y arriba 6:02:43; `failed=12` con backoff; 10/10 eventos llegaron en orden `seq` 0..9, sin duplicados, `dropped=0`; drenaje en ~11 s; control sin bloqueo ni FAULT.
- [x] 6.4 Actualizar `AGENTS.md` y el documento de contrato: `ts_ms`, `event_id`, `boot_id`+`seq`, latencias, separación de `temp_c`/`humidity` y stack `sqlite3` stdlib (sin ORM; SQLAlchemy/aiosqlite opcional); verificar que el ejemplo JSON valida contra el esquema.
- [x] 6.5 Documentar operación: arranque del backend, puerto 8000, firewall, SQLite y advertencia de no TLS/auth; verificar comandos copiables.

## Workflow follow-up

- No implementar la integración de firmware hasta que `cafesort-control-loop` tenga C5 (traza por grano) disponible.
- El backend puede implementarse y probarse antes de la placa; es el primer entregable verificable.
- No archivar hasta que la prueba end-to-end y la de backend caído estén registradas.
