# Design

## Context

Ver `proposal.md` para la motivación. La captura vigente está en
`cafesort/Backend/app/capture.py`: BRIO en el índice 2, 640×480, letterbox
640×640, ring de 30 frames, TCP 5000 y `/video`. `cafesort-live-view` está
aplicado 21/21 pero **no archivado**; por eso `live-capture` y
`operator-console` todavía no existen en `openspec/specs/` y este change debe
archivarse después.

Restricciones medidas y observadas:

- La banda de 48 cm ocupa 298 px a 640×480 → **6,2 px/cm**; un grano de 1,5 cm
  mide **~9 px**. El modelo necesita **≥40 px**.
- A 4K, si el campo vertical de ~77 cm se mantiene, son **~28 px/cm** (grano
  ~42 px); si el modo 16:9 recorta el campo, **~37 px/cm** (grano ~56 px). Es
  una horquilla a medir, no un valor asumido.
- Con 28-37 px/cm, un recorte de **640 px nativos** cubre **17,3-22,8 cm**;
  contiene la ventana de inspección de **8-22 cm**. A ~67 px/cm el recorte
  cubriría solo ~9,5 cm y no contendría esa ventana: por eso “67 px” es una
  señal de ROI demasiado estrecho, no un objetivo.
- La BRIO está en `USB\VID_046D&PID_085E`, padre `USB\ROOT_HUB30`,
  `Port_#0002.Hub_#0002`. El hub es xHCI, pero la velocidad SuperSpeed y el
  modo 4K deben confirmarse con la cámara libre.
- Hay un `uvicorn --reload` de desarrollo que mantiene la BRIO abierta; la
  medición 4K debe hacerse con ese proceso detenido.

## Goals / Non-Goals

**Goals:**

- Capturar 4K MJPG y recortar 640×640 nativos sin reescalar.
- Mantener dos JPEG reducidos en el ring y servir dos vistas MJPEG.
- Conservar `frame_id`, cabecera TCP y contrato de eventos/thumbnails.
- Exponer la ROI y su calibración de forma verificable.
- Medir rendimiento y declarar “no apto” sin ambigüedad cuando corresponda.

**Non-Goals:**

- Mover la cámara, cambiar lentes, reentrenar el modelo o tocar firmware.
- Servir 4K al navegador o grabar vídeo.
- Cambiar el esquema SQLite, la ingesta de eventos o la retención de 1.000
  thumbnails.
- Declarar clasificación válida sin C5 y sin calibración física.

## Decisions

### D1. Captura 4K con fallback explícito

Se fija `CAP_PROP_FOURCC=MJPG` **antes** de ancho/alto, luego
`3840×2160@15 fps`. Después de leer el primer frame se registran
`source_w`, `source_h`, `fourcc`, `fps_capture` y `fps_processed` reales; no
se confía en el valor solicitado. Si 15 fps no se negocia y la cámara entrega
30, se procesa un frame de cada dos; si el procesado queda <10 fps, el modo es
`4k_low_fps`. Modos:

| Modo | Condición | `apt_geometry` |
|---|---|---|
| `4k` | real ≥3840×2160, MJPG y `fps_processed` ≥10 | Según ROI/calibración |
| `4k_30_processed_15` | 4K a 30 fps, se procesa 1 de cada 2 | Según ROI/calibración |
| `4k_low_fps` | 4K a 5-9 fps procesados | `false` |
| `1080p_fallback` | 4K no se negocia, 1080p sí | `false` |
| `640x480_fallback` | 1080p tampoco | `false`; crop 640×640 no disponible |

El modo 1080p mantiene `/video` y la captura, pero no se presenta como apto.
Si no hay 1080p, `/video` sigue con 640×480 y `/video?crop=1` responde 503
porque no hay recorte nativo. **Alternativa descartada:** pedir 4K sin fijar
MJPG; el driver puede entregar YUY2 y no sostener el ancho de banda.

### D2. ROI nativo y ventana de inspección

La ROI es siempre un recorte **640×640 nativo**, sin `resize`:

```text
ROI_SIDE_PX = 640
ROI_CENTER_CM = 15          # desde el borde de alimentación
ROI_Y0_CM = 8               # ventana de inspección, no límite del crop
ROI_Y1_CM = 22
BELT_CM = 48
ROI_X_CENTER_NORM = 0.40    # medido en la foto real: banda x=230..282 de 640
ROI_FEED_EDGE = bottom|top  # hipótesis; Daner debe confirmar
```

