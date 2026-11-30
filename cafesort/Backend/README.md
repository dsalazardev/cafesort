# CafeSort Backend

API de ingesta y lectura para la telemetría de CafeSort. FastAPI + SQLite
(`sqlite3` de la biblioteca estándar, sin ORM). No incluye auth ni TLS: solo
para la Ethernet directa de banco.

## Arranque

```powershell
cd "cafesort\Backend"
uv venv .venv --python 3.15
uv pip install --python ".venv\Scripts\python.exe" -e ".[dev]"
uv run uvicorn app.main:app --host 0.0.0.0 --port 8000
```

La base se crea en `cafesort/Backend/data/cafesort.db`. La variable
`CAFESORT_DB` permite apuntar a otra base (tests y smoke la usan para no tocar
la de desarrollo).

```powershell
.venv\Scripts\python.exe seed.py --reset --force
# o para una base de prueba:
.venv\Scripts\python.exe seed.py --reset --db data/smoke.db
```

`--reset` sin `--db` ni `--force` se rechaza para no borrar la base de
desarrollo por accidente.

Los eventos y snapshots del seed llevan `synthetic: true`; la consola los marca
como datos de demostración y no deben presentarse como resultados reales.

## Endpoints

- `POST /api/v1/events` — idempotente por `event_id`.
- `POST /api/v1/telemetry`.
- `GET /api/v1/events?limit=50&offset=0&class=maduro&result=paso&since=<epoch_ms>`.
- `GET /api/v1/telemetry/latest`.
- `GET /api/v1/stats?window=1h|24h|all`.
- `GET /api/v1/health`.

CORS solo permite `http://localhost:4321` y `http://127.0.0.1:4321` en
desarrollo. El backend sirve `cafesort/Frontend/dist` en `/` después de
`/api/*`, con fallback a `index.html`.

## Tests

```powershell
cd "cafesort\Backend"
.venv\Scripts\python.exe -m pytest -q
```

La configuración de `pyproject.toml` fija
`--basetemp=C:/pytest-tmp/cafesort -p no:cacheprovider`; no hacen falta flags
extra. Deben pasar 12 tests. Usan una DB temporal vía `CAFESORT_DB` y no tocan
`data/cafesort.db`.

## Operación

- Firewall de Windows: permitir 8000 solo en la red directa; no exponer a Internet.
- No hay TLS ni autenticación en esta fase; cualquiera en el enlace puede escribir.
- SQLite es de un solo escritor; suficiente para 0,67 eventos/s.
