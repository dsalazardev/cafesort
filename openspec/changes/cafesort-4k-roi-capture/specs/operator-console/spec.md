# Spec Delta

## MODIFIED Requirements

### Requirement: Página /live

La consola SHALL ofrecer `/live` con un `<img>` MJPEG de `/video`, una tira de los últimos 10 eventos con thumbnail, clase, score, peso (o `—`) y resultado actualizada ≤2 s, overlay del ROI sobre el frame completo, checkbox **“Ver recorte del modelo”** que cambia a `/video?crop=1`, etiqueta **dinámica** `"ventana 8-22 cm · recorte {crop_cm} cm"` calculada desde `/api/v1/capture/roi` y badge de aptitud; SHALL marcar `synthetic` y mostrar banner si `/video` 503, sin bloquear el resto.

#### Scenario: Cámara disponible y eventos

- **WHEN** `/video` responde y hay eventos persistidos
- **THEN** se ve el video y la tira de 10 con sus thumbnails; un evento nuevo aparece en ≤2 s

#### Scenario: Ventana y etiqueta dinámica

- **WHEN** se abre `/live` y `/api/v1/capture/roi` devuelve `crop_cm`
- **THEN** el overlay muestra el ROI y la etiqueta usa el span real, nunca una etiqueta fija que contradiga el recorte

#### Scenario: Overlay y toggle de recorte

- **WHEN** el operario activa “Ver recorte del modelo”
- **THEN** la imagen cambia a `/video?crop=1` y el overlay se oculta porque ya se ve el recorte

#### Scenario: Aptitud separada

- **WHEN** `apt_geometry=true` pero `apt_performance=pending` o `failed`
- **THEN** `/live` muestra “no apto” y no presenta la vista como clasificación válida

#### Scenario: Sin ROI

- **WHEN** la captura no está disponible o no hay ROI
- **THEN** el overlay se oculta, el checkbox se deshabilita y la página muestra el estado no apto sin bloquear la tira de eventos

#### Scenario: Cámara caída

- **WHEN** `/video` responde 503
- **THEN** `/live` muestra el banner de cámara no disponible y el resto de la consola sigue navegable

#### Scenario: Evento sintético

- **WHEN** el evento tiene `synthetic: true`
- **THEN** la tira lo marca como sintético y no se presenta como clasificación real
