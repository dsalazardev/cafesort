# CafeSort Backend

API de ingesta, captura y lectura para CafeSort. FastAPI + SQLite
(`sqlite3` de la biblioteca estándar, sin ORM) + OpenCV para la cámara USB del
PC. No incluye auth ni TLS: solo para la Ethernet directa de banco.

## Arranque

```powershell
cd "cafesort\Backend"
uv venv .venv --python 3.15
uv pip install --python ".venv\Scripts\python.exe" -e ".[dev]"
uv run uvicorn app.main:app --host 0.0.0.0 --port 8000
```

La base se crea en `cafesort/Backend/data/cafesort.db`. `CAFESORT_DB` permite
apuntar a otra base (tests y smoke la usan para no tocar la de desarrollo).

```powershell
.venv\Scripts\python.exe seed.py --reset --force
# o para una base de prueba:
.venv\Scripts\python.exe seed.py --reset --db data/smoke.db
```

`--reset` sin `--db` ni `--force` se rechaza para no borrar la base de
desarrollo por accidente. Los eventos y snapshots del seed llevan
`synthetic: true`; la consola los marca como datos de demostración y no deben
presentarse como resultados reales.

## Cámara, 4K y ROI

La cámara se elige por configuración, nunca con un `0` fijo. La enumeración con
`cv2.VideoCapture(i, cv2.CAP_DSHOW)` del 2026-11-30 dio:

| Índice | Dispositivo | Resolución actual | Uso |
|---:|---|---|---|
| 0 | Integrated Camera | 640×480 | Techo, **no** la banda |
| 1 | Windows Virtual Camera | 1280×720 | Negro; no usar |
| 2 | Logitech BRIO | 640×480 (modo actual) | **Banda**; índice por defecto |
| 3 | OBS Virtual Camera | 640×480 | Logo estático; no usar |
| 4 | — | — | No abre |

La BRIO está en `USB\VID_046D&PID_085E`, padre `USB\ROOT_HUB30`,
`Port_#0002.Hub_#0002`. Por defecto el backend pide **1920×1080 MJPG**; si se
configura `CAFESORT_CAPTURE_W/H=3840/2160` intenta 4K y, si no negocia, cae a
1080p. Con 1080p marca `apt_geometry=false`; si tampoco, usa 640×480. Un índice
equivocado se detecta por resolución, brillo y la imagen de `/video`.

Variables:

| Variable | Default | Uso |
|---|---|---|
| `CAFESORT_CAPTURE_ENABLED` | `1` | `0` desactiva la captura; `/video` da 503 |
| `CAFESORT_CAMERA_SOURCE` | vacío | vacío/`2`/`brio` = BRIO índice 2; `droidcam` = dispositivo virtual DroidCam; URL `http://IP:4747/video` = MJPEG por Wi-Fi |
| `CAFESORT_CAMERA_INDEX` | `2` | Índice de la BRIO en este PC |
| `CAFESORT_CAMERA_DEVICE` | `Logitech BRIO` | Nombre del dispositivo para ffmpeg; con `droidcam` se usa este valor (default `DroidCam`) |
| `CAFESORT_CAMERA_LATENCY_MS` | `0` | Latencia glass-to-glass medida manualmente; si es 0 se reporta la latencia de proceso |
| `CAFESORT_CAPTURE_W/H` | `1920/1080` | Resolución solicitada |
| `CAFESORT_CAPTURE_FPS` | `15` | FPS solicitados; si no, 30 y procesa 1 de cada 2 |
| `CAFESORT_CAPTURE_SOURCE` | vacío | Imagen o vídeo para pruebas; ignora la cámara |
| `CAFESORT_ROI_SIDE_PX` | `640` | Lado del recorte nativo |
| `CAFESORT_ROI_CENTER_CM` | `15` | Centro desde el borde de alimentación |
| `CAFESORT_ROI_Y0_CM/Y1_CM` | `8/22` | Ventana de inspección, no límites del crop |
| `CAFESORT_BELT_CM` | `48` | Longitud de banda de referencia |
| `CAFESORT_ROI_X_CENTER_NORM` | `0.486` | Centro horizontal medido (banda 856..1011 de 1920) |
| `CAFESORT_ROI_X_CENTER` | `0` | Override explícito en px |
| `CAFESORT_ROI_FEED_EDGE` | `bottom` | `bottom|top`; hipótesis hasta confirmar con Daner |
| `CAFESORT_ROI_FEED_EDGE_CONFIRMED` | `0` | `1` solo con confirmación física |
| `CAFESORT_PX_PER_CM` | `0` | Medido con regla; sin él, `apt_geometry=false` |
| `CAFESORT_CAMERA_FOV_CM` | `0` | Campo longitudinal medido |
| `CAFESORT_CAMERA_DISTANCE_CM` | `0` | Distancia de montaje medida |
| `CAFESORT_BEAN_PX_TYPICAL` | `0` | Ancho típico del grano en px |
| `CAFESORT_DOMAIN_TEST` | `pending` | `pending|passed|failed` |
| `CAFESORT_MACRO_F1` | `0` | Macro-F1 de la prueba de dominio |
| `CAFESORT_FRAMES_DIR` | `Backend/data/frames` | Thumbnails |
| `CAFESORT_THUMBNAIL_LIMIT` | `1000` | Retención de thumbnails |
| `CAFESORT_TCP_ENABLED` | `1` | `0` no envía a la Luckfox |
| `CAFESORT_LUCKFOX_HOST/PORT` | `192.168.137.2/5000` | Destino TCP |

