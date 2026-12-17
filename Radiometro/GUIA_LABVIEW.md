# Guía del VI de LabVIEW — Radiómetro UV/IR

**Software:** LabVIEW 2018 (32 bits) + NI-VISA. Instalar una versión de NI-VISA compatible con 2018, por ejemplo la 18.5, 19.0 o 20.0.
**Firmware:** `compilados/prueba_nivel_uv_labview.elf`, que trae el modo LabVIEW (`t 1`) y la alarma (`s <seg>`).

Requisitos del curso que cubre este VI:

| Requisito | Dónde está |
|---|---|
| Actuador controlado desde el VI | Slider **Apertura obturador** → comando `p <ángulo>` (paso 5) |
| Registro de datos | Botón **Grabar** → CSV con fecha y hora (paso 7) |
| Alarma que dispara el buzzer | **Umbral IUV** + LED de alarma → comando `s 5` (paso 6) |
| Gráficas en tiempo real | Charts de **IUV** y de **TAMB/TOBJ** (paso 4) |
| Texto según el nivel UV | String **Recomendación** con color por nivel (paso 4) |
| Protección automática (extra) | Botón **OK alarma** → el obturador se cierra hasta IUV BAJO (sección 0) |

---

## 0. Estado actual del VI construido (`labview/Radiometro_UV_IR.vi`, 15/12/2026)

Las secciones 3 a 8 describen el diseño de referencia (dos lazos con eventos). **El VI que se construyó es más simple**: usa **un solo lazo While** y manda los comandos solo cuando cambian. Esta sección describe lo que hay realmente en el archivo.

### Panel frontal

| Control / indicador | Uso |
|---|---|
| Puerto VISA | COM de la Nucleo |
| z, a, b | Ley de potencia: **160, 484.5, 0.417** (calibración contra CAMS del 14 y 15/12, ±0.5 IUV típico) |
| Angulo cerrado (grados) | Ángulo del obturador con apertura 0 % (entrada `cerr` del Formula Node). Por defecto 89°; se ajusta si el brazo se corre |
| Umbral alarma IUV | Valor por defecto 11 |
| Duracion alarma (s) | Segundos que suena el buzzer (10) |
| **Alarma activa** (checkbox) | Habilita o deshabilita la alarma del VI |
| Silenciar | Manda `s 0` |
| Barrido automatico | Manda `b` |
| Apertura obturador (%) | Slider 0–100 → `p <ángulo>` con `ángulo = cerr − (cerr − 40)·apertura/100` (100 % → 40° libre, 0 % → "Angulo cerrado") |
| **OK alarma** | Activa el modo protección (ver abajo) |
| **Restablecer obturador** | Sale del modo protección |
| Grabar, Archivo de registro | Registro de datos |
| IUV, A0, V_UV, q_neta, Obturador, Nivel LM339 | Indicadores |
| Charts "Indice UV" (IUV + umbral) y "Temperaturas IR (C)" | Gráficas |
| LEDs ALARMA, Buzzer sonando, Discrepancia hardware | Estado |
| Recomendacion | Texto según el nivel |

### Diagrama de bloques

1. **Antes del lazo:** VISA Configure Serial Port (115200) → VISA Write `"t 1\na 0\n"`. Esto activa el modo LabVIEW y **apaga la alarma automática del firmware**, así que la alarma la decide solo el VI.
2. **Lectura:** VISA Read (200 bytes) → String Subset (offset 2, quita `D,`) → Spreadsheet String To Array (`,` y `%f`) → fila 0 → entrada `arr` del **Formula Node**.
   - Índices de `arr` (ya sin la `D`): 0 t, 1 A0, 2 V_UV, 3 nivel, 4 obt, 5 aguja, 6 TAMB, 7 TOBJ, 8 q, 9 buzzer, 10 discrepancia.
3. **Formula Node** (entradas `arr, z, a, b, aper, rst, protp, apap, ok`):
   ```
   a0=arr[1]; vuv=arr[2]; niv=arr[3]; obt=arr[4];
   tamb=arr[6]; tobj=arr[7]; q=arr[8]; buz=arr[9]; dis=arr[10];
   if (a0>z) iuv=((a0-z)/a)**(1/b); else iuv=0;
   if (iuv<3) {nv=0; col=49152;}
   else if (iuv<6) {nv=1; col=16769024;}
   else if (iuv<11) {nv=2; col=16744448;}
   else {nv=3; col=14680064;}
   ang=cerr-(cerr-40)*aper/100;
   float64 bas;
   if (rst!=0) prot=0; else if (ok!=0) prot=1; else prot=protp;
   if (ok!=0) bas=aper; else bas=apap;
   if (prot!=0 && iuv>=3) apa=max(bas-5,0); else apa=bas;
   if (prot!=0) ang=cerr-(cerr-40)*apa/100;
   ```
   - `prot → protp` y `apa → apap` pasan por **Feedback Nodes**: guardan el estado de una iteración a la siguiente.
   - `ok` y `rst` vienen de los botones **OK alarma** y **Restablecer obturador**, convertidos con **Boolean To (0,1)**.
