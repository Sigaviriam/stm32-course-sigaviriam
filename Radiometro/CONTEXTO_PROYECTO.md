# Contexto del proyecto: Radiómetro UV / IR térmico (para continuar con Claude Code)

> **Para Claude Code:** este archivo resume todo el trabajo hecho hasta ahora (hecho en Linux)
> para continuar desde Windows. Léelo completo antes de proponer cambios. Responde siempre en
> **español**. El usuario es estudiante de Ingeniería Física en Medellín (Colombia).
> Rama de git: **`radiometro`** del repositorio `Sigaviriam/stm32-course-sigaviriam`.

---

## 1. Objetivo y cursos

Radiómetro de dos bandas sobre una **Nucleo-F411RE** (STM32F411RE, 100 MHz desde HSI, HAL):

- **Banda UV:** sensor GY-ML8511 → acondicionamiento analógico → clasificador de 4 niveles en
  hardware (LM339 + compuertas 74HC) con LEDs, y lectura del nivel por el micro.
- **Banda IR térmica:** MLX90614 (módulo GY-906) por I2C → temperaturas, radiación neta y
  detector de nubes.

Cubre tres cursos:

| Curso | Qué aporta el proyecto |
|---|---|
| Instrumentación Electrónica | Acondicionamiento del UV, filtro RC, comparadores con histéresis, caracterización del MLX (calibración, emisividad, campo de visión) |
| Instrumentación Virtual (LabVIEW) | Panel de monitoreo/registro por serial (VISA) y control de un actuador desde LabVIEW — **pendiente** |
| Electrónica Digital | Clasificador combinacional (LM339 + 74HC), actuador controlado por sensor (servos), monitoreo remoto (ESP32 → ThingSpeak) — **ESP32 pendiente** |

---

## 2. Reglas de seguridad (no romper nunca)

1. **Nunca conectar el pin Vin del Nucleo.** La placa se alimenta solo por USB.
2. A **5 V** van únicamente: servos, ESP32 y LM339. **Todo lo demás a 3,3 V.**
3. **Nunca meter 5 V a un pin del micro.** Por eso las salidas del LM339 (colector abierto) tienen
   pull-ups de 10 kΩ **a 3,3 V**, no a 5 V.
4. **El MLX90614 nunca debe apuntar al sol** (campo de visión ≈ 90°; en diciembre al mediodía en
   Medellín el sol está a ~29° del cenit, dentro del cono si apunta recto al cielo).
5. Si los servos hacen reiniciar el micro: condensador 100–470 µF entre 5V y GND cerca de ellos,
   o fuente externa de 5 V / 2 A con **GND común** (nunca por Vin).
6. Antes de cargar firmware o mover cables, preguntar al usuario; él hace las conexiones físicas.

---

## 3. Hardware montado y verificado

### 3.1 Etapa UV (acondicionamiento) — VERIFICADA

```
ML8511 OUT ──► MCP6002 amp A (no inversor + resta) ──► pin 1 = V_acond = 3·V_UV − 2·V_off
                                                         │
                                                         ├──► nodo S (para el clasificador, baja impedancia)
                                                         │
                                                         └──► 14,7 kΩ ──┬──► nodo ADC ──► A0 (PA0)
                                                                        └── 1 µF ── GND
Trimmer V_off 5 kΩ entre 3V3 y GND (montado directo, sin resistencias extra)
   cursor ──► MCP6002 pin 5 (amp B seguidor), pines 6 y 7 unidos → pin 7 ≈ 1,43 V = V_off
```

- **Ojo con el trimmer:** su cursor es la **pata de la esquina marcada "1"**, NO la del medio.
  Método para identificarlo: entre las dos patas *extremo* la resistencia es fija (5 kΩ) al girar;
  la pata que da resistencia variable con las otras es el cursor.
- Con el sensor tapado (oscuridad) el nodo ADC marca ≈ 147–206 mV.
- El filtro RC hace que A0 vaya ~15 ms atrasado respecto a S.
- Con la linterna UV a 2–3 cm la señal satura en 3,3 V (nivel Extremo).

### 3.2 Escalera de umbrales — VERIFICADA

```
3V3 ─ 10k ─┬─ U3 (2,47 V) ─ 10k ─┬─ U2 (1,65 V) ─ 10k ─┬─ U1 (0,82 V) ─ 10k ─ GND
           ▼                     ▼                     ▼
      LM339 pin 8 (−)       LM339 pin 6 (−)       LM339 pin 4 (−)
```

### 3.3 Comparadores LM339 con histéresis — VERIFICADO

