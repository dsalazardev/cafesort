# AGENTS.md

CafeSort: clasificador de café en banda con Edge-AI y control mecatrónico.
Topología vigente (Opción B): cámara Logitech USB en el PC -> módulo
`Backend/capture/` (Python/OpenCV) -> JPEG 640x640 por Ethernet ->
`Backend-luckfox/` (C11, RKNN INT8 YOLO26n, sensores y actuadores) ->
telemetría/eventos HTTP -> `Backend/` (FastAPI + SQLite + WebSockets) ->
`Frontend/` (Astro + Tailwind CSS).
`Backend-luckfox/` es el borde; `Backend/` integra captura, ingesta, API y BD;
`Frontend/` es solo la interfaz Astro.
Stack oficial: C11 (firmware), Python 3.15 + FastAPI 0.165 (Backend),
Astro 7.4 + Tailwind 4.3 (Frontend). Context7 es obligatorio antes de
inicializar, instalar o escribir en `Backend/` y `Frontend/`.
No escribir, copiar, borrar ni ejecutar nada en la Luckfox sin autorización
explícita del usuario.

## Workspace & Directory Map

Raíz:
`C:\Users\USUARIO\OneDrive\Escritorio\Automatización Proyecto`

```text
AGENTS.md
cafesort/
  Backend/                       Servicio central + captura PC (reservado; hoy vacío)
                                 Python 3.15 + FastAPI 0.165 + SQLite
    app/                         FastAPI app: API REST, WebSocket, lifespan
    capture/                     Módulo de captura Logitech USB (OpenCV)
    data/                        SQLite runtime; no commitear
    pyproject.toml               Dependencias gestionadas con uv
  Backend-luckfox/               Firmware C11 del borde (Luckfox)
    CMakeLists.txt               Stub actual: cmake 4.3, C11, Hello World
    main.c                       Stub; no es el firmware real
    cmake-build-debug/           Build MinGW de Windows; NO es ARM
    assets/luckfox_rv1106/
      yolo26n-cafe-rv1106.rknn   Detector principal, 4 clases
      yolo26n-rv1106-tail.onnx   Decode de 6 cabezas; no incluye NMS
      mobilenetv2-cafe-rv1106.rknn  Clasificador opcional de recortes
      labels.txt                 maduro, pinton, verde, negro
      model_manifest.json        Contrato de entrada/salida y hashes
      README_LUCKFOX.md          Advertencias de validación
  Frontend/                      Dashboard Astro (reservado; hoy vacío)
                                 Astro 7.4 + TypeScript strict + Tailwind 4.3
Documentos Docente/              Guías, talleres y esquema APA
openspec/
  config.yaml                    Solo `schema: spec-driven`
  changes/                       Change activo cafesort-luckfox-smoke-test (FW-00..FW-02)
  specs/                         Vacío (solo .gitkeep)
Borrador de Proyecto...pdf       Taller 1 real
Luckfox...md/.pdf                OCR de 213 páginas; no es datasheet oficial
Diseño.skp                       Modelo SketchUp; no auditado
session-...md                    Log mixto de sesiones; evidencia, no código
```

Código firmware probado que debe consolidarse en `Backend-luckfox/`:
`C:\Users\USUARIO\Documents\LuckfoxCoffee\c`
- `src/main.c`, `src/gpio.c`, `src/motor.c`, `src/hx711.c`
- `CMakeLists.txt` 3.16, `cmake/toolchain-arm-luckfox.cmake`
- `coffee` compilado, `deploy.sh`, `README.md`
- Pines: STEP 66, DIR 67, HX711 DT 68, SCK 69
- No incluye loader RKNN.

Fronteras:
- `Backend/capture/` captura y comprime frames; no ejecuta NPU, no controla
  GPIO y no escribe la BD directamente (entrega al servicio de ingesta).
- `Backend-luckfox/` es el único que habla con NPU, GPIO, HX711, DHT22,
  IR, servos, LEDs y buzzer.
- `Backend/` integra captura, ingesta, validación, persistencia y API; no
  controla GPIO ni ejecuta inferencia RKNN.
- `Frontend/` es Astro + TypeScript + Tailwind; no accede a la BD ni a la red
  del borde; solo consume REST/WebSocket del `Backend/`.
- `Backend/` y `Frontend/` están vacíos hoy, pero **están reservados y son
  críticos**; no son directorios sobrantes ni se deben borrar.
