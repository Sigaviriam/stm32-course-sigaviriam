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

- **Resistencias del amp A (medidas con multímetro, fuera del circuito):** Rf = **19,14 kΩ**
  (pin 1 ↔ pin 2, nominal 20 kΩ) y Rg = **9,65 kΩ** (pin 2 ↔ pin 7, nominal 10 kΩ).
  Ganancia real **G = 1 + Rf/Rg = 2,983**, así que V_acond = 2,983·V_UV − 1,983·V_off.
- **V_oscuro del ML8511 = 1,005 V** (multímetro en el pin OUT, sensor tapado). Coincide con lo que
  se deduce de A0 = 159,2 mV: (0,1592 + 1,983·1,43)/2,983 = 1,004 V.
- **Con la linterna UV a ~1 cm el pin OUT del GY-ML8511 marca 3,315 V** (multímetro): el propio
  sensor llega a su riel de alimentación. Su rango útil es ≈1,0–3,3 V. Ese valor no sirve como V_max
  para diseñar la etapa: diseñar para 3,3 V exigiría V_off ≈ 4,6 V, que es imposible. En la misma
  prueba, por serial, el clasificador cambió en A0 = 831 / 1685 / 2506 mV al subir, con histéresis
  visible y 0 discrepancias en la autoprueba.
- **Pendiente (opción B, bajar la ganancia para medir todo el día sin saturar):** medir V_max en el
  pin OUT del ML8511 al mediodía solar (11:50–12:00, cielo despejado) y recalcular Rf/Rg y V_off.
- **Ojo con el trimmer:** su cursor es la **pata de la esquina marcada "1"**, NO la del medio.
  Método para identificarlo: entre las dos patas *extremo* la resistencia es fija (5 kΩ) al girar;
  la pata que da resistencia variable con las otras es el cursor.
- Con el sensor tapado (oscuridad) el nodo ADC marca ≈ 147–206 mV.
- El filtro RC hace que A0 vaya ~15 ms atrasado respecto a S.
- Con la linterna UV a 2–3 cm la señal satura en 3,3 V (nivel Extremo).

### 3.2 Escalera de umbrales — REDISEÑADA 16/12/2026 a la curva calibrada (antes 4 × 10 kΩ)

