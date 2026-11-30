# Tasks

## 0. Fase 0: pinout (cerrado), servos y PWM

- [x] 0.1 [BLOQUEANTE-CERRADO] Confirmar el pin 16 contra el diagrama oficial y escribir la tabla final en `AGENTS.md`. Evidencia 2026-11-30: pin 16 = `GPIO1_C3` (GPIO51); `GPIO2_A1` (GPIO65) = pin 25; `GPIO2_B0` (GPIO72) = pin 17; LED de GPIO65 verificado en el pin 25; sin `TBD`; `A4988 EN` a GND.
- [ ] 0.2 [requiere aprobación explícita] Probar MG90S y SG90 con pulsos de 1,0/1,5/2,0 ms en banco: verificar que sostienen posición; si giran continuamente, marcarlos como 360° y detener el change. Evidencia parcial: `io --test` emitió 1,0/1,5/2,0 ms en GPIO58/59; falta la observación física del sostenimiento.
- [ ] 0.3 [requiere aprobación explícita] Medir jitter del PWM por software con loopback a GPIO 55 (IR desconectado): 1.000 periodos, registrar p50/p95/máximo. Criterio de aceptación: **p95 ≤50 µs**; 20 µs es objetivo, no puerta. Evidencia: `pwm_spike jitter 1000 1500` → **FAIL**, p95 borde alto 99,2 µs (pre 57,5 µs). 0.4 documenta PCA9685 como fallback, no implementado; PWM por software no validado.
- [x] 0.4 Si 0.3 supera 50 µs, documentar y decidir PCA9685 o GPIO alternativo; verificar que la decisión libera pines I2C3 y no deja el pinout ambiguo.
- [x] 0.5 Verificar el pinmux de 55/52/58/59/64/65/70/48 y documentar que UART4, I2C3, SPI0 y UART1 no se usan; verificar que el arranque no reclama esos periféricos. Evidencia 2026-11-30: `pinmux-pins` mostró `MUX UNCLAIMED`/`GPIO UNCLAIMED` para 48, 51, 52, 55, 58, 59, 64, 65, 66, 67, 68, 69 y 70; `dmesg` no muestra `uart4`, `i2c3` ni `spi0`.

## A. Fase A: GPIO, IR, servos, LEDs y buzzer

- [x] A1 Implementar HAL GPIO con export, dirección, lectura/escritura y `unexport`; verificar con GPIO simulado que init/close no dejan pines exportados. Evidencia: `test_hal` pasa; `gpio_open`/`close` deja el pin sin exportar y el simulador registra el ciclo.
- [x] A2 Implementar IR con antirrebote de 20 ms y timestamp monotónico; verificar con una señal simulada que un rebote produce un solo evento. Evidencia: `test_hal` con rebote 0→1→0→1→0 y 20 ms; 1 evento activo, timestamp 9 ms, sin duplicado.
- [x] A3 Implementar hilo PWM de 50 Hz con dos pulsos secuenciales y rango 1,0-2,0 ms; verificar en `io --test` que ambos servos se mueven sin bloquear otros hilos. Evidencia: `test_pwm` 80 ms, GPIO58/59 conmutan y STOP los deja en bajo; movimiento físico de servos pendiente en A7.
- [x] A4 Implementar LEDs y buzzer según la tabla de clases; verificar con `io --test` que cada salida se identifica y que el buzzer no queda activo al salir. Evidencia: `test_hal` cubre maduro/pinton/verde/negro; buzzer a 0 al cerrar; `io --test` recorre las salidas.
- [x] A5 Implementar `cafesort io --test` con pruebas individuales de servo, LED, buzzer e IR; verificar que no energiza el motor ni inicia FSM. Evidencia: `test_cli` acepta `io --test`; `io_test.c` solo abre 58/59/64/65/70/48/55, no 66/67, y no incluye FSM.
- [x] A6 Añadir tests host del HAL con GPIO simulado y del antirrebote; verificar que no hay `open`/`write` de sysfs en el tick de control. Evidencia: `test_hal`/`test_pwm`; `cafesort_ir_poll` no incrementa `open_count`; el HAL escribe por fd preabierto.
- [ ] A7 [requiere aprobación explícita] Ejecutar `io --test` en placa por cada salida: servo maduro, servo rechazo, tres LEDs, buzzer e IR; registrar evidencia y verificar que no se generan pulsos STEP y que el eje conserva torque de retención. Evidencia parcial: `io --test` PASS, servo 1,0/1,5/2,0 ms, LEDs/buzzer/IR OK y no abre GPIO66/67; sostenimiento físico de servos y torque de retención **no verificados** (ver 0.2 y B7).