### DroidCam por Wi-Fi

La fuente se elige con `CAFESORT_CAMERA_SOURCE`; el valor por defecto no cambia
la BRIO. Para usar el celular:

```powershell
$env:CAFESORT_CAMERA_SOURCE="http://192.168.137.50:4747/video"
$env:CAFESORT_CAPTURE_W="1280"
$env:CAFESORT_CAPTURE_H="720"
$env:CAFESORT_CAPTURE_FPS="30"
.\.venv\Scripts\python.exe -m uvicorn app.main:app --host 0.0.0.0 --port 8000
```

- Si `/video` no entrega MJPEG, el backend intenta `/mjpegfeed` y luego cae a la
  BRIO índice 2. El campo `source` de `/api/v1/capture/roi` indica `url` o `brio`.
- `droidcam` usa el dispositivo virtual de DroidCam Client por nombre; requiere
  ffmpeg con DirectShow.
- `CAFESORT_CAMERA_LATENCY_MS` es la latencia glass-to-glass medida con el
  cronómetro; si no se define, `latency_ms` es solo el tiempo de proceso.
- El recorte 640×640, el ring y el TCP 5000 no cambian. La calibración de la
  lente del celular es independiente y hay que repetir `px_per_cm`/`bean_px`.

### Calibración vigente: **no apta**

Requisito de `cafesort-4k-roi-capture`: recorte de **640×640 px nativos** con
grano de 1,5 cm **≥40 px**, banda completa con **≥20 px de margen** por lado y
ventana 8-22 cm dentro del crop. `apt_geometry` exige además `px_per_cm`
medido, borde de alimentación confirmado y modo 4K con ≥10 fps procesados.

Estado del 2026-11-30:

- **4K no se negocia** en este enlace: `ffmpeg` 3840×2160 falla con “Could not set
  video options”; OpenCV/DSHOW entrega 640×480 YUY2. El fallback estable es
  **1080p por ffmpeg** a 15 fps; `mode=1080p_fallback`, `apt_geometry=false`.
- Escala medida sobre el frame 1080p: la banda verde de 48 cm ocupa 744 px →
  **15,5 px/cm**; un grano de 1,5 cm mediría **23,3 px**, por debajo de 40 px.
  El crop de 640 px cubre 41,3 cm; la ventana 8-22 cm queda dentro, pero el
  centro de 15 cm no cabe sin pegar al borde inferior, así que el crop real es
  `0-41,3 cm`.