`ROI_X_CENTER` se recalibra con el frame 4K: detectar los bordes verde de la
banda y calcular el centro; el default 0,40 es solo el valor medido del
montaje actual, no una suposición. El recorte SHALL contener la banda completa
con **≥20 px de margen a cada lado**; si un borde queda fuera, el ROI está mal
calibrado y `apt_geometry=false`.

Con `px_per_cm` medido:

```text
centro_px = round(ROI_CENTER_CM * px_per_cm)
y = (source_h - centro_px - 320) si feed=bottom
y = (centro_px - 320)             si feed=top
x = round(ROI_X_CENTER_NORM * source_w) - 320
x,y = clamp(x,y, 0, source_w/h - 640)
```

`px_per_cm` sale de `CAFESORT_PX_PER_CM`. Si es 0, se usa
`source_h / CAFESORT_CAMERA_FOV_CM` cuando ese campo está medido; si tampoco,
se usa un provisional `source_h / 77` y se marca `calibration=provisional`,
`apt=false`. **Nunca se declara medido un valor asumido.**

`ROI_Y0_CM`/`ROI_Y1_CM` describen la ventana 8-22 cm que debe quedar dentro
del crop. El span real del crop es `640 / px_per_cm` (17,3-22,8 cm en la
horquilla esperada). El endpoint publica ambos: `window_cm` y `crop_cm`. La
etiqueta de UI es dinámica: `"ventana 8-22 cm · recorte {crop_cm} cm"`; no se
inventa que el crop mide exactamente 14 cm.

La ROI es geométricamente válida solo si el rectángulo 8-22 cm cae dentro del
crop, la banda completa queda con ≥20 px de margen por lado, el grano mide
≥40 px y `px_per_cm` está medido. Si el grano sale >60 px, se revisa que la
ventana siga contenida antes de aceptar; “67 px” suele indicar un crop
demasiado estrecho. `ROI_FEED_EDGE` es una hipótesis hasta que Daner la
confirme con un grano y el motor; sin confirmación, `apt_geometry=false` y la
calibración queda pendiente.

### D3. Doble frame y ring acotado

`CapturedFrame` guarda `frame_id`, `ts_ms`, `mono_ns`, `jpeg_full`,
`jpeg_crop` y la ROI usada. El ring sigue siendo de 30 frames:

- `jpeg_full`: 4K reducido con letterbox a **640×480** (JPEG q80).
- `jpeg_crop`: 640×640 nativo (JPEG q80).

Nunca se guarda el buffer 4K. Estimación: 30 × (~40 KB full + ~50 KB crop)
≈ **2,7 MB**, muy por debajo de 100 MB. `lookup(frame_id)` devuelve el crop
para thumbnails; `latest_jpeg(crop=False)` devuelve full. El producto y el
ring se protegen con el lock corto existente. **Alternativa descartada:**
guardar 4K en el ring (24 MB/frame, 720 MB) o re-codificar el crop por cada
cliente.

### D4. API y contrato de vistas

`GET /video` sirve el full 640×480; `GET /video?crop=1` sirve el crop
640×640. Ambas usan `multipart/x-mixed-replace; boundary=frame`, primer frame
<1 s y el mismo `frame_id` interno. El cliente no recibe el `frame_id` en el
MJPEG; la paridad se verifica por hash y por el ring.

`GET /api/v1/capture/roi` devuelve, como mínimo:

```json
{
  "available": true,
  "mode": "4k",
  "apt": false,
  "apt_geometry": true,
  "apt_performance": "pending",
  "macro_f1": 0.0,
  "domain_test": "pending",
  "calibration": "measured",
  "x": 1536, "y": 1420, "w": 640, "h": 640,
  "px_per_cm": 28.1,
  "roi_x_center_norm": 0.40,
  "source_w": 3840, "source_h": 2160,
  "crop_cm": [3.6, 26.4],
  "window_cm": [8, 22],
  "band_margins_px": {"left": 170, "right": 170},
  "bean_px_typical": 42.2,
  "fps_capture": 30.0, "fps_processed": 15.0,
  "fourcc": "MJPG",
  "usb_port": "Port_#0002.Hub_#0002",
  "reasons": []
}
```