- No crear `Backend/capture/` ni un proyecto Astro todavía: esta fase solo
  fija el stack y los contratos; la implementación requiere aprobación.
- `cafesort/` no compila hoy: no tiene `src/` propio ni CMakeLists raíz.
- No usar `Backend-luckfox/cmake-build-debug` para la placa: es MinGW.
- No tratar el OCR de `Luckfox...md` como datasheet; validar pinout/esquema.

## System Topology & Data Flow

```text
[Camara Logitech USB]
        |
        v
[PC: Backend/capture/ (Python/OpenCV)]
        |  TCP 5000: JPEG 640x640 + frame_id + timestamp
        v
[Luckfox: Backend-luckfox/ (C11)]
  - JPEG decode
  - RKNN INT8 yolo26n-cafe-rv1106.rknn
  - 6 cabezas -> tail ONNX/C decode -> NMS
  - IR, HX711, DHT22
  - NEMA 17 + A4988, MG90S, SG90, 3 LEDs, buzzer
        |  HTTP 8000: telemetria/eventos JSON
        v
[PC: Backend/ (FastAPI + WebSockets + SQLite)]
        |  REST + WebSocket
        v
[PC: Frontend/ (Astro + TypeScript + Tailwind)]
```

Roles, lenguajes y límites:

| Carpeta | Rol | Stack | Runtime | Límite |
|---|---|---|---|---|
| `cafesort/Backend/capture/` | Captura Logitech USB y comprime frames | Python 3.15 + OpenCV 5.1 | PC | No infiere, no GPIO, no BD directa |
| `cafesort/Backend-luckfox/` | Borde: inferencia y control | C11 + CMake + ARM uClibc | Luckfox RV1106 | No dashboard, no persistencia |
| `cafesort/Backend/` | Captura, ingesta, validación, BD y API | Python 3.15 + FastAPI 0.165 | PC | No GPIO, no RKNN |
| `cafesort/Frontend/` | Dashboard y supervisión | Astro 7.4 + TS strict + Tailwind 4.3 | Navegador | Solo REST/WS; no BD directa |
| `openspec/` | Especificaciones y cambios | Markdown | CLI | No runtime |

Contrato de comunicación entre nodos:

| Enlace | Protocolo | Puerto | Payload | Dueño |
|---|---|---:|---|---|
| Captura PC -> Luckfox | TCP binario length-prefixed | 5000 | Header + JPEG 640x640 | `Backend/capture/` |
| Luckfox -> FastAPI | HTTP/1.1 POST JSON | 8000 | Evento de clasificación/telemetría | `Backend-luckfox/` |
| FastAPI -> Astro | REST JSON + WebSocket | 8000 | Stats, eventos, estado en vivo | `Backend/` |
| Astro -> navegador | HTTP estático | 4321 dev / 80 prod | HTML/CSS/JS | `Frontend/` |

Red y puertos sugeridos (MVP):
- PC: `192.168.137.1`; Luckfox: `192.168.137.2`; SSH alias `luckfox`.
- `Backend/capture -> Luckfox`: TCP `5000`; cabecera binaria:
  `uint32_be length | uint8 version | uint64_be frame_id | uint64_be ts_ms | JPEG`.
  Alternativa UDP `5001` con fragmentos y reensamblado; no empezar por UDP.
- `Luckfox -> Backend`: HTTP/1.1 `POST http://192.168.137.1:8000/api/v1/events`
  y `POST /api/v1/telemetry`; JSON; fallback TCP `8001` con JSON por línea
  si implementar HTTP en C resulta demasiado costoso.
- `Backend -> Frontend`: REST `http://192.168.137.1:8000/api/v1/*` y
  WebSocket `ws://192.168.137.1:8000/ws`; Astro dev en `http://localhost:4321`
  y build estático en `Frontend/dist/`. Habilitar CORS solo para el origen
  Astro en desarrollo; en producción, servir `dist/` desde FastAPI o un
  servidor estático y mantener el mismo origen.
- BD MVP: SQLite en `cafesort/Backend/data/cafesort.db`; no confundir con
  InfluxDB, que queda para una fase posterior.
- Firewall de Windows: permitir `5000` y `8000` en la red directa; no exponer
  el backend a Internet.