- LM339 alimentado a **5 V** (pin 3) y GND (pin 12).
- Salidas con pull-up de **10 kΩ a 3,3 V**:
  - **C1 = pin 2** (comparador con + en pin 5, − en pin 4 = U1)
  - **C2 = pin 1** (+ en pin 7, − en pin 6 = U2)
  - **C3 = pin 14** (+ en pin 9, − en pin 8 = U3)
- **Histéresis:** desde el nodo S (MCP6002 pin 1, *antes* del filtro RC), una resistencia de
  **10 kΩ independiente** a cada entrada + (pines 5, 7, 9), y una **R_h = 470 kΩ** de cada salida a
  su propia entrada +. Histéresis medida ≈ **55–60 mV**.
- Umbrales efectivos medidos (en mV del nodo ADC), usados por la autoprueba del firmware:
  - Al subir: U_SUBE = {838, 1685, 2528}
  - Al bajar: U_BAJA = {784, 1626, 2465}

### 3.4 Lógica de codificación (74HC14 / 74HC08 / 74HC32) y LEDs — VERIFICADA

- **Y1 = C2** (directo del LM339 pin 1).
- **Y0 = Mod + C3** (salida del 74HC32, pin 3), donde Mod = C1 · /C2 (Moderado).
- Códigos: **00 Bajo, 01 Moderado, 10 Alto, 11 Extremo**. Cada nivel enciende su LED.

### 3.5 Micro: lectura del nivel — VERIFICADA (0 discrepancias)

| Señal | Pin | Conector |
|---|---|---|
| Y1 | **PC12** | CN7-3 |
| Y0 | **PC11** | CN7-2 |

Se leen por **EXTI en ambos flancos** (EXTI15_10_IRQHandler). Cada 500 ms el firmware compara el
nivel del hardware con el que se deduce del voltaje en A0 (autoprueba).

### 3.6 MLX90614 (GY-906)

- I2C1: **PB8 = SCL (D15)**, **PB9 = SDA (D14)**, dirección 0x5A, alimentado a **3,3 V**.
- Registros: 0x06 = TAMB, 0x07 = TOBJ; T[K] = raw × 0,02. EEPROM 0x04 (comando 0x24) = emisividad.
- Funcionó con `prueba_sensores`. Las funciones nuevas (q_neta, nubes, comando `m`) **compilan
  pero aún no se han probado en la placa**.

### 3.7 Servos (TIM1, 50 Hz, PSC 99, ARR 19999, pulso 500–2400 µs = 0–180°, MOE activado)

| Servo | Pin | Función |
|---|---|---|
| Obturador | **PA8 = D7** (TIM1_CH1) | Varilla con un disco que tapa lentamente el sensor UV |
| Aguja | **PA9 = D8** (TIM1_CH2) | Servo acostado, aguja sobre una escala de 180° con 4 sectores |
| (libre) | PA10 = D2 (TIM1_CH3) | Tercer servo opcional |

Alimentación: rojo a 5V, café/negro a GND. Un servo sin carga funcionó con el 5V del Nucleo.
**Los servos con el firmware nuevo aún no se han probado.**

### 3.8 Otros pines

| Pin | Uso |
|---|---|
| PA2 / PA3 | USART2 por el ST-LINK (115200 8N1) |
| PA5 | LD2 (parpadea cada 250 ms = "micro vivo") |
| PH1 | LED externo "blinky" (parpadea cada 250 ms). El reloj es HSI, así que PH0/PH1 son GPIO |
| PC10, PD2 | Reservados para la máquina de estados |
| PB7 | Libre (en `prueba_clasificador` se usa como generador PWM de prueba) |

> En el mapa de pines antiguo del usuario aparece PF0/PF1 para el oscilador: en el F411 son **PH0/PH1**.

---

## 4. Proyectos de firmware (carpeta `Radiometro/`)

Cada `prueba_*` es un proyecto CMake independiente (copiado de una plantilla), con su propio
`Core/Src/main.c`. Los comandos seriales están documentados al inicio de cada `main.c`.

| Proyecto | Estado | Qué hace |
|---|---|---|
| `prueba_sensores` | Probado ✔ | Lee UV (A0) e IR (MLX) cada 500 ms |
| `prueba_servos` | Probado ✔ (bug de PH1 corregido después, sin probar) | Mueve 3 servos por comandos seriales |
| `prueba_clasificador` | Probado ✔ | Diagnóstico del clasificador: generador PWM en PB7 (`v <mV>`, `b` barrido, `r`), detección de entradas flotantes, lectura VDDA con VREFINT, registro de transiciones (histéresis) |
| `prueba_nivel_uv` | **Última versión compilada, NO cargada** | Firmware principal (ver abajo) |

### 4.1 `prueba_nivel_uv` (firmware principal)

