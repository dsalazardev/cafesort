# Spec Delta

## ADDED Requirements

### Requirement: Página /live

La consola SHALL ofrecer `/live` con un `<img>` MJPEG de `/video`, una tira de los últimos 10 eventos con thumbnail, clase, score, peso (o `—`) y resultado, actualizada ≤2 s; SHALL marcar los eventos `synthetic` y mostrar un banner si `/video` responde 503, sin bloquear el resto de la consola.

#### Scenario: Cámara disponible y eventos

- **WHEN** `/video` responde y hay eventos persistidos
- **THEN** se ve el video y la tira de 10 con sus thumbnails; un evento nuevo aparece en ≤2 s

#### Scenario: Ventana de inspección

- **WHEN** se abre `/live`
- **THEN** el texto de la página indica que el video es la ventana de inspección (16-22 cm), no la banda completa

#### Scenario: Cámara caída

- **WHEN** `/video` responde 503
- **THEN** `/live` muestra el banner de cámara no disponible y el resto de la consola sigue navegable

#### Scenario: Evento sintético

- **WHEN** el evento tiene `synthetic: true`
- **THEN** la tira lo marca como sintético y no se presenta como clasificación real
