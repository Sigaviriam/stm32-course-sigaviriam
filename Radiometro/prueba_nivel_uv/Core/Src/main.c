/* Lectura del nivel UV que entrega el clasificador de hardware (LM339 + 74HC).
 *   PC12 <- Y1 (LM339 pin 1 = C2)     \  código de 2 bits: 00 Bajo, 01 Moderado,
 *   PC11 <- Y0 (74HC32 pin 3)         /                   10 Alto, 11 Extremo
 *   PA0  <- nodo ADC de la etapa UV (V_acond filtrado)
 * Y1 y Y0 se atienden por interrupción (EXTI, ambos flancos): cada cambio de nivel se
 * reporta al instante. Cada 500 ms se reporta el estado y se compara el nivel del
 * hardware con el que se deduce de A0 (autoprueba). USART2 115200 8N1.
 * ESP32-C5: cada 500 ms sale la línea "D,..." por USART6 (PC6 TX -> IO4 del C5), 115200 8N1.
 *   Y recibe comandos de la página web por PC7 (RX <- IO5): solo "s <seg>", "p <grados>" y "a 0/1".
 * IR térmico: MLX90614 (GY-906) en I2C1, PB8 = SCL, PB9 = SDA, dirección 0x5A.
 *   Radiación neta: q = sigma * (Tobj^4 - Tamb^4)  [W/m^2], T en kelvin.
 *   Se usa emisividad 1 porque el MLX ya entrega TOBJ con su emisividad de fábrica (1,0):
 *   esa TOBJ es la "temperatura de radiancia", y sigma*Tobj^4 es justo la exitancia que llega.
 * Servos (TIM1, 50 Hz, pulso 500-2400 us = 0-180°):
 *   PA8 (D7, CH1)  Obturador: varilla con un disco que tapa poco a poco el sensor UV.
 *                  Barrido lento: va a 180°, baja en sentido horario hasta 0° -> pausa ->
 *                  vuelve a 180° -> pausa ...  En cada cambio imprime
 *                  ">> OBTURADOR: TAPADO/DESTAPADO en <g>° (A0=...)", decidido con A0.
 *   PA9 (D8, CH2)  Aguja indicadora (servo acostado): apunta al sector del nivel que
 *                  entrega el clasificador (Y1Y0): Bajo 22,5°, Moderado 67,5°, Alto 112,5°,
 *                  Extremo 157,5°. Se mueve suave (velocidad limitada) para no pedir picos de corriente.
 * Comandos por serial (terminar con Enter):
 *   b        inicia / detiene el barrido del obturador
 *   p <g>    lleva el obturador a <g> grados y detiene el barrido
 *   o <g>    ángulo de inicio del barrido (180°)  c <g>  ángulo "cerrado" (fin del barrido)
 *   v <g/s>  velocidad del obturador (por defecto 2 °/s)
 *   i        invierte el sentido de la aguja      ?      muestra la configuración
 *   n <g>    lleva la aguja a <g> grados (montaje/prueba)   n   vuelve al modo automático
 *   Aguja proporcional (por defecto): A0 mínimo -> 0°, A0 máximo -> 180°, en forma continua.
 *   w <mV>   A0 que corresponde a 0°     y <mV>  A0 que corresponde a 180°
 *   q        cambia entre aguja proporcional y aguja por 4 sectores del nivel
 *   m        medición IR promediada (20 lecturas en 5 s): media y desviación de TAMB y TOBJ
 * Índice UV con la curva calibrada contra CAMS (14 y 15/12/2026, error típico ±0,5 IUV):
 *            IUV = ((A0 - z) / UV_A) ^ (1 / UV_B),  z = 160 mV, UV_A = 484,5 mV, UV_B = 0,417
 *   x        medición UV promediada (40 lecturas en 10 s): A0 medio, desviación e IUV
 *   z <mV>   cambia el A0 de oscuridad (cero) si se vuelve a medir tapando el sensor
 * Buzzer activo de 5 V en PA6 (D12) con transistor NPN: suena 10 s al entrar a "Extremo".
 *   a        activa / desactiva el buzzer automático (a 0 / a 1 lo fija; útil al sol)
 * LabVIEW (ver GUIA_LABVIEW.md):
 *   t 1      modo LabVIEW: solo sale cada 500 ms la línea
 *            D,t_ms,A0_mV,V_UV_V,nivel,obt_grados,aguja_grados,TAMB_C,TOBJ_C,q_neta_Wm2,buzzer,discrepancia
 *            (TOBJ ya calibrada con la recta del agua; TAMB/TOBJ = -999 si el MLX no responde)
 *            t 0  vuelve al texto normal
 *   s <seg>  hace sonar el buzzer <seg> segundos (máx. 60)    s 0  lo silencia
 * Bitácora en flash: ya NO graba (la calibración terminó el 15/12/2026). Lo que quedó guardado
 *   se puede leer:  g  descarga como CSV        e 1  borra toda la bitácora
 * Pantalla OLED 1,3" SH1106 128x64 en el mismo I2C1 (PB8/PB9, dirección 0x3C o 0x3D, VCC a 3,3 V):
 *   IUV, nivel, TOBJ calibrada, TAMB, q_neta y estado (alarma / sin IR). Se refresca cada 500 ms,
 *   una página (de 8) por vuelta del lazo para no frenar los servos. Si no está, se reintenta cada 5 s.
 * (El detector de nubes se quitó el 16/12/2026; se mantiene q_neta.)
 * LD2 (PA5) y el LED de PH1 cambian de estado cada 250 ms. */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stm32f4xx_hal.h"

#define VREF_MV   3300
#define N_PROM    16
#define MARGEN_MV 30      /* tolerancia de la autoprueba alrededor de cada umbral */
#define ESTABLE_MS 3              /* espera tras un cambio: Y1 y Y0 no cambian exactamente a la vez */
#define MLX_ADDR   (0x5A << 1)
#define MLX_TA     0x06           /* temperatura ambiente */
#define MLX_TOBJ   0x07           /* temperatura del objeto */
/* Calibración con agua (16/12/2026, 4 puntos 9,3-62,3 °C, termómetro ±0,5 °C):
 * T_real = IR_CAL_M * TOBJ + IR_CAL_B (R² = 0,99975, U(k=2) ≈ 1,1 °C).
 * q_neta sigue usando la TOBJ del sensor (temperatura de radiancia, emisividad 1). */
#define IR_CAL_M   1.0229f
#define IR_CAL_B   (-0.989f)
#define SIGMA      5.670374e-8f   /* Stefan-Boltzmann, W/(m^2 K^4) */
#define PULSO_MIN_US  500
#define PULSO_MAX_US  2400
#define AGUJA_VEL     60.0f       /* °/s de la aguja */
#define PAUSA_MS      2000        /* pausa del obturador en cada extremo */

/* Umbrales medidos con histéresis (V_acond en mV): sube / baja.
 * Escalera rediseñada a la curva calibrada (16/12/2026): 3V3 - 68k - U3 - 10k - U2 - 10k - U1 -
 * (20k+10k+3,3k = 32,3k medido) - GND. Medidos con linterna (registros/umbrales_escalera_nueva_2026-12-16.csv):
 * IUV al subir 3,45 / 6,82 / 11,53 y al bajar 2,95 / 6,19 / 10,66. (Antes 4x10k: 838/1685/2528 y 784/1626/2465.) */
static const int32_t U_SUBE[3] = {  972, 1239, 1503 };
static const int32_t U_BAJA[3] = {  920, 1196, 1460 };
static const char *NOMBRE[4] = { "Bajo", "Moderado", "Alto", "Extremo" };

static ADC_HandleTypeDef  hadc1;
static UART_HandleTypeDef huart2;
static UART_HandleTypeDef huart6;   /* PC6 TX -> ESP32-C5 IO4 (RX); PC7 RX <- IO5 (opcional) */
static I2C_HandleTypeDef  hi2c1;
static TIM_HandleTypeDef  htim1;
static TIM_HandleTypeDef  htim3;

/* Buzzer en PA6 (D12, TIM3_CH1) a través de un transistor NPN (el buzzer es de 5 V).
 * Suena BUZZER_MS al entrar a "Extremo"; se vuelve a armar cuando el nivel lleva
 * BUZZER_REARME_MS fuera de Extremo (evita que la histéresis lo haga sonar una y otra vez). */
