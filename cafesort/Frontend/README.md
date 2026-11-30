# CafeSort Operator Console

Consola Astro estática para el backend de CafeSort. Sin CDN, sin fuentes
externas, sin auth ni WebSocket. Pensada para la LAN directa de banco.

## Desarrollo

```powershell
cd "cafesort\Frontend"
pnpm install
pnpm dev
```

Astro queda en `http://localhost:4321` y usa `PUBLIC_API_BASE_URL` de
`.env.development` (`http://localhost:8000`). El backend permite CORS para
`http://localhost:4321` y `http://127.0.0.1:4321`.

`/video` y los thumbnails también usan `PUBLIC_API_BASE_URL`; no se asume que
el backend esté en el mismo origen durante el desarrollo.

## Build y producción

```powershell
pnpm build
```

`dist/` se sirve desde FastAPI en `/` después de `/api/*`, con fallback a
`index.html`. En producción no se define `PUBLIC_API_BASE_URL`: la consola llama
al mismo origen.

## Vistas

- `/` panel de totales, clases, throughput, faults y salud.
- `/live` banda en vivo y tira de selecciones.
- `/events` tabla paginada, filtros y exportación CSV de todo el filtro.
- `/health` última telemetría, firmware, `config_hash`, contadores y errores.

### `/live`

- `<img>` MJPEG contra `/video` para el frame completo 640×480 y checkbox
  **“Ver recorte del modelo”** para cambiar a `/video?crop=1` (640×640 nativo).
- Overlay del ROI sobre el frame completo; la posición se calcula con
  `x/y/w/h` y `source_w/source_h` de `/api/v1/capture/roi`.
- Etiqueta **dinámica** `"ventana 8-22 cm · recorte {crop_cm} cm"`; nunca una
  etiqueta fija que contradiga el span real del recorte.
- La etiqueta de cámara muestra `source`, `fps_processed` y, si
  `latency_ms > 250`, el aviso `latencia alta: solo visualización`.
- Badge de aptitud: `apto` solo si `apt_geometry=true` y
  `apt_performance=passed`; con `pending` o `failed` muestra “no apto” y no se
  presenta como clasificación válida.
- Tira de los últimos 10 eventos con thumbnail, clase, score, peso (o `—`) y
  resultado. Polling de `/api/v1/events?limit=10&since=...` cada 1 s.
- Badge `synthetic` para los eventos de prueba.
- Banner si `/video` responde 503; el resto de la consola sigue navegable. Al
  recuperar la cámara, la imagen se recarga sin reiniciar el backend.
- No se graba vídeo: el ring de 2 s vive en RAM y solo se guardan thumbnails
  del recorte.

Los eventos con `synthetic: true` se marcan en la tabla y en el panel; no son
resultados reales. El polling se pausa con la pestaña oculta.

## Verificación

- `pnpm check` ejecuta `tsc --noEmit`. `astro check` no soporta TypeScript 7.0.2
  con Astro 7.4.13; por eso no se usa. El build y el smoke cubren las plantillas.
- `pnpm build` debe terminar sin errores.
- No debe haber peticiones a dominios externos; todos los recursos son locales.
  El comentario de licencia de Tailwind (`https://tailwindcss.com`) es legal y
  no es una petición; no se reescribe el artefacto.
- Con el backend apagado, la consola muestra el banner y conserva la última vista.
- `pnpm test:smoke` usa una base aislada `Backend/data/smoke.db`, una imagen
  sintética **3840×2160** con banda verde (`CAFESORT_CAPTURE_SOURCE`),
  thumbnails en `Backend/data/smoke-frames` y TCP desactivado; arranca uvicorn
  en `127.0.0.1:8010`, corre Playwright con Edge (`channel: "msedge"`) y
  detiene el backend. Cubre panel, eventos, CSV, salud, `/live`, MJPEG full y
  crop, overlay, checkbox, etiqueta dinámica, banner de cámara caída, thumbnail
  del recorte, actualización de la tira ≤2 s y ausencia de recursos externos.
  No toca `data/cafesort.db`. Requiere `pnpm build` previo y Microsoft Edge
  instalado.
