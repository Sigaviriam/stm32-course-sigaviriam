/* Lectura del nivel UV que entrega el clasificador de hardware (LM339 + 74HC).
 *   PC12 <- Y1 (LM339 pin 1 = C2)     \  código de 2 bits: 00 Bajo, 01 Moderado,
 *   PC11 <- Y0 (74HC32 pin 3)         /                   10 Alto, 11 Extremo
 *   PA0  <- nodo ADC de la etapa UV (V_acond filtrado)
 * Y1 y Y0 se atienden por interrupción (EXTI, ambos flancos): cada cambio de nivel se
 * reporta al instante. Cada 500 ms se reporta el estado y se compara el nivel del
 * hardware con el que se deduce de A0 (autoprueba). USART2 115200 8N1.
 * IR térmico: MLX90614 (GY-906) en I2C1, PB8 = SCL, PB9 = SDA, dirección 0x5A.
 *   Radiación neta: q = sigma * (Tobj^4 - Tamb^4)  [W/m^2], T en kelvin.
 *   Se usa emisividad 1 porque el MLX ya entrega TOBJ con su emisividad de fábrica (1,0):
 *   esa TOBJ es la "temperatura de radiancia", y sigma*Tobj^4 es justo la exitancia que llega.
 * Servos (TIM1, 50 Hz, pulso 500-2400 us = 0-180°):
 *   PA8 (D7, CH1)  Obturador: varilla con un disco que tapa poco a poco el sensor UV.
 *                  Barrido lento abierto -> cerrado -> pausa -> abierto -> pausa ...
 *   PA9 (D8, CH2)  Aguja indicadora (servo acostado): apunta al sector del nivel que
 *                  entrega el clasificador (Y1Y0): Bajo 22,5°, Moderado 67,5°, Alto 112,5°,
 *                  Extremo 157,5°. Se mueve suave (velocidad limitada) para no pedir picos de corriente.
 * Comandos por serial (terminar con Enter):
 *   b        inicia / detiene el barrido del obturador
 *   p <g>    lleva el obturador a <g> grados y detiene el barrido
 *   o <g>    ángulo "abierto" del obturador      c <g>  ángulo "cerrado"
 *   v <g/s>  velocidad del obturador (por defecto 2 °/s)
 *   i        invierte el sentido de la aguja      ?      muestra la configuración
 *   m        medición IR promediada (20 lecturas en 5 s): media y desviación de TAMB y TOBJ
 *   d <C>    límite "despejado" del detector de nubes (dT = TOBJ - TAMB, por defecto -25 °C)
 *   u <C>    límite "nublado" (por defecto -15 °C)
 * Detector de nubes (MLX apuntando al cielo, NUNCA al sol): dT < d -> Despejado,
 *   d..u -> Parcial, dT > u -> Nublado, con 2 °C de histéresis.
 * LD2 (PA5) y el LED de PH1 cambian de estado cada 250 ms. */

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
#define SIGMA      5.670374e-8f   /* Stefan-Boltzmann, W/(m^2 K^4) */
#define PULSO_MIN_US  500
#define PULSO_MAX_US  2400
#define AGUJA_VEL     60.0f       /* °/s de la aguja */
#define PAUSA_MS      2000        /* pausa del obturador en cada extremo */

/* Umbrales medidos con histéresis (V_acond en mV): sube / baja */
static const int32_t U_SUBE[3] = {  838, 1685, 2528 };
static const int32_t U_BAJA[3] = {  784, 1626, 2465 };
static const char *NOMBRE[4] = { "Bajo", "Moderado", "Alto", "Extremo" };

static ADC_HandleTypeDef  hadc1;
static UART_HandleTypeDef huart2;
static I2C_HandleTypeDef  hi2c1;
static TIM_HandleTypeDef  htim1;
static volatile uint8_t   hubo_cambio;

/* Recepción serial por interrupción (no se pierden caracteres mientras se transmite). */
static uint8_t           rx_byte;
static volatile uint8_t  rx_buf[64];
static volatile uint8_t  rx_w;
static uint8_t           rx_r;

