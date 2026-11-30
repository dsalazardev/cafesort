# Tasks

## 1. API de lectura y montaje

- [x] 1.1 Implementar `GET /api/v1/events` con `limit` 1–200, `offset`, `class`, `result` y `since`, orden `received_at DESC, seq DESC` y `total`; verificar página por defecto, filtros combinados y límite inválido.
- [x] 1.2 Verificar `GET /api/v1/telemetry/latest` y `GET /api/v1/stats?window=1h|24h|all` contra la consola; documentar que no requieren cambios de contrato.
- [x] 1.3 Añadir CORS solo para `http://localhost:4321`; verificar preflight GET/OPTIONS y que otro origen no recibe permiso.
- [x] 1.4 Montar `Frontend/dist` en `/` después de `/api/*`, con fallback a `index.html` para rutas SPA; verificar `/`, `/events`, un asset y `/api/v1/health`.

## 2. Base Astro

- [x] 2.1 Fijar Astro 7.4.13, TypeScript 7.0.2 strict y Tailwind 4.3.5 con Context7/npm; crear el proyecto y verificar `pnpm build` con `output: static`.
- [x] 2.2 Crear layout, navegación Panel/Eventos/Salud, tema oscuro legible y estado de error global; verificar que las tres rutas renderizan sin backend.

## 3. Panel

- [x] 3.1 Implementar tarjetas de totales, por clase, % rechazo, throughput 1 h, último fault, RSS, uptime, temp/humedad y versión; verificar con fixture de stats/telemetría.
- [x] 3.2 Implementar barras por clase y sparkline de throughput con SVG propio; verificar que no hay librerías de charts ni recursos externos.

## 4. Eventos

- [x] 4.1 Implementar tabla paginada con `ts_ms`, clase, score, peso, resultado, tolva y latencias; verificar primera página, siguiente/anterior y total.
- [x] 4.2 Implementar filtros por clase, resultado y ventana, reflejados en la URL; verificar que la tabla y el total se recalculan.

## 5. Exportación

- [x] 5.1 Implementar exportación CSV en cliente con cabecera y filas del filtro actual; verificar descarga, comillas/escapes y filtro vacío (solo cabecera).

## 6. Salud y degradación

- [x] 6.1 Implementar `/health` con última telemetría, antigüedad, firmware, `config_hash` y estado de API; verificar dato fresco y dato viejo.
- [x] 6.2 Implementar timeout de 5 s, banner rojo, "sin datos" y hora del último evento; verificar con backend apagado y recuperación.

## 7. Build y empaquetado

- [x] 7.1 Servir `dist/` desde FastAPI y verificar que `/api/*` tiene prioridad, que las rutas SPA devuelven `index.html` y que los assets tienen MIME correcto.
- [x] 7.2 Auditar que no hay CDN, fuentes externas, analítica ni peticiones a terceros; verificar build y navegación con la red aislada.

## 8. Integración y documentación

- [x] 8.1 Prueba end-to-end con `cafesort-telemetry` aplicado: backend arriba, eventos sintéticos, panel/eventos/salud coherentes; backend abajo, degradación visible.
- [x] 8.2 Documentar operación: `pnpm build`, arranque de FastAPI, URL `http://192.168.137.1:8000/`, CORS de desarrollo y advertencia de no auth/TLS; verificar comandos copiables.
- [x] 8.3 Smoke de UI reproducible con Playwright/Edge; verificar las 9 aserciones contra el build servido por FastAPI.

## Workflow follow-up

- No iniciar la consola hasta que `cafesort-telemetry` esté aplicado y archivado; sin eventos persistidos no hay prueba real.
- La consola puede maquetarse con fixtures, pero no declararse terminada sin la prueba end-to-end.
- No archivar hasta verificar backend arriba/abajo y la auditoría de red.
