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
  `CAFESORT_RKNN_LIB` -> `/root/project/lib` -> `/oem/usr/lib`.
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

## Ingesta TCP y modo `serve` (FW-03)

El modo continuo escucha en TCP 5000, una conexion a la vez, con este framing
big-endian:

```text
uint32_be length | uint8 version=1 | uint64_be frame_id | uint64_be ts_ms | JPEG
length = 17 + jpeg_len
```

Ejemplo con el fixture de 48.537 B: `length = 48.554` (`0x0000BDAA`) y
`4 + 48.554 = 48.558` bytes en el cable. El maximo es 512 KiB de JPEG, es decir
`length <= 524.305`. Se rechazan versiones distintas de 1 y longitudes fuera de
rango; una conexion con un frame incompleto se cierra a los 2 s desde el inicio
del frame, aunque lleguen bytes sueltos.

```bash
./cafesort serve --model models/yolo26n-cafe-rv1106.rknn --port 5000 \
  [--frames N] [--dump-dir dump] [--json]
```

El receptor y la inferencia son dos hilos con stacks de 64 KiB y 256 KiB. Hay
un frame en vuelo y uno pendiente; si llega otro, se descarta el pendiente mas
viejo y se incrementa `dropped_old`. La memoria RKNN se crea una vez y el lazo
no hace `malloc`; las metricas usan `CLOCK_MONOTONIC` y se emiten por frame en
texto o JSON (`frame_id`, `ts_ms`, detecciones, decode/infer/post/total).

Contadores de frame: `received`, `processed`, `dropped_old`,
`invalid_version`, `invalid_length`, `invalid_jpeg`, `frame_gap`, `in_flight`
(en vuelo o pendiente). Contadores de conexion: `accepted`, `closed` (cliente o
error, sin timeouts), `timeouts`, `active`.

Host verificado: `test_server` cubre 10 frames loopback, dos clientes y goteo
lento; `test_integration` procesa 100 + 1.000 frames con RSS estable;
`test_serve` procesa 100 frames con stub de RKNN (create=1, set=6, run=100,
close=1, malloc=0); `test_close` y `cafesort_tests_asan` verifican 21 ciclos
open/close con runtime falso (mems=21x7, ctx=21x1). El generador esta en
`tools/frame_gen.py`.

### Medición en placa (2026-11-29)

Modelo `yolo26n-cafe-rv1106.rknn`, runtime 2.3.2, `serve --json`, 1.000 frames
enviados a 10 fps durante 100,8 s:

| Métrica | Valor |
|---|---:|
| `received` / `processed` / `dropped_old` | 1.000 / 335 / 665 |
| `frame_gap` / `in_flight` | 0 / 0 |
| `accepted` / `closed` / `timeouts` / `active` | 1 / 1 / 0 / 0 |
| RSS inicial / máximo / final | 5.248 / 6.236 / 5.496 KB |
| RSS final - inicial | +248 KB |

Latencias por frame procesado (335 muestras):

| Etapa | p50 | p95 |
|---|---:|---:|
| decode | 116,4 ms | 116,6 ms |
| inferencia | 99,1 ms | 99,5 ms |
| postproceso | 9,46 ms | 27,1 ms |
| total | 226,6 ms | 244,5 ms |

La placa procesó 335 de 1.000 frames a 10 fps; el resto se descartó por
drop-oldest y `frame_gap=0`. Es una medición de esta corrida, no una promesa de
FPS.

Ráfaga de 200 frames (`--fps 0`, 1,99 s de envío): `received=200`,
`processed=7`, `dropped_old=193`, `frame_gap=0`, `counters_ok=true`. Confirma
que drop-oldest se activa bajo carga y que los IDs no se reinterpretan como
saltos de red.

## Volcado (`--dump-dir`)

- `head_cv2.0.bin`, `head_cv3.0.bin`: 25.600 float32 NCHW `[4,80,80]`.
- `head_cv2.1.bin`, `head_cv3.1.bin`: 6.400 float32 NCHW `[4,40,40]`.
- `head_cv2.2.bin`, `head_cv3.2.bin`: 1.600 float32 NCHW `[4,20,20]`.
- `decoded.bin`: 8.400 registros de 24 B (`cx,cy,w,h,score` float32 +
  `class_id` int32), sin NMS.
