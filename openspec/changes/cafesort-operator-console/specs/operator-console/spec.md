# Spec Delta

## Purpose

Dar al operario una vista de solo lectura del estado del equipo, los últimos granos y la salud del backend, servida como build estático desde FastAPI.

## ADDED Requirements

### Requirement: Panel de totales y salud

La consola SHALL mostrar en `/` el total de granos, el desglose por clase, el porcentaje de rechazo, el throughput de la última hora, el último `fault`, RSS, uptime, temperatura/humedad y la versión del firmware.

#### Scenario: Panel con datos

- **WHEN** la API devuelve estadísticas y la última telemetría
- **THEN** el panel muestra las tarjetas con los valores y la hora del último evento

#### Scenario: Backend caído

- **WHEN** la API no responde
- **THEN** el panel muestra un banner rojo, conserva los últimos valores y no queda en blanco

### Requirement: Lista paginada y filtrable

La consola SHALL mostrar en `/events` una tabla paginada con `ts_ms`, clase, score, peso, resultado, tolva y latencias; SHALL permitir filtrar por clase, resultado y ventana, y navegar entre páginas.

#### Scenario: Primera página

- **WHEN** hay más eventos que el tamaño de página
- **THEN** se muestra la primera página y el total, con controles para avanzar y retroceder

#### Scenario: Filtro por clase y resultado

- **WHEN** el operario selecciona `maduro` y `paso`
- **THEN** la tabla y el total se recalculan solo con esos eventos

### Requirement: Exportación CSV en cliente

La consola SHALL exportar a CSV los eventos del filtro actual desde el navegador, con cabecera y una fila por evento; SHALL NOT requerir un endpoint de exportación en el backend.

#### Scenario: Exportar filtro

- **WHEN** el operario pulsa "Exportar CSV"
- **THEN** se descarga un archivo con las columnas visibles y las filas del filtro actual

#### Scenario: Filtro vacío

- **WHEN** no hay eventos en el filtro
- **THEN** el CSV contiene solo la cabecera y la UI lo informa

### Requirement: Degradación visible sin backend

Si la API falla o tarda más de 5 s, la consola SHALL mostrar "sin datos", la hora del último evento conocido y un banner de error; SHALL NOT mostrar una pantalla en blanco ni bloquear la navegación.

#### Scenario: Timeout de API

- **WHEN** una petición supera 5 s
- **THEN** se cancela, se muestra el banner y se conserva la última vista válida

#### Scenario: Recuperación

- **WHEN** la API vuelve a responder
- **THEN** el banner desaparece y los datos se actualizan en el siguiente ciclo de polling

### Requirement: Build estático servido por FastAPI

La consola SHALL compilarse con `output: static` y SHALL servirse desde `Frontend/dist` en `/`; las rutas de la SPA SHALL devolver `index.html` y los assets SHALL resolverse sin un runtime Node en producción.

#### Scenario: Ruta raíz

- **WHEN** se solicita `/`
- **THEN** FastAPI devuelve `index.html` y los assets locales

#### Scenario: Ruta de la SPA

- **WHEN** se solicita `/events` directamente
- **THEN** FastAPI devuelve `index.html` y la consola resuelve la vista en el cliente

### Requirement: Sin peticiones externas

La consola SHALL cargar todos los recursos (JS, CSS, fuentes, iconos) desde el mismo origen; SHALL NOT usar CDN, fuentes externas, analítica ni peticiones a dominios de terceros.

#### Scenario: Red aislada

- **WHEN** el navegador abre la consola en la LAN de banco sin Internet
- **THEN** la consola funciona y no intenta cargar recursos externos

#### Scenario: Auditoría de red

- **WHEN** se inspeccionan las peticiones del navegador
- **THEN** todas van al mismo host de FastAPI
