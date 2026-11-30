# Proposal

## Why

El control y la telemetría ya pueden producir eventos por grano, pero no existe un protocolo para decidir si el pipeline y el modelo funcionan con granos reales en la banda. El modelo sigue `not_hardware_validated`, el dataset tiene 5 clases y el modelo 4, y no hay métricas de precisión, latencia o descarte sobre datos reales. Sin FW-07 no se puede afirmar que el sistema clasifica ni que enruta correctamente.

## What Changes

- Definir un protocolo de validación reproducible por etapas, con etiquetado humano ciego y condiciones registradas.
- Crear una herramienta de escritorio que lea eventos de SQLite, los cruce con etiquetas y calcule la matriz de confusión, precision/recall/F1, IC 95% y latencias.
- Fijar umbrales de aceptación separando “pipeline correcto” de “precisión del modelo”.
- Medir 40 granos de pipeline, **hasta 80 de baseline (20/clase, mínimo 10)**, velocidad **opcional** (solo si sobran granos), 30 de peso **solo si `RATE=80` y ruido <0,5 g**, y un soak de 30 min. Es una **prueba de concepto**: los resultados de precisión son preliminares.
- Producir un informe con tablas, condiciones y conclusión explícita sobre `not_hardware_validated`.

**No incluye:** reentrenar o cambiar el modelo, tocar el firmware, añadir auth/TLS, desplegar en producción o sustituir la consola.

## Capabilities

### New Capabilities

- `belt-validation`: protocolo de muestras, etiquetado ciego, cruce evento↔etiqueta, métricas con IC, criterios de parada y registro de condiciones.

### Modified Capabilities

Ninguna. `firmware-control`, `firmware-telemetry` y `backend-telemetry-ingest` se consumen tal como quedan definidos; FW-07 no cambia su contrato.

## Impact

- Código futuro: `cafesort/Backend/tools/validation/` (CLI Python 3.15, solo stdlib), hojas CSV de etiquetas y SQLite de solo lectura.
- Datos: eventos de `cafesort-telemetry`; no se escribe en la base desde la herramienta.
- Dependencias: `cafesort-control-loop` cerrado (0.2/0.3/A7/B/C) y `cafesort-telemetry` aplicado; sin backend solo se puede medir la traza local.
- Riesgo: el estado de `RATE` del HX711 puede bloquear la métrica de peso. El mapeo 5→4 está confirmado (`secos`/`sobremaduros` → `negro`) y no bloquea.
