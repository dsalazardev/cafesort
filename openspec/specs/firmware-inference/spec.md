# firmware-inference Specification

## Purpose

Firmware C11 de inferencia en el borde para CafeSort: compila para RV1106, carga el modelo RKNN, decodifica imágenes JPEG y entrega detecciones con NMS antes de integrar red o actuadores.

## Requirements

### Requirement: Compilación ARM uClibc del firmware
El firmware SHALL compilarse en C11 con CMake 3.16 o superior y el toolchain `arm-rockchip830-linux-uclibcgnueabihf` para producir un binario ARM uClibc ejecutable en la Luckfox Pico Max.

#### Scenario: Build cruzado exitoso
- **WHEN** WSL dispone de CMake, Make y el toolchain ARM
- **THEN** la compilación genera un binario `cafesort` para `armv7l` uClibc, sin usar MinGW ni un compilador Windows

#### Scenario: Toolchain ausente
- **WHEN** falta el toolchain o CMake
- **THEN** el build falla con un mensaje que indica la dependencia faltante y no produce un binario Windows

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

### Requirement: Tipo y de-cuantización de las salidas
El firmware SHALL de-cuantizar las salidas `INT8` con `scale`/`zero_point` antes de `sigmoid` (camino verificado en RV1106) y SHALL registrar `dtype`, `fmt`, `qnt_type`, `scale` y `zp` de cada tensor; solicitar `want_float=1` queda permitido solo si el runtime lo soporta y no se usa en esta placa.

#### Scenario: Salidas int8 sin conversión float
- **WHEN** el runtime entrega las cabezas en int8
- **THEN** el firmware las de-cuantiza con `scale`/`zero_point` antes de cualquier `sigmoid` y registra los parámetros usados

#### Scenario: Tipo de salida no soportado
- **WHEN** una salida tiene un dtype no soportado por el decodificador
- **THEN** el firmware falla con un error explícito y no ejecuta la inferencia

#### Scenario: Salida int8 sin de-cuantizar
- **WHEN** una clase llega como int8 sin de-cuantizar
- **THEN** el firmware rechaza el tensor con error de contrato, registra el dtype recibido y no ejecuta el postproceso

### Requirement: Decodificación de frame JPEG 640x640
El firmware SHALL decodificar un JPEG de 640x640 píxeles en RGB de 8 bits (0..255) y SHALL entregarlo al motor de inferencia sin aplicar una normalización externa adicional.

#### Scenario: JPEG válido
- **WHEN** llega un JPEG 640x640 válido
- **THEN** la decodificación produce 640x640x3 bytes RGB y el frame queda disponible para la NPU

#### Scenario: JPEG inválido o tamaño incorrecto
- **WHEN** el JPEG está corrupto o no mide 640x640
- **THEN** el firmware rechaza el frame con un error y no ejecuta inferencia

### Requirement: Postproceso de las seis cabezas YOLO26n
El firmware SHALL convertir las seis cabezas crudas —80x80, 40x40 y 20x20, con canales de caja y clase— en cajas `xywh` en píxeles y puntuaciones sigmoidales de las cuatro clases, preservando el orden de anclas 80→40→20.

#### Scenario: Vector sintético de caja
- **WHEN** el ancla (0,0) de la escala 80 recibe `a0=1`, `a1=2`, `b0=3`, `b1=4`
- **THEN** la caja resultante es `[12, 12, 32, 48]` y las cuatro puntuaciones son `0.5`

#### Scenario: Orden de escalas
- **WHEN** se procesan las seis cabezas
- **THEN** las primeras 6400 anclas corresponden a 80x80 con stride 8, las siguientes 1600 a 40x40 con stride 16 y las últimas 400 a 20x20 con stride 32

#### Scenario: Caja inválida
- **WHEN** una caja decodificada tiene ancho o alto menor o igual a cero, o queda fuera del frame
- **THEN** se descarta antes de NMS

### Requirement: NMS class-agnostic configurable
El firmware SHALL aplicar NMS class-agnostic sobre las detecciones con confianza mayor o igual a `0.25` e IoU mayor a `0.45`, limitando la salida a 32 detecciones; ambos umbrales SHALL ser configurables.

#### Scenario: Cajas solapadas de la misma clase
- **WHEN** dos cajas de la misma clase se solapan con IoU mayor a 0.45
- **THEN** se conserva solo la de mayor puntuación

#### Scenario: Cajas solapadas de clases distintas
- **WHEN** dos cajas de clases distintas se solapan con IoU mayor a 0.45
- **THEN** se conserva solo la de mayor puntuación, porque el NMS es class-agnostic

#### Scenario: Confianza baja
- **WHEN** todas las puntuaciones son menores a 0.25
- **THEN** la salida no contiene detecciones

#### Scenario: Límite de detecciones
- **WHEN** hay más de 32 detecciones válidas
- **THEN** la salida se limita a las 32 de mayor puntuación

### Requirement: Equivalencia numérica de punta a punta
Dado un frame fijo, el firmware SHALL volcar las seis cabezas de-cuantizadas con nombres y shapes; el postproceso C en PC SHALL reproducir la salida de `tail.onnx` sobre ese volcado.

#### Scenario: Comparación float contra tail ONNX
- **WHEN** las cabezas de-cuantizadas son float
- **THEN** las cajas y scores del postproceso C coinciden con el tail dentro de `1e-4` y el `argmax` no diverge

#### Scenario: Comparación placa INT8 contra PC
- **WHEN** las cabezas provienen del runtime INT8 de la placa
- **THEN** se comparan clases por `argmax` y cajas por `IoU >= 0.95`, documentando el delta de score observado; no se usa `1e-4` como criterio placa↔PC

#### Scenario: Divergencia de clase
- **WHEN** el `argmax` de una detección difiere entre C y `tail.onnx`
- **THEN** la prueba falla y se reporta el tensor, ancla y scores implicados

### Requirement: Smoke test de una sola imagen
El firmware SHALL ofrecer un modo de prueba que cargue el modelo, procese una única imagen JPEG y reporte las detecciones o el error, sin iniciar red ni actuadores.

#### Scenario: Prueba exitosa
- **WHEN** se ejecuta el modo smoke test con un modelo y una imagen válidos
- **THEN** termina con código 0 e imprime las detecciones con clase, confianza y caja

#### Scenario: Recurso faltante
- **WHEN** falta el modelo, la imagen o el runtime
- **THEN** termina con código distinto de cero e indica el recurso faltante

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