Evento mínimo que envía el firmware al Backend:
```json
{
  "schema_version": 1,
  "event_id": "b7c3f1a2:7",
  "boot_id": "b7c3f1a2",
  "seq": 7,
  "frame_id": 12345,
  "ts_ms": 1796012637356,
  "ts_mono_ns": 1234567890123,
  "class_id": 0,
  "class_name": "maduro",
  "score": 0.92,
  "bbox": [120, 80, 260, 240],
  "weight_g": 1.6,
  "latency_ms": {"decode": 125.4, "infer": 99.4, "post": 27.8, "total": 254.2},
  "decision_ms": 12.0,
  "result": "maduro",
  "gate": "mg90s",
  "belt_state": "running",
  "fault": null,
  "firmware": "fw06-0.1.0",
  "config_hash": "a1b2c3d4"
}
```

`ts_ms` es epoch ms del flanco IR; `ts_mono_ns` y las latencias usan
`CLOCK_MONOTONIC`. `temp_c`/`humidity` van en `/api/v1/telemetry`, no por grano.
El orden se reconstruye por `boot_id`+`seq`, no por `ts_ms`.

API mínima del Backend:
- `GET /api/v1/health`
- `POST /api/v1/events`
- `POST /api/v1/telemetry`
- `GET /api/v1/events?limit=100`
- `GET /api/v1/stats`
- `WS /ws` para el dashboard.

Contrato de captura:
- `Backend/capture/` no infiere; solo captura, recorta/letterbox a 640x640,
  codifica JPEG calidad ~80 y envía. No enviar RGB crudo a 30 fps por
  Ethernet 100M.
- El `frame_id` se conserva en el evento del firmware para correlacionar.
- El servicio `Backend/` no persiste frames por defecto; solo eventos y
  telemetría. Si el dashboard necesita video, `Backend/capture/` puede
  exponer un MJPEG local aparte.

## Build, Deploy & Tooling Commands

### Official stack baseline (verificado 2026-11-29)

| Nodo | Stack | Versión | Herramienta |
|---|---|---|---|
| `Backend-luckfox/` | C11 + CMake + GCC ARM uClibc | C11; GCC del SDK | WSL `arm-rockchip830-linux-uclibcgnueabihf-gcc` |
| `Backend/` | Python | **3.15.2** (última estable; sistema 3.15.1) | `uv` |
| `Backend/` | FastAPI | **0.165.0** | `uv` |
| `Backend/` | Uvicorn | **0.55.0** | `uv` |
| `Backend/` | Pydantic | **2.14.4** | `uv` |
| `Backend/` | sqlite3 | stdlib (sin ORM) | Python |
| `Backend/` | OpenCV | **5.1.0.95** | `uv` |
| `Backend/` | websockets | **17.4** | `uv` |
| `Frontend/` | Astro | **7.4.13** | `pnpm` 12.23.0 |
| `Frontend/` | TypeScript | **7.0.2** (strict) | `pnpm` |
| `Frontend/` | Tailwind CSS | **4.3.5** | `@tailwindcss/vite` 4.3.5 |
| PC | Node.js | **24.18.0** instalado; Astro exige >=22.23.4 | nvm4w |

El backend mínimo usa `sqlite3` de la stdlib, sin ORM. `SQLAlchemy 2.1.9` +
`aiosqlite 0.22.1` quedan como opcionales si el backend crece.

Versiones exactas consultadas en PyPI/npm el **2026-11-29**. Context7 confirmó
los patrones vigentes: FastAPI con `lifespan` y WebSocket; Astro con islas
cliente y Tailwind 4 vía `@tailwindcss/vite`; Tailwind 4 con
`@import "tailwindcss"` y configuración CSS-first. Context7 no publica el
número de release; para pinnear se usan los registros oficiales. Revalidar
con Context7 **antes de inicializar, instalar o escribir** en `Backend/` y
`Frontend/`; no usar sintaxis de versiones anteriores.

Toolchain ARM (WSL Ubuntu, usuario `salazar`):
```text
/home/salazar/luckfox-pico/tools/linux/toolchain/
  arm-rockchip830-linux-uclibcgnueabihf/bin/
  arm-rockchip830-linux-uclibcgnueabihf-gcc
```

Verificar:
```powershell
wsl -d Ubuntu -u salazar -e bash -lc '/home/salazar/luckfox-pico/tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf/bin/arm-rockchip830-linux-uclibcgnueabihf-gcc --version'
```

