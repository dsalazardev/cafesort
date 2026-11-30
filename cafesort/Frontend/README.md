# CafeSort Operator Console

Consola Astro estática para el backend de telemetría. Sin CDN, sin fuentes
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

## Build y producción

```powershell
pnpm build
```

`dist/` se sirve desde FastAPI en `/` después de `/api/*`, con fallback a
`index.html`. En producción no se define `PUBLIC_API_BASE_URL`: la consola llama
al mismo origen.

## Vistas

- `/` panel de totales, clases, throughput, faults y salud.
- `/events` tabla paginada, filtros y exportación CSV de todo el filtro.
- `/health` última telemetría, firmware, `config_hash`, contadores y errores.

Los eventos con `synthetic: true` se marcan en la tabla y en el panel; no son
resultados reales. El polling es cada 2 s y se pausa con la pestaña oculta.

## Verificación

- `pnpm build` debe terminar sin errores.
- No debe haber peticiones a dominios externos; todos los recursos son locales.
  El comentario de licencia de Tailwind (`https://tailwindcss.com`) es legal y
  no es una petición; no se reescribe el artefacto.
- Con el backend apagado, la consola muestra el banner y conserva la última vista.

## Tipos y smoke

- `pnpm check` ejecuta `tsc --noEmit`. `astro check` no soporta TypeScript 7.0.2
  con Astro 7.4.13; por eso no se usa. El build y el smoke cubren las plantillas.
- `pnpm test:smoke` usa una base aislada `Backend/data/smoke.db`, arranca
  uvicorn en `127.0.0.1:8010`, corre Playwright con Edge (`channel: "msedge"`),
  valida 9 aserciones y detiene el backend. No toca `data/cafesort.db`.
  Requiere `pnpm build` previo y Microsoft Edge instalado.