#define BUZZER_PASIVO     0       /* 0 = activo (basta con voltaje), 1 = pasivo (necesita tono PWM) */
#define BUZZER_FREC_HZ    2700    /* tono para el pasivo */
#define BUZZER_MS         10000
#define BUZZER_REARME_MS  3000
static int      buzzer_on = 1;    /* comando 'a' lo activa / desactiva */
static int      buzzer_sonando = 0, buzzer_armado = 1;
static uint32_t buzzer_t_ini = 0, buzzer_t_fuera = 0;
static int      buzzer_manual = 0;          /* comando s <seg>: alarma desde LabVIEW */
static uint32_t buzzer_manual_fin = 0;
static int      modo_lv = 0;                /* comando t 1: solo líneas CSV "D,..." para LabVIEW */
static volatile uint8_t   hubo_cambio;

/* Recepción serial por interrupción (no se pierden caracteres mientras se transmite). */
static uint8_t           rx_byte;
static volatile uint8_t  rx_buf[64];
static volatile uint8_t  rx_w;
static uint8_t           rx_r;
/* Comandos desde el ESP32-C5 (USART6 RX = PC7 <- IO5). Solo se aceptan los de la lista ESP_PERMITIDOS. */
static uint8_t           rx6_byte;
static volatile uint8_t  rx6_buf[64];
static volatile uint8_t  rx6_w;
static uint8_t           rx6_r;
#define ESP_PERMITIDOS   "spa"     /* s <seg> buzzer, p <grados> obturador, a 0/1 buzzer automático */
static int               cmd_desde_esp = 0;

/* Estado de los servos */
/* Ángulos medidos el 14/12/2026 con linterna UV fija (barrido_obturador.ps1): el disco tapa
 * por completo el sensor entre 85° y 95° (tapado parcial 70–110°) y lo deja libre de 0° a 65°
 * y de 115° a 180° (segundo barrido, con el brazo ya fijo). */
/* Barrido automático (15/12/2026): empieza en 180° (obt_inicio) y gira en sentido horario
 * (ángulo bajando) hasta 0° (obt_cerrado); pausa, vuelve a 180°, pausa, y repite.
 * Durante el barrido, A0 dice si el disco tapa el sensor (ver obt_detectar). */
#define OBT_VEL_IR  20.0f         /* °/s para llegar al inicio cuando se activa el barrido */
static float obt_inicio = 180.0f, obt_cerrado = 0.0f, obt_vel = 2.0f, obt_ang = 40.0f;
/* Detección tapado / destapado: A0 se compara con el máximo visto desde que se activó el barrido
 * (= sensor libre). Tapado si A0 < z + 30 % del rango; destapado si A0 > z + 60 % (histéresis). */
#define TAPA_FRAC     0.30f
#define DESTAPA_FRAC  0.60f
#define TAPA_LUZ_MIN  500.0f      /* mV sobre z: con menos rango no hay luz suficiente para decidir */
static float obt_a0_max = 0.0f, obt_a0_filt = -1.0f;
static int   obt_tapado = -1;     /* -1 sin decidir, 0 destapado, 1 tapado */
static int   obt_barrido = 0, obt_fase = 0;      /* fase: 0 cerrando, 1 pausa, 2 volviendo, 3 pausa, 4 yendo al inicio */
static uint32_t obt_t_pausa = 0;
/* Sentido normal: sin UV (A0 = aguja_a0_min) apunta a 0° y sube hasta 180° con A0 = aguja_a0_max.
 * 'i' la invierte (180° -> 0°). */
static float aguja_ang = 0.0f;
static int   aguja_invertida = 0;
static float aguja_manual = -1.0f;   /* >= 0: la aguja va a ese ángulo en vez de seguir el nivel */
/* Aguja proporcional (por defecto): A0 = aguja_a0_min -> 0°, A0 = aguja_a0_max -> 180°.
 * Valores medidos el 14/12/2026: oscuridad V_UV = 1,005 V (A0 ≈ 160 mV) y mediodía
 * V_UV = 1,464 V (A0 ≈ 1531 mV con G = 2,983 y V_off = 1,43 V). */
static int   aguja_prop = 1;         /* 1 = proporcional a A0, 0 = 4 sectores según el nivel */
static float aguja_a0_min = 160.0f, aguja_a0_max = 1531.0f;
static float aguja_a0_filt = -1.0f;  /* A0 filtrado (media móvil exponencial, ~0,15 s) */
static int32_t adc_mv(void);

/* Índice UV */
#define VREFINT_CAL (*(const uint16_t *)0x1FFF7A2AU)  /* lectura de VREFINT a 3,3 V, de fábrica */
#define UV_SAT_MV   3200          /* por encima, A0 está cerca de saturar */
/* Curva A0 = z + UV_A · IUV^UV_B, ajustada contra el IUV de cielo despejado de CAMS (14 y 15/12/2026,
 * 10 horas, error típico 0,51 IUV y máximo 0,98). Es la misma que usa el VI de LabVIEW. */
#define UV_A        484.5f        /* mV */
#define UV_B        0.417f
/* Etapa UV: V_acond = G·V_UV − (G−1)·V_off, con G = 1 + Rf/Rg (Rf 19,14 kΩ, Rg 9,65 kΩ medidas).
 * Si se cambia la etapa (opción B), actualizar estas dos constantes. */
#define ETAPA_G     2.983f
#define ETAPA_VOFF  1.43f         /* V, medido en el pin 7 del MCP6002 */
static float uv_cero = 160.0f;    /* A0 en oscuridad (mV) */

static float uv_iuv(float a0_mv)
{
    float x = (a0_mv - uv_cero) / UV_A;
    return (x <= 0.0f) ? 0.0f : powf(x, 1.0f / UV_B);
}

void Error_Handler(void);
static void SystemClock_Config(void);
static void GPIO_Init(void);
static void USART2_Init(void);
static void USART6_Init(void);
static void ADC1_Init(void);
static void I2C1_Init(void);
static void TIM1_Init(void);
static void TIM3_Init(void);

static void servo_set(uint32_t canal, float grados)
{
    if (grados < 0.0f) grados = 0.0f;
    if (grados > 180.0f) grados = 180.0f;
    uint32_t us = PULSO_MIN_US + (uint32_t)(grados * (PULSO_MAX_US - PULSO_MIN_US) / 180.0f + 0.5f);
    __HAL_TIM_SET_COMPARE(&htim1, canal, us);
}

static float acercar(float actual, float objetivo, float paso)
{
    if (actual < objetivo) return (objetivo - actual < paso) ? objetivo : actual + paso;
    return (actual - objetivo < paso) ? objetivo : actual - paso;
}

static void buzzer_set(int sonar)
{
    uint32_t ccr = 0;
    if (sonar) ccr = BUZZER_PASIVO ? (htim3.Init.Period + 1) / 2   /* tono: 50 % */
                                   : htim3.Init.Period + 1;        /* activo: nivel alto fijo */
    __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_1, ccr);
}

/* Llamar seguido con el nivel actual (0..3). */
static void buzzer_actualizar(int nivel)
{
    uint32_t ahora = HAL_GetTick();
    if (buzzer_manual) {                          /* alarma mandada desde LabVIEW (comando s) */
        if ((int32_t)(ahora - buzzer_manual_fin) < 0) return;
        buzzer_manual = 0;
        if (!buzzer_sonando) buzzer_set(0);
    }
    if (nivel == 3) {
        buzzer_t_fuera = ahora;
        if (buzzer_armado && buzzer_on) {
            buzzer_sonando = 1; buzzer_armado = 0; buzzer_t_ini = ahora;
            buzzer_set(1);
        }
    } else if (ahora - buzzer_t_fuera >= BUZZER_REARME_MS) {
        buzzer_armado = 1;
    }
    if (buzzer_sonando && (ahora - buzzer_t_ini >= BUZZER_MS || !buzzer_on)) {
        buzzer_sonando = 0;
        buzzer_set(0);
    }
}