4. **Comandos** (se concatenan y van a un VISA Write dentro del lazo):
   - Obturador/barrido: `Select(Barrido, "b\n", Format("p %.1f\n", ang))`. Solo se envía si cambió respecto a la iteración anterior (Feedback Node + Not Equal).
   - Alarma: `(IUV ≥ Umbral) AND Alarma activa` → flanco de subida (Feedback Node + Greater) → `Format("s %d\n", Duracion)`.
   - Silenciar → `"s 0\n"`.
5. **Registro:** Case "Grabar" → Build Array(`arr`, `iuv`) → **Write Delimited Spreadsheet** (1D data, append = TRUE, formato `%.3f`, separado por tabulaciones). Cada fila son los 11 campos de la línea D más el **IUV al final**. No hay cabecera ni columna de fecha.
6. **Después del lazo:** VISA Close.

### Modo protección (OK alarma)

1. Cuando el IUV supera el umbral, se enciende el LED ALARMA y el buzzer suena durante "Duracion alarma".
2. El usuario presiona **OK alarma**. El VI entra en modo protección (`prot = 1`), partiendo de la apertura actual del slider.
3. Mientras `IUV ≥ 3`, la apertura baja **5 % en cada lectura** (cada 0,5 s), es decir, unos 10 %/s. El VI manda los comandos `p` automáticamente.
4. Cuando el IUV baja de 3 (**BAJO**), la apertura deja de bajar y el obturador se queda en esa posición. Si el UV vuelve a subir, sigue cerrando.
5. **Restablecer obturador** sale del modo protección: el slider "Apertura obturador (%)" vuelve a controlar el servo.

**Limitaciones:**
- **Apagar "Barrido automatico"** antes de usar la protección. Con el barrido encendido, el VI manda `b` en vez de los comandos `p`.
- **OK alarma no silencia el buzzer.** El buzzer se apaga solo al terminar "Duracion alarma", o con **Silenciar**.
- No hay ventana emergente: OK alarma es un botón del panel, así el lazo nunca se detiene.

---

## 1. Protocolo serial (Nucleo ↔ LabVIEW)

**Puerto:** COM3 (`ASRL3::INSTR` en NI MAX), 115200 baudios, 8N1, sin control de flujo.
**Fin de línea:** la Nucleo termina cada línea en `\r\n`. LabVIEW debe terminar los comandos en `\n`.

### Comandos que envía el VI

| Comando | Qué hace |
|---|---|
| `t 1` | Entra en **modo LabVIEW**: desde ese momento solo salen líneas `D,...` cada 500 ms. Responde `MODO_LV ON` |
| `t 0` | Vuelve al texto normal (para depurar con el monitor serial) |
| `p <grados>` | Mueve el obturador a ese ángulo y apaga el barrido automático. **40° = libre, 90° = tapado** |
| `b` | Enciende o apaga el barrido automático del obturador |
| `s <seg>` | Hace sonar el buzzer `<seg>` segundos (máximo 60) |
| `s 0` | Silencia el buzzer |
| `a 0` / `a 1` | Apaga o enciende la alarma **automática** del firmware (la del nivel Extremo) |

### Línea de datos (cada 500 ms)

```
D,t_ms,A0_mV,V_UV_V,nivel,obt_grados,aguja_grados,TAMB_C,TOBJ_C,q_neta_Wm2,buzzer,discrepancia
D,123456,1071.3,1.3104,2,40.0,118.3,24.51,31.20,+43.8,0,0
```

