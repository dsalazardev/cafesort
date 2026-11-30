# Proposal

## Why

El operario solo ve eventos, contadores y salud; no puede confirmar que el grano que cruza la banda es el que se está clasificando ni revisar visualmente una selección. La cámara USB del PC no se usa todavía y `Backend/capture/` está vacío. Una vista en vivo con el mismo `frame_id` que recibe la Luckfox permite detectar desalineaciones, compuertas mal disparadas y eventos huérfanos sin tocar firmware ni placa.

## What Changes

- Añadir captura USB en el backend del PC, con `frame_id` monotónico, letterbox 640×640 y JPEG.
- Servir un stream MJPEG en `/video` y mantener un ring de los últimos 2 s a 15 fps.
- Generar un thumbnail anotado por evento (caja, clase, score, resultado) en `Backend/data/frames/{event_id}.jpg` y exponerlo en `GET /api/v1/events/{event_id}/frame.jpg`.
- Persistir `frame_path` en el evento y limpiar thumbnails antiguos (máximo 1.000).
- Añadir la página `/live` a la consola: video, últimos 10 eventos con thumbnail y banner si la cámara cae.
- Actualizar eventos por polling cada 1 s; WebSocket queda como evolución.
- Enviar el mismo frame a la Luckfox por **TCP 5000** con la cabecera de FW-03: mismo `frame_id` y mismo JPEG que el ring y `/video`. Es la mitad PC de FW-03.
- Calibrar el encuadre para que el grano mida ≥40 px; `/live` muestra la ventana de inspección (16-22 cm), no la banda completa.
- Documentar que no se graba video: el ring vive en RAM y solo se guardan thumbnails.

**No incluye:** clasificación real sin C5, cambios de modelo, firmware/Luckfox, grabación de video, WebSocket en esta fase, auth/TLS, almacenamiento en la nube ni vista de banda completa con una segunda cámara.

## Capabilities

### New Capabilities

- `live-capture`: captura USB, `frame_id` compartido con TCP 5000, ring buffer, stream MJPEG, reconexión y aislamiento del API.

### Modified Capabilities

- `backend-telemetry-ingest`: añade `/video`, `frame.jpg` y `frame_path` al evento; requiere que `cafesort-telemetry` esté aplicado y archivado.
- `operator-console`: añade la página `/live` con video y tira de selecciones; requiere que `cafesort-operator-console` esté aplicado y archivado.

## Impact

- Código futuro: `cafesort/Backend/app/capture.py`, rutas en `app/main.py`, `Backend/data/frames/`, `Frontend/src/pages/live.astro`, tests de API y smoke.
- Dependencias: OpenCV en el backend del PC (ya previsto en el stack); sin dependencias nuevas en firmware.
- Datos: ring en RAM; thumbnails JPEG en disco; no se persiste video.
- Dependencias de orden: `cafesort-telemetry` y `cafesort-operator-console` deben estar archivados antes de archivar este change; para eventos reales, C5 de `cafesort-control-loop`.
- Riesgo: sin C5 se usa video grabado o cámara con eventos `synthetic: true`; nunca se presenta como clasificación real.