Estado de herramientas:
- El build **oficial** del firmware es CMake. En WSL ya están **CMake 4.2.3** y
  **GNU Make 4.4.1** (instalados el 2026-11-29 con aprobación); el build ARM
  se verificó con ambos. `cmake --version` y `make --version` responden.
- `rknn_api.h` v2.3.2 está vendorizado en
  `cafesort/Backend-luckfox/third_party/rknn_api.h` (35.707 B, sha256
  `c48e11a6f41b451a5fd1e4ad774ea60252d3d94f78bee9b21ea3d21b21deba9a`).
  El SDK y la placa no traen ese header; el del proyecto es la fuente.
- `librknnrt.so` **no está** en la placa; sí `/oem/usr/lib/librknnmrt.so`
  (141.048 B, jul-2024) y, para este change,
  `/root/project/lib/librknnmrt.so` 2.3.2 (223.304 B, sha256
  `5dcaf6201a019b24d99bb05560b79a1a53fdf81451b89e0ada541ccf31cd3e84`).
- El SDK es un checkout disperso: `/home/salazar/luckfox-pico` solo tiene
  `tools/`; no hay headers RKNN.
- No instalar paquetes ni toolchain sin aprobación del usuario.

Compilar firmware legado `coffee` (ruta verificada, sin CMake):
```powershell
wsl -d Ubuntu -u salazar -e bash -lc 'cd "/mnt/c/Users/USUARIO/Documents/LuckfoxCoffee/c"; TC=/home/salazar/luckfox-pico/tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf; "$TC/bin/arm-rockchip830-linux-uclibcgnueabihf-gcc" -O2 -Wall -Wextra -pthread -I src src/*.c -o coffee -lm -lrt'
```

Si se instala CMake, usar:
```powershell
wsl -d Ubuntu -u salazar -e bash -lc 'cd "/mnt/c/Users/USUARIO/Documents/LuckfoxCoffee/c"; cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-arm-luckfox.cmake -DLUCKFOX_TOOLCHAIN=/home/salazar/luckfox-pico/tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf; cmake --build build'
```

Nunca compilar para la placa con MinGW/CLion Windows, con
`Backend-luckfox/cmake-build-debug` ni con un GCC ARM glibc genérico.
La placa usa uClibc.

Python en Windows:
- `uv`: `C:\Users\USUARIO\AppData\Local\Programs\Python\Python315\Scripts\uv.exe`
  (0.12.9); también hay `uv` 0.13.6 en el venv de `.ppt-master`.
- `py` launcher: `C:\WINDOWS\py.exe`.
- `conda`: `C:\ProgramData\miniconda3\Scripts\conda.exe` y
  `C:\ProgramData\anaconda3\Scripts\conda.exe`; no hay envs de proyecto.
- Python del sistema: `C:\Users\USUARIO\AppData\Local\Programs\Python\Python315\python.exe`
  (3.15.1); no asumir que tenga las dependencias.
- Captura heredada (solo pruebas rápidas; no es el stack oficial):
  `C:\Users\USUARIO\OneDrive\Escritorio\ARCHIVOS\DESARROLLO\COMPUTER_VISION\.venv\Scripts\python.exe`
  (Python 3.14; `cv2`, `numpy`, `PIL`; sin FastAPI).
- Utilidad ONNX/tail (no producción):
  `C:\Users\USUARIO\.ppt-master\venv\Scripts\python.exe`
  (Python 3.11; `onnxruntime`, `websockets`, `numpy`, `PIL`; sin FastAPI).

`Backend/` es el stack oficial de captura + API. Crear su venv **solo cuando
el usuario autorice la implementación**:
```powershell
uv venv "cafesort\Backend\.venv" --python 3.15
uv pip install --python "cafesort\Backend\.venv\Scripts\python.exe" `
  fastapi==0.165.0 "uvicorn[standard]==0.55.0" pydantic==2.14.4 `
  opencv-python==5.1.0.95 websockets==17.4
```
- Captura y API comparten el venv de `Backend/`; no crear un venv separado
  para `Backend/capture/`.
- `pyproject.toml` debe declarar las mismas versiones; `uv sync` reproduce el
  entorno. No usar `latest` sin pinnear.
- Ejecutar: `uv run uvicorn app.main:app --host 0.0.0.0 --port 8000 --reload`.
- No crear `.venv` dentro de `Backend-luckfox/`; ese árbol es solo firmware.