/* Llamar seguido: mueve el obturador y la aguja según el tiempo transcurrido. */
static void servos_actualizar(int nivel)
{
    static uint32_t t_ant = 0;
    uint32_t ahora = HAL_GetTick();
    buzzer_actualizar(nivel);                     /* también corre durante 'm' y 'x' */
    if (ahora - t_ant < 20) return;               /* una vez por periodo de PWM */
    float dt = (ahora - t_ant) / 1000.0f;
    if (dt > 0.2f) dt = 0.2f;
    t_ant = ahora;

    if (obt_barrido) {
        float paso = obt_vel * dt;
        switch (obt_fase) {
        case 0: obt_ang = acercar(obt_ang, obt_cerrado, paso);
                if (obt_ang == obt_cerrado) { obt_fase = 1; obt_t_pausa = ahora; } break;
        case 1: if (ahora - obt_t_pausa >= PAUSA_MS) obt_fase = 2; break;
        case 2: obt_ang = acercar(obt_ang, obt_inicio, paso);
                if (obt_ang == obt_inicio) { obt_fase = 3; obt_t_pausa = ahora; } break;
        case 4: obt_ang = acercar(obt_ang, obt_inicio, OBT_VEL_IR * dt);
                if (obt_ang == obt_inicio) { obt_fase = 3; obt_t_pausa = ahora; } break;
        default: if (ahora - obt_t_pausa >= PAUSA_MS) obt_fase = 0; break;
        }
    }
    servo_set(TIM_CHANNEL_1, obt_ang);

    float objetivo;
    if (aguja_prop) {
        int32_t mv = adc_mv();
        if (mv >= 0)
            aguja_a0_filt = (aguja_a0_filt < 0.0f) ? (float)mv : aguja_a0_filt + 0.12f * ((float)mv - aguja_a0_filt);
        float f = (aguja_a0_filt - aguja_a0_min) / (aguja_a0_max - aguja_a0_min);
        if (f < 0.0f) f = 0.0f;
        if (f > 1.0f) f = 1.0f;
        objetivo = 180.0f * f;
    } else {
        objetivo = 22.5f + 45.0f * (float)nivel;
    }
    if (aguja_invertida) objetivo = 180.0f - objetivo;
    if (aguja_manual >= 0.0f) objetivo = aguja_manual;   /* comando n <g>: prueba / montaje */
    else if (aguja_prop && objetivo - aguja_ang < 1.0f && aguja_ang - objetivo < 1.0f)
        objetivo = aguja_ang;                              /* banda muerta de 1°: sin temblor */
    aguja_ang = acercar(aguja_ang, objetivo, AGUJA_VEL * dt);
    servo_set(TIM_CHANNEL_2, aguja_ang);
}

/* Temperatura en kelvin (0,02 K por bit). Devuelve <0 si falla la lectura o el sensor marca error. */
/* Si el MLX deja de responder (cable suelto, bus trabado con SDA en bajo, BUSY pegado), se
 * reinicia el periférico y se liberan las líneas (i2c_bus_clear) como mucho una vez por segundo.
 * Así el sensor vuelve solo al reconectarlo, sin reiniciar la Nucleo. */
static uint32_t mlx_t_recup = 0;
static uint32_t mlx_recuperaciones = 0;
static void mlx_recuperar(void)
{
    uint32_t t = HAL_GetTick();
    if (mlx_recuperaciones != 0 && t - mlx_t_recup < 1000) return;
    mlx_t_recup = t;
    mlx_recuperaciones++;
    HAL_I2C_DeInit(&hi2c1);
    I2C1_Init();
}

/* TOBJ calibrada (°C) a partir de la TOBJ del sensor (°C). */
static float tobj_cal(float to_c) { return IR_CAL_M * to_c + IR_CAL_B; }

static float mlx_kelvin(uint8_t reg)
{
    uint8_t b[3];
    if (HAL_I2C_Mem_Read(&hi2c1, MLX_ADDR, reg, I2C_MEMADD_SIZE_8BIT, b, 3, 100) != HAL_OK) {
        mlx_recuperar();
        return -1.0f;
    }
    uint16_t raw = (uint16_t)((b[1] << 8) | b[0]);
    if (raw & 0x8000) return -2.0f;
    return raw * 0.02f;
}

void SysTick_Handler(void) { HAL_IncTick(); }
void USART2_IRQHandler(void) { HAL_UART_IRQHandler(&huart2); }
void USART6_IRQHandler(void) { HAL_UART_IRQHandler(&huart6); }

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *h)
{
    if (h->Instance == USART6) {
        rx6_buf[rx6_w % sizeof(rx6_buf)] = rx6_byte;
        rx6_w++;
        HAL_UART_Receive_IT(&huart6, &rx6_byte, 1);
        return;
    }
    if (h->Instance != USART2) return;
    rx_buf[rx_w % sizeof(rx_buf)] = rx_byte;
    rx_w++;
    HAL_UART_Receive_IT(&huart2, &rx_byte, 1);
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *h)
{
    if (h->Instance == USART2) HAL_UART_Receive_IT(&huart2, &rx_byte, 1);
    if (h->Instance == USART6) HAL_UART_Receive_IT(&huart6, &rx6_byte, 1);
}

void EXTI15_10_IRQHandler(void)
{
    HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_11);
    HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_12);
}

void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
    if (pin == GPIO_PIN_11 || pin == GPIO_PIN_12) hubo_cambio = 1;
}

static void uart_puts(const char *s)
{
    HAL_UART_Transmit(&huart2, (uint8_t *)s, (uint16_t)strlen(s), 200);
}

static void latido(void)
{
    static uint32_t t = 0;
    if (HAL_GetTick() - t >= 250) {
        t = HAL_GetTick();
        HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);
        HAL_GPIO_TogglePin(GPIOH, GPIO_PIN_1);
    }
}

static int32_t adc_mv(void)
{
    uint32_t acc = 0;
    for (int i = 0; i < N_PROM; i++) {
        HAL_ADC_Start(&hadc1);
        if (HAL_ADC_PollForConversion(&hadc1, 10) != HAL_OK) { HAL_ADC_Stop(&hadc1); return -1; }
        acc += HAL_ADC_GetValue(&hadc1);
        HAL_ADC_Stop(&hadc1);
    }
    uint32_t raw = (acc + N_PROM / 2) / N_PROM;
    return (int32_t)((raw * VREF_MV + 2047) / 4095);
}

/* Promedio de N_PROM conversiones de un canal (con una conversión descartada al cambiar de
 * canal) y deja configurado otra vez PA0. Devuelve el promedio en cuentas, o <0 si falla. */
static float adc_canal_prom(uint32_t canal)
{
    ADC_ChannelConfTypeDef ch = {0};
    ch.Channel = canal; ch.Rank = 1; ch.SamplingTime = ADC_SAMPLETIME_480CYCLES;
    HAL_ADC_ConfigChannel(&hadc1, &ch);
    uint32_t acc = 0;
    int ok = 1;
    for (int i = 0; i <= N_PROM; i++) {
        HAL_ADC_Start(&hadc1);
        if (HAL_ADC_PollForConversion(&hadc1, 10) != HAL_OK) { ok = 0; HAL_ADC_Stop(&hadc1); break; }
        uint32_t v = HAL_ADC_GetValue(&hadc1);
        HAL_ADC_Stop(&hadc1);
        if (i > 0) acc += v;                       /* la primera se descarta */
    }
    ch.Channel = ADC_CHANNEL_0;
    HAL_ADC_ConfigChannel(&hadc1, &ch);
    return ok ? (float)acc / N_PROM : -1.0f;
}

/* A0 en mV usando la VDDA real (VREFINT): no depende de que el USB dé 3,30 V exactos. */
static int uv_leer(float *a0_mv, float *vdda_mv)
{
    float vr = adc_canal_prom(ADC_CHANNEL_VREFINT);
    float a0 = adc_canal_prom(ADC_CHANNEL_0);
    if (vr <= 0.0f || a0 < 0.0f) return 0;
    *vdda_mv = 3300.0f * VREFINT_CAL / vr;
    *a0_mv   = a0 * *vdda_mv / 4095.0f;
    return 1;
}

/* ---- Bitácora en flash: sector 7 (0x08060000, 128 KB), fuera del programa ----
 * DESACTIVADA desde el 15/12/2026: la calibración UV ya terminó, así que el firmware ya no escribe
 * en la flash. Solo se conserva la lectura (g) de lo que quedó guardado y el borrado (e 1).
 * Formato: 8 bytes por registro = minuto, promedio (0,1 mV), mínimo y máximo de A0; 0xFFFE marca sesión. */
#define BIT_BASE    0x08060000U
#define BIT_FIN     0x08080000U
#define BIT_SESION  0xFFFEU

static void bit_flags_limpiar(void)
{
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP | FLASH_FLAG_OPERR | FLASH_FLAG_WRPERR |
                           FLASH_FLAG_PGAERR | FLASH_FLAG_PGPERR | FLASH_FLAG_PGSERR);
}

/* Borra el sector 7 (tarda 1–2 s; el micro se detiene mientras tanto). */
static int bit_borrar(void)
{
    HAL_FLASH_Unlock();
    bit_flags_limpiar();
    while (FLASH->SR & FLASH_SR_BSY) { }
    FLASH->CR &= ~(FLASH_CR_PSIZE | FLASH_CR_SNB);
    FLASH->CR |= FLASH_CR_PSIZE_1 | FLASH_CR_SER | (7U << FLASH_CR_SNB_Pos);   /* palabra, sector 7 */
    FLASH->CR |= FLASH_CR_STRT;
    while (FLASH->SR & FLASH_SR_BSY) { }
    FLASH->CR &= ~(FLASH_CR_SER | FLASH_CR_SNB);
    int ok = (FLASH->SR & (FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR)) == 0;
    HAL_FLASH_Lock();
    __HAL_FLASH_DATA_CACHE_DISABLE();          /* que no queden datos viejos en la caché */
    __HAL_FLASH_DATA_CACHE_RESET();
    __HAL_FLASH_DATA_CACHE_ENABLE();
    return ok;
}

