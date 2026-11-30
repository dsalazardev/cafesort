# Design

## Context

Ver `proposal.md`. `cafesort-telemetry` define la API de ingesta, SQLite y el contrato de eventos; la consola solo lee. `Frontend/` está vacío y el stack fijado es Astro 7.4, TypeScript strict y Tailwind 4.3. El backend es FastAPI + SQLite y ya expone `/api/v1/events`, `/api/v1/telemetry` y `/api/v1/stats`; este change añade lectura paginada, última telemetría y servicio del build. La capability `backend-telemetry-ingest` recibe requisitos ADDED; no se reescribe ningún requisito existente.

## Goals / Non-Goals

**Goals:**
- Un operario ve estado, eventos y salud sin tocar SQLite ni `curl`.
- Un solo proceso en producción: FastAPI sirve API y `dist/`.
- La consola funciona en la LAN sin Internet y degrada con claridad si la API cae.

**Non-Goals:**
- Auth, TLS, multiusuario, escritura, control de banda, WebSocket/SSE.
- Gráficas complejas o librerías de charts; SVG propio.
- Cambios en firmware, contrato de eventos o esquema SQLite.

## Decisions

### D1. Astro estático, sin SSR

`output: "static"` y `dist/` servido por FastAPI. No se usa adapter Node ni un segundo proceso en producción. En desarrollo, `pnpm dev` en `localhost:4321` con CORS permitido; en producción, mismo origen `http://192.168.137.1:8000`.

### D2. Polling cada 2 s

A 0,67 eventos/s, 2 s es suficiente y evita WebSocket/SSE. El cliente hace `fetch` con `AbortController` y timeout de 5 s; si falla, conserva la última vista y muestra banner. No se hace polling si la pestaña está oculta (`document.visibilityState`).

### D3. Rutas y datos

- `/`: `GET /api/v1/stats?window=1h`, `GET /api/v1/telemetry/latest`, `GET /api/v1/health`.
- `/events`: `GET /api/v1/events?limit=50&offset=...&class=...&result=...&since=...`; el total viene en la respuesta.
- `/health`: `GET /api/v1/telemetry/latest` y `GET /api/v1/health`.
- Sin acceso directo a SQLite; el frontend solo conoce REST.

### D4. Backend de lectura

- `GET /api/v1/events`: `limit` 1–200 (default 50), `offset`, `class`, `result`, `since`; `ORDER BY received_at DESC, seq DESC`; `total` con el mismo filtro.
- `GET /api/v1/telemetry/latest`: último por `received_at`.
- `GET /api/v1/stats?window=1h|24h|all`: ya existe; la consola lo consume.
- `GET /api/v1/health`: ya existe.
- Montaje estático: `app.mount("/", StaticFiles(directory="Frontend/dist", html=True), name="console")` después de las rutas `/api/*`; fallback explícito a `index.html` para rutas SPA. En desarrollo, si `dist/` no existe, la raíz devuelve un mensaje claro y no rompe la API.
- CORS: `allow_origins=["http://localhost:4321"]`, métodos GET/OPTIONS; sin `*`.

### D5. UI mínima

- **Panel**: tarjetas de totales, por clase, % rechazo, throughput 1 h, último fault, RSS, uptime, temp/humedad, versión y hora del último evento.
- **Eventos**: tabla con `ts_ms`, clase, score, peso, resultado, tolva, latencias; filtros de clase/resultado/ventana; paginación; CSV en cliente con `Blob` y `URL.createObjectURL`.
- **Salud**: última telemetría, antigüedad, firmware, `config_hash`, estado de API.
- **Errores**: banner rojo, "sin datos", hora del último dato; nunca pantalla en blanco.
- **Gráficas**: SVG propio para barras por clase y sparkline de throughput; sin librerías.

### D6. Tailwind y assets locales

Tailwind 4.3 con `@tailwindcss/vite` y `@import "tailwindcss";`; fuentes del sistema, iconos SVG inline. Sin CDN, Google Fonts, analítica ni imágenes remotas. El build debe funcionar con la red aislada.

### D7. Sin auth

Solo LAN de banco; la consola es de solo lectura y no expone escritura. El backend no se publica a Internet. El riesgo de lectura no autorizada se documenta; auth/TLS queda para un change posterior.

### D8. Despliegue

`pnpm build` genera `Frontend/dist/`; el backend lo sirve. El script de operación documenta: arrancar FastAPI, verificar `/api/v1/health`, abrir `http://192.168.137.1:8000/`. Rollback: servir la versión anterior de `dist/` o dejar la API sola; la ingesta no depende de la consola.

## Risks / Trade-offs

- **Backend vacío** → la consola no se prueba hasta aplicar `cafesort-telemetry`; se puede maquetar con fixtures, pero no declarar terminada.
- **Polling 2 s** → carga mínima a 0,67 eventos/s; si crece, evaluar SSE.
- **Static mount en `/`** → puede tapar rutas de API si se monta antes; se monta después de `/api/*` y se prueba.
- **Sin auth** → lectura en LAN; solo banco.
- **CSV en cliente** → exporta solo la página/filtro cargado; se documenta y se ofrece "todo el filtro" con paginación completa si el volumen lo permite.
- **Astro/Tailwind versiones** → fijar 7.4.13/4.3.5 y verificar con Context7 antes de crear el proyecto.

## Migration Plan

1. Aplicar `cafesort-telemetry` y verificar API/SQLite con eventos sintéticos.
2. Crear Astro y las tres vistas contra la API real; probar con backend arriba y abajo.
3. `pnpm build`; montar `dist/` en FastAPI; verificar `/`, `/events`, `/health` y `/api/v1/health`.
4. Rollback: retirar el mount estático; la API y la ingesta siguen.

## Open Questions

Ninguna que cambie el alcance. El número de eventos por página y la ventana por defecto son ajustables sin cambiar el contrato.