| # | Campo | Significado |
|---|---|---|
| 0 | `D` | Marca de línea de datos: descartar cualquier línea que no empiece por `D` |
| 1 | t_ms | Milisegundos desde el arranque de la Nucleo |
| 2 | A0_mV | Voltaje en A0, ya corregido por VDDA |
| 3 | V_UV_V | Salida del ML8511, calculada: `(A0 + 1.983·1.43)/2.983` |
| 4 | nivel | Nivel del LM339: 0 = Bajo, 1 = Moderado, 2 = Alto, 3 = Extremo |
| 5 | obt_grados | Ángulo actual del obturador |
| 6 | aguja_grados | Ángulo actual de la aguja |
| 7 | TAMB_C | Temperatura ambiente del MLX90614. Vale **-999** si el sensor no responde |
| 8 | TOBJ_C | Temperatura del objeto **ya calibrada** (T_real = 1,0229·TOBJ − 0,989, calibración con agua 16/12/2026). Vale **-999** si el sensor no responde |
| 9 | q_neta_Wm2 | σ·(TOBJ⁴ − TAMB⁴), con la TOBJ del sensor sin corregir (temperatura de radiancia) |
| 10 | buzzer | 1 si el buzzer está sonando |
| 11 | discrepancia | 1 si el LM339 y el ADC no coinciden |

---

## 2. Índice UV a partir de A0, calculado en el VI

Ley de potencia calibrada el 15/12/2026 contra el IUV de cielo despejado de CAMS (14 y 15/12, 10 horas; error típico 0.51 IUV, máximo 0.98):

```
IUV = ((A0_mV − 160) / 484.5) ^ (1 / 0.417)      si A0_mV ≤ 160 → IUV = 0
```

(La provisional del 14/12 era a = 513, b = 0.389.)

En LabVIEW se implementa con un **Formula Node**:

```
float x;
x = (a0 - z) / a;
if (x <= 0) iuv = 0; else iuv = x ** (1/b);
```

Entradas: `a0`, y las constantes `z = 160`, `a = 484.5`, `b = 0.417`. Salida: `iuv`.
**Las constantes van en controles del panel, dentro de la pestaña "Calibración"**, para poder cambiarlas sin editar el diagrama.

### Texto y color según el nivel

El nivel se calcula en el VI a partir de `iuv`: menor que 3, 3–6, 6–11 y 11 o más. Además se muestra el nivel del LM339 (campo 4) para compararlos.

| Nivel | Texto | Color de fondo |
|---|---|---|
| Bajo (< 3) | "BAJO — No se requiere protección." | Verde |
| Moderado (3–6) | "MODERADO — Use gafas de sol y bloqueador; busque sombra al mediodía." | Amarillo |
| Alto (6–11) | "ALTO — Reduzca la exposición entre 10 y 16 h; use sombrero, gafas y bloqueador." | Naranja |
| Extremo (≥ 11) | "EXTREMO — Evite exponerse al sol. ¡Alarma!" | Rojo / morado |

---

## 3. Panel frontal (Front Panel)

Usar un **Tab Control** con dos pestañas: **"Monitor"** y **"Calibración / Config"**.

**Pestaña Monitor**

1. **VISA resource name**: Controls → Modern → I/O → VISA Resource. Valor por defecto: COM3.
2. **Waveform Chart "Índice UV"**:
   - eje Y de 0 a 14, con **History length 7200** (1 hora a 2 Hz);
   - dos trazos: IUV, y la línea del umbral de alarma.
3. **Waveform Chart "Temperaturas IR"**: dos trazos, TAMB y TOBJ, en °C.
4. **Indicadores numéricos**: A0 (mV), V_UV (V), IUV (2 decimales), q_neta (W/m²), obturador (°) y aguja (°).
5. **String "Recomendación"**:
   - fuente grande, unos 20 pt, en negrita;
   - el color de fondo se cambia con un Property Node **BG Color**.
6. **Tanque o medidor "Nivel"** (0–3) o un **Ring**, para mostrar el nivel del LM339.
7. **Slider horizontal "Apertura obturador (%)"** de 0 a 100: 100 % = libre (40°) y 0 % = tapado (90°).
8. **Botón "Barrido automático"** (Boolean, Switch when pressed).
9. **Numeric control "Umbral alarma IUV"**: valor por defecto 11, rango 1–15.
10. **LED "ALARMA"** (rojo) y botón **"Silenciar"** (Latch when released).
11. **Botón "Grabar"** (Switch) y **File Path control "Archivo"**.
12. **LED "Discrepancia hardware"** y botón **STOP**.

**Pestaña Calibración / Config**

- Controles `z`, `a`, `b` de la ley de potencia.
- **"Duración alarma (s)"**, con valor por defecto 5.
- Checkbox **"Alarma automática del firmware"**, que manda `a 0` o `a 1`.

---

## 4. Diagrama de bloques — arquitectura

Se usa el patrón **Productor/Consumidor (eventos)**, que es lo que se espera en un curso de Instrumentación. Hay dos lazos `While` en paralelo que comparten **la misma referencia VISA**.

