# Spec Delta

## Purpose

Publicar la traza por grano y el estado del dispositivo desde la Luckfox al backend, sin bloquear el lazo de control ni cambiar la clasificación.

## ADDED Requirements

### Requirement: Evento por grano completo

El firmware SHALL emitir un evento por grano con `schema_version`, `event_id`, `boot_id`, `seq`, `frame_id`, `ts_ms`, `ts_mono_ns`, `class_id`, `class_name`, `score`, `bbox`, `weight_g`, `latency_ms`, `decision_ms`, `result`, `gate`, `belt_state`, `fault`, `firmware` y `config_hash`. `result` SHALL ser `maduro`, `rechazo` o `paso`; `gate`, `mg90s`, `sg90` o `none`.

#### Scenario: Grano con frame fresco

- **WHEN** un grano completa la decisión con un frame de edad ≤`frame_max_age_ms` (550 ms)
- **THEN** se emite un evento con todos los campos, `bbox` en píxeles 640x640 y el resultado de la compuerta accionada

#### Scenario: Frame viejo o peso no disponible

- **WHEN** el grano se descarta por `stale_frame` o el peso no es fiable
- **THEN** el evento lleva `fault="stale_frame"` o `weight_g=null`, `gate="none"` y `result="paso"` si no hubo actuación, y el lazo continúa

#### Scenario: Grano sin detección

- **WHEN** el frame del flanco IR no tiene detección (no hay clase válida para el contrato del backend)
- **THEN** no se emite evento; se incrementa `no_detection` y se reporta en el snapshot de `/api/v1/telemetry`

### Requirement: Idempotencia por event_id

El firmware SHALL generar `event_id` como `<boot_id>:<seq>` y SHALL reutilizarlo en cada reintento; el backend SHALL ignorar duplicados. `boot_id` SHALL cambiar en cada arranque y `seq` SHALL ser monótono dentro del arranque.

#### Scenario: Reintento del mismo evento

- **WHEN** el envío de un evento falla y se reintenta
- **THEN** se usa el mismo `event_id` y el backend no crea una segunda fila

#### Scenario: Reinicio del firmware

- **WHEN** la Luckfox se reinicia
- **THEN** cambia `boot_id` y `seq` vuelve a empezar sin colisión con el arranque anterior

### Requirement: Orden reconstruible

El orden de los eventos SHALL reconstruirse por `boot_id` y `seq`; `ts_ms` SHALL ser solo informativo y SHALL NOT usarse para ordenar ni para idempotencia.

#### Scenario: Llegada desordenada

- **WHEN** dos eventos del mismo arranque llegan al backend en orden inverso
- **THEN** las estadísticas los ordenan por `seq` y no por `ts_ms`

#### Scenario: Salto de reloj de pared

- **WHEN** `ts_ms` retrocede por un ajuste de reloj
- **THEN** el orden por `boot_id`+`seq` no cambia y no se descarta ningún evento

### Requirement: Cola acotada con descarte

El firmware SHALL encolar eventos en una cola estática de 64 entradas, SHALL descartar el más viejo al llenarse, SHALL incrementar `telemetry_dropped` y SHALL NOT bloquear el lazo de control.

#### Scenario: Backend caído y cola llena

- **WHEN** el backend no responde y llega el evento 65
- **THEN** se descarta el más viejo, `telemetry_dropped` aumenta y el control sigue produciendo eventos

#### Scenario: Cola con espacio

- **WHEN** hay menos de 64 eventos pendientes
- **THEN** el evento se encola sin esperar al hilo de telemetría

### Requirement: Backend caído sin bloquear

El cliente SHALL usar timeout de conexión de 500 ms, timeout de envío/recepción de 1 s y backoff de 1, 2, 4, 8, 16 y 30 s; SHALL reintentar el mismo `event_id` y SHALL drenar la cola al recuperar.

#### Scenario: Corte y recuperación

- **WHEN** el backend está caído y vuelve a responder
- **THEN** los eventos pendientes se envían en orden, los duplicados se ignoran y el control nunca espera

#### Scenario: Timeout de red

- **WHEN** una conexión supera el timeout
- **THEN** se cierra, se cuenta `telemetry_failed` y se aplica el backoff

### Requirement: Telemetría periódica

El firmware SHALL enviar cada 5 s un snapshot con `boot_id`, `ts_ms`, `uptime_s`, `firmware`, `rss_kb`, `temp_c` y `humidity` (nullable), `queue_depth`, contadores de frames/control/telemetría, estado de FSM y `last_error`.

#### Scenario: Snapshot periódico

- **WHEN** pasan 5 s desde el último snapshot
- **THEN** se envía uno con los contadores actuales y el estado de la FSM

#### Scenario: DHT22 no responde

- **WHEN** la lectura de DHT22 falla
- **THEN** `temp_c` y `humidity` van a `null`, se incrementa `dht_fail` y el snapshot se envía igual

### Requirement: Aislamiento de la telemetría

Un fallo de telemetría SHALL incrementar `telemetry_failed` o `telemetry_dropped` y SHALL NOT cambiar la clasificación, la actuación ni el estado de la FSM; SHALL NOT provocar FAULT.

#### Scenario: HTTP 500 del backend

- **WHEN** el backend responde 500 a un evento
- **THEN** el evento se reintenta o se descarta según la cola, el control sigue y la FSM no entra en FAULT

#### Scenario: Error de socket

- **WHEN** el socket se cierra a mitad del envío
- **THEN** se cuenta el fallo, se cierra la conexión y el lazo de control no se bloquea

### Requirement: Cero malloc en el lazo

La serialización, la cola y el envío SHALL usar buffers estáticos y SHALL NOT llamar `malloc`/`free` en el camino de control; las asignaciones de arranque SHALL limitarse a la inicialización.

#### Scenario: Ráfaga de eventos

- **WHEN** se procesan 1.000 granos seguidos
- **THEN** el contador de asignaciones del lazo es cero y el RSS se mantiene estable
