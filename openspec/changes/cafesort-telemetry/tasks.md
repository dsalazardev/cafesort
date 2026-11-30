# Tasks

## 1. Contrato y configuración

- [ ] 1.1 Definir `telemetry_event_t` y `telemetry_snapshot_t` con campos fijos, `schema_version=1` y límites de tamaño; verificar con un test de compilación que `sizeof` es estable y que no hay punteros dinámicos.
- [ ] 1.2 Añadir a `cafesort.conf` `telemetry_enabled`, `telemetry_host`, `telemetry_port`, `telemetry_period_ms` y `telemetry_queue`; verificar defaults, valores corruptos y que `telemetry_enabled=0` no crea hilo.
- [ ] 1.3 Implementar `boot_id` (4 bytes de `/dev/urandom`, fallback monótono+PID) y `seq` monótono; verificar que dos arranques no colisionan y que `event_id` es `<boot_id>:<seq>`.

## 2. Cliente HTTP/1.1

- [ ] 2.1 Implementar serialización del request `POST /api/v1/events` con `Host`, `Content-Type`, `Content-Length` y `Connection: close`; verificar contra un servidor HTTP local que el cuerpo y la cabecera son correctos.
- [ ] 2.2 Implementar `send_all` para escrituras parciales y lectura de status/`Content-Length`; verificar 200, 201, 409, 400, 500 y respuesta truncada.
- [ ] 2.3 Implementar timeouts de conexión 500 ms y envío/recepción 1 s con `poll`/`SO_*TIMEO`; verificar contra un servidor lento que el hilo no queda colgado.
- [ ] 2.4 Serializar el evento con `snprintf` en un buffer estático de 2 KiB; verificar `weight_g=null`, `fault=null`, bbox y latencias, y que un campo excesivo se rechaza sin desbordar.

## 3. Cola y backoff

- [ ] 3.1 Implementar la cola estática de 64 eventos con `pthread_mutex_trylock` en el productor, drop-oldest y `telemetry_dropped`; verificar que el evento 65 descarta el más viejo y el control no espera.
- [ ] 3.2 Implementar backoff 1→2→4→8→16→30 s con jitter ±20% y reloj falso; verificar la secuencia, el límite y que no hay `sleep` real en tests.
- [ ] 3.3 Implementar el hilo `telemetry` de 64 KiB y prioridad 5; verificar start/stop, drenaje de cola y que no bloquea al hilo de control.

## 4. Integración con control

- [ ] 4.1 Encolar un evento desde la traza C5 en `cafesort run`; verificar con un evento sintético que se copia completo y que el camino de control no llama `malloc`.
- [ ] 4.2 Enviar `/api/v1/telemetry` cada 5 s con `frame_queue_get_stats`, contadores de control, RSS, DHT22 y estado de FSM; verificar que los contadores cuadran con una corrida de 100 frames.
- [ ] 4.3 Verificar que `serve` y `smoke` no inician telemetría; ejecutar ambos y comprobar que no hay socket 8000 ni hilo `telemetry`.
- [ ] 4.4 Verificar aislamiento: backend con 500/timeout no cambia clasificación, actuación ni FSM; comprobar `telemetry_failed` y ausencia de FAULT.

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
- [ ] 6.2 [requiere aprobación explícita] Placa con backend arriba: `run` con 10 granos, verificar eventos en SQLite, RSS/CPU y que `serve` sigue funcionando.
- [ ] 6.3 [requiere aprobación explícita] Placa con backend abajo y luego arriba: verificar cola, backoff, drenaje, descartes contados y control sin bloqueo.
- [x] 6.4 Actualizar `AGENTS.md` y el documento de contrato: `ts_ms`, `event_id`, `boot_id`+`seq`, latencias, separación de `temp_c`/`humidity` y stack `sqlite3` stdlib (sin ORM; SQLAlchemy/aiosqlite opcional); verificar que el ejemplo JSON valida contra el esquema.
- [x] 6.5 Documentar operación: arranque del backend, puerto 8000, firewall, SQLite y advertencia de no TLS/auth; verificar comandos copiables.

## Workflow follow-up

- No implementar la integración de firmware hasta que `cafesort-control-loop` tenga C5 (traza por grano) disponible.
- El backend puede implementarse y probarse antes de la placa; es el primer entregable verificable.
- No archivar hasta que la prueba end-to-end y la de backend caído estén registradas.
