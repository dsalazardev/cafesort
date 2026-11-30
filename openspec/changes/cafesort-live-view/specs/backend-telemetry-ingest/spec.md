# Spec Delta

## ADDED Requirements

### Requirement: Thumbnail anotado por evento

Cuando llega un evento, el backend SHALL buscar su `frame_id` en el ring, dibujar caja, clase, score y resultado en una copia 320×320 JPEG q80, guardar `Backend/data/frames/{event_id}.jpg`, persistir `frame_path` y servirlo en `GET /api/v1/events/{event_id}/frame.jpg`. Si no hay frame, SHALL responder 404, no inventar thumbnail y contar `frame_missing`; SHALL retener como máximo 1.000 thumbnails.

#### Scenario: Evento con frame en el ring

- **WHEN** llega un evento con un `frame_id` disponible
- **THEN** se guarda el JPEG anotado, el evento incluye `frame_path` y `GET /frame.jpg` devuelve `image/jpeg`

#### Scenario: Frame ausente

- **WHEN** el `frame_id` ya no está en el ring
- **THEN** el thumbnail se guarda sin caja o no se genera, `frame_missing` aumenta y no se inventa una detección

#### Scenario: Retención

- **WHEN** hay más de 1.000 thumbnails
- **THEN** se eliminan los más antiguos y el total no supera 1.000
