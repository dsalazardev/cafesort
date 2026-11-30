# Design

## Context

Ver `proposal.md` para la motivación. El lazo de control define la traza por grano (`frame_id`, clase, score, `weight_g`, tiempo de decisión y resultado) y contadores de fallo, pero esa traza solo vive en la Luckfox. `serve` ya tiene dos hilos (rx 64 KiB/prio 10, inferencia 256 KiB/prio 20) y una cola de frames con snapshot thread-safe; la telemetría debe sumarse sin tocar ese contrato. El backend y el frontend están vacíos. La placa no tiene libcurl, TLS ni RTC/NTP.

## Goals / Non-Goals

**Goals:**
- Entregar eventos por grano y snapshots de estado al backend con un cliente HTTP/1.1 mínimo, sin bloquear el control.
- Fijar un contrato único en OpenSpec y persistirlo en SQLite con idempotencia.
- Mantener `smoke` y `serve` aislados: la telemetría solo se activa en `run`.

**Non-Goals:**
- TLS, autenticación, multiusuario, WebSocket, dashboard o exposición a Internet.
- Cambiar la FSM, el modelo, el pinout o la semántica de clasificación.
- Validar precisión o peso; eso es FW-07.

## Contrato de evento

```json
{
  "schema_version": 1,
  "event_id": "b7c3f1a2:7",
  "boot_id": "b7c3f1a2",
  "seq": 7,
  "frame_id": 12345,
  "ts_ms": 1796012637356,
  "ts_mono_ns": 1234567890123,
  "class_id": 0,
  "class_name": "maduro",
  "score": 0.92,
  "bbox": [120, 80, 260, 240],
  "weight_g": 1.6,
  "latency_ms": {"decode": 125.4, "infer": 99.4, "post": 27.8, "total": 254.2},
  "decision_ms": 12.0,
  "result": "maduro",
  "gate": "mg90s",
  "belt_state": "running",
  "fault": null,
  "firmware": "fw06-0.1.0",
  "config_hash": "a1b2c3d4"
}
```

`event_id` es `<boot_id>:<seq>`; `seq` ordena dentro del arranque; `ts_ms` es epoch de pared solo informativo; `ts_mono_ns` y `latency_ms`/`decision_ms` usan `CLOCK_MONOTONIC`; `weight_g` y `fault` pueden ser `null`; `bbox` son píxeles 640x640; `temp_c`/`humidity` no van por grano, solo en `/telemetry`.

## Decisions

### D1. Transporte: POST por evento, `Connection: close`

A 0,67 eventos/s, un POST cada ~1,5 s es trivial. Se descarta el lote cada 1 s porque añadiría hasta 1 s de latencia y complejidad de arrays sin ahorro real. TCP 8001 JSON-lines queda como fallback documentado, pero obliga a un segundo servidor y pierde la semántica REST/`/stats`; no se implementa en este change.

Cada request: `POST /api/v1/events HTTP/1.1`, `Host`, `Content-Type: application/json`, `Content-Length`, `Connection: close`. Sin chunked. El cliente lee la línea de estado y `Content-Length`; 2xx y 409 son éxito, 4xx es descarte permanente, 5xx/timeout es reintento.

### D2. Cliente HTTP mínimo

300–500 líneas C, `connect` + `send` en bucle para escrituras parciales + `recv` con timeout. Sin libcurl. Buffers estáticos: 1 KiB request, 1 KiB response, 2 KiB JSON. Hilo `telemetry` de 64 KiB y prioridad 5; el hilo de control nunca espera por red. Timeouts: conexión 500 ms, envío/recepción 1 s. `SIGPIPE` se ignora o se usa `MSG_NOSIGNAL`.

### D3. Cola acotada y descarte

Cola estática de 64 eventos (struct compacto, no JSON pre-serializado; ~32 KiB). El control hace `pthread_mutex_trylock`; si el lock está ocupado, descarta y cuenta, nunca espera. Al llenarse, drop-oldest y `telemetry_dropped++`. El hilo de telemetría copia el evento bajo lock y suelta antes de serializar/enviar.

### D4. Backend caído

Backoff 1, 2, 4, 8, 16 y 30 s con jitter ±20%. El lazo sigue; los eventos se acumulan hasta 64. Al volver, se drena en orden `seq`; los duplicados se ignoran por `event_id`. `telemetry_failed` cuenta intentos fallidos; `telemetry_dropped` cuenta descartes.

### D5. Snapshot `/telemetry` cada 5 s

