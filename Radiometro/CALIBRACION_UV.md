# Calibración del sensor UV contra el índice UV del SIATA

Objetivo: hallar la recta **IUV = (A0 − z) / k** para el ML8511 + acondicionamiento, usando como
referencia el índice UV que publica el SIATA para el Valle de Aburrá.

- **z** = A0 en oscuridad (mV), el cero.
- **k** = mV de A0 por cada unidad de índice UV, la pendiente.

## 0. Antes de empezar

- Firmware `prueba_nivel_uv` con los comandos `x`, `r`, `z` y `k`.
- **No tocar el trimmer de V_off** durante ni después de la calibración: si se mueve, se pierde.
- Sensor **horizontal, mirando al cenit**, sin vidrio, plástico ni sombras encima (las estaciones
  de radiación miden sobre un plano horizontal). Obturador abierto (`p 0`) y sin barrido.
- Ubícate lo más cerca posible de la estación del SIATA que vayas a usar, y anota cuál es.
- Revisa que la hora del PC esté bien sincronizada: es la que se cruza con los datos del SIATA.
- **El MLX90614 nunca debe apuntar al sol.** Si está montado, tápalo o apúntalo a otro lado.

## 0b. Ajuste de la etapa para no saturar al mediodía (opción B)

Hazlo **antes** de calibrar. Mide V_max en el pin OUT del GY-ML8511 entre las 11:50 y las 12:00,
con cielo despejado, y busca la fila más cercana **hacia arriba**. Solo se cambia **Rf** (pin 1 ↔
pin 2 del MCP6002); Rg sigue siendo la de 9,65 kΩ. Valores calculados con V_oscuro = 1,005 V, un
25 % de margen sobre V_max, A0 ≈ 0,15 V en oscuridad y ≤ 3,0 V en el máximo de diseño.

| V_max medido | Rf comercial | G = 1 + Rf/9,65k | V_off (pin 7) | A0 con ese V_max |
|---|---|---|---|---|
| hasta 1,8 V | 18 kΩ (la actual de 20 kΩ casi sirve) | 2,87 | 1,46 V | 2,43 V |
| 1,9 V | 13 kΩ (E24) o 12 kΩ (E12) | 2,35 / 2,24 | 1,64 / 1,69 V | 2,25 V |
| 2,0 V | 12 kΩ | 2,24 | 1,69 V | 2,38 V |
| 2,1 V | 10 kΩ | 2,04 | 1,83 V | 2,38 V |
| 2,2 V | 8,2 kΩ | 1,85 | 2,01 V | 2,36 V |
| 2,3 V | 6,8 kΩ | 1,70 | 2,22 V | 2,36 V |
| 2,4 V | 5,6 kΩ | 1,58 | 2,48 V | 2,36 V |
| 2,5 V | 4,7 kΩ | 1,49 | 2,76 V | 2,37 V |

Todas son de la serie E12 (las más fáciles de conseguir), excepto 13 kΩ, que es E24.

Después de montar la resistencia nueva:
1. **Mide Rf real** fuera del circuito (tiene ±5 %) y recalcula con ella:
   G = 1 + Rf/9,65 kΩ   y   **V_off = (G·1,005 − 0,15)/(G − 1)**.
2. Ajusta el trimmer hasta ese V_off, midiendo en el **pin 7**.
3. Sensor tapado → `x` → A0 ≈ 150 mV. Si da casi 0, baja un poco V_off; si da mucho más, súbelo.
4. Actualiza `ETAPA_G` y `ETAPA_VOFF` en `main.c`, y vuelve a medir los umbrales del clasificador
   con `prueba_clasificador` (U_SUBE / U_BAJA), porque cambian de significado.

## 1. Cero (z)

1. Tapa el sensor por completo, sin luz: cinta negra o una tapa opaca.
2. Envía `x` y espera 10 s.
3. Anota `A0 = ... ± ... mV` y la incertidumbre de la media. Esa media es **z**.
4. Repite al inicio y al final de cada sesión: el cero cambia con la temperatura. En el montaje
   original se vieron entre 147 y 206 mV.

