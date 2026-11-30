# Spec Delta

## Purpose

Persistir eventos y telemetría del borde en SQLite, exponer estadísticas y salud para operación y validación, y aceptar reintentos sin duplicar datos.

## ADDED Requirements

### Requirement: Persistencia idempotente de eventos

`POST /api/v1/events` SHALL validar el esquema, persistir el evento en SQLite y tratar `event_id` como único; un duplicado SHALL devolver éxito sin crear otra fila. Un payload inválido SHALL devolver 4xx y no escribir.

#### Scenario: Evento nuevo

- **WHEN** llega un evento válido con un `event_id` no visto
- **THEN** se guarda una fila y se devuelve 200 o 201

#### Scenario: Evento duplicado

- **WHEN** llega el mismo `event_id` por un reintento
- **THEN** se devuelve éxito, no se crea otra fila y el total no cambia

#### Scenario: Evento inválido

- **WHEN** falta un campo obligatorio o el JSON está corrupto
- **THEN** se devuelve 4xx y no se escribe ninguna fila

### Requirement: Ingesta de telemetría

`POST /api/v1/telemetry` SHALL persistir el snapshot con `boot_id` y `ts_ms`; `GET /api/v1/telemetry/latest` SHALL devolver el último snapshot por `received_at`.

#### Scenario: Snapshot almacenado

- **WHEN** llega un snapshot válido
- **THEN** se guarda y `GET /api/v1/telemetry/latest` lo devuelve como el más reciente

#### Scenario: Snapshot inválido

- **WHEN** el snapshot no tiene `boot_id` o `ts_ms`
- **THEN** se devuelve 4xx y no se guarda

### Requirement: Estadísticas agregadas

`GET /api/v1/stats?window=1h|24h|all` SHALL devolver totales por clase y resultado, faults, throughput y última telemetría; SHALL calcularse desde SQLite y cuadrar con los eventos almacenados.

#### Scenario: Ventana conocida

- **WHEN** hay eventos en la última hora y en las 24 horas
- **THEN** `window=1h` y `window=24h` devuelven los totales correspondientes y `all` incluye todo

#### Scenario: Conteo por clase y resultado

- **WHEN** se consultan las estadísticas
- **THEN** la suma por clase y resultado coincide con las filas de `events`

### Requirement: Salud del backend

`GET /api/v1/health` SHALL devolver 200 con estado de la base, edad del último evento y última telemetría, y versión; SHALL devolver 503 si SQLite no responde.

#### Scenario: Backend sano

- **WHEN** la base responde y hay datos
- **THEN** se devuelve 200 con las edades y la versión

#### Scenario: Base no disponible

- **WHEN** SQLite no puede abrirse o consultarse
- **THEN** se devuelve 503 sin terminar el proceso

### Requirement: Esquema SQLite al arrancar

El backend SHALL crear `cafesort/Backend/data/cafesort.db` y las tablas `events` y `telemetry` al arrancar, con `event_id` único e índices por `boot_id`+`seq` y `ts_ms`; SHALL NOT exigir migraciones manuales en el MVP.

#### Scenario: Arranque limpio

- **WHEN** el archivo de base no existe
- **THEN** se crea con las tablas e índices necesarios y la API queda lista

#### Scenario: Reinicio

- **WHEN** el backend se reinicia sobre una base existente
- **THEN** conserva los datos y no duplica tablas ni índices

### Requirement: Errores y límites de payload

El backend SHALL rechazar JSON inválido o payloads mayores de 64 KiB con 4xx, SHALL devolver 5xx ante un error de SQLite y SHALL NOT terminar el proceso por un error de una petición.

#### Scenario: Payload excesivo

- **WHEN** un POST supera 64 KiB
- **THEN** se devuelve 4xx y no se escribe nada

#### Scenario: Error de SQLite

- **WHEN** una escritura falla por la base
- **THEN** se devuelve 5xx, se registra el error y el proceso sigue atendiendo