static void uart_puts(const char *s);

/* Comando g: vuelca toda la bitácora por serial como CSV. */
static void bit_descargar(void)
{
    char s[64];
    uint32_t n = 0;
    uint16_t ses = 0;
    uart_puts("BITACORA_INICIO\r\nsesion,minuto,A0_prom_mV,A0_min_mV,A0_max_mV\r\n");
    for (uint32_t a = BIT_BASE; a < BIT_FIN; a += 8U) {
        uint32_t w0 = *(volatile uint32_t *)a, w1 = *(volatile uint32_t *)(a + 4U);
        if (w0 == 0xFFFFFFFFU && w1 == 0xFFFFFFFFU) break;
        if ((w0 & 0xFFFFU) == BIT_SESION) { ses = (uint16_t)(w0 >> 16); continue; }
        snprintf(s, sizeof(s), "%u,%lu,%.1f,%lu,%lu\r\n", ses, (unsigned long)(w0 & 0xFFFFU),
                 (w0 >> 16) / 10.0f, (unsigned long)(w1 & 0xFFFFU), (unsigned long)(w1 >> 16));
        uart_puts(s);
        n++;
    }
    snprintf(s, sizeof(s), "BITACORA_FIN,%lu registros\r\n", (unsigned long)n);
    uart_puts(s);
}

static int nivel_hw(void)
{
    int y1 = HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_12) == GPIO_PIN_SET;
    int y0 = HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_11) == GPIO_PIN_SET;
    return (y1 << 1) | y0;
}

/* Con histéresis, un voltaje cercano a un umbral admite dos niveles: el rango [min, max]. */
static void nivel_adc(int32_t mv, int *min, int *max)
{
    *min = 0; *max = 0;
    for (int k = 0; k < 3; k++) {
        if (mv > U_SUBE[k] + MARGEN_MV) (*min)++;
        if (mv > U_BAJA[k] - MARGEN_MV) (*max)++;
    }
}

static void uart_puts(const char *s);

static void mostrar_config(void)
{
    char s[200];
    snprintf(s, sizeof(s),
             "Obturador: barrido %.0f->%.0f (horario) vel=%.1f °/s barrido=%s ahora=%.1f° | Aguja: %s, ahora=%.1f°\r\n",
             obt_inicio, obt_cerrado, obt_vel, obt_barrido ? "SI" : "NO", obt_ang,
             aguja_manual >= 0.0f ? "MANUAL (n)" : (aguja_invertida ? "invertida" : "normal"), aguja_ang);
    uart_puts(s);
    if (aguja_prop)
        snprintf(s, sizeof(s), "Aguja PROPORCIONAL: A0=%.0f mV -> 0 grados, A0=%.0f mV -> 180 grados (w/y cambian, q = sectores)\r\n",
                 aguja_a0_min, aguja_a0_max);
    else
        snprintf(s, sizeof(s), "Aguja por SECTORES del nivel (q = proporcional)\r\n");
    uart_puts(s);
    snprintf(s, sizeof(s), "UV: IUV = ((A0 - %.1f) / %.1f) ^ (1 / %.3f)  (calibrada contra CAMS 14-15/12)\r\n",
             uv_cero, UV_A, UV_B);
    uart_puts(s);
    snprintf(s, sizeof(s), "Buzzer (PA6): %s, suena %d s al entrar a Extremo\r\n",
             buzzer_on ? "ACTIVADO" : "DESACTIVADO", BUZZER_MS / 1000);
    uart_puts(s);
}

static int  nivel_hw(void);
static void latido(void);

