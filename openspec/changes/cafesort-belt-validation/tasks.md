# Tasks

## 1. Preparación

- [ ] 1.1 Registrar el mapeo confirmado (`Maduros→maduro`, `Pintones→pinton`, `Verdes→verde`, `Secos→negro`, `Sobremaduros→negro`) en `README.md` y en la herramienta de etiquetado; cada etiqueta debe guardar `label_raw` (5) y `label_model` (4). Verificar con 5 etiquetas de prueba que ambas columnas se escriben y que la matriz usa `label_model`.
- [ ] 1.2 Definir la hoja CSV de etiquetas (`event_id`, `frame_id`, `label_raw`, `label_model`, `weight_g`, `gate_observed`, `operator`, `notes`) y el protocolo ciego; verificar con 10 filas sintéticas y una etiqueta duplicada.
- [ ] 1.3 Verificar precondiciones: control-loop 0.2/0.3/A7/B/C cerrados, `cafesort-telemetry` aplicado, backend arriba y `config_hash` estable; registrar el checklist.

## 2. Herramienta de métricas

- [ ] 2.1 Crear `Backend/tools/validation/belt_validation.py` con SQLite en `mode=ro` y lectura de etiquetas CSV; verificar que no escribe en la base y que falla con un mensaje claro si falta el archivo.
- [ ] 2.2 Implementar cruce por `event_id`/`frame_id`, detección de duplicados y huérfanos; verificar con fixtures: 1 válido, 1 duplicado, 1 sin evento.
- [ ] 2.3 Implementar matriz de confusión, precision/recall/F1, macro F1, IC 95% Wilson, latencias p50/p95, throughput y descartes; verificar con un fixture de 40 eventos y valores calculados a mano.
- [ ] 2.4 Implementar error de peso condicional y salida JSON/CSV/Markdown con condiciones y muestra; verificar que sin peso válido reporta “peso no medido”.

## 3. Etapa 0 — pipeline

- [ ] 3.1 [requiere aprobación explícita] Ejecutar 10 granos por clase (40) a 0,10 m/s con etiquetas ciegas y backend arriba; verificar 100% de traza, 0 crashes, 0 FAULT no explicado, 0 actuación con `stale_frame`, `gate_conflict` <1% y decisión p95 ≤300 ms.
- [ ] 3.2 Si la etapa 0 falla, detener la validación y reportar el fallo; verificar que la etapa 1 no se ejecuta.

## 4. Etapa 1 — baseline

- [ ] 4.1 [requiere aprobación explícita] Clasificar la bolsa en 4 pilas (maduro, pinton, verde, negro) y ejecutar **hasta 20 granos por clase (mínimo 10)** a 0,10 m/s, con etiquetado ciego y backend arriba; registrar el N real por clase y verificar que cada grano tiene etiqueta y evento. Si una clase queda con <10, marcarla "sin datos suficientes".
- [ ] 4.2 Calcular métricas con IC 95% y reportar el valor medido; comparar con los objetivos 0,80/0,75/0,78 solo como referencia y etiquetar “estimación preliminar de PoC, no concluyente”; no declarar precisión validada.

## 5. Etapa 2 — velocidad

- [ ] 5.1 [opcional, requiere aprobación explícita] Solo si quedan ≥30 granos por clase: ejecutar 30/clase a 0,08 y 0,12 m/s, con las mismas etiquetas; registrar velocidad y `config_hash`. Si no hay granos, marcar "no ejecutada por muestra insuficiente".
- [ ] 5.2 Comparar recall contra 0,10 m/s; verificar caída ≤10 puntos y que no aumentan `stale_frame` ni `gate_conflict`.

## 6. Etapa 3 — peso

- [ ] 6.1 [requiere aprobación explícita] Verificar `RATE=80` y piso de ruido <0,5 g; si se cumple, pesar 30 granos en báscula de cocina y comparar con `weight_g`; verificar mediana ≤0,3 g y p95 ≤0,5 g.
- [ ] 6.2 Si `RATE=10` o el ruido tapa la joroba, declarar “peso no medido”, dejar `weight_g=null` y no reportar error de peso.

## 7. Etapa 4 — soak

- [ ] 7.1 [requiere aprobación explícita] Ejecutar 30 min a 0,10 m/s con granos o simulación; verificar 0 crashes, RSS ±1 MiB, contadores cuadrados y 0 FAULT no explicado.

## 8. Informe y cierre

- [ ] 8.1 Generar el informe final con condiciones, tablas, IC, umbrales y conclusión; etiquetarlo como **PoC**, separar “pipeline verificado” de “precisión preliminar no concluyente” y declarar `not_hardware_validated`; si el peso no cumple la regla, escribir “peso no medido”.
- [ ] 8.2 Actualizar `AGENTS.md`/README con el estado real, el mapeo 5→4 y la conclusión de peso; incluir la tabla de mapeo confirmada y, si hay datos, el desglose `secos` vs `sobremaduros` por `label_raw`. Verificar que no se promete precisión ni FPS no medidos.

## Workflow follow-up

- No iniciar la etapa 1 hasta cerrar las precondiciones de control/telemetría y **clasificar la bolsa** registrando el N real por clase.
- La etapa 0 puede correr con logs locales; la etapa 1 exige backend y eventos persistidos.
- No archivar hasta que el informe final esté revisado por Daner.