/* Estado de los servos */
static float obt_abierto = 0.0f, obt_cerrado = 90.0f, obt_vel = 2.0f, obt_ang = 0.0f;
static int   obt_barrido = 0, obt_fase = 0;      /* fase: 0 cerrando, 1 pausa, 2 abriendo, 3 pausa */
static uint32_t obt_t_pausa = 0;
static float aguja_ang = 22.5f;
static int   aguja_invertida = 0;

/* Detector de nubes */
#define CIELO_HIST 2.0f
static float cielo_desp = -25.0f, cielo_nub = -15.0f;
static int   cielo = -1;
static const char *CIELO[3] = { "Despejado", "Parcial", "Nublado" };

static int clasificar_cielo(float dT)
{
    int n;
    if (cielo < 0) {
        n = (dT < cielo_desp) ? 0 : (dT < cielo_nub) ? 1 : 2;
    } else {
        n = cielo;
        if (cielo == 0 && dT > cielo_desp + CIELO_HIST) n = (dT > cielo_nub + CIELO_HIST) ? 2 : 1;
        if (cielo == 1) {
            if (dT < cielo_desp - CIELO_HIST)     n = 0;
            else if (dT > cielo_nub + CIELO_HIST) n = 2;
        }
        if (cielo == 2 && dT < cielo_nub - CIELO_HIST) n = (dT < cielo_desp - CIELO_HIST) ? 0 : 1;
    }
    cielo = n;
    return n;
}

void Error_Handler(void);
static void SystemClock_Config(void);
static void GPIO_Init(void);
static void USART2_Init(void);
static void ADC1_Init(void);
static void I2C1_Init(void);
static void TIM1_Init(void);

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

/* Llamar seguido: mueve el obturador y la aguja según el tiempo transcurrido. */
static void servos_actualizar(int nivel)
{
    static uint32_t t_ant = 0;
    uint32_t ahora = HAL_GetTick();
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
        case 2: obt_ang = acercar(obt_ang, obt_abierto, paso);
                if (obt_ang == obt_abierto) { obt_fase = 3; obt_t_pausa = ahora; } break;
        default: if (ahora - obt_t_pausa >= PAUSA_MS) obt_fase = 0; break;
        }
    }
    servo_set(TIM_CHANNEL_1, obt_ang);

    float objetivo = 22.5f + 45.0f * (float)nivel;
    if (aguja_invertida) objetivo = 180.0f - objetivo;
    aguja_ang = acercar(aguja_ang, objetivo, AGUJA_VEL * dt);
    servo_set(TIM_CHANNEL_2, aguja_ang);
}

/* Temperatura en kelvin (0,02 K por bit). Devuelve <0 si falla la lectura o el sensor marca error. */
static float mlx_kelvin(uint8_t reg)
{
    uint8_t b[3];
    if (HAL_I2C_Mem_Read(&hi2c1, MLX_ADDR, reg, I2C_MEMADD_SIZE_8BIT, b, 3, 100) != HAL_OK) return -1.0f;
    uint16_t raw = (uint16_t)((b[1] << 8) | b[0]);
    if (raw & 0x8000) return -2.0f;
    return raw * 0.02f;
}

void SysTick_Handler(void) { HAL_IncTick(); }
void USART2_IRQHandler(void) { HAL_UART_IRQHandler(&huart2); }

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *h)
{
    if (h->Instance != USART2) return;
    rx_buf[rx_w % sizeof(rx_buf)] = rx_byte;
    rx_w++;
    HAL_UART_Receive_IT(&huart2, &rx_byte, 1);
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *h)
{
    if (h->Instance == USART2) HAL_UART_Receive_IT(&huart2, &rx_byte, 1);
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
             "Obturador: abierto=%.0f° cerrado=%.0f° vel=%.1f °/s barrido=%s ahora=%.1f° | Aguja: %s, ahora=%.1f°\r\n",
             obt_abierto, obt_cerrado, obt_vel, obt_barrido ? "SI" : "NO", obt_ang,
             aguja_invertida ? "invertida" : "normal", aguja_ang);
    uart_puts(s);
    snprintf(s, sizeof(s), "Nubes: despejado si dT < %.1f C, nublado si dT > %.1f C (histeresis %.1f C)\r\n",
             cielo_desp, cielo_nub, CIELO_HIST);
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
             "MEDICION (n=%d): TAMB=%.2f +/- %.2f C | TOBJ=%.2f +/- %.2f C (desv. std; incert. de la media %.3f C) | q_neta=%+.1f W/m2\r\n",
             ok, ma, da, mo, dob, dob / raiz((float)ok), SIGMA * (to4 - ta4));
    uart_puts(s);
}