- **Nivel UV:** Y1/Y0 por EXTI; imprime `>> CAMBIO` en cada cambio (espera ESTABLE_MS = 3 ms
  porque Y1 y Y0 no cambian exactamente a la vez). Cada 500 ms: línea con nivel, mV en A0,
  ángulos de servos y resultado de la autoprueba (MARGEN 30 mV; "DISCREPANCIA" tras 2 fallas seguidas).
- **IR:** línea con TAMB, TOBJ, dT, **q_neta = σ(TOBJ⁴ − TAMB⁴)** en W/m² (ε = 1 porque el MLX
  trae emisividad 1,0 de fábrica y entrega temperatura de radiancia) y estado del cielo.
- **Detector de nubes** (MLX al cielo): dT = TOBJ − TAMB.
  dT < −25 °C → Despejado; −25…−15 → Parcial; > −15 → Nublado; histéresis 2 °C. Límites
  ajustables con `d` y `u` (calibrar con datos reales; en Medellín el cielo despejado puede verse menos frío).
- **Al arrancar** lee e imprime la emisividad guardada en la EEPROM del MLX (debería ser 1,000).
- **Obturador:** barrido lento abierto (0°) → cerrado (90°) a 2 °/s con pausas de 2 s en cada
  extremo. Arranca **detenido**. Cada `>> CAMBIO` reporta el ángulo del obturador → curva nivel vs. obstrucción.
- **Aguja:** ángulo = 22,5 + 45·nivel (Bajo 22,5°, Moderado 67,5°, Alto 112,5°, Extremo 157,5°),
  velocidad limitada a 60 °/s; `i` la invierte (180 − ángulo).
- **UART RX por interrupción** (prioridad NVIC 6). Comandos (terminar con Enter):

| Comando | Acción |
|---|---|
| `b` | Inicia / detiene el barrido del obturador |
| `p <g>` | Lleva el obturador a g grados (detiene el barrido) |
| `o <g>` / `c <g>` | Ángulo "abierto" / "cerrado" del obturador |
| `v <g/s>` | Velocidad del obturador |
| `i` | Invierte la aguja |
| `m` | Medición IR promediada: 20 lecturas en 5 s → media, desviación estándar e incertidumbre de la media de TAMB y TOBJ, y q_neta |
| `d <C>` / `u <C>` | Límites despejado / nublado del detector de nubes |
| `?` | Muestra la configuración |

- Detalle técnico: no se enlaza `libm` (daba errores de enlace); la raíz cuadrada usa la
  instrucción `vsqrt.f32` de la FPU en la función `raiz()`.

---

## 5. Compilar, cargar y leer el serial

### En Linux (como se hizo hasta ahora)
```
export PATH=$(echo ~/.local/share/stm32cube/bundles/ninja/*/bin):$PATH
cmake --preset Debug && cmake --build build/Debug
~/.local/share/stm32cube/bundles/programmer/2.24.0+st.1/bin/STM32_Programmer_CLI -c port=SWD -w build/Debug/<proyecto>.elf -v -rst
stty -F /dev/ttyACM0 115200 raw -echo cs8 -cstopb -parenb   # repetir tras cada reconexión, si no sale basura
timeout 10 cat /dev/ttyACM0
```

### En Windows (por configurar)
- Necesita: `arm-none-eabi-gcc`, CMake, Ninja (vienen con STM32CubeIDE / extensión STM32 de VS Code
  o STM32CubeCLT) y **STM32CubeProgrammer** (`STM32_Programmer_CLI.exe`).
- El `CMakeLists.txt` de cada proyecto toma la ruta del paquete STM32Cube F4 de `CMSIS_ROOT`:
  ```
  cmake --preset Debug -DCMSIS_ROOT=C:/ruta/a/STM32Cube_FW_F4_V1.28.0
  cmake --build build/Debug
  STM32_Programmer_CLI -c port=SWD -w build/Debug/prueba_nivel_uv.elf -v -rst
  ```
  (o definir la variable de entorno `CMSIS_ROOT`). El paquete se baja con STM32CubeMX o de st.com.