Con captura desactivada devuelve 200 con `available=false`, ceros/null y
`apt=false`; `/video` sigue 503. `/api/v1/camera/status` conserva sus campos y
añade `mode`, `apt_geometry`, `apt_performance`, `fps_capture` y
`fps_processed` sin romper la consola. `apt` solo puede ser true si
`apt_geometry=true` y `apt_performance=passed`; con `pending` o `failed` es
false. **Alternativa descartada:** poner la ROI solo en `/camera/status`; el
endpoint específico hace explícito el contrato de calibración.

### D5. TCP y thumbnails sobre el recorte

`TcpFrameSender` usa `jpeg_crop`; la cabecera no cambia:
`uint32_be length | uint8 version | uint64_be frame_id | uint64_be ts_ms | JPEG`.
El hash SHA-256 del crop debe coincidir en ring, `/video?crop=1` y TCP en tres
frames. El thumbnail decodifica el crop, dibuja el bbox del modelo **sin
transformarlo** (ya está en coordenadas 640×640 del crop) y reduce ×0,5 a
320×320. La retención, `frame_path`, `frame_missing` y 404 no cambian.
**Alternativa descartada:** enviar el full y recortar en la Luckfox; obligaría
a tocar firmware y el modelo seguiría viendo el frame completo.

### D6. Overlay y toggle en `/live`

La página muestra por defecto el full 640×480 con un overlay absoluto que
mapea `x/y/w/h` de la ROI desde `source_w/source_h` al rectángulo del JPEG
full. El checkbox “Ver recorte del modelo” cambia el `src` a
`/video?crop=1` y oculta el overlay; no reinicia la captura. La etiqueta es
dinámica: `"ventana 8-22 cm · recorte {crop_cm} cm"`, calculada desde
`/api/v1/capture/roi`; nunca una etiqueta fija. El overlay se calcula con el
frame full, no con el crop. Si no hay ROI, se oculta y el checkbox se
deshabilita; si `apt=false` pero hay ROI, se mantiene visible con un badge
“no apto” para diagnóstico. El banner 503 y la tira de eventos no cambian.
Sin recursos externos.

La etiqueta y el texto explican que el **recorte** es lo que recibe la
Luckfox, no el full que se ve por defecto.

### D7. Rendimiento, CPU y fallback

La captura se mide 60 s con el backend como único consumidor relevante:

- `fps_processed` = frames procesados / 60; debe ser ≥10.
- CPU del **proceso** normalizada: `psutil.Process().cpu_percent(interval=1)`
  con `interval=1`; aceptación **<60 % de un núcleo** (equivalente a 0,6
  cores). La CPU global del equipo se registra solo como contexto; no es criterio
  porque Edge/OneDrive la falsean.
- p95 de `/api/v1/events` y `/api/v1/stats` con y sin stream; delta ≤50 ms.

Si falla, se usa 1080p o 640×480, se registra `mode`, `fps_processed`, CPU y
motivo, y `apt=false`. El fallback no debe tumbar `/api/*`. **Alternativa
descartada:** subir el hilo de captura a prioridad alta; puede degradar la API
y el sistema.

### D8. USB y diagnóstico

`usb_port` se obtiene best-effort de la propiedad PnP
`DEVPKEY_Device_LocationInfo` del dispositivo BRIO; en esta máquina es
`Port_#0002.Hub_#0002`, padre `ROOT_HUB30`. Windows no expone de forma estable
la velocidad SuperSpeed por PnP, así que el indicador real es si 4K se negocia
y se sostiene. Si no, se reporta `mode=1080p_fallback`, `usb_port` y la
recomendación de usar un puerto USB 3.0 directo. **Alternativa descartada:**
inferir USB 2 solo por el árbol PnP; el mismo puerto puede enumerar a alta
velocidad con otro cable.

### D9. Dos aptitudes, no una

`apt_geometry` = grano ≥40 px, banda completa dentro del recorte con ≥20 px de
margen por lado, ventana 8-22 cm contenida, `px_per_cm` medido y modo 4K apto.
`apt_performance` = macro-F1 ≥0,60 medido con el modelo real sobre recortes
simulados a 42-56 px. Un recorte puede ser geométricamente apto y no
clasificar; el change SHALL NOT declarar aptitud de clasificación solo por
píxeles.

