# Spec Delta

## MODIFIED Requirements

### Requirement: Carga del runtime RKNN con orden configurable

El firmware SHALL buscar `librknnmrt.so` en el orden `CAFESORT_RKNN_LIB`, `/root/project/lib` y `/oem/usr/lib`, y SHALL usar la primera que abra e inicialice el modelo; SHALL reportar la ruta y versión usadas. Un runtime que aborte el proceso SHALL registrarse como incompatible y no SHALL usarse por defecto con modelos RKNN-Toolkit2 2.3.2. El modo continuo SHALL completar la selección y la carga del modelo antes de aceptar frames TCP.

#### Scenario: Runtime 2.3.2 usado por defecto

- **WHEN** no hay variable de entorno y `/root/project/lib/librknnmrt.so` acepta el modelo
- **THEN** el firmware lo usa, reporta esa ruta y continúa la inferencia

#### Scenario: Runtime del firmware incompatible

- **WHEN** `/oem/usr/lib/librknnmrt.so` aborta el proceso (`failed to decode config data` + SIGSEGV) con un modelo 2.3.2
- **THEN** se registra como incompatible, no se usa por defecto y no se promete recuperación dentro del mismo proceso

#### Scenario: Ningún runtime acepta el modelo

- **WHEN** ninguna de las rutas abre una librería que acepte el modelo
- **THEN** el firmware termina con código distinto de cero y muestra el error de cada candidato, sin ejecutar inferencia

#### Scenario: Runtime seleccionado antes de aceptar frames

- **WHEN** se inicia el modo continuo
- **THEN** el runtime y el modelo se validan antes de abrir el listener TCP y de aceptar el primer frame

## ADDED Requirements

### Requirement: Memoria RKNN persistente

El firmware SHALL crear la memoria de entrada y las seis salidas RKNN una vez al abrir el modelo, SHALL configurar `rknn_set_io_mem` una vez y SHALL reutilizar buffers de salida en cada frame; SHALL NOT crear, destruir ni asignar memoria RKNN por frame.

#### Scenario: Apertura del modelo

- **WHEN** el modelo se abre correctamente
- **THEN** la memoria de entrada y las seis salidas se crean y configuran una sola vez

#### Scenario: Frames consecutivos

- **WHEN** se procesan frames consecutivos
- **THEN** no se crea ni destruye memoria RKNN entre frames y las asignaciones del camino RKNN no aumentan

#### Scenario: Cierre ordenado

- **WHEN** el proceso termina o recibe una señal
- **THEN** libera la memoria RKNN una sola vez y no deja recursos del runtime abiertos
