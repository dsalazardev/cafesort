# Tasks

## 1. Configuración y captura 4K

- [x] 1.1 Añadir la configuración (`CAFESORT_CAPTURE_W=3840`, `H=2160`, `FPS=15`, `FOURCC=MJPG`, `ROI_SIDE_PX=640`, `ROI_CENTER_CM=15`, `ROI_Y0_CM=8`, `ROI_Y1_CM=22`, `BELT_CM=48`, `ROI_X_CENTER_NORM=0.40`, `ROI_FEED_EDGE`, `ROI_FEED_EDGE_CONFIRMED`, `PX_PER_CM`, `DOMAIN_TEST`, `MACRO_F1`) y documentar los defaults en `Backend/README.md`; verificar con `.venv\Scripts\python.exe -m pytest -q tests\test_capture.py -k config`.
- [x] 1.2 Implementar la apertura 4K fijando `CAP_PROP_FOURCC=MJPG` antes de ancho/alto/fps, leyendo `source_w`, `source_h`, `fourcc`, `fps_capture` y `fps_processed` reales; si 15 fps no negocia, usar 30 y procesar 1 de cada 2; si el procesado es <10, `4k_low_fps`; verificar con frame sintético 3840×2160 y `.venv\Scripts\python.exe -m pytest -q tests\test_capture.py -k 4k`.
- [x] 1.3 Implementar los fallbacks 1080p y 640×480 con `mode`, `apt_geometry=false` y motivo; verificar que `/video` sigue disponible y que `pytest -q tests\test_capture.py -k fallback` cubre 4K, 1080p y 640×480.
- [x] 1.4 Implementar el diagnóstico `usb_port` best-effort desde PnP (`DEVPKEY_Device_LocationInfo`) y exponerlo en el estado; verificar el valor `Port_#0002.Hub_#0002` en esta máquina o `unknown` sin fallar, con `pytest -q tests\test_capture.py -k usb`.

## 2. ROI y doble frame

- [x] 2.1 Implementar el cálculo de ROI con `px_per_cm` medido, centro a 15 cm, `ROI_X_CENTER_NORM`, `ROI_FEED_EDGE`, clamp a los bordes y el estado `calibration=measured|provisional|unmeasured`; verificar con un frame sintético 3840×2160 y `pytest -q tests\test_capture.py -k roi`.
- [x] 2.2 Implementar el recorte de 640×640 píxeles nativos sin `resize` ni interpolación, verificando que los píxeles del crop coinciden con el frame fuente y que `w=h=640`; ejecutar `pytest -q tests\test_capture.py -k crop`.
- [x] 2.3 Añadir `jpeg_full` 640×480 y `jpeg_crop` 640×640 al `CapturedFrame`, mantener el ring de 30 y comprobar que no se guarda ningún buffer 4K y que la memoria estimada es <100 MB; ejecutar `pytest -q tests\test_capture.py -k ring_memory`.
- [x] 2.4 Implementar `GET /video` con full 640×480 y `GET /video?crop=1` con crop 640×640, mismo `frame_id` interno, boundary MJPEG y primer frame <1 s; verificar con `pytest -q tests\test_api.py -k video_crop` y `curl` local.
- [x] 2.5 Mantener la expulsión del frame más viejo y `lookup()` devolviendo el crop; verificar que un `frame_id` desplazado incrementa `frame_missing` y que el ring sigue limitado a 30; ejecutar `pytest -q tests\test_capture.py -k ring`.

## 3. API, TCP y thumbnails

- [x] 3.1 Implementar `GET /api/v1/capture/roi` con `x,y,w,h,px_per_cm,roi_x_center_norm,source_w,source_h,mode,calibration,crop_cm,window_cm,bean_px_typical,fps_capture,fps_processed,fourcc,usb_port,reasons`; extender `/api/v1/camera/status` con `mode`, `apt_geometry`, `apt_performance`, `fps_capture` y `fps_processed`; documentar el contrato en `Backend/README.md` y verificar 200 con captura activa, 200 con `available=false` y `.venv\Scripts\python.exe -m pytest -q tests\test_api.py -k capture_roi`.
- [x] 3.2 Cambiar `TcpFrameSender` para enviar `jpeg_crop` con la cabecera FW-03 sin cambios; verificar tres frames con SHA-256 idéntico en ring, `/video?crop=1` y receptor local, y `pytest -q tests\test_capture.py -k tcp_parity`.
- [x] 3.3 Ajustar `make_thumbnail` para decodificar el crop, dibujar el bbox del modelo sin transformarlo y reducir ×0,5 a 320×320; documentar que el thumbnail usa coordenadas del crop en `Backend/README.md` y verificar caja, `frame_path` y `image/jpeg` con `pytest -q tests\test_capture.py -k thumbnail`.
- [x] 3.4 Verificar frame ausente, `frame_missing++`, 404 de `frame.jpg` y retención con `frame_path=NULL`; ejecutar `pytest -q tests\test_capture.py -k retention_missing`.
- [x] 3.5 Exponer `apt_geometry`, `apt_performance`, `macro_f1` y `domain_test` en `/api/v1/capture/roi`; `apt=true` solo si `apt_geometry=true` y `apt_performance=passed`; verificar con `pytest -q tests\test_api.py -k aptitudes` y documentar el contrato en `Backend/README.md`.