/* Raíz cuadrada con la instrucción VSQRT de la FPU (evita depender de libm). */
static float raiz(float x)
{
    if (x <= 0.0f) return 0.0f;
    float r;
    __asm volatile ("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x));
    return r;
}

/* 20 lecturas cada 250 ms: media y desviación estándar (para calibrar contra un termómetro). */
static void medir_promedio(void)
{
    const int N = 20;
    float sa = 0, sa2 = 0, so = 0, so2 = 0, ref_a = 0, ref_o = 0;
    int ok = 0;
    char s[200];
    uart_puts("Midiendo 20 lecturas (5 s), no muevas el sensor...\r\n");
    for (int i = 0; i < N; i++) {
        uint32_t t0 = HAL_GetTick();
        while (HAL_GetTick() - t0 < 250) { latido(); servos_actualizar(nivel_hw()); }
        float ta = mlx_kelvin(MLX_TA), to = mlx_kelvin(MLX_TOBJ);
        if (ta <= 0.0f || to <= 0.0f) continue;
        ta -= 273.15f; to -= 273.15f;
        /* Se acumulan desviaciones respecto a la primera lectura: evita perder precisión en float. */
        if (ok == 0) { ref_a = ta; ref_o = to; }
        float xa = ta - ref_a, xo = to - ref_o;
        sa += xa; sa2 += xa * xa; so += xo; so2 += xo * xo; ok++;
    }
    if (ok < 2) { uart_puts("Sin lecturas validas del MLX90614\r\n"); return; }
    float ma_d = sa / ok, mo_d = so / ok;
    float da  = raiz((sa2 - ok * ma_d * ma_d) / (ok - 1));
    float dob = raiz((so2 - ok * mo_d * mo_d) / (ok - 1));
    float ma = ref_a + ma_d, mo = ref_o + mo_d;
    float tak = ma + 273.15f, tok = mo + 273.15f;
    float ta4 = tak * tak * tak * tak, to4 = tok * tok * tok * tok;
    snprintf(s, sizeof(s),
             "MEDICION (n=%d): TAMB=%.2f +/- %.2f C | TOBJ=%.2f +/- %.2f C calibrada (desv. std; incert. de la media %.3f C; sensor %.2f C) | q_neta=%+.1f W/m2\r\n",
             ok, ma, da, tobj_cal(mo), IR_CAL_M * dob, IR_CAL_M * dob / raiz((float)ok), mo, SIGMA * (to4 - ta4));
    uart_puts(s);
}

/* Acumulador de lecturas UV (para 'x' y para el registro 'r'). Igual que en medir_promedio,
 * se acumulan desviaciones respecto a la primera lectura para no perder precisión. */
typedef struct { int n, sat; float ref, s, s2, vdda; } uv_acum_t;

static void uv_acum_agregar(uv_acum_t *a, float mv, float vdda)
{
    if (a->n == 0) a->ref = mv;
    float x = mv - a->ref;
    a->s += x; a->s2 += x * x; a->vdda += vdda; a->n++;
    if (mv > UV_SAT_MV) a->sat++;
}

static void uv_acum_resultado(const uv_acum_t *a, float *media, float *desv, float *vdda)
{
    float md = a->s / a->n;
    *media = a->ref + md;
    *desv  = (a->n > 1) ? raiz((a->s2 - a->n * md * md) / (a->n - 1)) : 0.0f;
    *vdda  = a->vdda / a->n;
}

/* 40 lecturas cada 250 ms (10 s). Imprime media, desviación e incertidumbre de la media. */
static void medir_uv(void)
{
    uv_acum_t a = {0};
    char s[220];
    uart_puts("Midiendo UV: 40 lecturas (10 s), no muevas el sensor ni le hagas sombra...\r\n");
    for (int i = 0; i < 40; i++) {
        uint32_t t0 = HAL_GetTick();
        while (HAL_GetTick() - t0 < 250) { latido(); servos_actualizar(nivel_hw()); }
        float mv, vdda;
        if (uv_leer(&mv, &vdda)) uv_acum_agregar(&a, mv, vdda);
    }
    if (a.n < 2) { uart_puts("Sin lecturas validas del ADC\r\n"); return; }
    float m, d, v;
    uv_acum_resultado(&a, &m, &d, &v);
    snprintf(s, sizeof(s),
             "MEDICION UV (n=%d): A0=%.1f +/- %.1f mV (desv. std; incert. de la media %.2f mV) | VDDA=%.0f mV | V_UV~%.3f V%s\r\n",
             a.n, m, d, d / raiz((float)a.n), v,
             (m / 1000.0f + (ETAPA_G - 1.0f) * ETAPA_VOFF) / ETAPA_G,
             a.sat ? " | OJO: cerca de saturar, no usar" : "");
    uart_puts(s);
    snprintf(s, sizeof(s), "   IUV = %.2f\r\n", uv_iuv(m));
    uart_puts(s);
}

static void procesar_comando(char *l)
{
    float g = strtof(l + 1, NULL);
    switch (l[0]) {
    case 'b': obt_barrido = !obt_barrido; obt_fase = 4;         /* primero va al inicio (180°) */
              obt_a0_max = 0.0f; obt_a0_filt = -1.0f; obt_tapado = -1;
              break;
    case 'p': obt_barrido = 0; obt_ang = g; break;
    case 'o': obt_inicio = g; if (!obt_barrido) obt_ang = g; break;
    case 'c': obt_cerrado = g; break;
    case 'v': if (g > 0.0f) obt_vel = g; break;
    case 'i': aguja_invertida = !aguja_invertida; break;
    case 'n': aguja_manual = (l[1] == '\0') ? -1.0f : (g < 0.0f ? 0.0f : (g > 180.0f ? 180.0f : g)); break;
    case 'q': aguja_prop = !aguja_prop; break;
    case 'w': if (g < aguja_a0_max) aguja_a0_min = g; break;
    case 'y': if (g > aguja_a0_min) aguja_a0_max = g; break;
    case 'm': medir_promedio(); return;
    case 'x': medir_uv(); return;
    case 'z': uv_cero = g; break;
    case 'a': buzzer_on = (l[1] == '\0') ? !buzzer_on : (g != 0.0f); break;
    case 's': if (g > 0.0f) {                       /* alarma desde LabVIEW: s <seg> (máx. 60 s) */
                  if (g > 60.0f) g = 60.0f;
                  buzzer_manual = 1;
                  buzzer_manual_fin = HAL_GetTick() + (uint32_t)(g * 1000.0f);
                  buzzer_set(1);
              } else {                                /* s 0: silenciar */
                  buzzer_manual = 0;
                  buzzer_sonando = 0;
                  buzzer_set(0);
              }
              if (modo_lv) return;
              break;
    case 't': modo_lv = (l[1] == '\0') ? !modo_lv : (g != 0.0f);
              uart_puts(modo_lv ? "MODO_LV ON\r\n" : "MODO_LV OFF\r\n");
              return;
    case 'g': bit_descargar(); return;
    case 'e': if (g == 1.0f) {
                  uart_puts("Borrando la bitacora (1-2 s)...\r\n");
                  uart_puts(bit_borrar() ? "Bitacora borrada.\r\n" : "ERROR al borrar la bitacora.\r\n");
              } else {
                  uart_puts("Para borrar TODA la bitacora escribe: e 1\r\n");
              }
              return;
    case '?': break;
    default:  if (cmd_desde_esp) return;
              uart_puts("Comandos: b, p <g>, o <g>, c <g>, v <g/s>, i, n <g>, q, w <mV>, y <mV>, m, x, z <mV>, a, s <seg>, t, g, e 1, ?\r\n"); return;
    }
    if (cmd_desde_esp) {   /* desde la web: solo un aviso corto (no la configuración completa) */
        if (!modo_lv) { char e[40]; snprintf(e, sizeof(e), ">> ESP32: %s\r\n", l); uart_puts(e); }
        return;
    }
    if (!modo_lv || l[0] == '?') mostrar_config();   /* en modo LabVIEW no se ensucia el flujo CSV */
}

static void leer_comandos_esp(void)
{
    static char linea[24];
    static int len = 0;
    while (rx6_r != rx6_w) {
        char ch = (char)rx6_buf[rx6_r % sizeof(rx6_buf)];
        rx6_r++;
        if (ch == '\r' || ch == '\n') {
            if (len > 0) {
                linea[len] = '\0';
                if (strchr(ESP_PERMITIDOS, linea[0]) != NULL) {
                    cmd_desde_esp = 1; procesar_comando(linea); cmd_desde_esp = 0;
                }
            }
            len = 0;
        } else if (len < (int)sizeof(linea) - 1) {
            linea[len++] = ch;
        } else {
            len = 0;   /* línea demasiado larga: se descarta */
        }
    }
}

static void leer_comandos(void)
{
    static char linea[24];
    static int len = 0;
    while (rx_r != rx_w) {
        char ch = (char)rx_buf[rx_r % sizeof(rx_buf)];
        rx_r++;
        if (ch == '\r' || ch == '\n') {
            if (len > 0) { linea[len] = '\0'; procesar_comando(linea); }
            len = 0;
        } else if (len < (int)sizeof(linea) - 1) {
            linea[len++] = ch;
        }
    }
}

/* ===================== Pantalla OLED 1,3" SH1106 (I2C1, compartido con el MLX) =====================
 * El SH1106 tiene 132 columnas de RAM y el panel muestra las 128 del centro: offset de 2 columnas.
 * Bus a 100 kHz (el MLX90614 no admite más): una página = 128 bytes ≈ 12 ms, así que se manda una
 * página por vuelta del lazo y nunca se bloquea más de eso. */
#define OLED_W 128
static uint8_t  oled_fb[8][OLED_W];
static uint16_t oled_addr = 0;        /* 0 = no encontrada */
static int      oled_pag  = 8;        /* página por enviar (8 = nada pendiente) */
static uint32_t oled_t_busca = 0;

/* Fuente 5x7 (ASCII 32..126) + 127 = signo de grado */
static const uint8_t FUENTE[96][5] = {
 {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},{0x14,0x7F,0x14,0x7F,0x14},
 {0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},{0x36,0x49,0x55,0x22,0x50},{0x00,0x05,0x03,0x00,0x00},
 {0x00,0x1C,0x22,0x41,0x00},{0x00,0x41,0x22,0x1C,0x00},{0x08,0x2A,0x1C,0x2A,0x08},{0x08,0x08,0x3E,0x08,0x08},
 {0x00,0x50,0x30,0x00,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x60,0x60,0x00,0x00},{0x20,0x10,0x08,0x04,0x02},
 {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},
 {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
 {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},{0x00,0x36,0x36,0x00,0x00},{0x00,0x56,0x36,0x00,0x00},
 {0x08,0x14,0x22,0x41,0x00},{0x14,0x14,0x14,0x14,0x14},{0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x51,0x09,0x06},
 {0x32,0x49,0x79,0x41,0x3E},{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
 {0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x49,0x49,0x7A},
 {0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},
 {0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
 {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},
 {0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
 {0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},{0x00,0x7F,0x41,0x41,0x00},
 {0x02,0x04,0x08,0x10,0x20},{0x00,0x41,0x41,0x7F,0x00},{0x04,0x02,0x01,0x02,0x04},{0x40,0x40,0x40,0x40,0x40},
 {0x00,0x01,0x02,0x04,0x00},{0x20,0x54,0x54,0x54,0x78},{0x7F,0x48,0x44,0x44,0x38},{0x38,0x44,0x44,0x44,0x20},
 {0x38,0x44,0x44,0x48,0x7F},{0x38,0x54,0x54,0x54,0x18},{0x08,0x7E,0x09,0x01,0x02},{0x0C,0x52,0x52,0x52,0x3E},
 {0x7F,0x08,0x04,0x04,0x78},{0x00,0x44,0x7D,0x40,0x00},{0x20,0x40,0x44,0x3D,0x00},{0x7F,0x10,0x28,0x44,0x00},
 {0x00,0x41,0x7F,0x40,0x00},{0x7C,0x04,0x18,0x04,0x78},{0x7C,0x08,0x04,0x04,0x78},{0x38,0x44,0x44,0x44,0x38},
 {0x7C,0x14,0x14,0x14,0x08},{0x08,0x14,0x14,0x18,0x7C},{0x7C,0x08,0x04,0x04,0x08},{0x48,0x54,0x54,0x54,0x20},
 {0x04,0x3F,0x44,0x40,0x20},{0x3C,0x40,0x40,0x20,0x7C},{0x1C,0x20,0x40,0x20,0x1C},{0x3C,0x40,0x30,0x40,0x3C},
 {0x44,0x28,0x10,0x28,0x44},{0x0C,0x50,0x50,0x50,0x3C},{0x44,0x64,0x54,0x4C,0x44},{0x00,0x08,0x36,0x41,0x00},
 {0x00,0x00,0x7F,0x00,0x00},{0x00,0x41,0x36,0x08,0x00},{0x08,0x04,0x08,0x10,0x08},{0x00,0x06,0x09,0x09,0x06},
};

static int oled_cmd(const uint8_t *c, uint16_t n)
{
    return HAL_I2C_Mem_Write(&hi2c1, oled_addr, 0x00, I2C_MEMADD_SIZE_8BIT, (uint8_t *)c, n, 20) == HAL_OK;
}

static void oled_buscar(void)
{
    static const uint8_t INIT[] = {
        0xAE,             /* apagada mientras se configura */
        0xD5, 0x80,       /* reloj */
        0xA8, 0x3F,       /* 64 filas */
        0xD3, 0x00,       /* sin desplazamiento vertical */
        0x40,             /* línea de inicio 0 */
        0xAD, 0x8B,       /* convertidor DC-DC interno encendido */
        0xA0, 0xC0,       /* girada 180° (como quedó montada; la normal es 0xA1, 0xC8) */
        0xDA, 0x12,
        0x81, 0xCF,       /* contraste */
        0xD9, 0x22, 0xDB, 0x35,
        0xA4, 0xA6,       /* muestra la RAM, sin invertir */
        0xAF              /* encender */
    };
    oled_t_busca = HAL_GetTick();
    oled_addr = 0;
    if      (HAL_I2C_IsDeviceReady(&hi2c1, 0x3C << 1, 2, 5) == HAL_OK) oled_addr = 0x3C << 1;
    else if (HAL_I2C_IsDeviceReady(&hi2c1, 0x3D << 1, 2, 5) == HAL_OK) oled_addr = 0x3D << 1;
    if (oled_addr && !oled_cmd(INIT, sizeof(INIT))) oled_addr = 0;
    oled_pag = 8;
}

static void oled_txt(int x, int pag, const char *t, int esc)   /* esc 1 = 6x8 px, 2 = 12x16 px */
{
    for (; *t && x <= OLED_W - 6 * esc; t++, x += 6 * esc) {
        unsigned char c = (unsigned char)*t;
        if (c == 0xB0) c = 127;                       /* '°' en Latin-1 */
        if (c < 32 || c > 127) c = '?';
        const uint8_t *g = FUENTE[c - 32];
        for (int col = 0; col < 5; col++) {
            uint8_t b = g[col];
            if (esc == 1) { if (pag < 8) oled_fb[pag][x + col] = b; continue; }
            uint16_t w = 0;                            /* estirar 8 -> 16 bits en vertical */
            for (int k = 0; k < 8; k++) if (b & (1 << k)) w |= (uint16_t)(3u << (2 * k));
            for (int dx = 0; dx < 2; dx++) {
                if (pag < 8)     oled_fb[pag][x + 2 * col + dx]     = (uint8_t)w;
                if (pag + 1 < 8) oled_fb[pag + 1][x + 2 * col + dx] = (uint8_t)(w >> 8);
            }
        }
    }
}

/* Arma la pantalla con los datos del ciclo de 500 ms y deja pendiente su envío. */
static void oled_dibujar(int nivel, float iuv, int uv_ok, int ir_ok, float ta_c, float to_c, float q,
                         int alarma, int disc)
{
    char t[24];
    if (!oled_addr) {
        if (HAL_GetTick() - oled_t_busca > 5000) oled_buscar();
        if (!oled_addr) return;
    }
    if (oled_pag < 8) return;                         /* la anterior aún no termina de salir */
    memset(oled_fb, 0, sizeof(oled_fb));
    oled_txt(0, 0, "RADIOMETRO UV/IR", 1);
    if (uv_ok) snprintf(t, sizeof(t), "IUV %4.1f", iuv); else snprintf(t, sizeof(t), "IUV  --");
    oled_txt(0, 1, t, 2);
    snprintf(t, sizeof(t), "Nivel: %s", NOMBRE[nivel & 3]);
    oled_txt(0, 3, t, 1);
    if (ir_ok) {
        snprintf(t, sizeof(t), "TOBJ %6.2f \xB0" "C", to_c); oled_txt(0, 4, t, 1);
        snprintf(t, sizeof(t), "TAMB %6.2f \xB0" "C", ta_c); oled_txt(0, 5, t, 1);
        snprintf(t, sizeof(t), "q   %+7.1f W/m2", q);    oled_txt(0, 6, t, 1);
    } else {
        oled_txt(0, 4, "IR: sin lectura", 1);
        oled_txt(0, 5, "(revisar MLX)", 1);
    }
    if (alarma)    oled_txt(0, 7, "!! ALARMA UV !!", 1);
    else if (disc) oled_txt(0, 7, "DISCREPANCIA", 1);
    else           oled_txt(0, 7, "OK", 1);
    if (alarma) for (int x = 0; x < OLED_W; x++) oled_fb[7][x] ^= 0xFF;   /* franja invertida */
    oled_pag = 0;
}

/* Envía una página pendiente (llamar en cada vuelta del lazo). */
static void oled_tick(void)
{
    if (!oled_addr || oled_pag >= 8) return;
    uint8_t c[3] = { (uint8_t)(0xB0 | oled_pag), 0x02, 0x10 };   /* página, columna 2 (offset SH1106) */
    if (!oled_cmd(c, 3) ||
        HAL_I2C_Mem_Write(&hi2c1, oled_addr, 0x40, I2C_MEMADD_SIZE_8BIT, oled_fb[oled_pag], OLED_W, 30) != HAL_OK) {
        oled_addr = 0; oled_pag = 8;                   /* se perdió: reintentar en 5 s */
        return;
    }
    oled_pag++;
}

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    GPIO_Init();
    USART2_Init();
    USART6_Init();
    ADC1_Init();
    I2C1_Init();
    TIM1_Init();
    TIM3_Init();
    HAL_UART_Receive_IT(&huart2, &rx_byte, 1);
    HAL_UART_Receive_IT(&huart6, &rx6_byte, 1);
    HAL_Delay(250);   /* el MLX90614 entrega su primer dato ~250 ms tras encender */

    uart_puts("\r\n=== Radiometro: nivel UV (Y1=PC12, Y0=PC11) + IR + servos ===\r\n");
    {   /* Emisividad guardada en la EEPROM del MLX90614 (dirección 0x04 -> comando 0x24) */
        uint8_t b[3];
        char e[80];
        if (HAL_I2C_Mem_Read(&hi2c1, MLX_ADDR, 0x24, I2C_MEMADD_SIZE_8BIT, b, 3, 100) == HAL_OK) {
            uint16_t raw = (uint16_t)((b[1] << 8) | b[0]);
            snprintf(e, sizeof(e), "MLX90614: emisividad en EEPROM = %.3f (raw 0x%04X)\r\n", raw / 65535.0f, raw);
        } else {
            snprintf(e, sizeof(e), "MLX90614: no responde en I2C (PB8/PB9)\r\n");
        }
        uart_puts(e);
    }
    oled_buscar();
    uart_puts(oled_addr ? "OLED SH1106: encontrada\r\n" : "OLED: no encontrada (se reintenta cada 5 s)\r\n");
    mostrar_config();

    char s[220];
    int anterior = -1, fallas_seguidas = 0;
    uint32_t t_rep = HAL_GetTick();

    uint32_t t_tapa = HAL_GetTick();
    for (;;) {
        latido();
        leer_comandos();
        leer_comandos_esp();
        servos_actualizar(nivel_hw());
        oled_tick();

        /* Durante el barrido: ¿el disco tapa el sensor?  Cada 50 ms, A0 filtrado contra el máximo. */
        if (obt_barrido && HAL_GetTick() - t_tapa >= 50) {
            t_tapa = HAL_GetTick();
            int32_t a = adc_mv();
            if (a >= 0) {
                obt_a0_filt = (obt_a0_filt < 0.0f) ? (float)a : obt_a0_filt + 0.3f * ((float)a - obt_a0_filt);
                if (obt_a0_filt > obt_a0_max) obt_a0_max = obt_a0_filt;
                float rango = obt_a0_max - uv_cero;
                /* Mientras va al inicio (fase 4) solo aprende el máximo: pasa por la zona libre. */
                if (obt_fase != 4 && rango >= TAPA_LUZ_MIN) {
                    int nuevo = obt_tapado;
                    if (obt_a0_filt < uv_cero + TAPA_FRAC * rango)         nuevo = 1;
                    else if (obt_a0_filt > uv_cero + DESTAPA_FRAC * rango) nuevo = 0;
                    if (nuevo != obt_tapado) {
                        obt_tapado = nuevo;
                        if (!modo_lv) {
                            snprintf(s, sizeof(s), ">> OBTURADOR: %s en %.1f° (A0=%.0f mV, libre=%.0f mV, %s)\r\n",
                                     nuevo ? "TAPADO" : "DESTAPADO", obt_ang, obt_a0_filt, obt_a0_max,
                                     obt_fase == 0 ? "bajando" : (obt_fase == 2 ? "subiendo" : "quieto"));
                            uart_puts(s);
                        }
                    }
                }
            }
        }

        if (hubo_cambio) {
            uint32_t t0 = HAL_GetTick();
            while (HAL_GetTick() - t0 < ESTABLE_MS) { }
            hubo_cambio = 0;
            int n = nivel_hw();
            if (n != anterior && !modo_lv) {
                snprintf(s, sizeof(s), ">> CAMBIO: %s -> %s (Y1Y0=%d%d) con A0=%ld mV, obturador en %.1f°\r\n",
                         anterior < 0 ? "?" : NOMBRE[anterior], NOMBRE[n],
                         (n >> 1) & 1, n & 1, (long)adc_mv(), obt_ang);
                uart_puts(s);
                anterior = n;
            }
        }

        if (HAL_GetTick() - t_rep < 500) continue;
        t_rep = HAL_GetTick();

        int n = nivel_hw();
        anterior = n;
        int32_t mv = adc_mv();
        int lo, hi;
        nivel_adc(mv, &lo, &hi);
        /* A0 pasa por el filtro RC y se atrasa ~15 ms: se exige que la falla se repita. */
        fallas_seguidas = (n < lo || n > hi) ? fallas_seguidas + 1 : 0;

        /* Línea CSV "D,..." (formato fijo, ver GUIA_LABVIEW.md). Sale SIEMPRE por USART6 (PC6) hacia
         * el ESP32-C5, y por USART2 solo en modo LabVIEW (t 1). El MLX se lee una sola vez por ciclo. */
        float mvc, vdda;
        int uv_ok = uv_leer(&mvc, &vdda);
        if (!uv_ok) mvc = (float)mv;
        float ta = mlx_kelvin(MLX_TA), to = mlx_kelvin(MLX_TOBJ);
        int ir_ok = (ta > 0.0f && to > 0.0f);
        {
            float vuv = (mvc / 1000.0f + (ETAPA_G - 1.0f) * ETAPA_VOFF) / ETAPA_G;
            float q = ir_ok ? SIGMA * (to * to * to * to - ta * ta * ta * ta) : 0.0f;
            snprintf(s, sizeof(s), "D,%lu,%.1f,%.4f,%d,%.1f,%.1f,%.2f,%.2f,%.1f,%d,%d\r\n",
                     (unsigned long)HAL_GetTick(), mvc, vuv, n, obt_ang, aguja_ang,
                     ir_ok ? ta - 273.15f : -999.0f, ir_ok ? tobj_cal(to - 273.15f) : -999.0f, q,
                     (buzzer_sonando || buzzer_manual) ? 1 : 0, fallas_seguidas >= 2 ? 1 : 0);
            HAL_UART_Transmit(&huart6, (uint8_t *)s, (uint16_t)strlen(s), 50);
            oled_dibujar(n, uv_iuv(mvc), uv_ok, ir_ok, ta - 273.15f, ir_ok ? tobj_cal(to - 273.15f) : 0.0f, q,
                         (n == 3 || buzzer_sonando || buzzer_manual), fallas_seguidas >= 2);
            if (modo_lv) { uart_puts(s); continue; }
        }

        snprintf(s, sizeof(s), "Nivel: %-8s (Y1Y0=%d%d) | A0=%4ld mV -> ADC: %s%s%s | obt=%5.1f° %s| aguja=%5.1f° | %s\r\n",
                 NOMBRE[n], (n >> 1) & 1, n & 1, (long)mv,
                 NOMBRE[lo], lo != hi ? " o " : "", lo != hi ? NOMBRE[hi] : "", obt_ang,
                 !obt_barrido ? "" : (obt_tapado == 1 ? "TAPADO " : (obt_tapado == 0 ? "DESTAPADO " : "(sin luz) ")),
                 aguja_ang,
                 fallas_seguidas >= 2 ? "DISCREPANCIA: revisar LM339/compuertas/cables" : "OK");
        uart_puts(s);
        if (uv_ok) {   /* la calibración se hizo con A0 corregido por VDDA: usar lo mismo */
            snprintf(s, sizeof(s), "   UV: A0=%.1f mV (VDDA=%.0f mV) -> IUV = %.1f\r\n",
                     mvc, vdda, uv_iuv(mvc));
            uart_puts(s);
        }

        if (ir_ok) {
            float ta4 = ta * ta * ta * ta, to4 = to * to * to * to;
            float q   = SIGMA * (to4 - ta4);
            snprintf(s, sizeof(s),
                     "   IR: TAMB=%.2f C  TOBJ=%.2f C (sensor %.2f) dT=%+.2f C | q_neta=%+.1f W/m2 (objeto %.1f, ambiente %.1f)\r\n",
                     ta - 273.15f, tobj_cal(to - 273.15f), to - 273.15f, to - ta, q, SIGMA * to4, SIGMA * ta4);
        } else {
            snprintf(s, sizeof(s), "   IR: sin lectura del MLX90614 (I2C %s)\r\n",
                     (ta == -2.0f || to == -2.0f) ? "responde con bit de error" : "no responde: revisar PB8/PB9/3V3/GND; reintentando cada 1 s");
        }
        uart_puts(s);
    }
}

/* 100 MHz desde HSI (PH0/PH1 quedan libres como GPIO). */
static void SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

    osc.OscillatorType      = RCC_OSCILLATORTYPE_HSI;
    osc.HSIState            = RCC_HSI_ON;
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.PLL.PLLState        = RCC_PLL_ON;
    osc.PLL.PLLSource       = RCC_PLLSOURCE_HSI;
    osc.PLL.PLLM            = 8U;
    osc.PLL.PLLN            = 100U;
    osc.PLL.PLLP            = RCC_PLLP_DIV2;
    osc.PLL.PLLQ            = 4U;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) Error_Handler();

    clk.ClockType      = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK |
                         RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV2;
    clk.APB2CLKDivider = RCC_HCLK_DIV1;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_3) != HAL_OK) Error_Handler();
}