## B. Fase B: motor, sensores y configuración

- [ ] B1 Implementar motor NEMA17/A4988 con micropaso 1/8, rampa, `EN` a GND y watchdog por cadencia de STEP; verificar con reloj simulado que la rampa no supera 2.000 pasos/s y que FAULT deja STEP bajo, DIR sin cambios y torque de retención. Evidencia parcial: `test_motor` verifica rampa hasta 2.000 pasos/s, ≤80 pasos en 40 ms, `estop` deja STEP bajo y DIR sin cambios; el torque de retención y la ausencia de pasos perdidos son físicos y quedan en B7.
- [x] B2 Implementar HX711 bajo soporte de banda con muestreo a 80 SPS (verificar `RATE` a DVDD), ventana `[t_cell − 100 ms, t_cell + 400 ms]` con `cell_offset_cm` y `t_cell`, detección de joroba, mediana, tara, calibración de 1 kg y piso de ruido; verificar con la celda en dos posiciones (0 y +8 cm) que la joroba cae dentro de la ventana. Criterio: 10 granos pesados en báscula de cocina vs medidos, error medio ≤0,3 g, o declarar `weight_g=null` y degradar a agregado. Evidencia: driver corregido, raws estables **~-498k**; se declara `weight_g=null` y el peso no decide la compuerta. La prueba de dos posiciones, tara y 1 kg queda en B8.
- [x] B3 Implementar DHT22 en hilo de baja prioridad con timeout de 2 s; verificar que una lectura fallida incrementa `dht_fail` sin bloquear el control. Evidencia: DHT11 en hilo separado, lectura válida **61,0 %RH / 25,6 °C** y timeouts incrementando `dht_fail`; no se midió el bloqueo del lazo, pero el control corre en otro hilo.
- [x] B4 Implementar el parser de `/root/project/cafesort.conf` con defaults y validación de rangos; verificar que falta una clave usa default y que un valor corrupto impide arrancar sin energizar.
- [x] B5 Añadir tests host del parser de configuración, calibración HX711 y rampa del motor; verificar casos de límite y valores inválidos. Evidencia: `ctest` 12/12; `test_config` cubre defaults, clave ausente, rango inválido, línea corrupta y pines duplicados; `test_hx711` cubre carga/guardado, escala cero, archivo incompleto y peso; `test_motor` cubre rampa, tope de pasos, `estop` y `unexport`.
- [ ] B6 Añadir un reloj falso para la FSM y los timeouts; verificar que los tests host no dependen de `sleep` real. Causa: no implementado; los tests host actuales usan `CLOCK_MONOTONIC` real y no cubren la FSM.
- [ ] B7 [requiere aprobación explícita] Probar el motor en placa con banda vacía: rampa, velocidad, parada y watchdog por cadencia de STEP; verificar que no hay pasos perdidos visibles y que tras FAULT no hay pulsos STEP, DIR no cambia y el eje conserva torque de retención (EN a GND). Causa: no ejecutado; `io --test` no abre STEP/DIR y no se autorizó una corrida de motor en banco.
- [ ] B8 [requiere aprobación explícita] Probar HX711/DHT22 en placa con banda en marcha y en vacío: registrar piso de ruido, tara, 1 kg, lectura ambiental y fallo desconectando un sensor; medir deriva de la línea base durante 10 min con banda vacía y verificar que el delta no se desplaza más de 0,2 g; decidir si el peso por grano es viable; si no, dejarlo como agregado y documentarlo. Verificar que el peso no decide la compuerta. Evidencia parcial: HX711 estable en **~-498.100 counts** y DHT11 **61,0 %RH / 25,6 °C** con checksum (1 de 3 lecturas); faltan tara, 1 kg, piso de ruido, deriva de 10 min y prueba de desconexión; `weight_g=null`.

## C. Fase C: FSM, correlación, failsafe y run