Incluye `boot_id`, `ts_ms`, `uptime_s`, `firmware`, `rss_kb` (de `/proc/self/status`), `temp_c`/`humidity` (null si DHT22 falla), `queue_depth`, contadores de frames (`frame_queue_get_stats`), contadores de control (`stale_frame`, `gate_conflict`, `motor_stall`, `hx711_miss`, `hx711_uncal`, `dht_fail`, `fault_hold`), estado de FSM y `last_error`. Es un snapshot bajo mutex corto; no se envía dentro del lock.

### D6. SQLite y API

FastAPI + `sqlite3` de la stdlib, sin ORM (decisión de implementación 2026-11-30 para el MVP). Archivo `cafesort/Backend/data/cafesort.db`, creado al arrancar con `executescript`.

- `events`: `event_id` TEXT UNIQUE, `boot_id`, `seq`, `frame_id`, `ts_ms`, `ts_mono_ns`, `class_name`, `score`, `weight_g`, `result`, `gate`, `fault`, `payload_json`, `received_at`. Índices por `(boot_id, seq)`, `received_at`, `class_name`, `result`.
- `telemetry`: `boot_id`, `ts_ms`, `received_at`, `payload_json`. Índice por `received_at`.
- `POST /api/v1/events`: `INSERT ... ON CONFLICT(event_id) DO NOTHING`; devuelve `created`/`duplicate`.
- `POST /api/v1/telemetry`: inserta snapshot.
- `GET /api/v1/stats?window=1h|24h|all`: agrega por clase/resultado/fault; la ventana usa `received_at` del servidor, no `ts_ms` del borde.
- `GET /api/v1/health`: `SELECT 1`, edad del último evento/telemetría, versión; 503 si falla.
- Límite de payload 64 KiB y validación Pydantic; errores 4xx/5xx sin tumbar el proceso.

### D7. Sin TLS ni auth

HTTP plano en Ethernet directa PC–Luckfox. Solo banco; firewall permite 8000 en el enlace directo y no se expone a Internet. El riesgo de inyección/suplantación se documenta; TLS/auth queda para un change posterior.

### D8. Relojes y orden

`CLOCK_MONOTONIC` para latencias, timeouts y `decision_ms`. `ts_ms` de pared en el flanco IR, solo informativo. El orden y la idempotencia usan `boot_id`+`seq`. `boot_id` se genera al arrancar leyendo 4 bytes de `/dev/urandom`; si falla, se usa el reloj monótono y el PID. `seq` es un `uint64_t` por arranque. El backend puede detectar deriva comparando `ts_ms` y `received_at`, pero no reordena por `ts_ms`.

### D9. Integración con `run`

La telemetría se inicia solo en `cafesort run`, después de abrir la FSM y antes de aceptar frames. `serve` y `smoke` no abren telemetría, preservando el requisito de aislamiento de `firmware-frame-ingest`. Claves nuevas de `cafesort.conf`: `telemetry_enabled=1`, `telemetry_host=192.168.137.1`, `telemetry_port=8000`, `telemetry_period_ms=5000`, `telemetry_queue=64`. Si `telemetry_enabled=0`, no se crea el hilo.

### D10. Contrato y AGENTS

El contrato canónico vive en `openspec/specs/firmware-telemetry` y `backend-telemetry-ingest`. `AGENTS.md` se actualiza en la tarea de documentación: el ejemplo ISO `ts` pasa a `ts_ms`; `temp_c`/`humidity` se mueven a `/telemetry`; se añaden `event_id`, `boot_id`, `seq`, latencias y `result`/`gate`.

## Risks / Trade-offs

- **Cliente HTTP propio** → parser limitado a status/`Content-Length`; tests contra servidor local y backend real.
- **Backend vacío** → sin backend solo hay traza local; la validación end-to-end queda bloqueada hasta aplicarlo.
- **Cola de 64** → un corte largo pierde eventos; se cuenta `telemetry_dropped` y se documenta.
- **Sin TLS/auth** → inyección en el enlace; solo banco, firewall y riesgo documentado.
- **Sin RTC/NTP** → `ts_ms` puede ser incorrecto; orden por `boot_id`+`seq`.
- **Hilo extra** → 64 KiB más (704 KiB de stacks); prioridad 5 para no competir con control/inferencia.
- **SQLite** → un solo escritor; suficiente para 0,67 eventos/s y un operario.

## Migration Plan

1. Backend primero: crear API/SQLite, verificar `/health` y `/events` con un evento sintético.
2. Firmware: probar primero con `telemetry_enabled=0` para verificar aislamiento; el default de `run` es `1`.
3. Probar con backend arriba y abajo; `serve`/`smoke` siguen sin telemetría.
4. Rollback: `telemetry_enabled=0` o detener el backend; el control sigue y la cola se descarta.

## Open Questions

Ninguna que cambie el contrato. El estado de `RATE` del HX711 y el mapeo 5→4 pertenecen a FW-07.
