# Spec Delta

## Purpose

Control físico del borde CafeSort: GPIO, IR, servos, motor, sensores, configuración, FSM, failsafe y modos de operación sobre el pipeline de inferencia ya validado.

## ADDED Requirements

### Requirement: HAL GPIO con ciclo de vida

El firmware SHALL exportar y configurar los GPIO al iniciar, SHALL liberarlos con `unexport` al cerrar y SHALL devolver errores tipados si un pin no existe o no se puede configurar. El lazo de control SHALL NOT hacer `open`/`write` de sysfs por bit.

#### Scenario: Inicialización y cierre

- **WHEN** el firmware arranca con pines válidos
- **THEN** exporta y configura cada pin una vez, y al cerrar los libera sin dejarlos exportados

#### Scenario: Pin inválido

- **WHEN** un GPIO no existe o no admite la dirección solicitada
- **THEN** devuelve un error tipado, no energiza actuadores y el proceso termina con código distinto de cero

### Requirement: IR con antirrebote y timestamp

El firmware SHALL leer el IR E18-D80NK con antirrebote de 20 ms y SHALL registrar un único evento por grano con timestamp de `CLOCK_MONOTONIC`.

#### Scenario: Rebote del sensor

- **WHEN** el IR conmuta varias veces dentro de 20 ms
- **THEN** se genera un solo evento y no se duplica la decisión del grano

#### Scenario: Grano válido

- **WHEN** el IR pasa de inactivo a activo y se mantiene estable
- **THEN** se registra el flanco con timestamp y se dispara una sola evaluación de frame

### Requirement: Servos de 180° por PWM software

El firmware SHALL generar PWM de 50 Hz para dos servos de 180° con pulsos de 1,0-2,0 ms, dos pulsos secuenciales dentro de cada periodo de 20 ms y jitter medido ≤50 µs (objetivo ≤20 µs). `io --test` SHALL probar 1,0/1,5/2,0 ms y SHALL detectar un servo de 360° si gira continuamente.

#### Scenario: Posicionamiento

- **WHEN** la FSM ordena abrir o cerrar una compuerta
- **THEN** el servo recibe el pulso correspondiente durante la ventana de movimiento (700 ms) y mantiene la posición hasta la siguiente orden; en reposo la señal queda en bajo para que el jitter no lo haga oscilar

#### Scenario: Jitter excesivo

- **WHEN** la medición por loopback da p95 >50 µs
- **THEN** el test falla y el change se detiene para evaluar PCA9685

### Requirement: LEDs y buzzer

El firmware SHALL encender LED verde para `maduro`, amarillo para `pinton` o `verde`, rojo para `negro` y SHALL activar el buzzer en rechazo o atasco.

#### Scenario: Clasificación madura

- **WHEN** la decisión es `maduro`
- **THEN** se enciende verde y no suena el buzzer

#### Scenario: Rechazo

- **WHEN** la decisión es `negro` o se detecta atasco
- **THEN** se enciende rojo y suena el buzzer

### Requirement: Motor con rampa y parada segura

El firmware SHALL mover el NEMA17 con rampa, SHALL limitar la frecuencia a 2.000 pasos/s a 0,10 m/s, SHALL dejar STEP bajo y DIR sin cambios en FAULT (EN a GND, torque de retención, corte manual de VMOT) y SHALL detectar falta de progreso por cadencia de pulsos STEP en 500 ms.

#### Scenario: Arranque y parada

- **WHEN** la FSM pasa de IDLE a RUN
- **THEN** el motor acelera por rampa hasta la velocidad nominal y decelera antes de STOP

#### Scenario: Atasco

- **WHEN** no hay flanco de STEP durante 500 ms en RUN
- **THEN** STEP queda bajo, DIR sin cambios, servos a neutro y se entra en FAULT; EN sigue a GND con torque de retención

### Requirement: HX711 y DHT22

El firmware SHALL medir HX711 bajo un soporte de banda como delta de carga, a 80 SPS si `RATE` está a DVDD, con detección de joroba, mediana, tara y calibración, y SHALL asociar el peso al grano mediante `cell_offset_cm`. DHT22 SHALL ir en hilo de baja prioridad cada 2 s. Ambos SHALL ser solo registro y SHALL NOT bloquear el control.

#### Scenario: Peso por grano

- **WHEN** un grano pasa por el soporte y HX711 tiene tara y escala válidas con `RATE=80`
- **THEN** se detecta la joroba, se registra `weight_g` en la traza y el lazo continúa

#### Scenario: RATE a 10 SPS

- **WHEN** `RATE` está a GND (10 SPS)
- **THEN** solo se registra peso agregado y no se promete peso por grano

#### Scenario: Celda aguas abajo del IR