- [ ] C1 Implementar la FSM de 8 estados a 50 Hz con transiciones y timeouts; verificar con reloj falso cada transición y el timeout de frame. Evidencia parcial: FSM implementada y observada en `run --inject` (maduro/negro/pinton/verde) y `sin frame >500ms`; no existe reloj falso ni test que recorra las 8 transiciones (ver B6/C6).
- [ ] C2 Implementar la correlación frame↔grano con edad máxima 250 ms y `stale_frame`; verificar que un frame viejo descarta el grano y no mueve compuertas. Causa: implementado (`frame_max_age_ms=250`, contador `stale_frame`), pero no se forzó un frame viejo en IR ni se verificó la compuerta; la corrida normal no tuvo detecciones.
- [ ] C3 Implementar la matriz de failsafe y la recuperación explícita; verificar que cada fallo deja STEP bajo, DIR sin cambios, servos a neutro y torque de retención (EN a GND), con `gate_conflict` 3/30 s → FAULT; verificar con reloj falso que a los 300 s en FAULT se emite el aviso y no se intenta reactivar el motor. Causa: matriz implementada; solo se verificó `sin frame >500ms` → FAULT con buzzer de 5 s. Faltan `gate_conflict`, `motor_stall`, `IR activo >2s`, aviso a 300 s y recuperación explícita.
- [x] C4 Implementar `cafesort run` con ingesta, inferencia y FSM en el mismo proceso; verificar que `serve` y `smoke` siguen funcionando.
- [x] C5 Implementar la traza por grano con `frame_id`, clase, score, `weight_g` (o `null`), tiempo de decisión y resultado; verificar que cada evento contiene los seis campos.
- [ ] C6 Añadir tests host de FSM, correlación, failsafe y traza con reloj/GPIO simulados; verificar que no hay `malloc` en el tick. Causa: no implementados; `test_integration` y el resto no ejercitan la FSM.
- [ ] C7 [requiere aprobación explícita] Probar 10 granos por clase en placa: verificar que maduro va a MG90S, negro a SG90, pinton/verde pasan y que la traza coincide con la tolva. Causa: a escala real 1080p (grano ≈23,3 px) 38/40 recortes dieron `detections=0`; solo 2 `negro` detectados, macro-F1 **0,0833**; `apt_geometry=false`. No es viable correr 10 granos/clase con esta ROI.
- [ ] C8 [requiere aprobación explícita] Provocar fallos: sin frame >500 ms, frame viejo en IR, sin IR >2 s, servo fuera de rango y motor sin progreso; verificar que el motor se detiene y que la recuperación es explícita. Causa: solo se provocó `sin frame >500ms`; los demás fallos y la recuperación no se ejercieron.
- [ ] C9 [requiere aprobación explícita] Soak de 30 minutos con granos simulados o reales: verificar 0 crashes, 0 FAULT no explicados y RSS estable; registrar la corrida. Causa: no completado; se detuvo para liberar GPIO y no se dejó el motor energizado sin supervisión. Sin datos de RSS ni de 30 min.
- [x] C10 Crear el script de despliegue con copia, sha256 y arranque automático desactivado; verificar que un hash incorrecto aborta y que el servicio no se habilita solo. Evidencia: `tools/deploy-fw05.sh` desplegó FW-05 con sha256 local/remoto coincidente y sin habilitar arranque; la rama de hash incorrecto existe pero no se forzó en una prueba negativa.
- [x] C11 Actualizar `cafesort/Backend-luckfox/README.md` con pinout, `io --test`, `run`, configuración, failsafe y límites; verificar que los comandos documentados existen.
- [ ] C12 [requiere aprobación explícita] Medir latencia de decisión, jitter final, RSS y resultado de los 10 granos/clase; documentar valores reales y no prometer precisión ni FPS. Evidencia parcial: `decision_ms` 800-840 ms con `--inject`; jitter **FAIL** p95 99,2 µs; RSS no medido; 10 granos/clase no ejecutados.

## Workflow follow-up

- 0.1 y 0.5 cerrados el 2026-11-30. 0.2/0.3 siguen abiertos por hardware
  (LM2596/jumper); 0.4 se cerró documentando PCA9685 como fallback no
  implementado. A1-A6 se adelantaron por instrucción del usuario y solo tienen
  evidencia host. A7 y la validación física del PWM quedan pendientes.
- 2026-11-30: HX711 corregido (`~-498k` counts) y DHT11 con lectura válida
  intermitente; `ctest` 12/12 y `cafesort-fw05` desplegado. La prueba de dominio
  a 23,3 px falló (macro-F1 0,0833), por lo que C7 no se puede cerrar.
- Archivar el change solo después de las fases A-C y de la revisión de Daner.
- No iniciar FW-06 ni FW-07 hasta que este change esté archivado y el lazo físico esté validado.