`Frontend/` es Astro 7.4 + TypeScript strict + Tailwind 4.3. Crear el
proyecto **solo cuando el usuario autorice la implementación**:
```powershell
pnpm dlx create-astro@latest "cafesort\Frontend" --template minimal --typescript strict
cd "cafesort\Frontend"
pnpm add tailwindcss@4.3.5 @tailwindcss/vite@4.3.5
pnpm add -D typescript@7.0.2
pnpm dev     # Astro en http://localhost:4321
pnpm build   # salida estática en dist/
```
- Node 24.18.0 instalado; Astro 7.4.13 exige Node >=22.23.4.
- `pnpm` está instalado vía nvm4w; fijar `pnpm@12.23.0` antes de crear el
  frontend: `corepack prepare pnpm@12.23.0 --activate` o
  `npm install -g pnpm@12.23.0`.
- Fijar Astro después del scaffold: `pnpm add astro@7.4.13`.
- Tailwind 4: usar `@tailwindcss/vite` en `astro.config.mjs` y
  `@import "tailwindcss";` en el CSS; no usar el setup PostCSS de Tailwind 3.
- `tsconfig.json`: `extends: "astro/tsconfigs/strict"`, incluir
  `.astro/types.d.ts` y `**/*`, excluir `dist`.
- El dashboard es estático (`output: "static"`); consume la API/WS del
  `Backend/`. No acceder a SQLite ni al puerto 5000.
- No ejecutar `pnpm create astro` ni `pnpm add` en esta fase; solo está
  documentado para cuando se autorice.

OpenSpec en PowerShell 5.1 (sin `&&`, con comillas dobles):
```powershell
Set-Location -LiteralPath "C:\Users\USUARIO\OneDrive\Escritorio\Automatización Proyecto"
openspec list --json
openspec new change "cafesort-model-smoke-test"
openspec status --change "cafesort-model-smoke-test" --json
openspec instructions "proposal" --change "cafesort-model-smoke-test" --json
```
- Si `openspec` no está en PATH: `& "C:\ruta\openspec.cmd" ...`.
- No crear `openspec/changes/` a mano; usar el CLI.
- No editar `openspec/config.yaml` fuera del flujo SDD.
- PowerShell 5.1 no soporta `&&`; usar líneas separadas o `;`.

Despliegue (solo con aprobación explícita del usuario):
```powershell
scp "C:\Users\USUARIO\Documents\LuckfoxCoffee\c\coffee" luckfox:/root/project/coffee
ssh luckfox "chmod +x /root/project/coffee"
```

Modelo (solo con aprobación explícita):
```powershell
ssh luckfox "mkdir -p /root/project/models"
scp "C:\Users\USUARIO\OneDrive\Escritorio\Automatización Proyecto\cafesort\Backend-luckfox\assets\luckfox_rv1106\yolo26n-cafe-rv1106.rknn" luckfox:/root/project/models/
scp "C:\Users\USUARIO\OneDrive\Escritorio\Automatización Proyecto\cafesort\Backend-luckfox\assets\luckfox_rv1106\yolo26n-rv1106-tail.onnx" luckfox:/root/project/models/
scp "C:\Users\USUARIO\OneDrive\Escritorio\Automatización Proyecto\cafesort\Backend-luckfox\assets\luckfox_rv1106\labels.txt" luckfox:/root/project/models/
```

Estado de inferencia (2026-11-29):
- Placa: `/dev/rknpu`, driver v0.8.2. `/oem/usr/lib/librknnmrt.so` (141.048 B)
  **no** acepta el modelo 2.3.2: `failed to decode config data` + SIGSEGV.
- El runtime 2.3.2 en `/root/project/lib/librknnmrt.so` (223.304 B, sha256
  `5dcaf6201a019b24d99bb05560b79a1a53fdf81451b89e0ada541ccf31cd3e84`) sí
  acepta el modelo y completa el smoke. Como `/oem` aborta, hay que definir
  `CAFESORT_RKNN_LIB=/root/project/lib/librknnmrt.so` para forzar 2.3.2.
- RV1106 no soporta `rknn_inputs_set`/`rknn_outputs_get` en este caso; el
  loader C usa zero-copy `rknn_create_mem` + `rknn_set_io_mem` y salidas
  nativas NHWC INT8 de-cuantizadas a float.
