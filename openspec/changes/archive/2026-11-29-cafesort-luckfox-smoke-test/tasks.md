# Tasks

## 1. Preparación de toolchain y headers (FW-00)

- [x] 1.1 Instalar CMake y Make en WSL solo con aprobación; verificar con `cmake --version` y `make --version`. Hecho el 2026-11-29: CMake 4.2.3 y GNU Make 4.4.1 instalados en WSL como root; build ARM con `Unix Makefiles` verificado.
- [x] 1.2 Descargar `rknn_api.h` v2.3.2 y verificar hash/tamaño con:
  ```powershell
  New-Item -ItemType Directory -Force "cafesort\Backend-luckfox\third_party" | Out-Null
  curl.exe -L -o "cafesort\Backend-luckfox\third_party\rknn_api.h" `
    "https://raw.githubusercontent.com/airockchip/rknn-toolkit2/v2.3.2/rknpu2/runtime/Linux/librknn_api/include/rknn_api.h"
  Get-FileHash "cafesort\Backend-luckfox\third_party\rknn_api.h" -Algorithm SHA256
  (Get-Item "cafesort\Backend-luckfox\third_party\rknn_api.h").Length
  # esperado: c48e11a6f41b451a5fd1e4ad774ea60252d3d94f78bee9b21ea3d21b21deba9a (35.707 B)
  ```
  Verificar que el archivo contiene `rknn_init`, `rknn_run`, `rknn_outputs_get`. Verificar con `Test-Path` que la carpeta y el header existen antes de continuar; la tarea 2.1 ya no crea `third_party/` (usa la existente).
- [x] 1.3 Vendorizar `stb_image.h` fijando el commit `6b5799bae8a1fe3792691ef4b72ae26434c3e799` (resuelto con `https://api.github.com/repos/nothings/stb/commits/master`), tamaño 278.442 B y sha256 `dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020`; crear `third_party/README.md` con URL, commit, sha256, licencia MIT/public domain y origen de `rknn_api.h` (Rockchip, mantener cabecera). Verificar con `Get-FileHash`.
- [x] 1.4 Verificar que el toolchain `arm-rockchip830-linux-uclibcgnueabihf-gcc` existe en `/home/salazar/luckfox-pico/tools/linux/toolchain/...` y que el build no usa MinGW; documentar la ruta y el resultado en el README del firmware.
- [x] 1.5 Copiar `C:\Users\USUARIO\OneDrive\Escritorio\CAFE_DATASET\Fotos\1_20210810_123700_jpg.rf.ggzdQuItGkRl1lIZPRzn.jpg` (640x640, 47,4 KB, sha256 `10d6cd1e722eb3512528016cd4d5495454d9910e168b65133e8ec2b5d6ebcbe5`) a `tests/fixtures/bean_train_640.jpg`; verificar el sha256 con `Get-FileHash` y registrar en `tests/fixtures/README.md` la procedencia (dataset Roboflow `cherrycoffeebeansegmentation`, CC BY 4.0), que es una imagen de *train* y por tanto sirve para el smoke test pero NO como métrica de precisión, y que el dataset tiene 5 clases frente a las 4 del modelo.

## 2. Scaffold C11 y build dual

- [x] 2.1 Reemplazar el stub Hello World de `cafesort/Backend-luckfox/` por `src/npu/`, `src/util/`, `tests/` y `CMakeLists.txt` 3.16, usando el `third_party/` creado en 1.2; verificar que `assets/luckfox_rv1106/` permanece intacto.
- [x] 2.2 Crear `cmake/toolchain-arm-luckfox.cmake` reutilizando el del proyecto legado, con `LUCKFOX_TOOLCHAIN` absoluto y `CMAKE_SYSTEM_NAME Linux`; compilar `main.c` en `build-arm/` y verificar con `file`/`readelf` que el binario es ARM uClibc, no x86/MinGW.
- [x] 2.3 Definir buffers estáticos de JPEG, RGB 640x640, seis salidas RKNN y detecciones; verificar con un test de compilación que el presupuesto estático total es menor a 10 MB y documentar los tamaños.
- [x] 2.4 Configurar build dual: `build-arm/` con toolchain/target `cafesort` y `build-host/` con GCC nativo/`cafesort_tests`; proteger los tests con `if(NOT CMAKE_CROSSCOMPILING)`. Verificar `cmake --build build-arm`, `ctest --test-dir build-host --output-on-failure` y `git -C "cafesort\Backend-luckfox" check-ignore -v build-arm build-host` (debe devolver ambas rutas), sin ejecutar binarios ARM en el PC.

## 3. Decodificación JPEG