static void GPIO_Init(void)
{
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();

    g.Pin   = GPIO_PIN_5;                 /* LD2 */
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOA, &g);
    g.Pin = GPIO_PIN_1;                   /* LED blinky externo en PH1 */
    HAL_GPIO_Init(GPIOH, &g);

    /* Y0 (PC11) e Y1 (PC12): ambas señales ya vienen manejadas a 0/3,3 V, sin pull interno. */
    g.Pin  = GPIO_PIN_11 | GPIO_PIN_12;
    g.Mode = GPIO_MODE_IT_RISING_FALLING;
    g.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOC, &g);
    HAL_NVIC_SetPriority(EXTI15_10_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);
}

static void USART2_Init(void)
{
    huart2.Instance          = USART2;
    huart2.Init.BaudRate     = 115200;
    huart2.Init.WordLength   = UART_WORDLENGTH_8B;
    huart2.Init.StopBits     = UART_STOPBITS_1;
    huart2.Init.Parity       = UART_PARITY_NONE;
    huart2.Init.Mode         = UART_MODE_TX_RX;
    huart2.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
    huart2.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&huart2) != HAL_OK) Error_Handler();
}

/* USART6: enlace con el ESP32-C5 (115200 8N1). Solo se usa TX por ahora. */
static void USART6_Init(void)
{
    huart6.Instance          = USART6;
    huart6.Init.BaudRate     = 115200;
    huart6.Init.WordLength   = UART_WORDLENGTH_8B;
    huart6.Init.StopBits     = UART_STOPBITS_1;
    huart6.Init.Parity       = UART_PARITY_NONE;
    huart6.Init.Mode         = UART_MODE_TX_RX;
    huart6.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
    huart6.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&huart6) != HAL_OK) Error_Handler();
}

