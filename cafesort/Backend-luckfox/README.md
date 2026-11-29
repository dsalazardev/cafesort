# CafeSort firmware (`Backend-luckfox`)

Firmware C11 de inferencia para Luckfox Pico Max RV1106G3. Este change cubre
FW-00..FW-02: build, carga del runtime RKNN, JPEG, postproceso YOLO26n/NMS y
smoke test de una imagen. No incluye red, servos, motor, HX711, DHT22 ni
telemetria.

## Estado verificado (2026-11-29)

- Build ARM con CMake 4.2.3 + GNU Make 4.4.1 y GCC 8.3.0 uClibc:
  `ELF 32-bit LSB executable, ARM, EABI5`, interprete `/lib/ld-uClibc.so.0`;
  `readelf -d` solo requiere `libc.so.0` (sin `librknnrt.so` ni `libjpeg`).
- Tests host (`ctest`): postproceso, NMS y JPEG validos/corruptos/tamano
  incorrecto, 1/1 suite aprobada.
- Smoke en placa: `exit 0`, 11 detecciones, 0,22 s de pared incluyendo
  arranque, decodificacion, `rknn_init`, inferencia y postproceso. No es una
  medida aislada de FPS ni de latencia de inferencia.
- Equivalencia C vs `tail.onnx` sobre el volcado real: 0 divergencias de
  `argmax`, IoU minimo 0,9999848, delta maximo de score 7,55e-8.
- `rknn_init` acepta el modelo 2.3.2 con el runtime 2.3.2 y devuelve las seis
  cabezas esperadas. Precision y FPS siguen **no medidos**.

Matriz de runtime observada:

| Runtime | Ruta | Tamano | Resultado |
|---|---|---:|---|
| 2.3.2 armhf-uclibc | `/root/project/lib/librknnmrt.so` | 223.304 B | acepta el modelo; smoke OK |
| firmware jul-2024 | `/oem/usr/lib/librknnmrt.so` | 141.048 B | `failed to decode config data` + SIGSEGV |

El runtime 2.3.2 tiene sha256
`5dcaf6201a019b24d99bb05560b79a1a53fdf81451b89e0ada541ccf31cd3e84`; no se
versiona en el repo. El runtime de `/oem` no se debe usar con este modelo.
Como `/oem` aborta el proceso (no devuelve un error limpio), el orden por
defecto no alcanza el plan B: hay que definir
`CAFESORT_RKNN_LIB=/root/project/lib/librknnmrt.so` para forzar 2.3.2.

RV1106 no soporta `rknn_inputs_set`/`rknn_outputs_get` para este caso. El
engine usa zero-copy: `rknn_create_mem` + `rknn_set_io_mem`,
`RKNN_QUERY_NATIVE_NHWC_OUTPUT_ATTR`, de-cuantizacion manual `INT8` con
`scale`/`zp` y reordenamiento NHWC -> NCHW float antes del postproceso.

## Dependencias

- `third_party/rknn_api.h`: RKNN-Toolkit2 v2.3.2, 35.707 B,
  sha256 `c48e11a6f41b451a5fd1e4ad774ea60252d3d94f78bee9b21ea3d21b21deba9a`.
- `third_party/stb_image.h`: commit `6b5799bae8a1fe3792691ef4b72ae26434c3e799`,
  278.442 B, sha256 `dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020`.
- Runtime en placa: `librknnmrt.so` 2.3.2. La busqueda es
  `CAFESORT_RKNN_LIB` -> `/oem/usr/lib` -> `/root/project/lib`.
- Modelo: `assets/luckfox_rv1106/yolo26n-cafe-rv1106.rknn` (no se mueve).

## Build ARM (WSL)

CMake y Make del sistema ya estan instalados. Para el target:

```powershell
wsl -d Ubuntu -u salazar -e bash -lc 'cd "/mnt/c/Users/USUARIO/OneDrive/Escritorio/Automatización Proyecto/cafesort/Backend-luckfox"; rm -rf build-arm; cmake -S . -B build-arm -G "Unix Makefiles" -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-arm-luckfox.cmake -DLUCKFOX_TOOLCHAIN=/home/salazar/luckfox-pico/tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf; cmake --build build-arm -j2'
```

Verificar:

```powershell
wsl -d Ubuntu -u salazar -e bash -lc 'file "/mnt/c/Users/USUARIO/OneDrive/Escritorio/Automatización Proyecto/cafesort/Backend-luckfox/build-arm/cafesort"'
```

Debe decir `ELF 32-bit LSB executable, ARM, EABI5`, interprete
`/lib/ld-uClibc.so.0`. No usar MinGW para el target.

Alternativa sin CMake del sistema (si se necesita): CMake portable 3.31.6 +
Ninja 1.12.1 en `/home/salazar/tools`, con `-G Ninja` y
`-DCMAKE_MAKE_PROGRAM=/home/salazar/tools/ninja/ninja`.