- El serial aparece como **COMx** (Administrador de dispositivos → "STMicroelectronics STLink
  Virtual COM Port"). En PowerShell se puede leer con un script de `System.IO.Ports.SerialPort`
  o con PuTTY / el monitor serial de VS Code. **Solo un programa puede abrir el COM a la vez.**
- Si sale "No debug probe detected": el USB está desconectado; pedir al usuario que lo conecte.

---

## 6. Lecciones / trucos de diagnóstico aprendidos

- **Entradas analógicas flotantes** heredan el valor del canal anterior del ADC: se hace una
  conversión "falsa" de VREFINT antes de cada canal. VDDA real = 3300 · VREFINT_CAL / lectura
  (VREFINT_CAL en 0x1FFF7A2A).
- **Entradas digitales flotantes:** se detectan alternando pull-up y pull-down; si la lectura sigue
  al pull, no hay cable.
- La histéresis no aparecía porque faltaba montar R_h; el nodo S debe tomarse del pin 1 del
  MCP6002 (baja impedancia), no después del RC.
- PC10 se descartó para Y1 (no respondía), se movió a PC12.
- Errores pasados: confundir el trimmer de V_off con el potenciómetro de prueba; confundir el cursor
  del trimmer (es la pata "1" de la esquina).

---

## 7. Pendiente (en orden sugerido)

1. **Cargar `prueba_nivel_uv`** y verificar: emisividad del MLX al arrancar, línea IR con q_neta y
   cielo, comando `m`, servos.
2. **Calibrar el obturador:** con `p 0`, `p 30`, `p 60`… el usuario dice en qué ángulo el disco
   queda fuera y en cuál tapa del todo el sensor → fijar con `o` y `c`, luego `b` para el barrido.
   Fuente UV: linterna fija o **luz del sol** (el disco solo bloquea la radiación directa; la difusa
   del cielo sigue llegando, así que el nivel quizá no baje hasta Bajo — disco grande y muy cerca).
   Verificar sentido de la aguja (`i`) y hacer escala de cartón con 4 sectores de 45°.
3. **Pruebas del MLX (curso de Instrumentación)**, todas usando el comando `m`:
   - Calibración con agua (hielo, ambiente, ~40 °C, ~60 °C, vasos > 10 cm, MLX a ~3 cm, termómetro
     de referencia) → recta de calibración, error, incertidumbre combinada (tipo A + tipo B).
   - Emisividad: lata de aluminio con agua caliente y tira de cinta aislante negra (ε ≈ 0,95);
     ε_metal ≈ (T_metal⁴ − T_amb⁴)/(T_cinta⁴ − T_amb⁴) en kelvin.
   - Campo de visión: objeto caliente de diámetro D a 2, 5, 10, 20, 40 cm; donde la lectura cae a
     la mitad, FOV ≈ 2·atan(D/2d); comparar con 90° del datasheet.
   - Detector de nubes al aire libre (temprano, tarde o de noche, o inclinado ~40° al norte;
     nada de vidrio/plástico delante) → ajustar `d` y `u`.
4. **LabVIEW** (en Windows, porque NI-VISA no soporta el Ubuntu 26.04 / kernel 7.0 del equipo):
   - Cambiar el firmware para que emita una **línea CSV fija** además (o en lugar) del texto, p. ej.
     `D,t_ms,mV_A0,nivel,TAMB,TOBJ,q_neta,cielo,ang_obt,ang_aguja`.
   - VI con VISA Configure Serial Port (115200) / VISA Read (terminación `\n`) / VISA Write
     (mismos comandos del firmware); Spreadsheet String to Array para separar.
   - Panel: 4 LEDs + gauge de nivel UV, gráfica de V_acond, gráfica TAMB/TOBJ, q_neta, cielo,
     slider del obturador, botones de barrido, registro a archivo, alarmas.
   - Requisito del curso: **actuador controlado desde LabVIEW** → p. ej. lazo de control por
     software que mueve el obturador para mantener el UV en Moderado; gráfica XY V_acond vs. ángulo;
     panel de calibración del IR con Linear Fit.
   - Arquitectura: máquina de estados o productor–consumidor + estructura de eventos.
5. **ESP32 → ThingSpeak** (monitoreo remoto, Electrónica Digital). ESP32 a 5 V; la comunicación
   con el Nucleo debe ser a 3,3 V.
6. Umbrales por PWM-DAC (idea opcional), tercer servo en PA10 (idea: barrido térmico con el MLX).
7. Actualizar el mapa de pines del usuario: PC11 = Y0, PC12 = Y1, PC10 + PD2 = máquina de estados,
   PH1 = blinky, PA8/PA9 = servos, PB8/PB9 = MLX.

---

## 8. Cómo trabajar con el usuario

- Explicaciones en español, claras y paso a paso para las conexiones (qué cable, de qué pin a qué
  fila de la protoboard). El usuario mide con multímetro y reporta valores.
- El usuario dio permiso para compilar, cargar y leer el serial; aun así confirmar antes de cargar
  si cambió el montaje.
- Mantener el **blinky** (LD2 + PH1 cada 250 ms) en todo firmware nuevo: así sabe que el micro está vivo.
- No hacer commit/push sin que el usuario lo pida.