- Loader en `cafesort/Backend-luckfox/src/main.c` y
  `src/npu/rknn_engine.c`; el stub Hello World fue eliminado.
- Smoke verificado: 11 detecciones, código 0, 0,22 s de pared. Precision y FPS
  siguen sin medirse; `not_hardware_validated` continúa vigente.
- No hay ONNX Runtime en la placa; el tail ONNX solo se usa como referencia en
  PC.

## Hardware Contract & Pinout

| Función | GPIO | Pin físico | Notas |
|---|---:|---:|---|
| STEP | 66 | 26 | A4988 STEP, 3.3 V |
| DIR | 67 | 27 | A4988 DIR |
| HX711 DT | 68 | 21 | Entrada; celda de barra |
| HX711 SCK | 69 | 22 | Salida |
| IR | 55 | 4 | E18-D80NK 5 V, salida NPN; pull-up 3.3 V o divisor |
| DHT11/22 | 52 | 7 | 3.3 V, pull-up 4.7 kΩ; unidad real DHT11 |
| Servo MG90S | 58 | 9 | 5 V externo, PWM 50 Hz |
| Servo SG90 | 59 | 10 | 5 V externo, PWM 50 Hz; verificar 180° vs 360° |
| LED verde | 64 | 24 | 3.3 V, 220–330 Ω |
| LED amarillo | 65 | 25 | 3.3 V, 220–330 Ω |
| LED rojo | 70 | 29 | 3.3 V, 220–330 Ω |
| Buzzer | 48 | 12 | 5 V, transistor NPN + diodo |

Pinout completo del header de 40 pines, con funciones alternas: [`PINOUT_LUCKFOX_PICO_MAX.md`](PINOUT_LUCKFOX_PICO_MAX.md). Verificado en placa el 2026-11-30: pinmux libre para todos los pines usados; GPIO65 confirmado con LED en el pin físico 25. El pin 16 es `GPIO1_C3` (GPIO51) y no se usa en CafeSort; `GPIO2_B0` (GPIO72) es el pin 17.

A4988:
- `VMOT` 12 V, `VDD` 3.3 V, GND común.
- `RST` y `SLP` a 3.3 V; `EN` a GND; `MS1` y `MS2` a 3.3 V, `MS3` a GND (1/8).
- Capacitor 100 µF entre VMOT/GND.
- Vref ~0.32 V para 0.4 A con R100; verificar motor/Rcs antes de subir.
- NEMA 17 42BYGH34H-23D; confirmar corriente real; disipador.

Alimentación:
- Techman AD-2515 -> 12 V para A4988.
- LM2596 -> 5 V para servos; ajustar a 5.0 V antes de conectar.
- Luckfox con 5 V propio/USB-C; GND común en un solo punto.
- No alimentar servos desde 3.3 V ni desde el pin 5 V de la Luckfox.
- Capacitor 1000 µF en el riel de servos; 100 nF por servo.
- Fusible/parada de emergencia; no dejar el motor energizado sin supervisión.

Cámara:
- Logitech USB en el PC; no MIPI CSI, no USB host en la Luckfox.
- `Backend/capture/` recorta/letterbox a 640x640, codifica JPEG ~80 y envía.
- PC IP 192.168.137.1; Luckfox 192.168.137.2; Ethernet directo.
- BGR de OpenCV -> RGB antes del modelo; letterbox gris 114.
- No ejecutar inferencia en `Backend/capture/`: eso es Opción A, no la vigente.

Clases y actuación (regla objetivo):
- `maduro` -> servo MG90S (tolva especial).
- `negro` -> servo SG90 (tolva de rechazo).
- `pinton` y `verde` -> paso directo (tolva intermedia/default).
- LED verde: maduro/OK; amarillo: pinton/verde; rojo: negro/rechazo.
- Buzzer: rechazo o atasco.
- Con 2 servos hay 3 destinos; no prometer 4 tolvas independientes.

## Edge-AI Model Contract (RV1106)

Archivo:
`cafesort/Backend-luckfox/assets/luckfox_rv1106/yolo26n-cafe-rv1106.rknn`
- 4.142.343 bytes; SHA-256 coincide con `model_manifest.json`.
- Target `rv1106`; RKNN-Toolkit2 2.3.2.
- 4 clases: `maduro`, `pinton`, `verde`, `negro`.
- Entrada: RGB NHWC uint8 0..255, 640x640, letterbox 114.
- **No dividir por 255** en el código; el modelo normaliza internamente.
- Salida: 6 cabezas crudas:
  `[1,4,80,80]`, `[1,4,40,40]`, `[1,4,20,20]` (x2).
