# Tasks

## 1. Captura USB

- [x] 1.1 Crear `Backend/app/capture.py` con selección de cámara por `capture_index`: enumerar 0-4, registrar resolución y frame no negro, y usar el índice configurado; `frame_id` monotónico, letterbox 114 y JPEG 640×640 q80. Verificar que el índice elegido entrega la banda (no el techo) y que el frame y el id avanzan con vídeo grabado.
- [x] 1.2 Enviar el mismo frame por TCP 5000 con la cabecera versionada de FW-03; verificar que el receptor ve el mismo `frame_id` y que el JPEG coincide.
- [x] 1.3 Implementar fallo/reconexión de cámara: `/video` 503, reintento cada 2 s y `/api/*` sano; verificar desconectando y reconectando la cámara.
- [x] 1.4 Calibrar el encuadre: regla sobre la banda y un grano; medir px/cm y bbox del grano; verificar **≥40 px** y campo **≤24 cm**; registrar `camera_fov_cm`, `camera_distance_cm` y `bean_px_typical` en el README. Si no cumple, la captura no se declara apta para clasificación.

## 2. Ring y MJPEG

- [x] 2.1 Implementar el ring estático de 30 frames/2 s con descarte del más viejo y búsqueda por `frame_id`; verificar que un frame desplazado incrementa `frame_missing`.
- [x] 2.2 Implementar `GET /video` como `multipart/x-mixed-replace` con boundary y JPEG; verificar con `curl` que hay partes y que un cliente nuevo recibe frame en <1 s.
- [x] 2.3 Verificar desconexión de cliente y concurrencia: el stream no detiene la captura y los generadores no bloquean a otros clientes.
- [x] 2.4 Medir p95 de `/api/v1/events` y `/api/v1/stats` con y sin stream; verificar que no sube más de 50 ms; si sube, documentar y separar captura en proceso.

## 3. Thumbnails y API

- [x] 3.1 Al recibir un evento, buscar el frame por `frame_id`, escalar el bbox ×0,5 antes de dibujar caja/clase/score/resultado en 320×320 JPEG q80, guardar `data/frames/{event_id}.jpg` y persistir `frame_path`; verificar con un evento `synthetic: true`.
- [x] 3.2 Implementar `GET /api/v1/events/{event_id}/frame.jpg` con `image/jpeg` o 404; verificar evento con thumbnail, evento sin frame y evento inexistente.
- [x] 3.3 Implementar retención máxima de 1.000 thumbnails y limpieza de los más antiguos; verificar que el total no supera 1.000 y que el evento purgado queda con `frame_path = NULL` y `frame.jpg` devuelve 404 sin error 500.
- [x] 3.4 Verificar que un frame ausente produce thumbnail sin caja o 404, `frame_missing++` y ninguna clase inventada.

## 4. Página `/live`

- [x] 4.1 Crear `/live` en Astro con `<img src="/video">`, tira de últimos 10 eventos y polling de `/events?limit=10&since=...` cada 1 s; verificar actualización ≤2 s, que el video corresponde a la ventana de inspección y que la página lo dice ("vista de inspección, 16-22 cm").
- [x] 4.2 Mostrar clase, score, peso (o `—`), resultado, thumbnail y badge `synthetic`; verificar que un evento sintético se marca y no se presenta como real.
- [x] 4.3 Implementar banner de cámara no disponible cuando `/video` da 503 y reintento al recuperar; verificar que el resto de la consola sigue navegable.
- [x] 4.4 Verificar que `/live` no carga recursos externos y que el build estático se sirve desde FastAPI.

## 5. Integración y documentación

- [x] 5.1 Prueba end-to-end con video grabado/cámara: evento sintético con `frame_id` del ring, thumbnail con caja y tira actualizada en ≤2 s.
- [x] 5.2 Prueba con cámara desconectada y reconectada: 503/banner, `/api/*` sano y stream recuperado sin reiniciar FastAPI.
- [x] 5.3 Documentar en `Backend/README.md` y `Frontend/README.md`: cámara, `frame_id`, MJPEG, thumbnails, límites, retención y que no se graba video.
- [x] 5.4 Verificar regresión de consola (`/`, `/events`, `/health`), API y auditoría de recursos externos; `openspec validate "cafesort-live-view" --strict` válido.
- [x] 5.5 Verificar paridad TCP: el JPEG y el `frame_id` que salen por 5000 son idénticos a los del ring y `/video`; comparar hash del JPEG en tres frames.

## Workflow follow-up

- No implementar hasta que `cafesort-telemetry` y `cafesort-operator-console` estén archivados; los deltas ADDED necesitan sus main specs.
- Sin C5, usar video grabado o cámara con `synthetic: true`; no simular una clasificación real.
- No tocar Luckfox/firmware; el envío TCP 5000 sale del PC.
- No archivar hasta que las pruebas de cámara y latencia estén registradas.
