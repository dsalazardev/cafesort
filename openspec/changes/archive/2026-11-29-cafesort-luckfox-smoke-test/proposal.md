# Proposal

## Why

El firmware de `cafesort/Backend-luckfox/` es hoy un stub Hello World compilado con MinGW y no puede cargar el modelo `yolo26n-cafe-rv1106.rknn`, decodificar los frames JPEG del PC ni convertir las 6 cabezas crudas de la NPU en detecciones. Sin ese camino mínimo no se puede validar la compatibilidad real entre el modelo RKNN 2.3.2 y `/oem/usr/lib/librknnmrt.so`, ni medir latencia o precisión antes de invertir en red, servos o integración completa.

## What Changes

- Reemplazar el stub de `Backend-luckfox/` por un proyecto C11 modular con CMake 3.16, toolchain ARM uClibc y estructura `src/npu`, `src/util`, `third_party/`, `tests/`.
- Incorporar `rknn_api.h` desde `airockchip/rknn-toolkit2` v2.3.2 (`rknpu2/runtime/Linux/librknn_api/include/`) e instalar `cmake`/`make` en WSL.
- Cargar el runtime RKNN con orden configurable `CAFESORT_RKNN_LIB` → `/oem/usr/lib` → `/root/project/lib`; si el runtime del firmware rechaza el `.rknn`, usar el `librknnmrt.so` 2.3.2 (223.304 B) como fallback y reportar cuál se usó.
- Solicitar las salidas RKNN como float (`want_float=1`) o de-cuantizarlas con `scale`/`zero_point` antes de `sigmoid`; registrar dtype, formato, cuantización y parámetros por tensor.
- Vendorizar `third_party/stb_image.h` con `STBI_NO_STDIO` y `STBI_ONLY_JPEG` para decodificar imágenes JPEG 640x640 RGB sin `libjpeg`/`turbojpeg`.
- Implementar `npu/yolo26_post.c` en C11 puro: decodificación de las 6 cabezas, `sigmoid` de 4 clases y NMS class-agnostic.
- Añadir pruebas de PC `tests/test_postprocess.c` y `tests/test_nms.c` con el vector sintético `[12, 12, 32, 48]` y comparación contra `yolo26n-rv1106-tail.onnx`.
- No incluye todavía recepción TCP, servos, motor, HX711, DHT22, telemetría ni frontend.

## Capabilities

### New Capabilities

- `firmware-inference`: firmware C11 capaz de compilar para RV1106, cargar el modelo YOLO26n mediante `librknnmrt`, decodificar JPEG y transformar sus 6 salidas crudas en detecciones con NMS.

### Modified Capabilities

- Ninguna. No existían capabilities de firmware en `openspec/specs/`.

## Impact

- Código: `cafesort/Backend-luckfox/` (nuevo `CMakeLists.txt`, `src/npu/`, `src/util/`, `third_party/stb_image.h`, `tests/`); se conserva `assets/luckfox_rv1106/` sin mover.
- Dependencias: `rknn_api.h` (P0, ausente), `librknnmrt.so` del firmware y `librknnmrt.so` 2.3.2 opcional (223.304 B), `stb_image.h` (vendorizado), CMake/Make (ausentes en WSL) y un fixture JPEG 640x640 para tests.
- Plataforma: WSL con toolchain `arm-rockchip830-linux-uclibcgnueabihf-gcc`; Luckfox con `/dev/rknpu` y `/oem/usr/lib/librknnmrt.so`.
- Fuera de alcance: red, actuadores, sensores, backend FastAPI, frontend Astro y validación de precisión en banda real.
- Gobernanza: no se escribirá ni ejecutará nada en la Luckfox sin autorización explícita; el change es solo planificación.