static void procesar_comando(char *l)
{
    float g = strtof(l + 1, NULL);
    switch (l[0]) {
    case 'b': obt_barrido = !obt_barrido; obt_fase = 0; break;
    case 'p': obt_barrido = 0; obt_ang = g; break;
    case 'o': obt_abierto = g; if (!obt_barrido) obt_ang = g; break;
    case 'c': obt_cerrado = g; break;
    case 'v': if (g > 0.0f) obt_vel = g; break;
    case 'i': aguja_invertida = !aguja_invertida; break;
    case 'm': medir_promedio(); return;
    case 'd': cielo_desp = g; cielo = -1; break;
    case 'u': cielo_nub = g; cielo = -1; break;
    case '?': break;
    default:  uart_puts("Comandos: b, p <g>, o <g>, c <g>, v <g/s>, i, m, d <C>, u <C>, ?\r\n"); return;
    }
    mostrar_config();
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

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    GPIO_Init();
    USART2_Init();
    ADC1_Init();
    I2C1_Init();
    TIM1_Init();
    HAL_UART_Receive_IT(&huart2, &rx_byte, 1);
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
    mostrar_config();

    char s[220];
    int anterior = -1, fallas_seguidas = 0;
    uint32_t t_rep = HAL_GetTick();

    for (;;) {
        latido();
        leer_comandos();
        servos_actualizar(nivel_hw());

        if (hubo_cambio) {
            uint32_t t0 = HAL_GetTick();
            while (HAL_GetTick() - t0 < ESTABLE_MS) { }
            hubo_cambio = 0;
            int n = nivel_hw();
            if (n != anterior) {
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

        snprintf(s, sizeof(s), "Nivel: %-8s (Y1Y0=%d%d) | A0=%4ld mV -> ADC: %s%s%s | obt=%5.1f° aguja=%5.1f° | %s\r\n",
                 NOMBRE[n], (n >> 1) & 1, n & 1, (long)mv,
                 NOMBRE[lo], lo != hi ? " o " : "", lo != hi ? NOMBRE[hi] : "", obt_ang, aguja_ang,
                 fallas_seguidas >= 2 ? "DISCREPANCIA: revisar LM339/compuertas/cables" : "OK");
        uart_puts(s);

        float ta = mlx_kelvin(MLX_TA), to = mlx_kelvin(MLX_TOBJ);
        if (ta > 0.0f && to > 0.0f) {
            float ta4 = ta * ta * ta * ta, to4 = to * to * to * to;
            float q   = SIGMA * (to4 - ta4);
            snprintf(s, sizeof(s),
                     "   IR: TAMB=%.2f C  TOBJ=%.2f C  dT=%+.2f C | q_neta=%+.1f W/m2 (objeto %.1f, ambiente %.1f) | cielo: %s\r\n",
                     ta - 273.15f, to - 273.15f, to - ta, q, SIGMA * to4, SIGMA * ta4,
                     CIELO[clasificar_cielo(to - ta)]);
        } else {
            snprintf(s, sizeof(s), "   IR: sin lectura del MLX90614 (I2C %s)\r\n",
                     (ta == -2.0f || to == -2.0f) ? "responde con bit de error" : "no responde: revisar PB8/PB9/3V3/GND");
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

void HAL_UART_MspInit(UART_HandleTypeDef *h)
{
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

void HAL_TIM_PWM_MspInit(TIM_HandleTypeDef *h)
{
    if (h->Instance != TIM1) return;
    GPIO_InitTypeDef g = {0};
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
