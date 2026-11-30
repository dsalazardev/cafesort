# Spec Delta

## MODIFIED Requirements

### Requirement: Stream MJPEG

El backend SHALL capturar a 3840×2160 MJPG y 15 fps, verificando fourcc, resolución y fps reales; si 15 fps no se negocia, SHALL usar 30 fps procesando un frame de cada dos y exponer `fps_capture`/`fps_processed`. Si el procesado queda <10 fps, el modo SHALL ser `4k_low_fps` y `apt_geometry=false`; si no hay 4K, SHALL usar 1080p y declarar la captura no apta. `GET /video` SHALL servir MJPEG 640×480 del frame completo.

#### Scenario: 4K disponible

- **WHEN** la cámara abre a 3840×2160 MJPG
- **THEN** `/video` entrega el frame completo 640×480 y `/api/v1/capture/roi` informa `source_w=3840`, `source_h=2160` y `mode=4k`

#### Scenario: 30 fps procesando uno de cada dos

- **WHEN** 4K negocia 30 fps y no 15
- **THEN** se procesa un frame de cada dos, se informan `fps_capture=30` y `fps_processed=15`, y el modo sigue siendo apto para geometría

#### Scenario: 4K low fps

- **WHEN** 4K solo sostiene entre 5 y 10 fps
- **THEN** el modo es `4k_low_fps`, `apt_geometry=false` y se registra el motivo

#### Scenario: Fallback 1080p

- **WHEN** el modo 4K no se negocia
- **THEN** la captura usa 1920×1080, `/video` sigue disponible y `/api/v1/capture/roi` informa `mode=1080p_fallback` y `apt_geometry=false`

#### Scenario: Nuevo cliente

- **WHEN** un cliente abre `/video`
- **THEN** recibe el boundary, un frame actual en <1 s y el stream continúa a ≥10 fps

#### Scenario: Cliente que se desconecta

- **WHEN** el cliente cierra la conexión
- **THEN** la captura y el ring siguen activos para el siguiente cliente

### Requirement: Encuadre de inspección

La captura SHALL obtener un recorte de 640×640 px nativos de la fuente 4K, centrado a `ROI_CENTER_CM=15` desde la alimentación, configurable por `ROI_X_CENTER_NORM` medido (inicial 0,40), `ROI_Y0_CM=8`, `ROI_Y1_CM=22`, `BELT_CM=48` y `px_per_cm` medido. SHALL contener la banda completa con ≥20 px de margen por lado y la ventana 8-22 cm; SHALL verificar que un grano de 1,5 cm mide ≥40 px; si no, `apt_geometry=false`.

#### Scenario: ROI válido

- **WHEN** hay 4K, `px_per_cm` medido, banda centrada y un grano de prueba
- **THEN** el recorte es 640×640 nativo, `x/y/w/h` se publican, el grano mide ≥40 px y `apt_geometry=true`

#### Scenario: Banda completa dentro del recorte

- **WHEN** se consulta la calibración
- **THEN** ambos bordes de la banda están dentro del recorte con ≥20 px de margen

#### Scenario: Grano insuficiente

- **WHEN** el grano mide menos de 40 px
- **THEN** `apt_geometry=false`, se registra el valor medido y no se declara la captura geométricamente apta

#### Scenario: Ventana fuera del recorte

- **WHEN** el recorte de 640 px no contiene la ventana 8-22 cm
- **THEN** `apt_geometry=false` y `/api/v1/capture/roi` reporta el motivo y el campo real cubierto

#### Scenario: Sin calibración

- **WHEN** `px_per_cm` no fue medido
- **THEN** la calibración se reporta como `unmeasured`, `apt_geometry=false` y no se usa un valor asumido como válido

### Requirement: Frame único

El backend SHALL asignar un `frame_id` monotónico a cada frame y SHALL usar el mismo id en el recorte del ring, `/video?crop=1` y el envío TCP 5000; el JPEG del recorte SHALL ser idéntico en las tres salidas.