```
3V3 ─ 68k ─┬─ U3 (~1,44 V) ─ 10k ─┬─ U2 (~1,16 V) ─ 10k ─┬─ U1 (~0,89 V) ─ 20k+10k+3,3k (32,3k medido) ─ GND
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
  - Al subir: U_SUBE = {972, 1239, 1503} → IUV 3,45 / 6,82 / 11,53
  - Al bajar: U_BAJA = {920, 1196, 1460} → IUV 2,95 / 6,19 / 10,66
  - Medidos el 16/12/2026 con linterna (`registros/umbrales_escalera_nueva_2026-12-16.csv`,
    4–7 cruces por umbral). Histéresis ≈ 43–52 mV. Con la escalera vieja eran {838, 1685, 2528} /
    {784, 1626, 2465}. **Firmware con estos umbrales cargado el 16/12/2026 (arranca OK, sin discrepancia en oscuro).**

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
| PC10, PD2 | Libres. Estaban reservados para una máquina de estados en hardware (74HC74), pero el 16/12/2026 el usuario decidió **no hacerla** |
| PB7 | Libre (en `prueba_clasificador` se usa como generador PWM de prueba) |
| PA6 (D12) | Buzzer **activo de 5 V** con transistor NPN (TIM3_CH1). Suena 10 s al entrar a "Extremo"; se rearma tras 3 s fuera de Extremo; comando `a` lo activa/desactiva. Conexión: PA6 → 1 kΩ → base; emisor a GND; colector → (−) del buzzer; (+) del buzzer a 5V. **Montado y probado 15/12/2026** (`s 2` sonó; NPN, 1 kΩ en base, sin diodo por ahora — agregar 1N4148/1N4007 en paralelo, cátodo a 5V, en el montaje final). |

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

## 6b. Plan acordado

**Lunes 14/12/2026: UV**
1. Montar y probar los servos: obturador PA8, aguja PA9, 5 V con GND común y condensador de
   100–470 µF. Ajustar `p`, `o`, `c` e `i`, y hacer la escala de 4 sectores.
2. 11:45–12:00: V_max en el pin OUT del GY-ML8511, cada minuto, al sol. `registrar_a0.ps1` corre en
   segundo plano y guarda A0 en `registros/registro_a0_noche_y_mediodia.csv` para cruzarlo.
3. Decidir la etapa (dejarla, cambiar Rf según la tabla de CALIBRACION_UV.md o poner 4,7 kΩ con
   V_off ≈ 2,76 V). Actualizar `ETAPA_G` y `ETAPA_VOFF` y cargar el firmware con `x`, `r`, `z` y `k`.
4. Tarde: cero con `x`, `registrar_uv.ps1` hasta las 17:00 anotando las horas despejadas, y luego
   `calibrar_uv_cams.ps1 -SoloHoras ...` → z y k.
5. Buzzer activo de 5 V en PA6 con transistor: montado y probado el 15/12/2026 con `s 2` (ver 3.8). Disparo automático al entrar a Extremo también probado con linterna (sonó). Desde el VI también probado: con IUV > umbral se encienden ALARMA y "Buzzer sonando", suena "Duracion alarma" (10 s desde el 15/12/2026, antes 5 s) y "Silenciar" lo corta. Ojo: si se desconecta el USB con el VI corriendo, LabVIEW queda con error VISA −1073807360 hasta cerrarlo y reabrirlo.

**Resultado del lunes 14:** V_max = 1,464 V (A0 ≈ 1531 mV) con IUV ≈ 11–13 según CAMS. La etapa no
se cambia. El sensor no es lineal con el IUV (mide UVA): hay que ajustar una curva de potencia, no una
recta. La escalera del LM339 se rediseña con la curva (IUV 3, 6 y 11). Firmware cargado con buzzer,
aguja proporcional (A0 160 mV → 0°, 1531 mV → 180°), obturador abierto 40° / cerrado 90° y bitácora en
flash (probada 20 min con power bank: OK). Registros en `registros/`.

**Martes 15/12/2026: UV todo el día + IR + LabVIEW**
0. 8:00:00 conectar la Nucleo al power bank (sensor afuera, al sol) hasta las 17:10. Después:
   `descargar_bitacora.ps1 -Inicio "2026-12-15 08:00"` y ajuste de la curva contra CAMS.
   El IR se hace después de las 17:10 (usa la misma Nucleo conectada al PC).
   **Real: conectada al power bank el 15/12/2026 a las 8:22** → descargar con
   `descargar_bitacora.ps1 -Inicio "2026-12-15 08:22" -Sesion <la que dure ~7 h>`.
   **Corte de energía ~15:35:** el power bank se desconectó y se reconectó enseguida. Al reiniciar,
   la placa abre una **sesión nueva** (la anterior queda en flash). Son dos descargas: la sesión
   larga con `-Inicio "2026-12-15 08:22"` y la nueva con `-Inicio` = hora exacta de reconexión.
   El usuario tardó **2 minutos** en reconectar: hora de reconexión = 08:22 + (minutos de la
   sesión larga) + 2 min. Usar esa hora como `-Inicio` de la sesión nueva.
   **Fin del registro: ~16:38** (no se llegó a las 17:10). La sesión nueva dura ~1 h.
   **Descargada el 15/12 a las 16:40:** sesión 8 = 444 min, sesión 9 = 61 min (la 10 es la de
   conexión al PC). Contando hacia atrás desde el fin real (16:38) y el hueco de 2 min, la sesión 8
   empezó hacia las **08:11**, no a las 08:22; el mediodía solar de la envolvente de A0 (minuto ~222,
   mediodía solar ≈ 11:57) da ~08:15 ± 5, que lo confirma. Archivos con esas horas:
   `registros/registro_bitacora_2026-12-15_ses8.csv` (08:11–15:35) y `..._ses9.csv` (15:37–16:38).
   Crudo completo: `registros/bitacora_cruda_2026-12-15.csv`. El usuario confirmó usar 08:11.
   **Ajuste contra CAMS (15/12, pares horarios ±5 min en `registros/pares_uv_cams_2026-12-15.csv`):**
   ley `A0 = z + a·IUV^b` con z = 160 mV fijo (cero oscuro), referencia IUV de cielo despejado,
   horas 9–15 (la de 16:00 se descarta: A0 muy variable, desv 179 mV, nubes o sombra):
   **a = 462.6, b = 0.437, R² = 0.984, error típico 0.27 IUV** (n = 7).
   El modelo provisional (a = 513, b = 0.389) daba ~0.56 IUV y se pasaba hasta +0.9 IUV al mediodía.
   Con la referencia "con nubes" de CAMS: a = 471.4, b = 0.455 (error 0.41 IUV).
   Umbrales de A0 con la curva nueva: IUV 3 → 908 mV, IUV 6 → 1172 mV, IUV 11 → 1479 mV
   (con la provisional eran 946, 1191 y 1464 mV).
   **Validación con el 14/12 y ajuste combinado (14 + 15/12, 10 horas, sin las 16:00):**
   - solo 15/12 (462.6 / 0.437): error típico 0.52 IUV, máx. 1.08;
   - provisional (513 / 0.389): 0.61 IUV, máx. 1.03;
   - **combinada: a = 484.5, b = 0.417 → 0.51 IUV, máx. 0.98. Es la recomendada y ya está como
     valor por defecto en el VI (guardado 15/12 16:47).**
   - **Firmware final (15/12, `compilados/prueba_radiometro_final.elf`, CARGADO 15/12 en la noche; arranca bien, A0 ≈ 159 mV
     en interior → IUV 0.0; el MLX no respondía en ese momento):** la calibración
     terminó, así que se quitó la grabación de la bitácora en flash (solo quedan `g` para leer lo viejo y
     `e 1`), el registro `r` y la recta `k`. El IUV ahora usa la curva 160 / 484.5 / 0.417 en el texto
     normal y en `x`. La línea `D,...` de LabVIEW no cambió (el VI sigue igual). CMakeLists enlaza `m`
     (powf).
   - **Barrido del obturador (15/12, cargado y verificado):** a pedido del usuario, `b` lleva el servo a
     180° (20 °/s), pausa 2 s, y baja en sentido horario a 2 °/s hasta `cerrado` (90°), pausa, vuelve a
     180°, y repite. `o <g>` cambia el inicio. El montaje no se tocó: el barrido 180→0 con linterna dio
     tapado 150–180°, parcial 95–145°, tapado 75–85°, libre 35–60°
     (`registros/barrido_obturador_180a0_2026-12-15.csv`).
   - **Barrido 180→0 con detección por ADC (15/12, cargado):** `obt_cerrado` = 0°. Durante el barrido el
     firmware compara A0 con el máximo visto (tapado < 30 %, destapado > 60 % del rango sobre z) e imprime
     `>> OBTURADOR: TAPADO/DESTAPADO en X°`. Prueba con linterna (2 ciclos, 2 °/s): tapa en 95,3° y destapa en
     57,7° al bajar; tapa en 57,8° y destapa en 92,8° al subir → **zona tapada ≈ 58°–95°, centro ≈ 76°**;
     libre de 0° a 55° y de 98° a 180°. Con la linterna tan cerca A0 llegó a 3296 mV (saturado).
   Umbrales de A0 con la combinada: 926 / 1183 / 1477 mV (IUV 3 / 6 / 11). Difieren de la escalera
   actual del LM339 en menos de 20 mV, así que la escalera no se cambia.
   Las 16:00 dan A0 casi en el cero los dos días (243 y 500 mV): sombra sistemática en el sitio de
   medida a esa hora, no un error de la curva.
1. Conectar el MLX, verificar ε = 1,000 y probar `m` y q_neta en la placa.
2. Calibración con agua (hielo, ambiente, ~40 y ~60 °C), recipiente ancho lleno casi hasta el borde,
   5–8 cm de agua, sensor a 2–3 cm y exposiciones cortas por la condensación.
3. LabVIEW: línea CSV fija en el firmware y VI con VISA (ver punto 4 de la lista siguiente).

## 7. Pendiente (en orden sugerido)

> **PUNTO DE PAUSA (16/12/2026)** — cuando el usuario diga "volvamos a lo que estábamos", se retoma
> aquí: Arduino IDE 2.3.11 + paquete esp32 4.0.0 ya instalados (placa "Nologo ESP32C3 Super Mini",
> USB CDC On Boot = Enabled); siguiente paso esta noche: hacer responder el MLX por I2C, calibrarlo
> con agua (y opcionalmente medir el cielo de noche para `d`/`u`), luego código Nucleo (USART6) +
> ESP32‑C3 (ThingSpeak + página en vivo). La escala impresa de la aguja ya está (escala_aguja*.svg, 10×8 cm).
>
> **Escalera del LM339 rediseñada a la curva calibrada (16/12, MONTADA y medida, ver 3.2; se usó 68k/10k/10k/(20k+10k+3,3k)):**
> Con el kit del usuario (sin 33k ni 16k): **recomendada** 3V3 ─ 6.8k ─ U3 ─ (1k + 47Ω) ─ U2 ─
> (470Ω + 470Ω) ─ U1 ─ 3.3k ─ GND → al subir ≈ 920 / 1182 / 1474 mV (IUV 2.94 / 5.99 / 10.95).
> Simple (4 piezas): 20k / 3.3k / 2.2k / 10k → 949 / 1158 / 1472 mV (IUV 3.22 / 5.66 / 10.89).
> Al montarla hay que medir U_SUBE/U_BAJA de nuevo y actualizarlos en el firmware (autoprueba).

> **Calibración del MLX con agua — HECHA (16/12/2026 noche):** 4 puntos (termómetro 9,3 / 26,9 / 44,5 /
> 62,3 °C), comando `m` (n = 20), sensor a 2–3 cm, TAMB ≈ 29,4–30,2 °C. Datos:
> `registros/calibracion_mlx_agua_2026-12-16.csv`. Recta: **T_real = 1,0229·TOBJ − 0,989** (R² = 0,99975,
> s_res = 0,44 °C, u(m) = 0,011, u(b) = 0,46 °C). Error máx. sin corregir 1,0 °C → con la recta 0,5 °C.
> Incertidumbre combinada ≈ 0.53 °C (A: 0,44; B termómetro ±0,5 °C, rectangular → 0,29; resolución 0,03), U(k=2) ≈ 1.1 °C.
> **Recta aplicada en el firmware (16/12, cargado):** `IR_CAL_M`/`IR_CAL_B`; TOBJ calibrada en el texto
> (`TOBJ=… (sensor …)`), en `m` y en la línea `D,...` del VI. q_neta y dT siguen con la TOBJ del sensor
> (temperatura de radiancia). **Recuperación automática del I2C:** si una lectura falla, el firmware hace
> DeInit + liberación del bus (9 pulsos SCL + STOP) + Init, como mucho 1 vez/s → el MLX vuelve solo al
> reconectarlo. Falta: mostrar en la OLED.

> **Canal de ThingSpeak creado (16/12/2026):** "Radiometro UV-IR", Channel ID **3622674**. **Público desde 17/12/2026**
> (a pedido del usuario): https://thingspeak.mathworks.com/channels/3622674 muestra las 8 gráficas sin cuenta.
> La descripción del canal todavía dice "ESP32-C3" (no se cambió; el usuario no lo pidió).
> Campos: 1 IUV, 2 Nivel UV (0-3), 3 A0 (mV), 4 TOBJ (C, calibrada), 5 TAMB (C), 6 q_neta (W/m2),
> 7 Obturador (grados), 8 Alarma (0/1). La Write API Key la pega el usuario en el sketch (no guardarla aquí).

> **ESP32 real = ESP32‑C5 "mini" (no C3), conectado 16/12/2026:** Nucleo **PC6 (CN10‑4) → IO4** (RX del C5),
> GND (CN10‑9) ↔ GND, PC7 (D9) ← IO5 opcional. C5 por su USB‑C (aparece como **COM6**, VID 303A). No usar en el C5:
> TX/IO14, RX/IO12 (UART0), IO2/IO3/IO7 (arranque), vin/3v3. Arduino: placa **"ESP32C5 Dev Module"**
> (`esp32:esp32:esp32c5`, core 4.0.0). Wi‑Fi 2,4 y 5 GHz.
> **Código hecho (16/12/2026):** firmware Nucleo: la línea `D,...` sale SIEMPRE por USART6 (PC6) cada 500 ms
> (por USART2 solo en `t 1`); el MLX se lee una vez por ciclo. **Cargado y verificado (16/12/2026).**
> **Prueba 16/12 noche:** enlace OK (2 líneas/s, 0 malas); Wi‑Fi = hotspot del iPhone (IP 172.20.10.2);
> ThingSpeak recibe cada ~20 s (HTTP 200, entradas 1 y 2 con los 8 campos). Página en vivo **probada en el
> iPhone (carga OK)**. **Alarma probada (16/12):** 1.ª prueba falló porque Y1 (LM339 pin 1 → PC12) quedó
> pegado en 0 tras mover cables (DISCREPANCIA); el usuario lo arregló y en la 2.ª: Bajo→Moderado→Alto→Extremo,
> 0 discrepancias, buzzer y alarma en la web; ThingSpeak entradas 28–29 con nivel 3 y Alarma = 1, enviadas
> adelantadas (~16–17 s). **Cola sin Wi‑Fi probada (16/12):** hotspot apagado ~2 min → cola llegó a 5; al
> reconectar, bulk_update (HTTP 202) y ThingSpeak las insertó unos segundos después como entradas 39–43 con
> sus horas reales (03:49:18 … 03:50:38 UTC, cada 20 s), sin hueco en la gráfica. 0 líneas malas en todo.
> Aviso inofensivo en el monitor: `wifi:sta is connecting, return error` (el respaldo de reconexión choca
> con la reconexión automática). **ESP32 + ThingSpeak + web: COMPLETO.**
> Sketch `esp32_radiometro/` (+ `secretos.h` que llena el usuario: Wi‑Fi y Write API Key; no subirlo a GitHub):
> valida cada línea, promedia 20 s → ThingSpeak (f1 IUV prom., f2 nivel máx., f3 A0, f4 TOBJ, f5 TAMB, f6 q,
> f7 obturador, f8 alarma; status = IUV máx.), alarma adelanta el envío (≥15 s), cola de 1 h sin Wi‑Fi con
> bulk_update + hora NTP, web en vivo `http://radiometro.local` (o IP) cada 0,5 s. Compila con
> `esp32:esp32:esp32c5:CDCOnBoot=cdc,PartitionScheme=huge_app` (1,35 MB; la partición por defecto de 1,2 MB no
> alcanza). OJO: compilar desde una ruta corta (la carpeta del proyecto es tan larga que falla un paso de copia
> del core); se compila copiando a `%TEMP%\...\scratchpad\esp32_radiometro`. IUV se calcula en el ESP32 con
> cero 160 mV (si se cambia `z` en la Nucleo, cambiar `UV_CERO` en el sketch).

