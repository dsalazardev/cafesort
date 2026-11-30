# firmware-frame-ingest Specification

## Purpose

Recibir frames JPEG del PC por TCP y sostener un lazo de inferencia continuo en la Luckfox, con validación, descarte controlado y métricas, sin actuadores ni telemetría.

## Requirements

### Requirement: Framing TCP versionado

El servidor SHALL escuchar en TCP 5000 y aceptar una conexión a la vez. Cada frame SHALL usar `uint32_be length | uint8 version | uint64_be frame_id | uint64_be ts_ms | JPEG`, con `length = 17 + jpeg_len`; SHALL aceptar solo versión 1 y SHALL registrar `invalid_version` para cualquier otra.

#### Scenario: Frame válido

- **WHEN** llega un frame con versión 1 y `length` correcto
- **THEN** se acepta, se conservan `frame_id`/`ts_ms` y se publica para inferencia

#### Scenario: Versión inválida

- **WHEN** llega un frame con versión distinta de 1
- **THEN** se rechaza, se incrementa `invalid_version` y no se infiere ese frame

### Requirement: Límite y truncamiento de frame

El servidor SHALL rechazar `length < 17` o `length > 524305`, cerrar la conexión y contar `invalid_length`; SHALL cerrar una conexión con frame incompleto tras 2 s contados desde el inicio del frame, aunque lleguen bytes sueltos, y contar `timeout` sin terminar el proceso.

#### Scenario: Longitud excesiva

- **WHEN** llega `length` mayor a 524305
- **THEN** cierra la conexión, incrementa `invalid_length` y sigue aceptando conexiones

#### Scenario: Frame truncado

- **WHEN** faltan bytes del frame y transcurren 2 s
- **THEN** cierra la conexión, incrementa `timeout` y no ejecuta inferencia

#### Scenario: Goteo lento

- **WHEN** un cliente envía 1 byte cada 1,5 s sin completar el frame
- **THEN** la conexión se cierra al cumplirse 2 s desde el inicio del frame, se incrementa `timeout` y el proceso sigue aceptando conexiones

### Requirement: Validación JPEG 640x640

El servidor SHALL verificar que el JPEG decodifica a 640x640 RGB de 3 canales antes de inferir; si falla, SHALL contar `invalid_jpeg`, descartar el frame y continuar con el siguiente sin terminar el proceso.

#### Scenario: JPEG válido

- **WHEN** el frame contiene un JPEG 640x640 RGB de 3 canales
- **THEN** se decodifica y se ejecuta la inferencia

#### Scenario: JPEG inválido o tamaño distinto

- **WHEN** el JPEG está corrupto, mide 320x320 o no tiene 3 canales
- **THEN** se incrementa `invalid_jpeg`, no se infiere y el proceso continúa

### Requirement: Doble buffer con drop-oldest

El servidor SHALL mantener un frame en vuelo y un frame pendiente; al llegar otro, SHALL descartar el pendiente más viejo, instalar el nuevo y contar `dropped_old`, conservando `frame_id` y `ts_ms` del frame pendiente.

#### Scenario: Inferencia ocupada

- **WHEN** llega un frame mientras hay uno en vuelo y otro pendiente
- **THEN** se descarta el pendiente anterior, se incrementa `dropped_old` y se conserva el nuevo

#### Scenario: Cola libre

- **WHEN** no hay frame pendiente
- **THEN** el frame se guarda como pendiente y se procesa después del frame en vuelo

### Requirement: Métricas por frame

El servidor SHALL emitir por frame `frame_id`, `ts_ms`, detecciones y latencias con `CLOCK_MONOTONIC`; SHALL mantener contadores de frame (`received`, `processed`, `dropped_old`, `invalid_version`, `invalid_length`, `invalid_jpeg`, `frame_gap`, `in_flight` = en vuelo o pendiente) y de conexión (`accepted`, `closed` = cliente/error sin timeouts, `timeouts`, `active`).

#### Scenario: Frame procesado

- **WHEN** termina el postproceso de un frame
- **THEN** emite métricas con `frame_id`, `ts_ms`, detecciones y latencias

#### Scenario: Resumen de ejecución

- **WHEN** termina por `--frames N` o por señal
- **THEN** muestra los contadores agregados de la ejecución

### Requirement: Operación sostenida

El servidor SHALL procesar al menos 1000 frames consecutivos sin crash ni fuga de memoria, y SHALL registrar RSS inicial, máximo y final; los contadores SHALL cuadrar con los frames recibidos.

#### Scenario: 1000 frames consecutivos

- **WHEN** se envían 1000 frames válidos sin reiniciar el proceso
- **THEN** termina con código 0, sin crash, con RSS registrado y contadores consistentes

#### Scenario: Cuadratura de contadores

- **WHEN** termina una ejecución
- **THEN** se cumple
  `received = processed + dropped_old + invalid_version + invalid_length + invalid_jpeg + in_flight`
  y, por separado,
  `accepted = closed + timeouts + active`; el resumen declara `in_flight` y
  `active` explícitamente.

### Requirement: Reconexión sin reinicio

El servidor SHALL cerrar solo la conexión activa ante timeout o error y SHALL volver a aceptar una conexión nueva sin reiniciar el proceso; SHALL conservar `frame_id` para detectar saltos entre conexiones.

#### Scenario: Corte del generador

- **WHEN** el cliente cierra la conexión o deja de enviar datos
- **THEN** se cierra solo esa conexión, se contabiliza y el servidor vuelve a `accept`

#### Scenario: Nueva conexión

- **WHEN** el generador se reconecta
- **THEN** el proceso sigue vivo y el siguiente frame se procesa sin reiniciar el modelo

### Requirement: Aislamiento de actuadores y telemetría

El modo `serve` SHALL limitarse a TCP 5000, decodificación, inferencia, postproceso y métricas; SHALL NOT abrir GPIO, PWM, telemetría HTTP, backend ni actuadores.

#### Scenario: Modo serve aislado

- **WHEN** se ejecuta `cafesort serve`
- **THEN** solo se abre el listener TCP 5000 y no se inicializan GPIO, PWM ni telemetría