#### Scenario: Frame capturado y enviado

- **WHEN** la captura produce un frame
- **THEN** el hash del JPEG del recorte y el `frame_id` coinciden en ring, `/video?crop=1` y TCP 5000

#### Scenario: Evento con frame

- **WHEN** llega un evento con un `frame_id` del ring
- **THEN** el thumbnail usa el recorte y el bbox del modelo se interpreta en coordenadas del recorte

## ADDED Requirements

### Requirement: Doble frame

El backend SHALL publicar dos vistas del mismo frame: `GET /video` con el frame completo reducido a 640×480 y `GET /video?crop=1` con el recorte nativo 640×640; ambas SHALL compartir `frame_id`, entregar frame en <1 s y NOT almacenar frames 4K en el ring.

#### Scenario: Vista completa

- **WHEN** un cliente abre `/video`
- **THEN** recibe el frame completo 640×480 y el ring conserva ese JPEG reducido, no el frame 4K

#### Scenario: Vista recorte

- **WHEN** un cliente abre `/video?crop=1`
- **THEN** recibe el recorte 640×640 del mismo `frame_id` que la vista completa

#### Scenario: Dos clientes

- **WHEN** hay un cliente en cada vista
- **THEN** ambos reciben frames, cerrar uno no detiene al otro y la captura sigue avanzando

#### Scenario: Memoria del ring

- **WHEN** el ring está lleno con 30 frames
- **THEN** solo contiene JPEG full 640×480 y crop 640×640, con memoria total <100 MB y ningún buffer 4K

### Requirement: Rendimiento y fallback

La captura 4K SHALL sostener ≥10 fps procesados y CPU del proceso <60 % de un núcleo durante 60 s; si no, SHALL usar 1080p o 640×480, registrar el modo y declarar `apt=false`, sin aumentar el p95 de `/api/v1/events` y `/api/v1/stats` más de 50 ms.

#### Scenario: Rendimiento aceptable

- **WHEN** se capturan 4K durante 60 s
- **THEN** `fps_processed` es ≥10, la CPU del proceso es <60 % de un núcleo y el p95 de `/events` y `/stats` no sube más de 50 ms

#### Scenario: Rendimiento insuficiente

- **WHEN** `fps_processed` es <10 o la CPU del proceso es ≥60 %
- **THEN** se usa el fallback documentado, `apt=false` y `/api/*` sigue respondiendo

#### Scenario: 4K no disponible o USB limitado

- **WHEN** la BRIO no negocia 4K o el puerto no sostiene el ancho de banda
- **THEN** se registra el puerto y el modo 1080p, `apt_geometry=false` y `/video` sigue disponible sin frames 4K en RAM

### Requirement: Aptitud geométrica y de desempeño

El backend SHALL exponer `apt_geometry` y `apt_performance` por separado, con `macro_f1` y `domain_test` (`pending|passed|failed`). `apt_geometry` exige grano ≥40 px, banda con ≥20 px de margen, ventana 8-22 cm dentro del crop, `px_per_cm` medido y modo 4K apto. `apt_performance` queda `pending` hasta la prueba de dominio o la etapa 1 de `cafesort-belt-validation`; umbral PoC macro-F1 ≥0,60, objetivo 0,75-0,80. `apt` solo es true con `apt_geometry=true` y `apt_performance=passed`.

#### Scenario: Geométrico sí, desempeño no

- **WHEN** el grano mide 45 px pero la macro-F1 es 0,48
- **THEN** `apt_geometry=true`, `apt_performance=failed`, `apt=false` y `/live` muestra “no apto”

#### Scenario: Sin prueba de dominio

- **WHEN** no se ha corrido la prueba
- **THEN** `apt_performance=pending`, `apt=false` y no se presenta como clasificación válida

#### Scenario: Desempeño aceptable

- **WHEN** la prueba de dominio da macro-F1 ≥0,60
- **THEN** `apt_performance=passed`, `domain_test=passed` y `apt` puede ser true si la geometría también cumple