- Postproceso: `yolo26n-rv1106-tail.onnx` -> `[1,8,8400]`; luego NMS.
- 8 canales = 4 caja + 4 clase; 8400 = 80² + 40² + 20².
- El tail **no incluye NMS**; implementarlo en C o usar ONNX Runtime.
- No hay ONNX Runtime en la placa; el camino “todo C” exige decode/NMS en C.
- `mobilenetv2-cafe-rv1106.rknn` es opcional; no es detector; no usarlo como principal.

Advertencias:
- `model_manifest.json` dice `not_hardware_validated: true`.
- La calibración usó el split train; no incluye cinta azul/verde real.
- El dataset `CAFE_DATASET` tiene 5 clases; el modelo 4. Confirmar el mapeo
  (`secos`/`sobremaduros` -> `negro`?) antes de confiar en métricas.
- El runtime de la placa (`librknnmrt.so`, jul-2024) puede ser incompatible
  con 2.3.2; probar `rknn_init` antes de escribir el backend completo.
- Un smoke test con una imagen no valida precisión; se requiere un conjunto
  por clase y matriz de confusión.
- El modelo se ejecuta **solo** en `Backend-luckfox/`; `Backend/` y
  `Backend/capture/` no cargan `.rknn`.

## Code Style & Engineering Conventions

C11 embebido (`Backend-luckfox/`):
- `-std=c11 -O2 -Wall -Wextra`; enlazar `-pthread -lm -lrt`.
- Sin C++ en firmware; sin `system()`; sin allocaciones dinámicas en el
  lazo de control; buffers fijos y reutilizados.
- Verificar retornos de `open/read/write/ioctl`; cerrar fds; no dejar GPIO
  exportados; `volatile sig_atomic_t` para flags de señal.
- Tiempo: `clock_nanosleep` absoluto para STEP/PWM; evitar busy-wait;
  documentar jitter y prioridad.
- GPIO: sysfs es solo prototipo; objetivo `libgpiod`/`gpiochip`. No 5 V en
  GPIO 3.3 V; revisar pinmux.
- Motor: rampa de aceleración, enable, topes, watchdog; no sostener stall.
- HX711: canal A, 24 bits, mediana, calibración con 1 kg; validar gramos.
- Visión: decode JPEG, RGB, letterbox 114; no normalizar dos veces; medir
  FPS/latencia; liberar buffers RKNN.
- Memoria: 181 MB visibles; 640x640; un frame a la vez; reutilizar buffers;
  no 4K ni RGB crudo a 30 fps.

Python/Backend (`Backend/`, Python 3.15 + FastAPI 0.165):
- Stack: FastAPI + Uvicorn + Pydantic 2.14 + `sqlite3` stdlib (sin ORM) +
  OpenCV 5.1 + websockets 17.4; gestionado con `uv`.
- `Backend/capture/`: OpenCV, sin inferencia; ejecutar captura bloqueante en
  `asyncio.to_thread`/executor; cola acotada; descartar frames viejos;
  reconectar; no bloquear el event loop; no escribir SQLite directamente.
- `Backend/app/`: inicializa la DB con `sqlite3` stdlib (sin ORM);
  modelos Pydantic; timestamps UTC; idempotencia por `frame_id`; WebSocket
  broadcast; `/health`; CORS solo para `http://localhost:4321` y
  `http://127.0.0.1:4321` en desarrollo.
- `Frontend/` (Astro 7.4 + TypeScript 7.0 strict + Tailwind 4.3):
  `output: "static"`; islas cliente para WebSocket/SSE; `PUBLIC_API_BASE_URL`
  configurable; no acceder a SQLite ni al puerto 5000; no hardcodear IPs.
- Entornos: `Backend/.venv` con Python 3.15; no usar el venv de
  `COMPUTER_VISION` para producción; firmware con el GCC cruzado.
- Context7 es obligatorio antes de inicializar, instalar o escribir en
  `Backend/` y `Frontend/`: `resolve-library-id` y `query-docs` para
  FastAPI/Astro/Tailwind y para cualquier librería nueva; contrastar la
  versión con PyPI/npm y pinnear. No usar APIs obsoletas.