- `dump.json`: runtime, versiones, nombres, dims logicas/nativas, dtype,
  `scale`, `zp` y tamanos.

## Estado

- Build ARM, tests host, smoke en placa y equivalencia C/tail de FW-02:
  verificados.
- FW-03 implementado y verificado en host: parser/cola/servidor, 1.100 frames
  con RSS 2.776 -> 3.240 KB y arena JPEG con pico de 1.882.528 B.
- `serve` en placa: 1.000 frames a 10 fps, 335 procesados / 665 descartados;
  repeticion con `rc=0`: 334 / 666. Rafaga de 200: 7 procesados / 193
  descartados, `frame_gap=0`.
- Carga RKNN con runtime 2.3.2: verificada; el runtime de `/oem` falla.
- El `serve` de placa procesa ~3,3 frames/s en esta carga; no se promete FPS ni
  latencia de placa. La tabla p50/p95 esta arriba.
- Cierre en placa: `[INFO] rknn: close mems=7 ctx=1 fds=4`, con resumen
  5/5 `counters_ok=true`; `test_close` y ASan pasan en host.
- Precision: **no medida**; un fixture de train no valida precision.
- `model_manifest.json` mantiene `not_hardware_validated: true`.

Alcance del smoke: valida el pipeline (JPEG → NPU → postproceso), no la
exactitud; la equivalencia C/tail valida el postproceso, no el orden de
canales RGB ni el letterbox.

## FW-05: control físico (2026-11-30)

El binario `cafesort-fw05` añade motor, HX711, DHT, configuración, FSM de 8
estados, failsafe, traza y `run`; conserva `smoke`, `serve` y `io --test`.
FW-04 no se sobrescribe.

### Pinout usado

| Señal | GPIO | Pin | Dirección |
|---|---:|---:|---|
| STEP | 66 | 26 | salida |
| DIR | 67 | 27 | salida |
| HX711 DT | 68 | 21 | entrada |
| HX711 SCK | 69 | 22 | salida |
| IR | 55 | 4 | entrada, activo-bajo |
| DHT11 | 52 | 7 | bidireccional |
| Servo maduro | 58 | 9 | PWM 50 Hz |
| Servo rechazo | 59 | 10 | PWM 50 Hz |
| LED verde | 64 | 24 | salida |
| LED amarillo | 65 | 25 | salida |
| LED rojo | 70 | 29 | salida |
| Buzzer | 48 | 12 | salida |

`EN` del A4988 a GND; MS1/MS2 a 3,3 V y MS3 a GND (1/8). El torque de
retención existe en FAULT y el corte de VMOT es manual. El contrato completo
está en `AGENTS.md`/`PINOUT_LUCKFOX_PICO_MAX.md`.

### Comandos

```bash
./bin/cafesort-fw05 io --test
./bin/cafesort-fw05 run --model models/yolo26n-cafe-rv1106.rknn \
  --config cafesort.conf --trace logs/trace.csv
./bin/cafesort-fw05 run --inject maduro --trace logs/trace-inject.csv
./bin/cafesort-fw05 serve --model models/yolo26n-cafe-rv1106.rknn --port 5000
```

`run --inject` es solo banco: sintetiza IR/detección cada 2 s y marca
`synthetic=1`; no valida clasificación real. `run` normal integra TCP,
inferencia, FSM, motor, servos y sensores en el mismo proceso.

### Configuración

Defaults en `src/core/config.c`; ejemplo en `cafesort.conf.example`. Acepta
`clave=valor`, ignora claves desconocidas, aplica default si falta una clave y
aborta sin energizar si un valor está corrupto o fuera de rango. Claves
canónicas: `step_gpio`, `dir_gpio`, `hx711_dt_gpio`, `hx711_sck_gpio`,
`ir_gpio`, `dht_gpio`, `servo_maduro_gpio`, `servo_rechazo_gpio`,
`led_verde_gpio`, `led_amarillo_gpio`, `led_rojo_gpio`, `buzzer_gpio`.

### Failsafe

- Sin frame >500 ms en RUN: `FAULT`, STEP bajo, DIR sin cambios, servos a
  neutro, LED rojo, buzzer; motor con torque de retención.
- Frame >`frame_max_age_ms` (550 ms) en IR: `stale_frame++`, se descarta el grano, no se mueve
  compuerta.