> **Botones web PROBADOS (17/12/2026, 17:20–17:24, con fuente externa de 5 V para servos y buzzer, GND común):**
> al principio no llegaba nada (cable IO5 → D9 mal puesto); el usuario lo arregló y desde las 17:20 cada `[CMD]` del
> ESP32 aparece en la Nucleo como `>> ESP32: ...` en < 0,1 s. Slider → `p 62.0`, `p 40.0`, etc. y el obturador sigue;
> Silenciar → `s 0`; buzzer automático → `a 1` / `a 0`; **modo protección con linterna** (Extremo): cerró 5 % por
> lectura, 57,2° → 89° en ~7 s; Restablecer devuelve la apertura del slider. 0 líneas malas. Registro:
> `registros/prueba_botones_web_2026-12-17.txt` (Nucleo + ESP32; el de antes del arreglo es `prueba_botones_2026-12-17.txt`). Falta: prueba de integración larga.
>
> **Control remoto por ThingSpeak TalkBack (17/12/2026, ESP32 CARGADO y probado):** TalkBack "Radiometro
> control remoto", ID 58907 (la clave está solo en `secretos.h` como TB_ID/TB_KEY; no copiarla aquí). El ESP32
> saca un comando cada 3 s (`gestionar_talkback()`) y lo ejecuta con `ejecutar_accion()`, la misma función de
> la página local: `silenciar`, `auto_on`, `auto_off`, `proteger`, `restablecer`, `apertura N`. Descarta
> comandos con más de 120 s de antigüedad. Prueba: `silenciar` puesto en la cola desde internet → `s 0` en la
> Nucleo en 4 s. Página para el usuario remoto: `control_remoto/index.html` (lee el canal público y pide la
> clave una vez; la guarda en localStorage). Las páginas de Claude (artefactos) no pueden hacer fetch a
> ThingSpeak, por eso es un archivo aparte. **Publicada en GitHub Pages** (17/12/2026, a pedido del usuario):
> https://sigaviriam.github.io/stm32-course-sigaviriam/ desde la rama `gh-pages` (solo tiene esa página; para
> actualizarla, copiar `control_remoto/index.html` a esa rama y hacer push). La página no contiene la clave.
>
> **Gráficas en la página del ESP32 (17/12/2026, CARGADO y verificado en el iPhone: "se ven bien"):** el ESP32 guarda un
> punto cada 2 s de los últimos 10 min (IUV, TOBJ, TAMB; 300 puntos) y lo sirve en `/historia`. La página dibuja en
> canvas el IUV con bandas de color por nivel y TOBJ/TAMB, y agrega un punto cada 2 s. `guardar_hist()` va después
> de las funciones que usan `Envio` (si va antes, el generador de prototipos de Arduino rompe la compilación).
>
> **Comunicación ESP32 → STM32 HECHA (16/12/2026 noche, cargada en las dos placas):** cable IO5 →
> D9 (PC7, USART6 RX por interrupción). La Nucleo solo acepta del ESP32 `s`, `p` y `a` (lista ESP_PERMITIDOS) y
> avisa `>> ESP32: <cmd>` en modo texto. Página web: sección Control con Silenciar, slider Apertura (0–100 %,
> 100 % = 40°, 0 % = 89°), Modo protección (como OK alarma del VI: con IUV ≥ 3 cierra 5 % por lectura),
> Restablecer y buzzer automático on/off. Endpoint `POST /cmd?accion=...&v=...`. **Mañana (17/12): probarlo
> desde el iPhone** (slider 50 % → ~64,5°, 100 % → 40°, silenciar, protección con linterna, restablecer),
> registrando la Nucleo en modo texto para ver las líneas `>> ESP32:`. **Cuando el usuario diga "ahora botones",
> se refiere a esta prueba.** Luego: prueba de integración con todo junto.