- Tests: unitarios para protocolo/parseo/DB; hardware-in-the-loop para GPIO,
  HX711, servos y NPU; registrar evidencia; no declarar “validado” sin prueba.
- Git: no hay repo; si se inicializa, commits convencionales (`feat:`,
  `fix:`, `docs:`, `test:`); ignorar `.venv/`, `dist/`, builds y secretos.
- Nombres: `cafesort` es el canónico; `coffee`/`luckfox_stepper` son legado.
- Documentación y respuestas al usuario en español; código/APIs en inglés.

### Context7 verification protocol (permanente)

Antes de inicializar un proyecto, instalar dependencias o escribir código en
`Backend/` o `Frontend/`:

1. Llamar `resolve-library-id` para la librería exacta (FastAPI, Astro,
   Tailwind CSS, sqlite3, OpenCV, etc.).
2. Llamar `query-docs` con una consulta acotada a un concepto (p. ej.
   “lifespan + WebSocket”, “Astro client islands”, “Tailwind 4 Vite plugin”).
3. Contrastar la versión devuelta con PyPI/npm; pinnear la versión exacta.
4. Si la documentación muestra una API/patrón más nuevo, usarlo; no copiar
   sintaxis obsoleta de memoria.
5. Registrar en el PR/commit la versión y la referencia consultada.

Context7 no publica números de release de Python/Node; para esos se usan
`python.org`/`endoflife.date` y el registro de npm, y se pinnear igual.
No se considera terminada una tarea de `Backend/`/`Frontend/` sin esta
verificación.

## Hard Guardrails (Safety & Governance)

1. **Luckfox:** prohibido escribir, copiar, borrar o ejecutar comandos sin
   autorización explícita del usuario. Incluso las pruebas de lectura por SSH
   se piden primero.
2. **Compilación:** nunca usar MinGW/Windows para el target; solo WSL con
   `arm-rockchip830-linux-uclibcgnueabihf-gcc` y uClibc. El lazo principal de
   la Luckfox es C11; no Python en la placa para control ni inferencia.
3. **OpenSpec:** no modificar `openspec/` fuera del flujo SDD; no crear
   changes a mano; usar el CLI.
4. **Eléctrico:** 5 V del IR no va directo a GPIO 3.3 V; usar pull-up/divisor.
   Servos con 5 V externo y GND común; no desde la Luckfox.
5. **Potencia:** verificar polaridad y voltaje antes de conectar; LM2596 a
   5.0 V; Techman a 12 V; fusible/parada de emergencia.
6. **Modelo:** no afirmar que clasifica bien si solo cargó;
   `not_hardware_validated` sigue vigente hasta prueba con cámara/banda real.
7. **Secretos:** no copiar `id_luckfox`, claves SSH ni credenciales al repo.
8. **Archivos del usuario:** no borrar `session-...md`, PDFs, `Diseño.skp`,
   `Documentos Docente` ni assets sin permiso.
9. **Pinout:** no cambiar GPIO sin actualizar código, docs y pruebas; el pinout
   canónico es 66/67/68/69.
10. **Fronteras:** no meter captura en el firmware, no meter inferencia en
    `Backend/`, no meter GPIO en `Backend/`, no meter BD en el firmware.
11. **Directorios reservados:** `Backend/` y `Frontend/` están vacíos hoy pero
    son parte de la arquitectura; no borrarlos ni tratarlos como sobrantes.
12. **Alcance:** no implementar dashboard/BD antes del smoke test de inferencia;
    no prometer 4 tolvas con 2 servos.
13. **Context7:** obligatorio antes de inicializar, instalar o escribir en
    `Backend/`/`Frontend/`. Contrastar con PyPI/npm y pinnear versiones; no
    usar sintaxis obsoleta.
14. **Sin scaffolding:** en esta fase no crear proyectos ni archivos dentro de
    `cafesort/`; solo se actualiza `AGENTS.md`. La implementación requiere
    aprobación explícita.
15. **Versiones:** baseline 2026-11-29: Python 3.15.2, FastAPI 0.165.0,
    Uvicorn 0.55.0, Pydantic 2.14.4, sqlite3 stdlib (sin ORM),
    OpenCV 5.1.0.95, websockets 17.4, Astro 7.4.13, TypeScript 7.0.2,
    Tailwind 4.3.5, pnpm 12.23.0. Revalidar antes de instalar.