## 4. `/live`

- [x] 4.1 Añadir el overlay del ROI sobre el frame completo usando `x/y/w/h` y `source_w/source_h`, con etiqueta dinámica `"ventana 8-22 cm · recorte {crop_cm} cm"` desde `/api/v1/capture/roi`, sin recursos externos; verificar posición proporcional y `pnpm check`.
- [x] 4.2 Añadir el checkbox “Ver recorte del modelo” que cambia a `/video?crop=1`, conserva el estado al recuperar la cámara y oculta el overlay; documentar overlay/toggle en `Frontend/README.md` y verificar con `node tests\smoke.mjs`.
- [x] 4.3 Mostrar badge “no apto” si `apt=false`, deshabilitar overlay/checkbox solo si no hay ROI, y mantener el banner 503 y la tira de eventos; verificar en smoke y con `/api/*` sano.
- [x] 4.4 Verificar build servido por FastAPI y ausencia de peticiones externas; ejecutar `pnpm build` y la auditoría de `dist/` de `scripts\verify.ps1`.

## 5. Calibración, rendimiento e integración

- [x] 5.1 Detener el `uvicorn --reload` que retiene la BRIO (con autorización), medir el modo real 4K/MJPG/resolución/fps y registrar `usb_port`; si no hay 4K, dejar `1080p_fallback`, `apt_geometry=false` y documentarlo en `Backend/README.md`.
- [x] 5.2 Calibrar con regla y grano: medir `px_per_cm` y bbox del grano, verificar **≥40 px** y que la ventana 8-22 cm cae dentro del crop; registrar `camera_fov_cm`, `camera_distance_cm`, `bean_px_typical`, `crop_cm`, `window_cm` y el veredicto en el README. Si el grano sale >60 px, revisar que el crop no haya quedado demasiado estrecho.
- [x] 5.3 Medir 60 s con cámara real: `fps_processed` ≥10, CPU del proceso <60 % de un núcleo con `psutil.Process().cpu_percent(interval=1)` y p95 de `/api/v1/events` y `/api/v1/stats` sin superar +50 ms con stream; registrar el resultado y aplicar fallback documentado si falla.
- [x] 5.4 Actualizar `scripts/verify.ps1` para validar `cafesort-4k-roi-capture` y ejecutar la verificación completa: `.venv\Scripts\python.exe -m pytest -q` dos veces, `pnpm check`, `pnpm build`, `node tests\smoke.mjs` y `scripts\verify.ps1`; exigir `VERIFY OK`.
- [x] 5.5 Ejecutar `openspec validate "cafesort-4k-roi-capture" --strict` y confirmar 7 requisitos / 25 tareas; el aviso de archive por specs base es esperado hasta archivar `cafesort-live-view`.
- [x] 5.6 Calibrar `ROI_X_CENTER_NORM` con un frame 4K: detectar los bordes verdes de la banda, calcular centro y margen, verificar **≥20 px por lado**; registrar `roi_x_center_norm`, `band_margins_px` y `band_edges_px` en `Backend/README.md` y `/api/v1/capture/roi`. Sin `ROI_FEED_EDGE` confirmado por Daner, la tarea queda bloqueada y `apt_geometry=false`.
- [x] 5.7 Prueba de dominio: generar 40 recortes 640×640 (10 por clase del modelo, mapeando `secos`/`sobremaduros`→`negro`) reducidos a grano 42-56 px, JPEG q80; correr `cafesort smoke --model ... --image ...` en la placa, calcular matriz de confusión y macro-F1. `domain_test=passed` si ≥0,60; `failed` si <0,60; si la placa o el dataset no están disponibles, `pending` y `apt=false`.

## Workflow follow-up

- Archivar en orden `cafesort-telemetry` → `cafesort-operator-console` → `cafesort-live-view` → `cafesort-4k-roi-capture`; después validar las specs base `live-capture` y `operator-console`.
- No tocar firmware, modelo, pinout ni contrato TCP; el envío del recorte sale del PC.
- No declarar la captura apta si el modo es 1080p/640×480, `px_per_cm` no está medido, el grano mide <40 px, la banda no tiene ≥20 px de margen por lado, la ventana 8-22 cm no cabe en el crop o `apt_performance` no es `passed`.
- Sin C5 o sin prueba de dominio, usar eventos `synthetic: true` y `domain_test=pending`; no simular clasificación real.
- No grabar vídeo ni persistir frames 4K; solo ring en RAM y thumbnails.