## 2. Registro al sol

1. Cierra el monitor serial de VS Code: solo un programa puede abrir el COM a la vez.
2. En PowerShell, dentro de la carpeta `Radiometro`, ejecuta:
   ```
   powershell -ExecutionPolicy Bypass -File .\registrar_uv.ps1 -Puerto COM3
   ```
3. Déjalo registrando durante el día, idealmente desde las 7:00 hasta las 16:00, para cubrir
   índices bajos, medios y altos. Cada 10 s se guarda una fila en `registro_uv_<fecha>.csv`.
4. Termina con Ctrl+C.
5. Prefiere días despejados o con nubes estables. Con nubes que pasan rápido, la estación y tu
   sensor ven cosas distintas.

**Saturación:** la etapa satura cerca de 3,3 V en A0. Las filas con `sat > 0` (A0 > 3200 mV) **no
sirven** para calibrar: el voltaje ya no sigue a la radiación. Si al mediodía satura, la calibración
solo vale para la parte baja y media de la escala. Para cubrir índices altos (en Medellín hay días
de IUV 12–15) hay que bajar la ganancia de la etapa.

## 3. Datos del SIATA

- Consulta el índice UV de la estación más cercana en el sitio del SIATA o en su cuenta de X, y
  anota **la hora exacta de cada dato** y el intervalo que representa (instantáneo, promedio de
  1 min, de 10 min…).
- Promedia tus filas sobre el mismo intervalo que el SIATA. Por ejemplo, si el SIATA da un valor
  cada 10 min, promedia tus 60 filas de esos 10 min.
- Busca al menos 15–20 pares (IUV_SIATA, A0) repartidos en todo el rango.

## 3b. Alternativa: índice UV de CAMS (Copernicus), sin esperar al SIATA

La capa "Piranómetro UV" del mapa del SIATA no estaba entregando datos (diciembre de 2026). Mientras
tanto se puede usar el IUV horario del modelo **CAMS** (Copernicus Atmosphere Monitoring Service), que
Open-Meteo sirve gratis y sin registro, también para fechas pasadas.

```
powershell -ExecutionPolicy Bypass -File .\calibrar_uv_cams.ps1 registro_uv_2026-12-15_0700.csv
```

El script baja el IUV de los días del registro y promedia tus filas ±5 min alrededor de cada hora
en punto. Luego hace el ajuste con dos referencias, imprime k, z, u(k), u(z) y R², y guarda la
tabla en `pares_uv_cams.csv` para graficarla en Excel:
- `IUV_cams`: con las nubes que pronosticó el modelo.
- `IUV_despejado`: el IUV que habría con cielo despejado.

Qué hay que saber de esta referencia, para el informe:
- **No es una medición, es un modelo.** CAMS asimila datos de satélite (ozono, aerosoles) y calcula
  el IUV. La resolución es de unos 40 km: el punto de malla más cercano queda a unos 5 km del campus,
  en 6,30 N, −75,60.
- **Las nubes del modelo casi nunca coinciden con las que pasan sobre el campus.** La forma más
  limpia es calibrar **solo con horas de cielo despejado** (anótalas mientras registras) contra
  `IUV_despejado`. Por ejemplo:
  `.\calibrar_uv_cams.ps1 registro.csv -SoloHoras "2026-12-15T08:00","2026-12-15T09:00","2026-12-15T10:00"`.
- El valor de CAMS es instantáneo, en la hora en punto. Con la ventana de ±5 min, cerca del mediodía
  (cuando la curva cambia rápido) se introduce un pequeño sesgo. En una prueba con datos sintéticos
  dio k = 178 frente a 180 reales.
- La incertidumbre tipo B de la referencia es grande, del orden de 1 IUV o más. Declárala y
  justifícala en el informe.
- Cita: CAMS global atmospheric composition forecasts (Copernicus) y Open-Meteo.

## 4. Ajuste (Excel u Hojas de cálculo)

Columnas: `IUV_SIATA` (x) y `A0_mV` (y), una fila por intervalo.