Prueba de dominio (barata, sin firmware):
1. Tomar **40 imágenes** de `CAFE_DATASET` (10 por clase del modelo).
2. Reducirlas hasta que el grano mida **42-56 px**.
3. Pegarlas centradas en un canvas 640×640 con fondo verde de banda.
4. Guardar JPEG q80 y enviarlas a la placa.
5. Correr `cafesort smoke --model ... --image ...` en la placa, comparar la
   clase top-1 contra la etiqueta, calcular matriz de confusión y **macro-F1**.
6. `domain_test=passed` si macro-F1 ≥0,60; `failed` si <0,60; `pending` si la
   placa o el dataset no están disponibles.

Las 5 clases del dataset se mapean a las 4 del modelo (`secos` +
`sobremaduros` → `negro`); se conserva `label_raw` para auditoría. El umbral
PoC es 0,60; el objetivo del curso sigue siendo 0,75-0,80. `apt` solo puede
ser true con `apt_geometry=true` y `apt_performance=passed`.

**Alternativa descartada:** aceptar la captura solo porque el grano mide
≥40 px; eso valida píxeles, no que el modelo clasifique el recorte.

## Risks / Trade-offs

- **4K/USB 2** → 4K no negotiation or drops; fallback 1080p, `apt=false`, report
  port and mode.
- **CPU/GIL** → 4K MJPG decode + two JPEGs can exceed 60 % of one core or
  10 fps; measure and fallback, do not hide it.
- **ROI origin wrong** → feed edge/direction is configurable but must be
  confirmed; calibrate with a ruler and bean; if wrong, `apt_geometry=false`.
- **Window vs crop span** → 8-22 cm is a window, crop is 17-23 cm at expected
  scale; publish both and use a dynamic label.
- **Domain performance** → geometric crop can still fail the model; measure
  macro-F1 and keep `apt_performance=pending` until evidence exists.
- **`/video` change** → existing consumers see 640×480 full instead of 640×640;
  update smoke and docs; `/video?crop=1` is the model view.
- **Archive order** → `live-capture` and `operator-console` are not main specs
  yet; archiving this change before `cafesort-live-view` is refused.
- **Dev server holds camera** → stop `uvicorn --reload` before 4K/ROI
  calibration; otherwise the BRIO is busy.
- **No C5** → real events remain synthetic; do not claim classification.
- **Privacy** → no recording; only in-RAM JPEGs and thumbnails.

## Migration Plan

1. Archivar `cafesort-live-view` (21/21) para crear las specs base.
2. Detener el `uvicorn --reload` que retiene la BRIO y verificar que el índice
   2 abre.
3. Implementar config/4K/fallback y probar con un frame sintético 3840×2160.
4. Implementar ROI, doble ring, `/video?crop=1`, `/capture/roi` y TCP del crop.
5. Ajustar thumbnails al crop y la UI de overlay/toggle.
6. Calibrar `px_per_cm` y grano con la cámara real; medir 60 s de fps/CPU/p95.
7. Documentar `apt`/no apto, USB, fallback y límites; ejecutar `verify.ps1`.
8. Rollback: `CAFESORT_CAPTURE_MODE=1080p` o desactivar captura; `/video`,
   `/api/*` y thumbnails siguen con el modo anterior.

## Open Questions

- **Dirección de alimentación:** `ROI_FEED_EDGE` SHALL ser confirmado por
  Daner con un grano y el motor antes de la calibración; sin confirmación, la
  tarea 5.6 queda bloqueada y el ROI no se declara calibrado. El default
  `bottom` no es una decisión, es una hipótesis.
- **USB real:** confirmar que el puerto `Port_#0002.Hub_#0002` sostiene 4K con
  la BRIO; el hub es xHCI, pero la velocidad efectiva se valida con la captura
  y los fps reales.
- **Aceptación del grano y desempeño:** Daner debe aceptar 42-56 px y un
  macro-F1 ≥0,60 como “apto” PoC, aunque el entrenamiento fue a 200-400 px y
  el objetivo del curso sea 0,75-0,80. Si no, el change se cierra como no apto
  y la única salida es mover la cámara, fuera de alcance.
- **Ventana 8-22 vs crop real:** confirmar que la etiqueta dinámica
  `"ventana 8-22 cm · recorte {crop_cm} cm"` describe la ventana de inspección
  y que el crop nativo puede cubrir 17-23 cm; el endpoint publica el span real.