## Build host y tests (PC)

Con CMake de CLion y MinGW (solo host; no target):

```powershell
$cmake = "C:\Program Files\JetBrains\CLion 2026.2\bin\cmake\win\x64\bin\cmake.exe"
$ninja = "C:\Program Files\JetBrains\CLion 2026.2\bin\ninja\win\x64\ninja.exe"
$gcc = "C:\Program Files\JetBrains\CLion 2026.2\bin\mingw\bin\gcc.exe"
& $cmake -S "cafesort\Backend-luckfox" -B "cafesort\Backend-luckfox\build-host" -G Ninja `
  "-DCMAKE_C_COMPILER=$gcc" "-DCMAKE_MAKE_PROGRAM=$ninja"
& $cmake --build "cafesort\Backend-luckfox\build-host"
& "C:\Program Files\JetBrains\CLion 2026.2\bin\cmake\win\x64\bin\ctest.exe" `
  --test-dir "cafesort\Backend-luckfox\build-host" --output-on-failure
```

Los tests usan `tests/fixtures/bean_train_640.jpg` (640x640, train, no metrica
de precision), `wrong_size.jpg` (320x320) y `tail_ref.json` (referencia
sintetica generada con `tail.onnx` en PC). No ejecutan la NPU.

Latencia de decodificacion JPEG medida en PC (MinGW, una muestra):
**4,86 ms** para 640x640 RGB. Es solo una referencia de host; en la placa no
se ha medido. `stb_image` es suficiente para el smoke test, pero no autoriza
afirmar FPS ni latencia del sistema.

Presupuesto estatico del firmware: JPEG 512 KB + RGB 1.228.800 B + dos arreglos
de 8400 anclas (~403 KB) + detecciones (<1 KB) = menos de 2,5 MB; el modelo
pesa 4,14 MB; el total queda por debajo de 10 MB, sin contar asignaciones
internas del runtime RKNN.

## Smoke test (solo en la placa, con aprobacion)

```powershell
ssh luckfox "mkdir -p /root/project/models /root/project/lib /root/project/dump"
scp "cafesort\Backend-luckfox\build-arm\cafesort" luckfox:/root/project/cafesort
scp "cafesort\Backend-luckfox\assets\luckfox_rv1106\yolo26n-cafe-rv1106.rknn" luckfox:/root/project/models/
scp "cafesort\Backend-luckfox\tests\fixtures\bean_train_640.jpg" luckfox:/root/project/frame_640.jpg
scp "librknnmrt.so" luckfox:/root/project/lib/librknnmrt.so
ssh luckfox "chmod +x /root/project/cafesort; cd /root/project; CAFESORT_RKNN_LIB=/root/project/lib/librknnmrt.so ./cafesort smoke --model models/yolo26n-cafe-rv1106.rknn --image frame_640.jpg --dump-dir dump"
```

Para obtener el runtime 2.3.2:
```powershell
curl.exe -L -o librknnmrt.so "https://raw.githubusercontent.com/airockchip/rknn-toolkit2/v2.3.2/rknpu2/runtime/Linux/librknn_api/armhf-uclibc/librknnmrt.so"
Get-FileHash librknnmrt.so -Algorithm SHA256
# esperado: 5dcaf6201a019b24d99bb05560b79a1a53fdf81451b89e0ada541ccf31cd3e84 (223.304 B)
```

Antes de `rknn_init` se revisaron `free -m` (181 MB totales, ~127 MB libres),
`dmesg | grep -i rknpu` (driver v0.8.2) y
`cat /sys/kernel/debug/dma_buf/bufinfo` (un objeto de 12 KB). El smoke no abre
red ni GPIO.

## Volcado (`--dump-dir`)

- `head_cv2.0.bin`, `head_cv3.0.bin`: 25.600 float32 NCHW `[4,80,80]`.
- `head_cv2.1.bin`, `head_cv3.1.bin`: 6.400 float32 NCHW `[4,40,40]`.
- `head_cv2.2.bin`, `head_cv3.2.bin`: 1.600 float32 NCHW `[4,20,20]`.
- `decoded.bin`: 8.400 registros de 24 B (`cx,cy,w,h,score` float32 +
  `class_id` int32), sin NMS.
- `dump.json`: runtime, versiones, nombres, dims logicas/nativas, dtype,
  `scale`, `zp` y tamanos.

## Estado

- Build ARM, tests host, smoke en placa y equivalencia C/tail: verificados.
- Carga RKNN con runtime 2.3.2: verificada; el runtime de `/oem` falla.
- Precision/FPS: **no medidos**; un fixture de train no valida precision.
- `model_manifest.json` mantiene `not_hardware_validated: true`.

Alcance del smoke: valida el pipeline (JPEG → NPU → postproceso), no la
exactitud; la equivalencia C/tail valida el postproceso, no el orden de
canales RGB ni el letterbox.