> **OLED HECHA (16/12/2026 noche):** 1,3" I2C SH1106 128x64 en I2C1 compartido con el MLX (PB8/PB9 en
> paralelo, VCC a 3V3, dirección 0x3C/0x3D autodetectada). Muestra: título, IUV grande, nivel, TOBJ calibrada,
> TAMB, q_neta y estado (OK / DISCREPANCIA / "!! ALARMA UV !!" invertida). 500 ms, una página por vuelta del
> lazo (bus a 100 kHz por el MLX); si se suelta, se reintenta cada 5 s. Imagen girada 180° (A0/C0) por cómo
> quedó montada; sin línea bajo el título. **Detector de nubes quitado** (comandos d/u y "cielo"), q_neta se
> mantiene. Cargado y verificado por el usuario ("se ve bien").

> **Cambio de alcance del IR (16/12/2026):** el usuario decidió que el MLX90614 solo se **calibra**
> (con agua) y sus datos se **muestran en una pantalla OLED**. Las pruebas de emisividad, campo de
> visión y detector de nubes del punto 3 quedan fuera. Falta decidir el modelo de OLED (lo más
> probable: SSD1306 I2C 128×64, compartiendo el bus I2C del MLX en PB8/PB9, dirección 0x3C).
> **OLED debe mostrar:** TOBJ calibrada, TAMB, IUV y nivel UV (y q_neta).
> **Decidido:** quitar del firmware el detector de nubes (comandos `d`/`u`, histéresis y texto de
> cielo); **mantener q_neta** (es el dato de radiómetro IR, cálculo sin costo, y el VI ya lo
> muestra: la línea `D,...` no cambia). Se hace junto con el código de la OLED.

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
   **Placa del usuario: ESP32‑C3 Super Mini** (16/12/2026). Plan: Nucleo USART6 **PC6 (TX) → GPIO20**
   (RX del C3), PC7 (RX) ← GPIO21 (opcional), GND común; el C3 con su propio USB‑C (no del 5V de la
   Nucleo). Evitar GPIO 2, 8, 9 (arranque; 8 = LED). Arduino IDE: "ESP32C3 Dev Module", USB CDC On
   Boot = Enabled. Wi‑Fi solo 2,4 GHz (hotspot del celular). La Nucleo reenvía la línea `D,...` por
   USART6; el C3 envía a ThingSpeak cada ~20 s (8 campos: IUV, nivel, A0, TOBJ, TAMB, q, obt, alarma).
   La Write API Key y la contraseña Wi‑Fi las pone el usuario en el código.
   **Decidido (16/12):** ThingSpeak cada 15–20 s con promedio + máximo de IUV, alarma inmediata en
   el siguiente envío permitido, buffer si se cae el Wi‑Fi (hora por NTP) y validación de la línea;
   **más una página web en vivo servida por el C3** (cada 0,5 s, misma red/hotspot). Bulk update
   opcional. Se hará más adelante (se puede probar de noche, con la linterna para la alarma).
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
- **Puertos (acordado 17/12/2026):** COM3 (Nucleo) queda para LabVIEW. Claude monitorea por **COM6** (ESP32: resumen
  cada 5 s + `[CMD]` de la web). Si necesita el texto detallado de la Nucleo (COM3), pedir antes al usuario que
  detenga el VI, y soltar COM3 al terminar. No dejar registros de COM3 corriendo en segundo plano.