| Qué | Fórmula (Excel en español) |
|---|---|
| Pendiente **k** (mV por IUV) | `=PENDIENTE(A0; IUV)` |
| Ordenada (comparar con z) | `=INTERSECCION.EJE(A0; IUV)` |
| R² | `=COEFICIENTE.R2(A0; IUV)` |
| Incertidumbres de k y de la ordenada | `=ESTIMACION.LINEAL(A0; IUV; VERDADERO; VERDADERO)` (fila 2 de la matriz) |

- La ordenada del ajuste debería parecerse al **z** medido en oscuridad. Si difiere mucho, revisa
  si hay sombras o datos mal emparejados.
- Haz la gráfica de residuos (A0 − ajuste) contra la hora. Una curva sistemática por la mañana
  frente a la tarde es esperable: el ML8511 mide sobre todo UVA (≈280–390 nm) y el índice UV está
  ponderado hacia el UVB (espectro eritémico). Su relación cambia con el ángulo del sol, el ozono y
  las nubes, así que la recta es una aproximación. Dilo en el informe como una fuente de
  incertidumbre.

**Incertidumbre del IUV estimado:** combina la incertidumbre tipo A (desviación de la media de A0
con `x`), la del ajuste (k y z) y la tipo B de la referencia (exactitud de la estación del SIATA,
si la publican; si no, justifica un valor). Para propagar a IUV = (A0 − z)/k:

  u(IUV)² ≈ (u(A0)/k)² + (u(z)/k)² + ((A0 − z)·u(k)/k²)²

## 5. Cargar la calibración

En el monitor serial:
```
z 160.0      <- tu cero en mV
k 180.0      <- tu pendiente en mV por unidad de IUV
?
```
Desde ese momento, cada 500 ms aparece `UV: ... IUV estimado = ...`, y `x` también da el IUV.
Estos valores se pierden al reiniciar la placa. Cuando estén definitivos, se pueden dejar fijos en
el código (`uv_cero` y `uv_k` en `main.c`).

## 6. Umbrales del clasificador (opcional)

Con k y z conocidos, el voltaje en A0 que corresponde a un IUV dado es **A0 = z + k·IUV**. Si quieres
que los 4 LEDs sigan las bandas de la OMS (0–2 Bajo, 3–5 Moderado, 6–7 Alto, 8+ Muy alto/Extremo),
calcula A0 para IUV = 3, 6 y 8. Después cambia las resistencias de la escalera para que U1, U2 y U3
queden en esos voltajes, y vuelve a medir U_SUBE y U_BAJA con `prueba_clasificador`.

### 6b. Decisión (14/12/2026): cortes en IUV 3, 6 y 11

Niveles: Bajo < 3, Moderado 3–6, Alto 6–11 (Alto + Muy alto de la OMS), **Extremo ≥ 11**. El buzzer
suena 10 s al entrar a Extremo.

Medición del mediodía del 14/12: V_max = 1,464 V en OUT (A0 ≈ 1525 mV) con IUV ≈ 11,3 según CAMS.
El multímetro y el ADC coincidieron en ±1 mV durante 16 lecturas (11:45–12:00). La etapa no satura
(se satura en V_UV ≈ 2,06 V), así que **no se cambia Rf**.

Recta **provisional** (z = 160 mV, k ≈ 121 mV/IUV, un solo punto contra CAMS) → objetivos en A0:
U1 = 0,523 V, U2 = 0,886 V, U3 = 1,491 V. Recalcular con la recta definitiva antes de montar.

Escalera (3V3 → R_top → U3 → R3 → U2 → R2 → U1 → R1 → GND):

| | Comercial | Umbral | Solo con 10 kΩ | Umbral |
|---|---|---|---|---|
| R_top | 33k + 1,5k | — | 3 en serie + 2 en paralelo (35k) | — |
| R3 | 12k | U3 = 1,502 V | 1 × 10k | U3 = 1,427 V (IUV ≈ 10,5) |
| R2 | 6,8k | U2 = 0,876 V | 10k ∥ (10k+10k) = 6,67k | U2 = 0,892 V |
| R1 | 10k | U1 = 0,521 V | 1 × 10k | U1 = 0,535 V |
