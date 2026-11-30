# Spec Delta

## ADDED Requirements

### Requirement: Consulta paginada de eventos

`GET /api/v1/events` SHALL aceptar `limit` (1–200, default 50), `offset`, `class`, `result` y `since` (epoch ms), SHALL devolver `items` y `total`, y SHALL ordenar por `received_at` descendente y `seq` descendente.

#### Scenario: Página por defecto

- **WHEN** se solicita `/api/v1/events` sin parámetros
- **THEN** se devuelven hasta 50 eventos, el total y el orden más reciente primero

#### Scenario: Filtros combinados

- **WHEN** se envía `class=maduro&result=paso&since=<epoch>`
- **THEN** `items` y `total` solo incluyen eventos que cumplen los tres filtros

#### Scenario: Límite inválido

- **WHEN** `limit` es 0, negativo o mayor de 200
- **THEN** se devuelve 4xx y no se consulta la base

### Requirement: Servicio del build estático

FastAPI SHALL servir `Frontend/dist` en `/`, SHALL devolver `index.html` para las rutas de la SPA y SHALL resolver los assets locales; las rutas `/api/*` SHALL tener prioridad sobre el fallback estático.

#### Scenario: Raíz y assets

- **WHEN** se solicita `/` o un asset existente
- **THEN** se devuelve el archivo correspondiente con su tipo MIME

#### Scenario: Ruta de la SPA

- **WHEN** se solicita `/events` y no existe un archivo con ese nombre
- **THEN** se devuelve `index.html` para que Astro resuelva la vista

#### Scenario: API primero

- **WHEN** se solicita `/api/v1/health`
- **THEN** responde la API y no el fallback estático

### Requirement: CORS de desarrollo

El backend SHALL permitir CORS solo para `http://localhost:4321` durante desarrollo y SHALL NOT usar `*` ni permitir orígenes externos en producción.

#### Scenario: Origen de desarrollo

- **WHEN** el navegador en `http://localhost:4321` llama a la API
- **THEN** recibe las cabeceras CORS permitidas

#### Scenario: Origen no permitido

- **WHEN** un origen distinto intenta llamar a la API
- **THEN** no recibe cabeceras CORS de permiso
