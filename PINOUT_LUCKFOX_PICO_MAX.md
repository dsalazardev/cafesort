# Pinout — Luckfox Pico Pro/Max

Transcripción del pinout oficial **AR4236-AR4237-Luckfox-Pico-Pro-Max-Pinout** (header de 40 pines).

- **Orientación:** USB-C arriba, como en la imagen.
- **Columna izquierda:** pines 1–20, de arriba hacia abajo.
- **Columna derecha:** pines 40–21, de arriba hacia abajo.
- **Pin 1** queda arriba a la izquierda; **pin 40** arriba a la derecha; **pin 20** abajo a la izquierda; **pin 21** abajo a la derecha.
- Las etiquetas `_d`, `_u` y `_z` son las del fabricante (dirección/pull/estado del pad).

## Header completo

| Fila | Pin izq. | GPIO izq. | Funciones alternas izq. | Pin der. | GPIO der. | Funciones alternas der. |
|---:|---:|---|---|---:|---|---|
| 1 | 1 | `GPIO1_B2_d` | `UART2_TX_M1` | 40 | `V/BUS` | Alimentación |
| 2 | 2 | `GPIO1_B3_u` | `UART2_RX_M1` | 39 | `VSYS` | Alimentación |
| 3 | 3 | `GND` | — | 38 | `GND` | — |
| 4 | 4 | `GPIO1_C7_d` | `UART4_CTS_M1`, `PWM11_IR_M1` | 37 | `3V3_EN` | Control de sistema |
| 5 | 5 | `GPIO1_C6_d` | `UART4_RTS_M1`, `PWM10_M1` | 36 | `3V3(OUT)` | Alimentación 3,3 V |
| 6 | 6 | `GPIO1_C5_d` | `UART4_TX_M1`, `PWM9_M1` | 35 | `NC` | No conectado |
| 7 | 7 | `GPIO1_C4_d` | `UART4_RX_M1`, `PWM8_M1` | 34 | `GPIO3_A7_d` | `UART0_CTS_M1`, `I2C3_SDA_M0` |
| 8 | 8 | `GND` | — | 33 | `GND` | — |
| 9 | 9 | `GPIO1_D2_d` | `I2C3_SDA_M1`, `SPI0_CS1_M0`, `PWM0_M1` | 32 | `GPIO4_C1_z` | `SARADC_IN1` |
| 10 | 10 | `GPIO1_D3_d` | `I2C3_SCL_M1`, `PWM11_IR_M2` | 31 | `GPIO4_C0_z` | `SARADC_IN0` |
| 11 | 11 | `GPIO2_B1_d` | `I2C1_SDA_M1`, `UART0_TX_M1`, `PWM6_M1` | 30 | `RESET` | Control de sistema |
| 12 | 12 | `GPIO1_C0_d` | `SPI0_CS0_M0`, `PWM2_M2` | 29 | `GPIO2_A6_d` | `UART0_RTS_M1`, `I2C3_SCL_M0` |
| 13 | 13 | `GND` | — | 28 | `GND` | — |
| 14 | 14 | `GPIO1_C1_d` | `SPI0_CLK_M0`, `PWM4_M2` | 27 | `GPIO2_A3_d` | — |
| 15 | 15 | `GPIO1_C2_d` | `SPI0_MOSI_M0`, `PWM5_M2` | 26 | `GPIO2_A2_d` | — |
| 16 | 16 | `GPIO1_C3_d` | `SPI0_MISO_M0`, `PWM6_M2` | 25 | `GPIO2_A1_d` | `UART1_RTS_M1`, `I2C4_SCL_M0` |
| 17 | 17 | `GPIO2_B0_d` | `I2C1_SCL_M1`, `UART0_RX_M1`, `PWM5_M1` | 24 | `GPIO2_A0_d` | `UART1_CTS_M1`, `I2C4_SDA_M0` |
| 18 | 18 | `GND` | — | 23 | `GND` | — |
| 19 | 19 | `GPIO1_D0_d` | `UART3_TX_M1`, `PWM3_IR_M2` | 22 | `GPIO2_A5_d` | `UART1_RX_M1` |
| 20 | 20 | `GPIO1_D1_d` | `UART3_RX_M1`, `PWM10_M2` | 21 | `GPIO2_A4_d` | `UART1_TX_M1` |

## LED integrado

| Elemento | GPIO | Nota |
|---|---|---|
| LED de la placa | `GPIO3_C6_d` | LED superior; en Linux se expone como `/sys/class/leds/work` |

## Asignación CafeSort

Esta tabla no forma parte de la imagen; es la asignación del proyecto sobre el header anterior.

| Función | GPIO | Pin físico | GPIO del header | Nota |
|---|---:|---:|---|---|
| STEP | 66 | 26 | `GPIO2_A2_d` | A4988 STEP |
| DIR | 67 | 27 | `GPIO2_A3_d` | A4988 DIR |
| HX711 DT | 68 | 21 | `GPIO2_A4_d` | Entrada |
| HX711 SCK | 69 | 22 | `GPIO2_A5_d` | Salida |
| IR E18-D80NK | 55 | 4 | `GPIO1_C7_d` | `UART4_CTS_M1` / `PWM11_IR_M1` |
| DHT22 | 52 | 7 | `GPIO1_C4_d` | `UART4_RX_M1` / `PWM8_M1` |
| Servo MG90S | 58 | 9 | `GPIO1_D2_d` | `I2C3_SDA_M1` / `PWM0_M1` |
| Servo SG90 | 59 | 10 | `GPIO1_D3_d` | `I2C3_SCL_M1` / `PWM11_IR_M2` |
| LED verde | 64 | 24 | `GPIO2_A0_d` | `UART1_CTS_M1` / `I2C4_SDA_M0` |
| LED amarillo | 65 | 25 | `GPIO2_A1_d` | `UART1_RTS_M1` / `I2C4_SCL_M0` |
| LED rojo | 70 | 29 | `GPIO2_A6_d` | `UART0_RTS_M1` / `I2C3_SCL_M0` |
| Buzzer | 48 | 12 | `GPIO1_C0_d` | `SPI0_CS0_M0` / `PWM2_M2` |

`A4988 EN` no tiene GPIO: queda puenteado a GND.

## Verificación en placa

- **2026-11-30:** `pinmux-pins` mostró `MUX UNCLAIMED` y `GPIO UNCLAIMED` para 48, 51, 52, 55, 58, 59, 64, 65, 66, 67, 68, 69 y 70; no hay `uart4`, `i2c3` ni `spi0` reclamándolos.
- **2026-11-30:** GPIO65 confirmado con LED en el **pin físico 25** (`GPIO2_A1_d`).
- **Pin 16:** `GPIO1_C3_d` = **GPIO51**, libre; no se usa en CafeSort.
- **Pin 17:** `GPIO2_B0_d` = **GPIO72**, libre; no es el pin 16.