- [x] 3.1 Implementar `src/npu/jpeg_decode.c/h` sobre `stbi_load_from_memory` con salida RGB 640x640; probar con el fixture y verificar dimensiones, 3 canales y rango 0..255.
- [x] 3.2 Probar un JPEG corrupto y uno de tamaño distinto de 640x640; verificar que ambos se rechazan con error y no se llama al motor de inferencia.
- [x] 3.3 Medir latencia de decodificación con el fixture; documentar el resultado y si `stb_image` es suficiente para el smoke test.

## 4. Motor RKNN y carga del modelo

- [x] 4.1 Implementar `src/npu/rknn_engine.c/h` con `dlopen`/`dlsym` y orden `CAFESORT_RKNN_LIB` → `/oem/usr/lib` → `/root/project/lib`; verificar que un entorno sin librería devuelve error explícito y que se reporta la ruta usada. Verificado en placa: runtime 2.3.2 reporta ruta/version; en chroot sin runtime devuelve `ningun runtime acepto` y exit 1, tras registrar ambas rutas probadas.
- [x] 4.2 Consultar `rknn_query` de versión de SDK y atributos de las seis salidas; imprimir por tensor `name`, `dims`, `dtype`, `fmt`, `qnt_type`, `scale`, `zp`; verificar que el binario no depende de `librknnrt.so` ni `libjpeg`. Verificado en placa: api 2.3.2/drv 0.8.2, entrada 1x640x640x3 INT8 NHWC, salidas lógicas 1x4x80x80 (x2), 1x4x40x40 (x2), 1x4x20x20 (x2) y nativas NHWC 1x80x80x4/etc; `readelf -d` solo requiere libc.so.0.
- [x] 4.3 [requiere aprobación explícita] Copiar binario, modelo y fixture a `/root/project/` y ejecutar `cafesort smoke`; antes de `rknn_init` ejecutar `free -m`, `dmesg | grep -i rknpu` y `cat /sys/kernel/debug/dma_buf/bufinfo` (con `sudo` si el sistema lo exige, bajo la misma aprobación); verificar que `rknn_init` acepta el modelo o registra el rechazo, y que salen exactamente 6 tensores con shapes `[1,4,80,80]`, `[1,4,80,80]`, `[1,4,40,40]`, `[1,4,40,40]`, `[1,4,20,20]`, `[1,4,20,20]` (sin importar el orden; el mapeo es por `attr.name` en 4.7). Verificado: 181 MB totales/127 MB libres, driver v0.8.2, bufinfo con 1 objeto de 12 KB; `rknn_init` aceptó el modelo con runtime 2.3.2, salieron las 6 shapes y el smoke terminó con exit 0.
- [x] 4.4 Volcar las seis cabezas de-cuantizadas a `.bin` y un `.json` con nombres/shapes; verificar que el volcado se puede leer en PC y que los tamaños coinciden con los shapes. Verificado: `head_*.bin` de 102.400/25.600/6.400 B, `decoded.bin` de 8.400 registros de 24 B y `dump.json`; copiado a PC y leído con numpy, con conteos y tamaños correctos.
- [x] 4.5 [requiere aprobación explícita] Probar el runtime 2.3.2 en `/root/project/lib/librknnmrt.so` (223.304 B, sha256 `5dcaf6201a019b24d99bb05560b79a1a53fdf81451b89e0ada541ccf31cd3e84`) si el runtime del firmware falla; antes de `rknn_init` ejecutar `free -m`, `dmesg | grep -i rknpu` y `cat /sys/kernel/debug/dma_buf/bufinfo` (con `sudo` si el sistema lo exige, bajo la misma aprobación); registrar en la matriz D2 qué runtime aceptó el modelo y cuál fue rechazado. Verificado: 2.3.2 aceptó y completó el smoke; el runtime de `/oem` (141.048 B) falló con `failed to decode config data` + SIGSEGV.
- [x] 4.6 Si (1) y (2) fallan por el driver `/dev/rknpu` v0.8.2, detener el change y registrar la decisión pendiente (actualizar firmware del sistema o reconvertir el modelo); no continuar con postproceso/red. No aplica: el runtime 2.3.2 aceptó el modelo; no se detuvo el change.
- [x] 4.7 Verificar que el orden de las seis salidas se mapea por `attr.name`, nunca por índice, y que el engine convierte a float o de-cuantiza antes de postprocesar. Verificado por revisión de `src/npu/rknn_engine.c`: `map_heads()` busca `cv2.0`...`cv3.2` en `attr.name` y falla si falta o se duplica; `want_float=1` con fallback de de-cuantizacion manual.

## 5. Postproceso YOLO26n y NMS