- `ROI_X_CENTER_NORM=0.486` medido con los bordes verdes (856..1011 de 1920);
  con el crop de 640 px los márgenes son **251/257 px**, ambos ≥20 px.
- `camera_fov_cm=69,7 cm`, `camera_distance_cm` no medido (`0`).
- `usb_port=Port_#0002.Hub_#0003`, fourcc `FFMPEG`, `fps_capture=15`.
- 60 s reales en 1080p: **12,82 fps procesados**, CPU del proceso **49,0 % de un
  núcleo**, p95 `/events` -0,19 ms y `/stats` -2,98 ms con stream.
- Prueba de dominio: 40 recortes (10/clase) desde `CAFE_DATASET`, grano 42-56 px,
  `cafesort smoke` en la placa con `CAFESORT_RKNN_LIB=/root/project/lib/librknnmrt.so`;
  **macro-F1=0,7118**, `domain_test=passed`, `apt_performance=passed`.
- `apt=false` global porque `apt_geometry=false`: no hay 4K y el grano mide
  23,3 px. No se declara clasificación válida en la cámara.

Mientras falte 4K, la captura queda **no apta**; el sistema funciona en 1080p
para diagnóstico y prueba, pero no cumple el objetivo de grano. El borde de
alimentación se observó `bottom` (rodillos en la parte inferior); la prueba con
motor queda pendiente de confirmación de Daner.

Arranque con la calibración medida 1080p (no 4K):

```powershell
$env:CAFESORT_PX_PER_CM="15.5"
$env:CAFESORT_BEAN_PX_TYPICAL="23.3"
$env:CAFESORT_ROI_X_CENTER_NORM="0.486"
$env:CAFESORT_ROI_FEED_EDGE_CONFIRMED="1"
$env:CAFESORT_DOMAIN_TEST="passed"
$env:CAFESORT_MACRO_F1="0.7118"
uv run uvicorn app.main:app --host 0.0.0.0 --port 8000
```

`apt` seguirá siendo `false` porque `apt_geometry=false`; no se debe presentar
como clasificación válida hasta tener 4K o mover la cámara.

## Captura, ring y TCP

- Full 4K reducido a **640×480** para `/video`; recorte **640×640 nativo** para
  modelo, `/video?crop=1` y TCP.
- `frame_id` monotónico por frame; ring de 30 frames (2 s) con solo los dos
  JPEG reducidos, nunca el buffer 4K. No se graba vídeo.
- `GET /video` y `GET /video?crop=1` sirven
  `multipart/x-mixed-replace; boundary=frame`; ambos comparten `frame_id`.
- El recorte se envía a la Luckfox por TCP 5000 con
  `uint32_be length | uint8 version | uint64_be frame_id | uint64_be ts_ms | JPEG`
  y `length = 17 + len(JPEG)`. El JPEG y el `frame_id` son idénticos al ring y
  a `/video?crop=1`.
- El servidor FW-03 atiende una conexión a la vez; el emisor mantiene una
  conexión y reconecta si falla. Si la placa no está arriba, se cuentan
  `tcp_errors` y la captura sigue.

## Thumbnails

Al recibir un evento, se busca su `frame_id` en el ring y se dibuja caja,
clase, score y resultado sobre una copia 320×320 JPEG q80 del **recorte**. El
bbox del modelo ya está en coordenadas 640×640 del crop; solo se escala
**×0,5** al dibujar. Se guarda en `Backend/data/frames/{event_id}.jpg`, se
persiste `frame_path` y se sirve en
`GET /api/v1/events/{event_id}/frame.jpg`.

- Sin frame en el ring: `frame_missing++`, no se inventa thumbnail ni clase;
  `frame.jpg` devuelve 404.
- Retención: máximo `CAFESORT_THUMBNAIL_LIMIT` (1.000 por defecto). Al purgar
  el más antiguo se pone `frame_path = NULL`; su `frame.jpg` devuelve 404, no
  500.
- No se persisten frames completos ni vídeo; solo thumbnails de eventos.

## Endpoints