```
                ┌──────────── Lazo 1: EVENTOS (UI → comandos) ─────────────┐
 VISA Configure │  Event Structure:                                          │
 Serial Port ───┤   • "Apertura obturador": Value Change → VISA Write "p .." │
 (COM3,115200,  │   • "Barrido automático": Value Change → VISA Write "b"    │
  term char \n, │   • "Silenciar": Value Change → VISA Write "s 0"           │
  enable term   │   • "Alarma automática": Value Change → "a 0" / "a 1"     │
  char = TRUE)  │   • "STOP": Value Change → detener ambos lazos             │
      │         │   • Timeout (-1 = espera indefinida)                       │
      │         └────────────────────────────────────────────────────────────┘
      │         ┌──────────── Lazo 2: ADQUISICIÓN (cada línea D) ───────────┐
      └─────────┤  VISA Read (512 bytes; termina en \n)                      │
  VISA Write    │  → Trim Whitespace → ¿empieza por "D,"?                    │
  "t 1\n"       │  → Spreadsheet String To Array (delimitador ",", %f)       │
  (antes de     │  → Index Array: campos 2,3,4,5,6,7,8,9,10,11               │
   los lazos)   │  → Formula Node IUV → nivel → texto + color                │
                │  → Charts, indicadores                                     │
                │  → Alarma (detector de flanco) → VISA Write "s <dur>"      │
                │  → Si Grabar: Write Delimited Spreadsheet (append)         │
                └────────────────────────────────────────────────────────────┘
 Después de los lazos: VISA Write "t 0\n" → VISA Close → Simple Error Handler
```

### Por qué así

- El lazo de adquisición **no lleva Wait**: el propio **VISA Read** se bloquea hasta que llega la línea, y eso marca el ritmo de 2 Hz que impone la Nucleo.
- Los comandos van en otro lazo, así que mover el slider **no frena la gráfica**.
- Para detener los dos lazos con un solo STOP, se usa una **Local Variable** de STOP en el lazo 2. En el lazo 1, STOP se pone en **Latch** dentro de su propio caso de evento; o se usa un Notifier.

---

## 5. Paso a paso: inicialización y actuador

1. **VISA Configure Serial Port** (Functions → Instrument I/O → Serial):
   - VISA resource = control del panel;
   - baud rate = 115200;
   - **termination char = 10** (`\n`);
   - **enable termination char = TRUE**;
   - timeout = 2000 ms.
2. **VISA Flush I/O Buffer**, para descartar el texto de arranque.
3. **VISA Write** con `"t 1\n"`.
   - Para escribir `\n` en una constante string: clic derecho → **'\' Codes Display**.
   - Después, **Wait 200 ms** y otro **VISA Flush**, para descartar la respuesta `MODO_LV ON`.
4. **Actuador (evento "Apertura obturador": Value Change)**:
   - Conversión: `ángulo = cerr − (cerr − 40) · apertura/100`. 100 % → 40° (libre); 0 % → el valor del control **"Angulo cerrado (grados)"** (por defecto 89°, centro de la zona tapada 71°–107° medida con el barrido por ADC del 15/12). Si el brazo se corre, se repite el barrido (`b` en modo texto), se toma el centro entre los ángulos TAPADO y DESTAPADO y se escribe en ese control.
   - **Format Into String** con el formato `p %.1f\n` → **VISA Write**.
   - Al mover el slider, la Nucleo apaga el barrido. Hay que poner el botón "Barrido automático" en FALSE con un Property Node **Value**.
5. **Evento "Barrido automático": Value Change** → VISA Write `"b\n"`.

**Opcional (suma puntos): control en lazo cerrado.**
- Agregar un control **"IUV objetivo"** y un switch **"Modo automático"**.
- En el lazo 2, si el modo está activo: `apertura += Kp·(IUV_objetivo − IUV)`, con Kp ≈ 2 %/IUV.
- Limitar el resultado a 0–100 % (In Range and Coerce) y mandar `p` solo si el ángulo cambió más de 1°.
- Es un **control proporcional** del índice que le llega al sensor, que es exactamente "controlar cuánto UV le entra".

---

## 6. Paso a paso: alarma con buzzer

Dentro del lazo 2:

1. `alarma = (IUV ≥ Umbral)`. Conectarla al **LED ALARMA**.
2. **Detector de flanco de subida**: un **Shift Register** guarda la alarma anterior, y `flanco = alarma AND NOT anterior`.
3. **Case Structure** sobre `flanco`. En TRUE: Format Into String `s %d\n` con la "Duración alarma" → **VISA Write**.
4. **Rearme:**
   - que solo vuelva a sonar cuando IUV baje del umbral **menos 0,5** (histéresis);
   - para eso, guardar en otro Shift Register un booleano "armado".
