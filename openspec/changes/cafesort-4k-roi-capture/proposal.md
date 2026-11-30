# Proposal

## Why

La BRIO no puede bajarse físicamente de su montaje. A 640×480 la banda de 48 cm ocupa 298 px (**6,2 px/cm**) y un grano de 1,5 cm mide **~9 px**, muy por debajo de los **≥40 px** que necesita el modelo. Capturar a 3840×2160 y recortar 640×640 píxeles nativos es la única vía para aumentar el grano sin mover la cámara, reentrenar el modelo ni cambiar el firmware. `cafesort-live-view` ya está aplicado 21/21 pero **no archivado**; este change se apoya en su captura y debe archivarse después.

## What Changes

- Capturar la BRIO a **3840×2160 MJPG**, verificando fourcc, resolución y fps reales; si 15 fps no se negocia, usar 30 fps procesando un frame de cada dos, y declarar `4k_low_fps` si el procesado queda por debajo de 10 fps. Si no se negocia 4K, usar **1080p como fallback declarado no apto**.
- Obtener un **ROI de 640×640 píxeles nativos** centrado a 15 cm desde la alimentación, con `ROI_X_CENTER_NORM` medido, banda completa con **≥20 px de margen** por lado y ventana de inspección 8-22 cm.
- Separar **`apt_geometry`** (píxeles/geometría) de **`apt_performance`** (macro-F1 ≥0,60 en la prueba de dominio); `apt` solo es true si ambas cumplen y el rendimiento operativo es aceptable.
- Publicar dos salidas del mismo frame: `/video` con el frame completo reducido a 640×480 y `/video?crop=1` con el recorte 640×640; ambas comparten `frame_id`.
- Exponer `GET /api/v1/capture/roi` con `x`, `y`, `w`, `h`, `px_per_cm`, `roi_x_center_norm`, `source_w`, `source_h`, `mode`, `apt_geometry`, `apt_performance`, `macro_f1`, `domain_test`, `crop_cm`, `window_cm`, `bean_px_typical`, `fps_capture`, `fps_processed`, `fourcc`, `usb_port` y `reasons`.
- Enviar por **TCP 5000 el recorte**, con la cabecera FW-03 sin cambios (`length|version|frame_id|ts_ms|JPEG`); el JPEG del ring, `/video?crop=1` y TCP SHALL ser idéntico.
- Generar thumbnails sobre el recorte, sin transformar el bbox del modelo, y reducirlos ×0,5 a 320×320.
- Añadir a `/live` el overlay del ROI, el checkbox **“Ver recorte del modelo”** y la etiqueta **dinámica** `"ventana 8-22 cm · recorte {crop_cm} cm"` calculada desde la API.
- Sostener **≥10 fps procesados** y CPU **del proceso** <60 % de un núcleo durante 60 s; si no, fallback documentado y captura no apta, sin degradar `/api/*` más de +50 ms p95.

**No incluye:** mover la cámara, reentrenar el modelo, cambiar el firmware o el contrato TCP, cambiar el esquema SQLite, grabar vídeo, servir 4K al navegador ni declarar clasificación válida sin la prueba de dominio.

## Capabilities

### New Capabilities

Ninguna.

### Modified Capabilities

- `live-capture`: captura 4K, ROI nativo, doble frame, paridad TCP del recorte, rendimiento/fallback y **aptitud separada** (geométrica vs desempeño). La captura 640×640 actual se reemplaza; el requisito de encuadre pasa de “bajar la cámara” a “recortar 4K”. El delta contiene **6 requisitos** (3 MODIFIED + 3 ADDED).
- `operator-console`: la página `/live` gana overlay del ROI, toggle de recorte, etiqueta dinámica y badge de aptitud; el resto de la consola no cambia. El delta contiene **1 requisito MODIFIED**.

**Dependencia de archivo:** `live-capture` y `operator-console` todavía no existen en `openspec/specs/`; existen como deltas ADDED de `cafesort-live-view`. Archivado obligatorio en este orden: `cafesort-telemetry` → `cafesort-operator-console` → `cafesort-live-view` → `cafesort-4k-roi-capture`. `openspec archive` de este change falla con “target spec does not exist” hasta que `live-capture` y `operator-console` existan en `openspec/specs/`. Después de cada archivado, correr `openspec validate "cafesort-4k-roi-capture" --strict`.

## Impact

- **Backend:** `cafesort/Backend/app/capture.py` (apertura 4K, ROI, doble JPEG, ring, TCP, detección de banda), `app/main.py` (`/video?crop=1`, `/api/v1/capture/roi`, `/camera/status`), tests y README.
- **Frontend:** `cafesort/Frontend/src/pages/live.astro`, tipos de API, smoke y README.
- **API:** `/video` cambia de 640×640 a frame completo 640×480; se añade `/video?crop=1` y `/api/v1/capture/roi`. Eventos, `frame_path`, thumbnails y `/api/v1/events` conservan su contrato.
- **Hardware:** más ancho de banda USB y CPU por decodificar 4K MJPG; la BRIO está en `ROOT_HUB30`, `Port_#0002.Hub_#0002`, pero el modo 4K debe confirmarse con el servidor de desarrollo detenido. No se toca la Luckfox.
- **Datos:** el ring guarda solo JPEG reducidos (full 640×480 + crop 640×640), nunca frames 4K; la retención de thumbnails sigue en 1.000.
- **Dependencia de verificación:** `psutil` se usa solo para medir CPU del proceso; no entra en el lazo de captura.
- **Orden:** `cafesort-live-view` → `cafesort-4k-roi-capture`; no archivar antes.
