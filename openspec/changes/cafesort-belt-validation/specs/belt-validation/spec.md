# Spec Delta

## Purpose

Definir un protocolo reproducible de prueba de concepto (PoC) para medir pipeline y modelo con granos reales, cruzar eventos con etiquetas humanas y reportar una estimación preliminar con IC, sin declarar precisión validada.

## ADDED Requirements

### Requirement: Protocolo por etapas

La validación SHALL ejecutarse por etapas con muestras, velocidades y condiciones registradas: 40 granos de pipeline, baseline con N real por clase (objetivo 20, mínimo 10), velocidad opcional si sobran granos, 30 de peso condicional y 30 min de soak. Cada corrida SHALL registrar firmware, `config_hash`, velocidad, hora, operador y número de granos.

#### Scenario: Corrida registrada

- **WHEN** se ejecuta una etapa
- **THEN** el registro incluye firmware, `config_hash`, velocidad, hora, operador y muestra antes de aceptar los datos

#### Scenario: Condición faltante

- **WHEN** falta una condición obligatoria o el `config_hash` no coincide con el firmware
- **THEN** la corrida se marca inválida y no se usa para métricas

### Requirement: Etiquetado ciego y cruce

El etiquetado SHALL ser ciego (el operario no ve la predicción), con una etiqueta por grano que guarde `label_raw` (5) y `label_model` (4), y SHALL cruzar `event_id` o `frame_id`; duplicados o etiquetas sin evento SHALL reportarse y no contarse.

#### Scenario: Etiqueta válida

- **WHEN** una etiqueta coincide con un evento y no está duplicada
- **THEN** se cuenta una vez en la matriz 4×4 usando `label_model`

#### Scenario: Etiqueta duplicada o huérfana

- **WHEN** hay dos etiquetas para el mismo grano o una etiqueta sin evento
- **THEN** se reporta el conflicto y no se inventa una clase

### Requirement: Métricas con intervalo de confianza

La herramienta SHALL calcular matriz de confusión 4×4 sobre `label_model`, precision/recall/F1 por clase, macro F1, IC 95% de Wilson, latencias p50/p95, throughput, tasa de descarte y, solo si la regla de peso se cumple, error de peso; SHALL declarar “sin datos suficientes” si hay menos de 10 granos por clase y SHALL etiquetar el resultado como estimación preliminar de PoC, no concluyente.

#### Scenario: Muestra suficiente

- **WHEN** hay al menos 10 granos por clase
- **THEN** se reportan las métricas con IC 95%, el tamaño de muestra y la etiqueta “estimación preliminar de PoC, no concluyente”

#### Scenario: Sin datos suficientes

- **WHEN** una clase tiene menos de 10 granos
- **THEN** se marca “sin datos suficientes” y no se declara precisión de esa clase

### Requirement: Criterio de parada de la etapa 0

La etapa 0 SHALL parar si falta un campo de traza, hay un crash, un FAULT no explicado, una actuación con `stale_frame`, `gate_conflict` ≥1% o decisión p95 >300 ms; en ese caso no SHALL ejecutarse la etapa 1.

#### Scenario: Etapa 0 pasa

- **WHEN** los 40 granos cumplen traza completa, 0 crashes, 0 FAULT no explicado, 0 actuación con `stale_frame`, `gate_conflict` <1% y p95 ≤300 ms
- **THEN** se habilita la etapa 1

#### Scenario: Etapa 0 falla

- **WHEN** falla cualquiera de las condiciones
- **THEN** se detiene la validación, se reporta el fallo y no se calculan métricas de precisión

### Requirement: Informe y estado de validación

El informe SHALL incluir condiciones, tablas, IC, umbrales y conclusión; SHALL separar “pipeline verificado” de “precisión preliminar de PoC” y SHALL mantener `not_hardware_validated` sin declarar precisión validada.

#### Scenario: Informe completo

- **WHEN** termina una etapa
- **THEN** el informe muestra condiciones, muestra, métricas, umbrales, IC y etiqueta PoC

#### Scenario: Validación incompleta

- **WHEN** la etapa 1 no se ejecutó o la muestra es insuficiente
- **THEN** el informe declara `not_hardware_validated` y no promete precisión
