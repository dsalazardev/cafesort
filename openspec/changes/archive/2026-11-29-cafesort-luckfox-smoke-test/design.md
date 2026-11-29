# Design

## Context

Ver `proposal.md` para la motivación. El estado real que condiciona el diseño:

- `cafesort/Backend-luckfox/` es un stub CMake 4.3 + Hello World compilado con MinGW; no hay código de inferencia.
- El código probado de motor/HX711 vive en `C:\Users\USUARIO\Documents\LuckfoxCoffee\c` y no se toca en este change.
- La placa tiene `/dev/rknpu`, `/oem/usr/lib/librknnmrt.so` (141 KB) y **no** `librknnrt.so`.
- `rknn_api.h` no existía en Windows, WSL, SDK ni placa; se vendorizó en
  `third_party/rknn_api.h` durante FW-00 y dejó de ser bloqueante.
- WSL tiene el toolchain `arm-rockchip830-linux-uclibcgnueabihf` pero no `cmake`/`make`.
- La placa no tiene `libjpeg`/`turbojpeg` ni PWM hardware expuesto; este change no usa PWM.
- El modelo es `yolo26n-cafe-rv1106.rknn`, 4 clases, entrada 640x640 RGB uint8, 6 cabezas crudas, `not_hardware_validated: true`.
- El `tail.onnx` ya fue inspeccionado: 19 nodos, salida `[1,8,8400]`, sin NMS. La fórmula exacta se documenta abajo.

## Goals / Non-Goals

**Goals:**

- Compilar un binario C11 ARM uClibc para RV1106 con CMake y toolchain, sin MinGW.
- Cargar `librknnmrt.so` en runtime y verificar si acepta el `.rknn` 2.3.2.
- Decodificar JPEG 640x640 RGB sin `libjpeg`.
- Reproducir en C11 el postproceso de las 6 cabezas y el NMS class-agnostic.
- Probar el vector sintético y comparar contra `tail.onnx` en PC.
- Dejar un smoke test de una imagen, sin red ni actuadores.

**Non-Goals:**

- Recepción TCP del PC, telemetría HTTP, servos, motor, HX711, DHT22, IR, LEDs, buzzer.
- Precisión en banda real, dataset, reentrenamiento o matriz de confusión (FW-07).
- Cambios en `Backend/`, `Frontend/`, `openspec/specs/` principales o en la placa.
- Habilitar PWM hardware o cambiar el device tree.

## Decisions

### D1. C11 + CMake 3.16 + toolchain ARM uClibc

Se reemplaza el stub por `project(cafesort C)`, C11, `-Wall -Wextra -O2`, `-D_POSIX_C_SOURCE=200809L`, `Threads::Threads m rt`. Se reutiliza `cmake/toolchain-arm-luckfox.cmake` del proyecto legado, con `LUCKFOX_TOOLCHAIN` absoluto.

- **Alternativa descartada:** seguir usando MinGW/CLion Windows. Genera un `.exe` x86, no un binario ARM uClibc, y no puede ejecutarse en la Luckfox.
- **Alternativa descartada:** compilar con un GCC ARM glibc genérico. La placa usa uClibc; el binario no cargaría.

### D2. Header estático `rknn_api.h` + runtime dinámico `dlopen`

`rknn_engine.c` incluirá `rknn_api.h` de RKNN-Toolkit2 v2.3.2
(`rknpu2/runtime/Linux/librknn_api/include/`; 35.707 B, sha256
`c48e11a6f41b451a5fd1e4ad774ea60252d3d94f78bee9b21ea3d21b21deba9a`) y
resolverá el runtime con `dlopen`/`dlsym` en orden:

1. `CAFESORT_RKNN_LIB` si está definida.
2. `/oem/usr/lib/librknnmrt.so`.
3. `/root/project/lib/librknnmrt.so`.

Gana la primera librería que abra y acepte el modelo; el firmware reporta ruta
y versión. Enlaza `${CMAKE_DL_LIBS}`.

**Matriz de FW-01:**

| Orden | Runtime | Ruta | Tamaño | Criterio |
|---|---|---|---:|---|
| 1 | firmware actual | `/oem/usr/lib/librknnmrt.so` | 141.048 B | `rknn_init` OK → seguir |
| 2 | 2.3.2 armhf-uclibc | `/root/project/lib/librknnmrt.so` | 223.304 B | probar si (1) falla |
| 3 | reconversión | RKNN-Toolkit2 compatible con el runtime que sí cargue | — | último recurso |

**Resultado en placa (2026-11-29):** el runtime (1) de `/oem` aborta con
`failed to decode config data` y SIGSEGV al llamar `rknn_init`; el runtime (2)
2.3.2 acepta el modelo, reporta `api_version=2.3.2` y `drv_version=0.8.2`, y el
smoke termina con código 0. Se usa (2). Como (1) aborta con SIGSEGV en vez de
devolver error, el orden por defecto no alcanza (2): el smoke define
`CAFESORT_RKNN_LIB=/root/project/lib/librknnmrt.so`. El binario no enlaza
`librknnrt.so` ni `libjpeg`; solo `libc.so.0`.

