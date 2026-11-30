# Proposal

## Why

El lazo de control ya define una traza por grano, pero hoy no sale de la Luckfox: no hay eventos persistidos, ni estado del dispositivo, ni forma de validar el sistema con datos reales. Sin telemetría, FW-07 no puede medir precisión, latencias ni fallos, y la consola de operario no tiene qué mostrar. Este change define el contrato y el camino mínimo para llevar esos datos al PC sin bloquear el control.

## What Changes

- Añadir un cliente HTTP/1.1 mínimo en C en `Backend-luckfox/`, sin libcurl ni TLS, con cola acotada, reintentos y backoff.
- Publicar un evento por grano en `POST /api/v1/events` y un snapshot periódico en `POST /api/v1/telemetry`.
- Fijar el contrato de evento y telemetría en OpenSpec; el firmware lo produce y el backend lo consume.
- Crear el backend mínimo FastAPI + SQLite con `POST /api/v1/events`, `POST /api/v1/telemetry`, `GET /api/v1/stats` y `GET /api/v1/health`.
- Garantizar idempotencia por `event_id`, orden por `boot_id`+`seq` y aislamiento: si la telemetría falla, la clasificación y el control siguen.
- Alinear el ejemplo de evento de `AGENTS.md` con el contrato (`ts_ms`, sin `temp_c`/`humidity` por grano).

**No incluye:** TLS, autenticación, multiusuario, WebSocket, dashboard, cambios de modelo o de la FSM, ni validación de precisión (FW-07).

## Capabilities

### New Capabilities

- `firmware-telemetry`: cliente HTTP/1.1, cola acotada, backoff, contrato de evento por grano y snapshot de estado desde el firmware.
- `backend-telemetry-ingest`: API FastAPI y persistencia SQLite para eventos, telemetría, estadísticas y salud.

### Modified Capabilities

Ninguna. `firmware-inference`, `firmware-frame-ingest` y `firmware-control` conservan sus requisitos; este change consume la traza de `firmware-control`.

## Impact

- Código futuro: `cafesort/Backend-luckfox/src/telemetry/`, integración en `run`, `cafesort/Backend/app/`, `cafesort/Backend/tests/`, `cafesort/Backend/data/` (SQLite runtime).
- Contratos: `openspec/specs/firmware-telemetry/`, `openspec/specs/backend-telemetry-ingest/` y actualización de `AGENTS.md`.
- Dependencias: ninguna nueva en el firmware; backend con FastAPI, Uvicorn, Pydantic y `sqlite3` de la stdlib (sin ORM).
- Red: Ethernet directa PC `192.168.137.1` / Luckfox `192.168.137.2`; puerto 8000; sin exposición a Internet.
- Riesgo: el backend nace vacío; si no está arriba, solo hay traza local y la validación end-to-end queda bloqueada.