- IR activo >2 s: FAULT.
- `motor_stall`: sin cambio de STEP durante el watchdog → FAULT.
- `gate_conflict` 3 veces en 30 s → FAULT.
- FAULT no se auto-reinicia; tras `fault_hold_max_s` (300 s) se emite
  `FAULT_HOLD; requiere corte manual de VMOT`. El buzzer suena **5 s** en FAULT,
  se apaga solo y vuelve a sonar 5 s en `FAULT_HOLD`; no queda continuo.
- HX711/DHT caídos solo incrementan contadores; no paran el lazo.

### Evidencia de esta sesión

- Host: `ctest` 12/12; incluye `test_config`, `test_motor` y `test_hx711`.
- `io --test` en placa: PASS; servo MG90S/SG90 1,0/1,5/2,0 ms; LEDs; buzzer;
  IR raw=1 active=0; no abre STEP/DIR.
- Buzzer FAULT verificado: `t=11s value=1`, `t=17s value=0`; pulso de **5 s**,
  no continuo.
- HX711 corregido: `sensors --test` da raws **~-498.100** (el módulo está en
  -498k), mediana válida y `weight_g=null` por falta de calibración. El `-1`
  se descarta como muestra inválida.
- DHT11: lectura válida **61-62 %RH / 25,6-25,7 °C** con checksum; falla
  intermitentemente (1 de 3 lecturas en la última prueba), `dht_fail++`.
- Jitter `pwm_spike jitter 1000 1500`: **FAIL**; p95 borde alto 99,2 µs
  (pre 57,5 µs), límite 50 µs. 0.4 queda documentado como fallback PCA9685/no
  implementado; no se declara PWM validado.
- `run --inject`: 3 trazas por clase; maduro→`maduro`, negro→`rechazo`,
  pinton/verde→`paso`; `decision_ms` 800-840 ms; `weight_g=null`; `synthetic=1`.
- Motor instrumentado: `motor --speed 25/200/1000/2000` con rampa
  2000 pasos/s²; a 2000 el promedio real fue 1665 pasos/s por el tick de
  2 kHz; pulso alto máximo 76 µs. `run` a 0,05 m/s (1000 pasos/s) queda en
  `ARMED` y suma ~1000 pasos/s.
- Failsafe corregido: el bloque `CTRL_FAULT` era inalcanzable tras el timeout
  de frame; ahora apaga el buzzer a los 5 s y emite `FAULT_HOLD` (probado con
  `fault_hold_max_s=10`), manteniendo STEP bajo y los steps congelados.
- Prueba con imagen de granos en pantalla de teléfono: el ROI vivo da
  `detecciones=0`; al recortar/ampliar la pantalla, `smoke` da 2 `pinton`
  0,5287. Confirma que el límite es la escala (~23 px), no el modelo.
- `run` normal: 634 frames recibidos, 197 procesados, 437 drop-oldest; al
  cortar los frames el control entró en `FAULT (sin frame >500ms)`; `serve`
  cerró con `counters_ok=true`; `smoke` siguió dando 11 detecciones.
- ROI 1080p medido: banda 48 cm = 744 px → **15,5 px/cm**, grano 1,5 cm ≈
  **23,3 px**; `bean_px<40` → `apt_geometry=false`.
- Prueba de dominio a escala real 23,3 px: 40 recortes, **38/40 sin
  detección**, macro-F1 **0,0833**; `domain_test=failed`, `apt_performance=false`.
  La prueba a 50 px (macro-F1 0,7118) es solo referencia y **no** se usa para
  declarar apto.
- Limitaciones: **C7 no cerrada**: con 23,3 px el modelo da `detections=0` y no
  se probaron 10 granos/clase. Peso por grano no calibrado
  (HX711 `weight_g=null`); DHT/HX711 requieren calibración/estabilidad. Soak de
  30 min no ejecutado; se detuvo para liberar GPIO.

### Despliegue

`tools/deploy-fw05.sh [luckfox]` copia `build-arm/cafesort` a
`/root/project/bin/cafesort-fw05`, verifica sha256, copia modelo/config solo si
faltan y **no habilita arranque automático**. El binario FW-04 y
`/root/project/bin/cafesort.bak` se conservan.
