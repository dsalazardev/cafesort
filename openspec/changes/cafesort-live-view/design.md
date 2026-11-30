# Design

## Context

Ver `proposal.md`. El backend ya sirve eventos, telemetría, stats, salud y la consola Astro; no hay captura y `Backend/capture/` está vacío. La cámara USB está en el PC; la Luckfox no tiene cámara. `cafesort-telemetry` y `cafesort-operator-console` están implementados en el árbol pero **no archivados**, así que este change debe archivarse después de ambos. Los eventos reales dependen de C5 de `cafesort-control-loop`; hasta entonces se usa video grabado o cámara con eventos `synthetic: true`, nunca una clasificación fingida.

## Goals / Non-Goals

**Goals:**
- Ver el frame actual y los últimos 2 s de la banda desde la consola.
- Correlacionar el frame mostrado con el evento por `frame_id`, sin tocar la Luckfox.
- Generar thumbnails anotados y una tira de selecciones para revisión visual.
- Soportar cámara ausente/reconectada sin tumbar el backend.

**Non-Goals:**
- Grabar video, almacenar frames completos o hacer streaming a Internet.
- WebSocket, overlay en tiempo real o auth/TLS.
- Cambiar el modelo, el firmware, el pinout o la clasificación.
- Usar la cámara como fuente de verdad de clasificación.

## Decisions

### D1. Un proceso FastAPI con router de captura

La captura vive en `Backend/app/capture.py` y se monta en `app.main`. Un solo puerto, un solo CORS, un solo despliegue. Si el GIL o el MJPEG degradan `/api/*` más de 50 ms p95, se separa en un proceso auxiliar y se documenta; no se separa por defecto.

### D2. MJPEG para `/video`

`GET /video` devuelve `multipart/x-mixed-replace; boundary=frame` con partes JPEG 640×640. El navegador lo consume con `<img src="/video">`, sin JS ni WebSocket. WebSocket binario queda como evolución si se necesita overlay.

### D3. Ring buffer de 2 s

Ring estático de 30 frames JPEG a 15 fps (~2,5 MB). Cada frame lleva `frame_id`, `ts_mono_ns` y bytes. El productor descarta el más viejo; los clientes MJPEG leen el último frame, no una cola por cliente. Los eventos buscan por `frame_id`; si el frame ya salió, `frame_missing++` y el thumbnail se genera sin caja.

### D4. Thumbnail anotado

Al recibir un evento, se busca el frame y se dibuja caja/clase/score/resultado sobre una copia 320×320 JPEG q80 con OpenCV. Se guarda en `Backend/data/frames/{event_id}.jpg` y se persiste `frame_path`. `GET /api/v1/events/{event_id}/frame.jpg` devuelve `image/jpeg` o 404. Retención máxima: 1.000 thumbnails; se eliminan los más antiguos por `mtime`/`received_at`. El bbox viene en coordenadas 640×640 y se escala **×0,5** al dibujar en 320×320. Al purgar thumbnails por retención se pone `frame_path = NULL` en el evento; nunca se deja una ruta a un archivo borrado.

### D5. Aviso de eventos por polling

La página `/live` consulta `GET /api/v1/events?limit=10&since=<epoch>` cada 1 s. Es suficiente para 0,67 eventos/s y no añade WebSocket. La tira se actualiza ≤2 s. WebSocket queda como evolución.

### D6. Cámara y reconexión

La cámara se selecciona por **configuración** (`capture_index`), no por un 0 fijo: en este PC el orden es `Integrated Camera`, `REDMI 15C`, `Logitech BRIO`, `OBS Virtual Camera`, y el índice 0 abre la cámara equivocada. El arranque enumera índices 0-4 con `cv2.VideoCapture(i, cv2.CAP_DSHOW)`, registra resolución y primer frame no negro, y usa el índice configurado; el README documenta cuál corresponde a la BRIO. Si no abre o no entrega frames en 2 s, `/video` responde 503, se reintenta cada 2 s y `/api/*` sigue.

### D7. Un solo frame para video y TCP

La captura produce un frame 640×640 con letterbox 114 y JPEG q80; asigna `frame_id` monotónico y lo publica al ring y al envío TCP 5000. El frame que se ve en `/live` es el mismo que recibe la Luckfox. Si el envío TCP aún no existe, se usa el mismo objeto de frame y se documenta la integración pendiente.