5. El botón **Silenciar** (lazo 1) manda `s 0\n`.
6. **Campo 10 (buzzer) de la línea D:** conectarlo a un LED "Buzzer sonando", para ver en el panel que la Nucleo realmente lo activó (confirmación del actuador).

Nota: el firmware también tiene su alarma automática en "Extremo", del LM339. Para que solo mande LabVIEW, usar el checkbox que envía `a 0`.

---

## 7. Paso a paso: registro de datos

1. Fuera de los lazos, construir el nombre del archivo:
   - **Get Date/Time String** → `registro_LV_AAAA-MM-DD_HHMM.csv` (o usar el File Path del panel);
   - escribir la **cabecera** con **Write Delimited Spreadsheet**:
     `fecha_hora,t_ms,A0_mV,V_UV_V,IUV,nivel_LM339,nivel_VI,obt_grados,TAMB_C,TOBJ_C,q_neta,buzzer,alarma`
2. En el lazo 2, dentro de un **Case "Grabar" = TRUE**:
   - armar un array de strings: fecha y hora de **Format Date/Time String** con `%Y-%m-%d %H:%M:%S`, más los valores;
   - **Write Delimited Spreadsheet** con **append? = TRUE** y delimitador `,`.
3. **Más eficiente (opcional):**
   - abrir el archivo una sola vez con **Open/Create/Replace File**;
   - en cada línea usar **Write to Text File** con la línea ya formateada (Format Into String);
   - **Close File** al final.
4. El CSV queda en el mismo formato que `registrar_a0.ps1`, así que los scripts de análisis lo pueden leer.

---

## 8. Texto y color del nivel

1. Con el `iuv`, calcular `nivel_VI`: **Threshold 1D Array** sobre `[0, 3, 6, 11]`, o una cadena de **Greater or Equal?** + **Select**.
2. **Case Structure** con `nivel_VI` como selector (casos 0, 1, 2, 3). Cada caso entrega:
   - el **texto** de la tabla de la sección 2;
   - el **color**, con constantes **Color Box**: verde 0x00C000, amarillo 0xFFE000, naranja 0xFF8000, rojo 0xE00000.
3. Escribir el texto en el indicador **Recomendación** y el color en su Property Node **BG Color** (Text.BGColor).
4. Comparar `nivel_VI` con el `nivel` del LM339 (campo 4). Si difieren por más de un nivel, mostrar el aviso "revisar escalera". El LED "Discrepancia hardware" usa el campo 11.

---

## 9. Prueba sin sol (con la linterna UV)

1. Cargar `prueba_nivel_uv_labview.elf`, abrir NI MAX y comprobar que COM3 aparece como `ASRL3::INSTR`.
2. Ejecutar el VI. A0 debería estar en ~160 mV (oscuro) y el texto en "BAJO", verde.
3. Encender la linterna: IUV sube, el texto cambia de color y la gráfica se mueve.
4. **Actuador:** mover el slider de 100 % a 0 %. El obturador tapa el sensor y la gráfica de IUV baja. Esa es la evidencia de que el actuador controla el UV que entra.
5. **Alarma:** bajar el umbral a, por ejemplo, 1 y acercar la linterna. Se enciende el LED y suena el buzzer 10 s.
6. **Protección:**
   - con "Barrido automatico" apagado y la linterna encendida, presionar **OK alarma**;
   - el obturador debe cerrarse poco a poco hasta que la Recomendación diga BAJO, y quedarse ahí;
   - presionar **Restablecer obturador** y comprobar que el slider vuelve a mandar.
7. Grabar un minuto y abrir el archivo. Cada fila debe tener 12 columnas: los 11 campos más el IUV.

**Para el informe:** capturas del panel en los cuatro niveles, del diagrama de bloques y de la gráfica mientras se mueve el slider.

---

## 10. Errores comunes

| Síntoma | Causa | Solución |
|---|---|---|
| Error -1073807343 al abrir el puerto | NI-VISA no instalado, o COM3 ocupado | Cerrar el monitor serial y PuTTY; verificar el puerto en NI MAX |
| Timeout en VISA Read | La Nucleo no está en modo LabVIEW | Mandar `t 1\n` y revisar que termination char = 10 |
| Campos corridos o ceros | Se procesó una línea que no es `D,` | Filtrar con **Match Pattern** `^D,` |
| La gráfica va a saltos | Hay un Wait en el lazo 2 | Quitar el Wait: el VISA Read ya marca el ritmo |
| El servo no se mueve | Falta `\n` en el comando | Activar la vista de '\' Codes en la constante |