- `POST /api/v1/events` — idempotente por `event_id`; genera thumbnail del crop.
- `POST /api/v1/telemetry`.
- `GET /api/v1/events?limit=50&offset=0&class=maduro&result=paso&since=<epoch_ms>`.
- `GET /api/v1/events/{event_id}/frame.jpg` — `image/jpeg` o 404.
- `GET /api/v1/telemetry/latest`.
- `GET /api/v1/stats?window=1h|24h|all`.
- `GET /api/v1/health`.
- `GET /api/v1/camera/status` — disponible, índice, resolución, frames,
  `mode`, `apt_geometry`, `apt_performance`, fps, ring y TCP.
- `GET /api/v1/capture/roi` — `x,y,w,h,px_per_cm,roi_x_center_norm,source_w,
  source_h,mode,apt_geometry,apt_performance,macro_f1,domain_test,crop_cm,
  window_cm,band_margins_px,bean_px_typical,fps_capture,fps_processed,fourcc,
  usb_port,source,source_value,latency_ms,latency_kind,fps,reasons`.
- `GET /video` — MJPEG full 640×480.
- `GET /video?crop=1` — MJPEG del recorte 640×640; 503 si no hay crop.

CORS solo permite `http://localhost:4321` y `http://127.0.0.1:4321` en
desarrollo. El backend sirve `cafesort/Frontend/dist` en `/` después de
`/api/*`, con fallback a `index.html`.

## Tests

```powershell
cd "cafesort\Backend"
.venv\Scripts\python.exe -m pytest -q
```

La configuración de `pyproject.toml` fija
`--basetemp=C:/Users/USUARIO/AppData/Local/cafesort-pytest -p no:cacheprovider`;
no hacen falta flags extra. Deben pasar **35 tests**: API, captura 4K sintética,
configuración, modos de fallback, ROI, ring/memoria, reconexión de fuente,
paridad TCP del crop, MJPEG full/crop, thumbnails, bbox ×0,5, retención con
`frame_path=NULL`, `/video` 503, USB, aptitudes separadas (pending y passed),
fuente DroidCam por URL, parsing de fuente y fallback a BRIO.
Usan una DB temporal vía `CAFESORT_DB` y no tocan `data/cafesort.db`.

## Verificación

- `scripts\verify.ps1` ejecuta pytest dos veces, `pnpm check`, `pnpm build`,
  auditoría de recursos externos, validación OpenSpec y smoke; debe imprimir
  `VERIFY OK`.
- El smoke usa una imagen sintética **3840×2160** con banda verde, modo 4K
  simulado, overlay, checkbox “Ver recorte del modelo”, etiqueta dinámica y
  thumbnail del crop. No usa la cámara física.
- Medición real 1080p fallback: **12,82 fps procesados**, CPU del proceso
  **49,0 % de un núcleo**, primer chunk crop **5,6 ms**, p95 `/events`
  -0,19 ms y `/stats` -2,98 ms con stream.
- Prueba de dominio en placa: 40 recortes, matriz de confusión, macro-F1
  **0,7118** (`domain_test=passed`); `apt_performance=passed` si se arranca con
  `CAFESORT_DOMAIN_TEST=passed` y `CAFESORT_MACRO_F1=0.7118`.
- El 4K real no está disponible en este enlace; `apt_geometry=false` y
  `apt=false`. No se declara la cámara apta para clasificación.
- `CAFE_DATASET` está en `C:\Users\USUARIO\OneDrive\Escritorio\CAFE_DATASET`;
  los 40 recortes de dominio se generaron y ejecutaron en la Luckfox con
  `cafesort smoke`.

## Operación

- Firewall de Windows: permitir 8000 y 5000 solo en la red directa; no exponer
  a Internet.
- No hay TLS ni autenticación en esta fase; cualquiera en el enlace puede
  escribir.
- SQLite es de un solo escritor; suficiente para 0,67 eventos/s.
- No se graba vídeo; el ring vive en RAM y los thumbnails se pueden purgar.
- `psutil` se usa solo para la medición de CPU del proceso; no está en el lazo
  de captura.