### D8. Sin grabación

No se escribe video ni frames completos. El ring vive en RAM; solo se persisten thumbnails JPEG de eventos. Al reiniciar, el ring y los thumbnails se pierden (los thumbnails se pueden recrear solo si el frame sigue en RAM; no se garantiza).

### D9. Concurrencia

Un hilo de captura produce frames; un lock corto protege el ring y el último frame. Los generadores MJPEG copian el último JPEG y lo envían fuera del lock. La anotación y el guardado de thumbnails usan un threadpool/`asyncio.to_thread` para no bloquear el event loop. La captura no hace `malloc` por frame en el lazo de control; el ring es estático.

### D10. Cambios de API y datos

- `GET /video` (MJPEG) y `GET /api/v1/events/{event_id}/frame.jpg`.
- Evento con `frame_path: string|null`; el backend lo actualiza al generar el thumbnail.
- `GET /api/v1/events` ya soporta `since`; se reutiliza para `/live`.
- La capability `backend-telemetry-ingest` recibe requisitos ADDED; no se reescribe la ingesta. `operator-console` recibe ADDED para `/live`; el requisito existente de “sin peticiones externas” cubre la página nueva.

### D11. Pruebas

- `curl` a `/video` verifica boundary y partes JPEG.
- Evento sintético con `frame_id` del ring produce thumbnail con caja y `frame_path`.
- Cámara simulada/ausente: `/video` 503 y `/api/*` sano; reconexión.
- Latencia p95 de `/events` y `/stats` con/sin stream; límite +50 ms.
- Playwright: `/live` video, tira de 10, banner de cámara y badge `synthetic`.
- Auditoría de `dist/` con peticiones reales, no comentarios.
- Verificar que el índice configurado entrega imagen de la banda y no de otra cámara; un índice equivocado debe ser detectable por resolución/encuadre.

### D12. Encuadre y tamaño del grano

Medición del 2026-11-30 con la BRIO a la distancia actual: la banda de 48 cm ocupa 298 px → 6,2 px/cm y un grano de 1,5 cm mide ~9 px. El modelo necesita ≥40 px. Por tanto la cámara SHALL bajar a **20-25 cm** de la banda para cubrir **16-22 cm** (32 px/cm a 20 cm → grano de 48 px). Consecuencia explícita: `/live` muestra la **ventana de inspección**, no los 48 cm completos; la vista de banda entera exigiría una segunda cámara y queda fuera de alcance.

Procedimiento de calibración: regla sobre la banda en el centro del frame, medir px/cm; colocar un grano y medir su bbox; registrar `camera_fov_cm`, `camera_distance_cm` y `bean_px_typical` en `Backend/README.md`.

## Risks / Trade-offs

- **Cámara/DSHOW** → driver o índice incorrecto; se prueba con cámara real y video grabado, y se documenta el fallback.
- **GIL/MJPEG** → si el p95 sube >50 ms, separar captura en proceso; no ignorar la medición.
- **Frame no encontrado** → thumbnails sin caja; `frame_missing` visible, no se inventa.
- **Disco** → thumbnails pueden crecer; retención 1.000 y limpieza al arrancar.
- **Sin C5** → no hay eventos reales; se usa `synthetic: true` y se marca en UI.
- **Privacidad** → video de banda en LAN; no se graba ni se sube a Internet.
- **Dependencia de orden** → telemetry y consola deben archivarse antes; si no, los deltas ADDED no tienen main spec.

## Migration Plan

1. Archivar/aplicar `cafesort-telemetry` y `cafesort-operator-console`.
2. Añadir `opencv-python` al backend y el router de captura; probar con video grabado y cámara.
3. Activar `/video` y thumbnails; probar evento sintético con `frame_id`.
4. Añadir `/live` y polling; probar cámara arriba/abajo.
5. Medir latencia con/sin stream, ajustar o separar captura.
6. Documentar cámara, límites y ausencia de grabación.
7. Rollback: desactivar router de captura; API/consola siguen.

## Open Questions

Ninguna que cambie el alcance. El índice de cámara y el backend (`CAP_DSHOW`) son configuración; la separación en proceso es una decisión medida, no una pregunta abierta.
