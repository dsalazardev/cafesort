# Design

## Context

Ver `proposal.md`. `cafesort-control-loop` define la traza por grano y los contadores de fallo; `cafesort-telemetry` los persiste en SQLite. El modelo tiene 4 clases y el dataset 5; `model_manifest.json` mantiene `not_hardware_validated` y la calibración usó el split train. La banda va a 0,10 m/s, con granos cada 12–15 cm e IR 10 cm antes del desviador. El HX711 solo es métrica si `RATE=80` y el piso de ruido es menor que el peso típico.

## Goals / Non-Goals

**Goals:**
- Un protocolo que cualquiera pueda repetir y auditar con las mismas condiciones.
- Separar fallos de pipeline de errores del modelo.
- Reportar métricas con IC y tamaño de muestra, sin prometer precisión con 10 granos.

**Non-Goals:**
- Reentrenar, calibrar el modelo o cambiar el firmware.
- Sustituir la consola o el backend; la herramienta lee SQLite/CSV.
- Validar auth/TLS o despliegue en producción.

## Decisions

### D1. Herramienta CLI en Python 3.15, solo stdlib

`cafesort/Backend/tools/validation/belt_validation.py`, ejecutada con el venv de `Backend/`. Lee SQLite en modo solo lectura (`sqlite3` URI `mode=ro`) y una hoja CSV de etiquetas. No añade dependencias; no escribe en la base. Salida: JSON, CSV de métricas y Markdown para el informe.

### D2. Etiquetado ciego

El operario etiqueta clase real, peso en báscula de cocina y tolva observada sin ver la predicción. La hoja CSV tiene `event_id`, `frame_id`, `label_raw`, `label_model`, `weight_g`, `gate_observed`, `operator`, `notes`; `label_raw` es la clase del dataset (5) y `label_model` la del modelo (4). Una etiqueta por grano; duplicados y huérfanas se reportan y no se cuentan.

### D3. Cruce por `event_id` y `frame_id`

El cruce primario es `event_id`; `frame_id` es la comprobación. Si un evento no tiene etiqueta o una etiqueta no tiene evento, se cuenta como `unmatched` y se excluye de la matriz. No se imputa clase.

### D4. Métricas

- Matriz de confusión 4×4 (`label_model` vs predicha).
- Precision, recall y F1 por clase; macro F1; exactitud global.
- IC 95% de Wilson para recall/precision; se reporta el intervalo, no solo el punto.
- Latencias p50/p95 de `total`, `decision` y `infer`; throughput de la corrida.
- Tasa de descarte (`stale_frame`, `gate_conflict`, `hx711_miss`, `hx711_uncal`) y faults.
- Error de peso: mediana y p95 de `|weight_g − báscula|`, solo si la etapa 3 es válida.

### D5. Etapas y umbrales

| Etapa | Muestra | Criterio |
|---|---|---|
| 0 Pipeline | **40 granos cualesquiera** (no exige 10 por clase; su objetivo es pipeline, no precisión) a 0,10 m/s | 100% traza, 0 crashes, 0 FAULT no explicado, 0 actuación con `stale_frame`, `gate_conflict` <1%, decisión p95 ≤300 ms |
| 1 Baseline (PoC) | **20/clase objetivo, mínimo 10**, N real registrado, 0,10 m/s, **1 sesión** (repetible si algo falla) | matriz de confusión y recall/precision con IC 95% Wilson; **estimación preliminar, no concluyente** |
| 2 Velocidad (**opcional**) | 30/clase × 2 si sobran granos, 0,08/0,12 m/s | caída de recall ≤10 puntos vs 0,10; sin aumento de `stale_frame`/`gate_conflict` |
| 3 Peso | 30 granos; pueden **reutilizarse** granos de la etapa 1 (pesarlos en báscula de cocina y volver a pasarlos) | `RATE=80` y piso <0,5 g; error mediano ≤0,3 g, p95 ≤0,5 g; si no, peso no medido |
| 4 Soak | 30 min | 0 crashes, RSS ±1 MiB, contadores cuadrados |

Los umbrales 0,80/0,75/0,78 son **objetivo de diseño**, no criterio de aceptación de la PoC: con 20/clase el IC es amplio (±20 puntos). El informe reporta el valor medido con su IC y no declara "precisión validada".

### D6. Mapeo 5→4

**Mapeo 5→4 confirmado por el dueño (2026-11-30).** El modelo tiene 4 clases (`maduro`, `pinton`, `verde`, `negro`; `labels.txt` y `metadata.yaml` `names: 0..3`). El dataset tiene 5: `Maduros→maduro`, `Pintones→pinton`, `Verdes→verde`, `Secos→negro`, `Sobremaduros→negro`. `secos` y `sobremaduros` son estados distintos del fruto pero el modelo los colapsa en `negro`; no se separan sin reentrenar. El etiquetado guarda `label_raw` (5 clases) y `label_model` (4); la matriz de confusión y precision/recall se calculan sobre `label_model`, y el informe puede añadir un desglose `secos` vs `sobremaduros` usando `label_raw`. No es bloqueante: la etapa 1 ya puede empezar.

### D7. Peso condicional

**Regla cerrada:** el peso es métrica solo si `RATE=80 SPS` y el piso de ruido con banda vacía (30 s) es <0,5 g. Si no se cumple, `weight_g=null`, el informe no incluye error de peso y se documenta como “no medido”. La celda debe estar bajo el soporte de la banda; si `RATE=10` o el ruido tapa la joroba, aplica la misma regla.

### D8. Sin backend

Sin `cafesort-telemetry` aplicado solo se puede medir traza local, latencias, routing, failsafe y una matriz manual. No se puede validar persistencia, idempotencia, orden ni `/stats`. La etapa 1 exige backend arriba y eventos persistidos; la etapa 0 puede correr con logs locales.

## Risks / Trade-offs

- **Mapeo 5→4 fijado** → si se reentrena con otra taxonomía, revisar la tabla y `label_model`; hoy no bloquea nada.
- **HX711 a 10 SPS o ruidoso** → peso no medido; se declara y no se reporta error de peso.
- **Modelo no validado en hardware** → baseline puede ser bajo; no se fijan umbrales definitivos antes de medir.
- **Control-loop incompleto** → 0.2/0.3/A7/B/C deben estar cerrados; si no, la validación mide una base inestable.
- **Muestra pequeña** → 20/clase (mínimo 10) da IC de ±20 puntos o más; se reporta el IC real y se etiqueta como preliminar. No se promete precisión.
- **Sesgo de etiqueta** → ciego y una etiqueta por grano; se registra operador.
- **Sin backend** → no hay end-to-end; la etapa 1 se bloquea.
- **Bolsa mezclada** → N real por clase; objetivo 20, mínimo 10; si una clase queda por debajo, se marca “sin datos suficientes”.

## Migration Plan

1. Clasificar la bolsa y registrar N real por clase; confirmar precondiciones de control/telemetría.
2. Preparar hoja de etiquetas y herramienta; probar con datos sintéticos.
3. Etapa 0 con logs locales; si falla, parar.
4. Aplicar telemetría, ejecutar etapa 1 con backend arriba; luego etapa 2 si sobran granos y etapas 3–4.
5. Informe final; actualizar `AGENTS.md`/README con el estado real y `not_hardware_validated`.

## Open Questions

No hay preguntas de alcance; estas son condiciones que se resuelven con la medición:

- Estado de `RATE` del HX711 y piso de ruido real (condiciona etapa 3).
- N real por clase tras clasificar la bolsa (objetivo 20, mínimo 10); la etapa de velocidad solo corre si sobran granos.
