# Proposal

## Why

El backend de telemetría guarda eventos y snapshots, pero un operario no puede ver el estado del equipo, revisar los últimos granos ni detectar un backend caído. Sin una consola, la única forma de leer los datos es SQLite o `curl`. La consola convierte la API de solo ingesta en una herramienta de operación y supervisión, sin añadir escritura ni acceso directo a la base.

## What Changes

- Crear un dashboard Astro estático con tres vistas: panel, eventos y salud.
- Añadir al backend los endpoints de lectura paginada de eventos, estadísticas por ventana y última telemetría.
- Servir `Frontend/dist` desde FastAPI en `/` para que un solo proceso atienda API y consola.
- Añadir CORS solo para `http://localhost:4321` en desarrollo.
- Mostrar degradación explícita si la API no responde; nunca pantalla en blanco.
- Exportar CSV en el cliente desde los datos de la API, sin endpoint nuevo.
- Gráficas SVG propias y Tailwind local; sin CDN, fuentes externas ni WebSocket/SSE.

**No incluye:** autenticación, TLS, multiusuario, escritura desde la UI, control de la banda, WebSocket/SSE, ni cambios en el firmware o en el contrato de eventos.

## Capabilities

### New Capabilities

- `operator-console`: panel de totales y salud, lista filtrable de eventos, export CSV y estados de error, servido como build estático.

### Modified Capabilities

- `backend-telemetry-ingest`: se añaden lectura paginada de eventos, estadísticas por ventana, última telemetría, servicio del build estático y CORS de desarrollo. No se cambia la ingesta ni la idempotencia existentes.

## Impact

- Código futuro: `cafesort/Frontend/` (Astro 7.4 + Tailwind 4.3), `cafesort/Backend/app/` (rutas de lectura y montaje estático), tests de API y build.
- Depende de `cafesort-telemetry` aplicado y archivado: sin eventos persistidos no hay consola útil.
- No cambia el firmware, el modelo, el pinout ni el contrato de eventos.
- Riesgo: el backend y el frontend están vacíos; la consola no puede probarse end-to-end hasta aplicar FW-06.