**Fork explícito:** si (1) y (2) fallan por el driver `/dev/rknpu` v0.8.2, se
detiene el change y se decide entre actualizar el firmware del sistema o
reconvertir el modelo. No se escribe red ni actuadores antes de resolverlo.

- **Por qué:** evita exigir `librknnmrt.so` en el sysroot de enlace y permite
  diagnosticar si el runtime de julio 2024 acepta el modelo 2.3.2.
- **Alternativa descartada:** enlace directo `-lrknnmrt`; requiere copiar la
  librería al sysroot y puede fallar por versión/ruta.
- **Alternativa descartada:** `rknn-toolkit-lite2`/Python en la placa; no está
  instalado y el lazo principal debe ser C11.
- **Consecuencia:** el header sigue siendo obligatorio en compilación; sin él
  no hay FW-01. La diferencia 141.048 B vs 223.304 B es evidencia de un plan B
  descargable, no una hipótesis.

### D3. JPEG con `stb_image.h` vendorizado

Se añade `third_party/stb_image.h` con `STBI_NO_STDIO` y `STBI_ONLY_JPEG`; se usa `stbi_load_from_memory` para decodificar el buffer JPEG a RGB 640x640.

- **Por qué:** la placa no tiene `libjpeg`/`turbojpeg`; `stb_image` es header-only, portable y suficiente para el smoke test.
- **Alternativa descartada:** cross-compilar `libjpeg-turbo`; más rápido, pero requiere fuente, CMake y sysroot ARM que hoy no están.
- **Alternativa descartada:** decodificar JPEG en el PC y enviar RGB crudo; 640x640x3 a 30 fps satura Ethernet 100M y aumenta el acoplamiento.
- **Trade-off:** `stb_image` usa CPU y una asignación por frame; se medirá latencia y se reutilizará buffer si hace falta.

### D4. Postproceso en C11 puro, sin ONNX Runtime

El `tail.onnx` se usa solo como referencia de PC. En la placa, `yolo26_post.c` implementa la misma matemática:

```text
Para cada escala s en {80x80 stride 8, 40x40 stride 16, 20x20 stride 32}:
  ancla i con Gx=x+0.5, Gy=y+0.5
  a0=box[0][i], a1=box[1][i], b0=box[2][i], b1=box[3][i]
  cx = Gx + 0.5*(b0-a0)
  cy = Gy + 0.5*(b1-a1)
  w  = a0+b0
  h  = a1+b1
  X=cx*stride, Y=cy*stride, W=w*stride, H=h*stride
  score_c = sigmoid(cls[c][i]), c=0..3
  salida = [X,Y,W,H,score0..score3]  # [1,8,8400]
```

Orden de anclas: 80x80 (0..6399), 40x40 (6400..7999), 20x20 (8000..8399). Es `xywh` en píxeles, no `xyxy`; se convierte a `xyxy` para NMS. El vector de prueba es `a0=1,a1=2,b0=3,b1=4` en el ancla 0 de 80x80, que produce `[12,12,32,48,0.5,0.5,0.5,0.5]`.

- **Alternativa descartada:** ejecutar `tail.onnx` con ONNX Runtime en la placa; no está instalado, pesa y añade CPU.
- **Alternativa descartada:** usar un decoder YOLOv8 genérico; YOLO26n tiene 4 canales de caja sin DFL y una fórmula distinta; produciría cajas incorrectas.
- **Contrato de dtype (RV1106):** `rknn_inputs_set`/`rknn_outputs_get` no
  están soportados en esta plataforma; el engine usa zero-copy con
  `rknn_create_mem` + `rknn_set_io_mem` y
  `RKNN_QUERY_NATIVE_NHWC_OUTPUT_ATTR`. Las seis salidas nativas son `INT8`
  NHWC `[1,H,W,4]`; el engine las de-cuantiza con `scale`/`zp` y las reordena
  a NCHW float antes de `yolo26_post`. No se usa `want_float=1` en la placa.
  El volcado de 4.4 confirma los tamaños y la equivalencia de 5.6.
- **Doble `sigmoid`:** si el conversor INT8 plegó la `sigmoid` en el grafo, las
  clases pueden quedar entre 0.45 y 0.75 y una segunda `sigmoid` las aplasta.
  Se detecta con la prueba de equivalencia; el firmware no aplica `sigmoid`
  sobre int8 sin de-cuantizar ni sobre una salida que ya la incluya.
- **Consecuencia:** si el runtime devuelve los tensores en otro orden/dtype, el
  engine debe mapearlos por `attr.name` (nunca por índice) y convertirlos a
  float; se valida en FW-01.

### D5. NMS class-agnostic

