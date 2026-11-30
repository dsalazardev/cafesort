# Spec Delta

## Purpose

Capturar la cámara USB del PC y publicar el frame actual, el ring de los últimos frames y la correlación con los eventos del borde, sin tocar la Luckfox.

## ADDED Requirements

### Requirement: Stream MJPEG

El backend SHALL servir `GET /video` como `multipart/x-mixed-replace` con JPEG 640×640 a ≥10 fps; un cliente nuevo SHALL recibir el frame actual en <1 s y su desconexión SHALL NOT detener la captura.

#### Scenario: Nuevo cliente

- **WHEN** un cliente abre `/video`
- **THEN** recibe el boundary, un frame actual en <1 s y el stream continúa a ≥10 fps

#### Scenario: Cliente que se desconecta

- **WHEN** el cliente cierra la conexión
- **THEN** la captura y el ring siguen activos para el siguiente cliente

### Requirement: Encuadre de inspección

La cámara SHALL montarse de modo que el frame 640×640 cubra un campo longitudinal de **≤24 cm** (objetivo 16-22 cm) y un grano de 1,5 cm SHALL medir **≥40 px** de ancho en el frame. El backend SHALL exponer `camera_fov_cm` y `camera_distance_cm` en la configuración y SHALL registrar el tamaño medido.

#### Scenario: Encuadre válido

- **WHEN** se coloca una regla y un grano sobre la banda
- **THEN** el campo medido es ≤24 cm y el bbox del grano mide ≥40 px en 640×640

#### Scenario: Encuadre insuficiente

- **WHEN** el grano mide menos de 40 px
- **THEN** la verificación de encuadre falla, se documenta el valor medido y no se declara la captura como apta para clasificación

### Requirement: Frame único

El backend SHALL asignar un `frame_id` monotónico a cada frame capturado y SHALL usar ese mismo id en el envío TCP 5000 y en el evento; el ring SHALL indexar por `frame_id`.

#### Scenario: Frame capturado y enviado

- **WHEN** la captura produce un frame
- **THEN** el `frame_id` se conserva al enviarlo a la Luckfox y al asociarlo con el evento

#### Scenario: Evento con frame

- **WHEN** llega un evento con un `frame_id` del ring
- **THEN** el frame recuperado es el mismo que se mostró en `/video`

### Requirement: Ring buffer de 2 s

El backend SHALL conservar en RAM los últimos 2 s a 15 fps (30 frames JPEG) y, al recibir un evento, SHALL buscar su `frame_id`; si no está, SHALL contar `frame_missing`, generar thumbnail sin caja y no inventar una detección. SHALL NOT persistir video; solo thumbnails.

#### Scenario: Evento dentro del ring

- **WHEN** el evento llega antes de que su frame salga del ring
- **THEN** se recupera el frame y se puede anotar el thumbnail

#### Scenario: Evento fuera del ring

- **WHEN** el `frame_id` ya fue desplazado
- **THEN** `frame_missing++`, el thumbnail no lleva caja y no se inventa clase

### Requirement: Fallo y reconexión de cámara

Si `cv2.VideoCapture` falla, el backend SHALL mantener `/api/*` operativo, `GET /video` SHALL responder 503 y SHALL reintentar la cámara; al reconectar SHALL reanudar el stream sin reiniciar el proceso.

#### Scenario: Cámara desconectada

- **WHEN** la cámara deja de abrir o de entregar frames
- **THEN** `/video` responde 503, `/events` y `/stats` siguen funcionando y la UI muestra el aviso

#### Scenario: Cámara reconectada

- **WHEN** la cámara vuelve a estar disponible
- **THEN** el stream se reanuda y el ring vuelve a llenarse sin reiniciar FastAPI

### Requirement: Aislamiento del API

La captura y el stream SHALL NOT bloquear `/api/v1/events` ni `/api/v1/stats`; con un stream activo, el p95 de esas rutas SHALL NOT aumentar más de 50 ms respecto de la línea base.

#### Scenario: Línea base

- **WHEN** no hay stream activo
- **THEN** se registra el p95 de `/events` y `/stats` con el seed

#### Scenario: Stream activo

- **WHEN** un cliente consume `/video`
- **THEN** el p95 de `/events` y `/stats` no supera la línea base + 50 ms