- **WHEN** `cell_offset_cm` > 0 y un grano cruza el IR
- **THEN** la captura empieza en `t_cell − 100 ms` y el peso se asigna al grano que disparó el IR

#### Scenario: Sin joroba o ruido alto

- **WHEN** no hay joroba o el piso de ruido supera el peso típico del grano
- **THEN** `weight_g=null`, se incrementa `hx711_miss` y la clasificación no cambia

#### Scenario: Sin calibrar

- **WHEN** la celda no tiene tara o escala válidas
- **THEN** `weight_g=null`, se incrementa `hx711_uncal` y el lazo continúa

#### Scenario: Sensor caído

- **WHEN** HX711 o DHT22 no responden dentro de su timeout
- **THEN** se incrementa el contador de fallo, se conserva el último valor válido y no se detiene el control

### Requirement: FSM de 8 estados a 50 Hz

El firmware SHALL ejecutar una FSM a 50 Hz con los estados `IDLE`, `WAIT_FRAME`, `ARMED`, `AT_IR`, `DECIDED`, `ACTUATING`, `CLEARING` y `FAULT`, con transiciones y timeouts verificables.

#### Scenario: Ciclo válido

- **WHEN** hay frame fresco y un grano cruza el IR
- **THEN** la FSM pasa por ARMED, AT_IR, DECIDED, ACTUATING y CLEARING, y vuelve a ARMED

#### Scenario: Timeout de frame

- **WHEN** no hay frame durante 500 ms
- **THEN** la FSM pasa a FAULT y no ejecuta una actuación nueva

### Requirement: Correlación frame↔grano

El firmware SHALL usar el frame más reciente con edad ≤`frame_max_age_ms` (550 ms por defecto) en el flanco IR, medida desde la recepción del frame (incluye decode+inferencia), SHALL descartar el grano y contar `stale_frame` si la edad es mayor y SHALL registrar `frame_id` en la traza del grano.

#### Scenario: Frame fresco

- **WHEN** la edad del frame en el IR es ≤550 ms
- **THEN** la clase y el score de ese frame se usan para decidir la compuerta

#### Scenario: Frame viejo

- **WHEN** la edad del frame supera 550 ms
- **THEN** no se actúa, se cuenta `stale_frame` y el grano se registra como descartado

### Requirement: Failsafe y recuperación

El firmware SHALL aplicar la matriz de failsafe: STEP bajo, DIR sin cambios, servos a neutro y LED rojo ante fallo, con EN a GND y torque de retención; SHALL requerir recuperación explícita, SHALL NOT auto-reset silencioso y SHALL contar `gate_conflict` (3 en 30 s → FAULT).

#### Scenario: Sin frame

- **WHEN** pasan más de 500 ms sin frame
- **THEN** STEP bajo, DIR sin cambios, servos a neutro, LED rojo y estado FAULT; EN sigue a GND con torque de retención

#### Scenario: Conflicto de compuertas

- **WHEN** ocurren 3 `gate_conflict` en 30 s
- **THEN** los granos afectados se descartan, el motor deja de recibir pasos y se entra en FAULT

#### Scenario: FAULT prolongado

- **WHEN** el equipo permanece en FAULT más de `fault_hold_max_s`
- **THEN** emite el aviso de corte manual de VMOT, mantiene STEP bajo y servos a neutro, y registra `fault_hold`

#### Scenario: Recuperación

- **WHEN** el operador reinicia `run` tras corregir el fallo
- **THEN** la FSM arranca en IDLE y solo energiza el motor después de la comprobación de sensores

### Requirement: Modos de operación

El firmware SHALL ofrecer `cafesort io --test` para probar salidas sin FSM y `cafesort run` para ingesta + control; `smoke` y `serve` SHALL seguir funcionando.

#### Scenario: Prueba de salidas

- **WHEN** se ejecuta `io --test`
- **THEN** cada servo, LED y buzzer se prueba de forma identificable y el motor no recibe pulsos STEP; EN sigue a GND

#### Scenario: Run

- **WHEN** se ejecuta `run` con configuración válida
- **THEN** la ingesta TCP, la inferencia y la FSM coexisten en el mismo proceso

### Requirement: Despliegue reproducible

El despliegue SHALL copiar binario, modelo y configuración, SHALL verificar sha256 y SHALL dejar el arranque automático desactivado por defecto.

#### Scenario: Instalación

- **WHEN** se ejecuta el script de despliegue
- **THEN** verifica los hashes y no habilita el servicio sin una acción explícita

### Requirement: Trazabilidad por grano

El firmware SHALL registrar por grano `frame_id`, clase, score, `weight_g` (o `null`), tiempo de decisión y resultado (`maduro`, `rechazo` o `paso`).

#### Scenario: Grano procesado

- **WHEN** termina una actuación
- **THEN** la traza contiene los seis campos y el resultado coincide con la compuerta accionada