void HAL_UART_MspInit(UART_HandleTypeDef *h)
{
    if (h->Instance == USART6) {
        GPIO_InitTypeDef g6 = {0};
        __HAL_RCC_USART6_CLK_ENABLE();
        __HAL_RCC_GPIOC_CLK_ENABLE();
        g6.Pin       = GPIO_PIN_6 | GPIO_PIN_7;   /* PC6 TX (CN10-4), PC7 RX (D9) */
        g6.Mode      = GPIO_MODE_AF_PP;
        g6.Pull      = GPIO_PULLUP;               /* PC7 queda en alto si no se conecta */
        g6.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
        g6.Alternate = GPIO_AF8_USART6;
        HAL_GPIO_Init(GPIOC, &g6);
        HAL_NVIC_SetPriority(USART6_IRQn, 6, 0);
        HAL_NVIC_EnableIRQ(USART6_IRQn);
        return;
    }
    if (h->Instance != USART2) return;
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_USART2_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    g.Pin       = GPIO_PIN_2 | GPIO_PIN_3;   /* PA2 TX, PA3 RX */
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_PULLUP;
    g.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = GPIO_AF7_USART2;
    HAL_GPIO_Init(GPIOA, &g);
    HAL_NVIC_SetPriority(USART2_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
}

static void ADC1_Init(void)
{
    ADC_ChannelConfTypeDef ch = {0};
    hadc1.Instance                   = ADC1;
    hadc1.Init.ClockPrescaler        = ADC_CLOCK_SYNC_PCLK_DIV4;
    hadc1.Init.Resolution            = ADC_RESOLUTION_12B;
    hadc1.Init.ScanConvMode          = DISABLE;
    hadc1.Init.ContinuousConvMode    = DISABLE;
    hadc1.Init.DiscontinuousConvMode = DISABLE;
    hadc1.Init.ExternalTrigConvEdge  = ADC_EXTERNALTRIGCONVEDGE_NONE;
    hadc1.Init.ExternalTrigConv      = ADC_SOFTWARE_START;
    hadc1.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
    hadc1.Init.NbrOfConversion       = 1;
    hadc1.Init.DMAContinuousRequests = DISABLE;
    hadc1.Init.EOCSelection          = ADC_EOC_SINGLE_CONV;
    if (HAL_ADC_Init(&hadc1) != HAL_OK) Error_Handler();

    ch.Channel      = ADC_CHANNEL_0;                 /* PA0 */
    ch.Rank         = 1;
    ch.SamplingTime = ADC_SAMPLETIME_480CYCLES;      /* fuente de 14,7 kΩ: muestreo largo */
    if (HAL_ADC_ConfigChannel(&hadc1, &ch) != HAL_OK) Error_Handler();
}

void HAL_ADC_MspInit(ADC_HandleTypeDef *h)
{
    if (h->Instance != ADC1) return;
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_ADC1_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    g.Pin  = GPIO_PIN_0;
    g.Mode = GPIO_MODE_ANALOG;
    g.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &g);
}