`yolo26_post.c` filtra `score >= 0.25`, ordena por score descendente y suprime cajas con IoU > 0.45; máximo 32. La clase es `argmax` de las 4 puntuaciones sigmoidales. Se usa NMS class-agnostic porque las clases son independientes y una misma caja puede activar varias.

- **Alternativa descartada:** NMS por clase; puede dejar cajas duplicadas de distintas clases sobre el mismo grano.
- **Trade-off:** dos granos muy solapados podrían suprimirse; se ajustará el IoU con datos reales. Los umbrales son configurables y no forman parte del `.rknn`.

### D6. Estructura y pruebas

- `src/npu/rknn_engine.c/h`: `dlopen`, `rknn_init/run`, zero-copy de entrada y salida, query de versiones/attrs.
- `src/npu/jpeg_decode.c/h`: wrapper de `stb_image`.
- `src/npu/yolo26_post.c/h`: fórmula + NMS.
- `src/util/`: buffers estáticos, logging, tiempo.
- `tests/test_postprocess.c`, `tests/test_nms.c`: PC, comparación con `tail.onnx` y casos límite.
- `CMakeLists.txt` con build dual:
  - `build-arm/`: toolchain `arm-rockchip830-linux-uclibcgnueabihf`, target `cafesort`.
  - `build-host/`: GCC MinGW de CLion en Windows (no corre desde WSL: `ctest` da `Not Run`), target `cafesort_tests` y CTest; guardar con
    `if(NOT CMAKE_CROSSCOMPILING)`.
  - Sin el guard, `ctest` produce binarios ARM que no corren en el PC; el build
    host es obligatorio para los tests de postproceso/NMS.
- El firmware final no incluye código de test ni el tail ONNX.

### D7. Smoke test de una imagen

Modo `cafesort smoke --model <path> --image <jpg> [--dump-dir <dir>]`: carga runtime/modelo, decodifica, infiere, postprocesa, imprime `clase score x1 y1 x2 y2` y sale 0/1. Con `--dump-dir` escribe las seis cabezas, `decoded.bin` y `dump.json`. No abre sockets ni GPIO.

- **Alternativa descartada:** integrar primero TCP/servos; imposible validar la NPU y el postproceso de forma aislada.

## Risks / Trade-offs

- **`rknn_api.h` ausente** -> Bloqueante P0; la primera tarea es obtenerlo del repo oficial 2.3.2. Sin él no se compila.
- **Runtime 2024 vs modelo 2.3.2** -> Resuelto: (1) falla con SIGSEGV; (2) 2.3.2 acepta el modelo. Se usa (2); no se requiere reconversión.
- **`librknnmrt.so` no expone versión** -> Consultar `rknn_query` de SDK versión; documentar el resultado; no asumir compatibilidad.
- **`stb_image` más lento que libjpeg** -> Medir decodificación de 640x640; si no alcanza, evaluar libjpeg-turbo cross o decodificación MPP.
- **Tolerancia float C vs tail ONNX** -> Para comparaciones float usar `1e-4`; para placa INT8 comparar `argmax` y `IoU >= 0.95`, documentando el delta de score; no usar `1e-4` como criterio placa↔PC.
- **Orden/dtype de las 6 salidas** -> Mapear por `attr.name`, nunca por índice; query de attrs; no confiar en el orden visual.
- **NMS class-agnostic suprime granos cercanos** -> Ajustar IoU/conf con datos reales; parámetros configurables.
- **Modelo no validado** -> Este change no promete precisión; solo valida que el pipeline carga y decodifica. La precisión es FW-07.
- **Sin PWM/actuadores** -> Fuera de alcance; no se toca la placa ni se cablea nada.
- **Build CMake ausente** -> Instalar `cmake`/`make` con aprobación; el GCC directo es fallback.

## Migration Plan

1. Obtener `rknn_api.h` 2.3.2 e instalarlo en una ruta del proyecto/SDK.
2. Instalar `cmake`/`make` en WSL; verificar el toolchain.
3. Reemplazar el stub `Backend-luckfox/` por el esqueleto modular; conservar `assets/luckfox_rv1106/`.
4. Vendorizar `stb_image.h`; implementar engine, JPEG y postproceso.
5. Compilar y ejecutar tests de PC; comparar contra `tail.onnx`.
6. Copiar el binario/modelo/imagen a la placa solo con autorización; ejecutar smoke test.
7. Rollback: el stub y el código legado permanecen fuera de este change; si falla, se restaura el `CMakeLists`/`main.c` anterior y no se toca la placa.

## Open Questions

- **Respondido:** el runtime 2.3.2 de `/root/project/lib/librknnmrt.so` acepta el modelo; el de `/oem` no.
- **Respondido:** `stb_image` decodifica 640x640 en 4,86 ms en PC; el smoke completo en placa tarda 0,22 s de pared. No se midió FPS aislado.
- **Respondido:** en RV1106 se usa zero-copy `INT8` NHWC y de-cuantización manual; `want_float=1` no es el camino. El volcado de 4.4 y la equivalencia de 5.6 lo confirman.