- [x] 5.1 Implementar `src/npu/yolo26_post.c/h` con `cx=(x+0.5)+0.5*(b0-a0)`, `cy=(y+0.5)+0.5*(b1-a1)`, `w=a0+b0`, `h=a1+b1`, multiplicación por stride 8/16/32 y `sigmoid` de 4 clases; probar el vector sintético y verificar `[12,12,32,48,0.5,0.5,0.5,0.5]`.
- [x] 5.2 Implementar NMS class-agnostic con `CONF=0.25`, `IOU=0.45`, `MAX=32`; probar solapamiento misma clase, distinta clase, confianza baja y más de 32 detecciones.
- [x] 5.3 Crear `tests/test_postprocess.c` y `tests/test_nms.c` ejecutables en `build-host/`; verificar que pasan con `ctest` y que los unit tests no usan Python ni ONNX Runtime; el harness de referencia de 5.4 sí usa ONNX Runtime, solo en PC.
- [x] 5.4 Crear una referencia PC con `yolo26n-rv1106-tail.onnx` y ONNX Runtime (solo test) y comparar C vs tail para vectores sintéticos; usar `1e-4` **solo** en comparaciones float.
- [x] 5.5 Verificar que el postproceso no aplica `sigmoid` dos veces, no usa `softmax`, respeta 80→40→20, descarta `w<=0`/`h<=0` y mapea clases por `labels.txt`.
- [x] 5.6 Prueba de equivalencia con volcado real: `tail.onnx` en PC vs `yolo26_post` en C sobre las mismas seis cabezas; exigir cero divergencias de `argmax` y `IoU >= 0.95`; documentar el delta de score observado. Verificado: 0 divergencias de `argmax` en 8.400 anclas, IoU mínimo 0,9999848, delta máximo de score 7,55e-8.

## 6. Smoke test de una imagen

- [x] 6.1 Implementar `cafesort smoke --model <path> --image <jpg>` que cargue runtime/modelo, decodifique, infiera, postprocese e imprima `clase score x1 y1 x2 y2`; verificar que no abre sockets, GPIO ni servo. Implementado en `src/main.c`; `grep` sobre `src/` no encuentra llamadas a socket/GPIO/servo/PWM (solo el texto de ayuda). La ejecucion real queda en 6.2.
- [x] 6.2 [requiere aprobación explícita] Ejecutar el smoke test en la placa con el fixture 640x640; verificar código 0, detecciones impresas y tiempo medible. Verificado: exit 0, 11 detecciones (todas `verde`, scores 0,5855..0,9091), 0,22 s de pared con `/usr/bin/time`; no es una medida aislada de FPS.
- [x] 6.3 Probar errores de recurso faltante (modelo, imagen, runtime); verificar código distinto de cero y mensaje claro en cada caso. Verificado en placa: modelo e imagen faltantes salen con código 1 y mensaje; runtime ausente en chroot sale con código 1 y `ningun runtime acepto`, tras registrar las rutas probadas.
- [x] 6.4 Documentar en `cafesort/Backend-luckfox/README.md` build dual, comando smoke, requisitos `rknn_api.h`/`librknnmrt` y limitación `not_hardware_validated`; verificar que los comandos documentados existen y son copiables.
- [x] 6.5 Actualizar `AGENTS.md` al cerrar FW-00: corregir las líneas que dicen que `openspec/changes/` está vacío y que `rknn_api.h` no se encontró; verificar con `Select-String` que ya no quedan afirmaciones obsoletas. Hecho: `changes/` refleja el change activo, `rknn_api.h` figura vendorizado, CMake/Make instalados y el estado de inferencia actualizado; sin afirmaciones obsoletas.

## 7. Verificación final del change

- [x] 7.1 Ejecutar `openspec validate "cafesort-luckfox-smoke-test" --strict` en PowerShell 5.1 y verificar salida válida sin warnings.
- [x] 7.2 Verificar que ningún comando documentado referencia rutas inexistentes, paquetes ya instalados o binarios que no existan; usar `Test-Path`/`Get-Command` sin instalar nada.
- [x] 7.3 Revisar que `proposal.md`, `specs/firmware-inference/spec.md`, `design.md` y `tasks.md` mantengan el alcance FW-00..FW-02 y no prometan red, actuadores, precisión ni FPS no medidos.
- [x] 7.4 Ejecutar `git status --porcelain` y verificar que solo aparecen el change `openspec/changes/cafesort-luckfox-smoke-test/`, `.gitignore`, la implementacion dentro de `cafesort/Backend-luckfox/` y `AGENTS.md` actualizado por 6.5; confirmar que no hay cambios en `cafesort/Backend/`, `cafesort/Frontend/`, `openspec/specs/` ni `openspec/config.yaml`. No inicializar un repositorio si no existe.

## Workflow follow-up

- Archivar el change después de la revisión y de que FW-00..FW-02 estén implementados y verificados.
- No iniciar FW-03 (TCP/JPEG remoto) hasta que el smoke test de NPU y el postproceso C11 estén aprobados.