/* Si el micro se reinició a mitad de una lectura, el esclavo puede tener SDA en bajo:
 * se generan hasta 9 pulsos en SCL y un STOP antes de entregar los pines al periférico. */
static void i2c_bus_clear(void)
{
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOB_CLK_ENABLE();
    g.Pin   = GPIO_PIN_8 | GPIO_PIN_9;
    g.Mode  = GPIO_MODE_OUTPUT_OD;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8 | GPIO_PIN_9, GPIO_PIN_SET);
    HAL_GPIO_Init(GPIOB, &g);
    for (int i = 0; i < 9 && HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_9) == GPIO_PIN_RESET; i++) {
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8, GPIO_PIN_RESET); HAL_Delay(1);
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8, GPIO_PIN_SET);   HAL_Delay(1);
    }
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_9, GPIO_PIN_RESET); HAL_Delay(1);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_9, GPIO_PIN_SET);   HAL_Delay(1);
}

static void I2C1_Init(void)
{
    i2c_bus_clear();
    hi2c1.Instance             = I2C1;
    hi2c1.Init.ClockSpeed      = 100000U;
    hi2c1.Init.DutyCycle       = I2C_DUTYCYCLE_2;
    hi2c1.Init.OwnAddress1     = 0U;
    hi2c1.Init.AddressingMode  = I2C_ADDRESSINGMODE_7BIT;
    hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
    hi2c1.Init.OwnAddress2     = 0U;
    hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
    hi2c1.Init.NoStretchMode   = I2C_NOSTRETCH_DISABLE;
    if (HAL_I2C_Init(&hi2c1) != HAL_OK) Error_Handler();
}

void HAL_I2C_MspInit(I2C_HandleTypeDef *h)
{
    if (h->Instance != I2C1) return;
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_I2C1_CLK_ENABLE();
    g.Pin       = GPIO_PIN_8 | GPIO_PIN_9;   /* PB8 SCL, PB9 SDA, AF4 */
    g.Mode      = GPIO_MODE_AF_OD;
    g.Pull      = GPIO_NOPULL;               /* el GY-906 ya trae pull-ups de 4,7 kΩ */
    g.Speed     = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = GPIO_AF4_I2C1;
    HAL_GPIO_Init(GPIOB, &g);
    __HAL_RCC_I2C1_FORCE_RESET();
    __HAL_RCC_I2C1_RELEASE_RESET();
}

/* TIM1: 100 MHz / 100 = 1 MHz (1 us por cuenta), periodo 20000 us = 50 Hz. */
static void TIM1_Init(void)
{
    TIM_OC_InitTypeDef oc = {0};
    TIM_BreakDeadTimeConfigTypeDef bdt = {0};

    htim1.Instance               = TIM1;
    htim1.Init.Prescaler         = 99;
    htim1.Init.CounterMode       = TIM_COUNTERMODE_UP;
    htim1.Init.Period            = 19999;
    htim1.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    htim1.Init.RepetitionCounter = 0;
    htim1.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    if (HAL_TIM_PWM_Init(&htim1) != HAL_OK) Error_Handler();

    oc.OCMode       = TIM_OCMODE_PWM1;
    oc.OCPolarity   = TIM_OCPOLARITY_HIGH;
    oc.OCNPolarity  = TIM_OCNPOLARITY_HIGH;
    oc.OCFastMode   = TIM_OCFAST_DISABLE;
    oc.OCIdleState  = TIM_OCIDLESTATE_RESET;
    oc.OCNIdleState = TIM_OCNIDLESTATE_RESET;
    oc.Pulse        = PULSO_MIN_US + (uint32_t)(obt_ang * (PULSO_MAX_US - PULSO_MIN_US) / 180.0f);
    if (HAL_TIM_PWM_ConfigChannel(&htim1, &oc, TIM_CHANNEL_1) != HAL_OK) Error_Handler();
    oc.Pulse        = PULSO_MIN_US + (uint32_t)(aguja_ang * (PULSO_MAX_US - PULSO_MIN_US) / 180.0f);
    if (HAL_TIM_PWM_ConfigChannel(&htim1, &oc, TIM_CHANNEL_2) != HAL_OK) Error_Handler();

    /* TIM1 es un temporizador avanzado: sin MOE las salidas no se activan */
    bdt.OffStateRunMode  = TIM_OSSR_DISABLE;
    bdt.OffStateIDLEMode = TIM_OSSI_DISABLE;
    bdt.LockLevel        = TIM_LOCKLEVEL_OFF;
    bdt.DeadTime         = 0;
    bdt.BreakState       = TIM_BREAK_DISABLE;
    bdt.BreakPolarity    = TIM_BREAKPOLARITY_HIGH;
    bdt.AutomaticOutput  = TIM_AUTOMATICOUTPUT_DISABLE;
    if (HAL_TIMEx_ConfigBreakDeadTime(&htim1, &bdt) != HAL_OK) Error_Handler();

    if (HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1) != HAL_OK) Error_Handler();
    if (HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_2) != HAL_OK) Error_Handler();
}

/* TIM3: 100 MHz / 100 = 1 MHz; periodo para BUZZER_FREC_HZ. Arranca en silencio (CCR = 0). */
static void TIM3_Init(void)
{
    TIM_OC_InitTypeDef oc = {0};
    htim3.Instance               = TIM3;
    htim3.Init.Prescaler         = 99;
    htim3.Init.CounterMode       = TIM_COUNTERMODE_UP;
    htim3.Init.Period            = 1000000U / BUZZER_FREC_HZ - 1U;
    htim3.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    if (HAL_TIM_PWM_Init(&htim3) != HAL_OK) Error_Handler();
    oc.OCMode     = TIM_OCMODE_PWM1;
    oc.OCPolarity = TIM_OCPOLARITY_HIGH;
    oc.OCFastMode = TIM_OCFAST_DISABLE;
    oc.Pulse      = 0;
    if (HAL_TIM_PWM_ConfigChannel(&htim3, &oc, TIM_CHANNEL_1) != HAL_OK) Error_Handler();
    if (HAL_TIM_PWM_Start(&htim3, TIM_CHANNEL_1) != HAL_OK) Error_Handler();
}

void HAL_TIM_PWM_MspInit(TIM_HandleTypeDef *h)
{
    GPIO_InitTypeDef g = {0};
    if (h->Instance == TIM3) {
        __HAL_RCC_TIM3_CLK_ENABLE();
        __HAL_RCC_GPIOA_CLK_ENABLE();
        g.Pin       = GPIO_PIN_6;               /* PA6 = D12, TIM3_CH1 -> base del transistor */
        g.Mode      = GPIO_MODE_AF_PP;
        g.Pull      = GPIO_PULLDOWN;            /* transistor apagado mientras arranca */
        g.Speed     = GPIO_SPEED_FREQ_LOW;
        g.Alternate = GPIO_AF2_TIM3;
        HAL_GPIO_Init(GPIOA, &g);
        return;
    }
    if (h->Instance != TIM1) return;
    __HAL_RCC_TIM1_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    g.Pin       = GPIO_PIN_8 | GPIO_PIN_9;   /* PA8 = CH1 obturador, PA9 = CH2 aguja */
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_NOPULL;
    g.Speed     = GPIO_SPEED_FREQ_LOW;
    g.Alternate = GPIO_AF1_TIM1;
    HAL_GPIO_Init(GPIOA, &g);
}

void Error_Handler(void)
{
    __disable_irq();
    for (;;) { }
}
