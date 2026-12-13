/* Diagnóstico del clasificador UV (LM339 + 74HC14/08/32).
 * El micro genera V_UV de prueba (PWM + filtro RC), mide los voltajes de entrada, lee las
 * salidas lógicas, calcula lo que cada chip DEBERÍA entregar y reporta por USART2
 * (115200 8N1) dónde no cuadra.
 *
 * Generador de V_UV de prueba:
 *   PB7 (CN7-21, TIM4_CH2, PWM 20 kHz) -> 10 kΩ -> nodo V_UV -> 1 µF -> GND
 *   nodo V_UV -> LM339 pines 5, 7, 9 y A1
 *
 * Puntas (todas del lado de 3,3 V; NUNCA tocar el pin 3 del LM339 ni el cable de 5V).
 * Solo usa pines libres del mapa del proyecto:
 *   A0 (PA0)  <- V_UV real: nodo ADC de la etapa UV (también va a los pines 5, 7, 9 del LM339)
 *   A2 (PA4)  <- U1: LM339 pin 4
 *   A4 (PC1)  <- U2: LM339 pin 6
 *   A5 (PC0)  <- U3: LM339 pin 8
 *   D4 (PB5)  <- C1: LM339 pin 2
 *   PC12      <- Y1 = C2: LM339 pin 1 (en el montaje final irá a PC10)
 *   D6 (PB10) <- C3: LM339 pin 14
 *   D10 (PB6) <- Y0: 74HC32 pin 3 (en el montaje final irá a PC11)
 * Los LEDs no se leen: el reporte dice cuál debería estar prendido y se compara a ojo.
 * Una entrada digital sin cable se reporta como "-" (se detecta alternando pull-up/pull-down).
 * LD2 (PA5) y el LED de PH1 cambian de estado cada 250 ms.
 *
 * Comandos (terminar con Enter):
 *   v <mV>   fija V_UV de prueba (0-3300) y queda reportando cada 500 ms
 *   b        barrido automático 0 -> 3300 -> 0 mV; reporta dónde cambia cada salida
 *   r        reinicia el registro de mínimo/máximo de V_UV */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stm32f4xx_hal.h"

#define VREF_MV   3300
#define N_PROM    16
#define BANDA_MV  120    /* cerca de un umbral (más la histéresis) el resultado es ambiguo: no se juzga */
#define PWM_ARR   4999   /* 100 MHz / 5000 = 20 kHz */

static ADC_HandleTypeDef  hadc1;
static UART_HandleTypeDef huart2;
static TIM_HandleTypeDef  htim4;

void Error_Handler(void);
static void SystemClock_Config(void);
static void GPIO_Init(void);
static void USART2_Init(void);
static void ADC1_Init(void);
static void TIM4_Init(void);

void SysTick_Handler(void) { HAL_IncTick(); }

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

static void espera_ms(uint32_t ms)
{
    uint32_t t0 = HAL_GetTick();
    while (HAL_GetTick() - t0 < ms) latido();
}

static void fijar_mv(int32_t mv)
{
    if (mv < 0) mv = 0;
    if (mv > VREF_MV) mv = VREF_MV;
    __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_2, (uint32_t)mv * (PWM_ARR + 1) / VREF_MV);
}

/* Una conversión de VREFINT (~1,21 V) antes de cada canal: si un pin externo está al aire,
 * leerá ~1200 mV en vez de "heredar" el valor del canal anterior. Devuelve VDDA en mV. */
static int32_t vdda_mv(void)
{
    ADC_ChannelConfTypeDef c = {0};
    c.Channel      = ADC_CHANNEL_VREFINT;
    c.Rank         = 1;
    c.SamplingTime = ADC_SAMPLETIME_480CYCLES;
    if (HAL_ADC_ConfigChannel(&hadc1, &c) != HAL_OK) return -1;
    HAL_ADC_Start(&hadc1);
    if (HAL_ADC_PollForConversion(&hadc1, 10) != HAL_OK) { HAL_ADC_Stop(&hadc1); return -1; }
    uint32_t raw = HAL_ADC_GetValue(&hadc1);
    HAL_ADC_Stop(&hadc1);
    uint32_t cal = *(volatile uint16_t *)0x1FFF7A2AU;   /* VREFINT_CAL medido de fábrica a 3,3 V */
    return raw ? (int32_t)(3300U * cal / raw) : -1;
}

static int32_t adc_mv(uint32_t canal)
{
    vdda_mv();
    ADC_ChannelConfTypeDef c = {0};
    c.Channel      = canal;
    c.Rank         = 1;
    c.SamplingTime = ADC_SAMPLETIME_480CYCLES;
    if (HAL_ADC_ConfigChannel(&hadc1, &c) != HAL_OK) return -1;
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

static void espera_corta(void) { for (volatile int i = 0; i < 2000; i++) { } }

/* 1 o 0 si el pin está manejado; -1 si está suelto (sigue al pull interno). */
static int leer_dig(GPIO_TypeDef *p, uint16_t pin)
{
    GPIO_InitTypeDef g = {0};
    g.Pin  = pin;
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(p, &g);
    espera_corta();
    int con_up = HAL_GPIO_ReadPin(p, pin) == GPIO_PIN_SET;
    g.Pull = GPIO_PULLDOWN;
    HAL_GPIO_Init(p, &g);
    espera_corta();
    int con_down = HAL_GPIO_ReadPin(p, pin) == GPIO_PIN_SET;
    if (con_up && !con_down) return -1;
    return con_down;
}

static char d2c(int v) { return v < 0 ? '-' : (char)('0' + v); }

/* Compara el valor esperado (e, -1 = no se juzga) con el leído (l, -1 = sin cable). */
static int falla(int e, int l) { return e >= 0 && l >= 0 && e != l; }

typedef struct {
    int32_t vuv, u[3];
    int c[3], y0;
    int ce[3];      /* C esperados según los voltajes */
    int le[5];      /* Bajo, Moderado, Alto, Extremo, Y0 esperados según los C leídos */
} muestra_t;

static void medir(muestra_t *m)
{
    m->vuv  = adc_mv(ADC_CHANNEL_0);   /* V_UV real: nodo ADC de la etapa UV (A0) */
    m->u[0] = adc_mv(ADC_CHANNEL_4);
    m->u[1] = adc_mv(ADC_CHANNEL_11);
    m->u[2] = adc_mv(ADC_CHANNEL_10);
    m->c[0] = leer_dig(GPIOB, GPIO_PIN_5);
    m->c[1] = leer_dig(GPIOC, GPIO_PIN_12);
    m->c[2] = leer_dig(GPIOB, GPIO_PIN_10);
    m->y0   = leer_dig(GPIOB, GPIO_PIN_6);
    for (int k = 0; k < 3; k++) {
        int32_t d = m->vuv - m->u[k];
        m->ce[k] = (d > BANDA_MV) ? 1 : (d < -BANDA_MV) ? 0 : -1;
    }
    const int *c = m->c;
    for (int k = 0; k < 5; k++) m->le[k] = -1;
    if (c[0] >= 0)                  m->le[0] = !c[0];
    if (c[0] >= 0 && c[1] >= 0)     m->le[1] = c[0] && !c[1];
    if (c[1] >= 0 && c[2] >= 0)     m->le[2] = c[1] && !c[2];
    if (c[2] >= 0)                  m->le[3] = c[2];
    if (m->le[1] >= 0 && c[2] >= 0) m->le[4] = m->le[1] || c[2];
}

static const char *zona(const muestra_t *m)
{
    static const char *nom[4] = { "Bajo", "Moderado", "Alto", "Extremo" };
    for (int k = 0; k < 4; k++) if (m->le[k] == 1) return nom[k];
    return "?";
}

static const char *pin_u[3]   = { "4", "6", "8" };
static const char *pin_in[3]  = { "5", "7", "9" };
static const char *pin_out[3] = { "2", "1", "14" };

/* Agrega a err las incoherencias de la muestra; devuelve cuántas hubo. */
static int fallas(const muestra_t *m, char *err, size_t n)
{
    static const int32_t u_nom[3] = { 825, 1650, 2475 };
    char s[120];
    int f = 0;
    err[0] = '\0';
    for (int k = 0; k < 3; k++) {
        if (m->u[k] < u_nom[k] - 150 || m->u[k] > u_nom[k] + 150) {
            snprintf(s, sizeof(s), " U%d fuera de rango (pin %s/escalera);", k + 1, pin_u[k]);
            strncat(err, s, n - strlen(err) - 1); f++;
        }
        if (falla(m->ce[k], m->c[k])) {
            snprintf(s, sizeof(s), " C%d deberia ser %d (LM339 pines %s,%s->%s);",
                     k + 1, m->ce[k], pin_in[k], pin_u[k], pin_out[k]);
            strncat(err, s, n - strlen(err) - 1); f++;
        }
    }
    if (falla(m->le[4], m->y0)) {
        snprintf(s, sizeof(s), " Y0 deberia ser %d (74HC08 p3 -> 74HC32 p1, C3 -> 74HC32 p2, salida p3);", m->le[4]);
        strncat(err, s, n - strlen(err) - 1); f++;
    }
    return f;
}

static void barrido(void)
{
    char s[200], err[400], primera[400] = "";
    int prev_c[3] = { -2, -2, -2 }, prev_y0 = -2, n_fallas = 0;
    const char *prev_z = "";
    muestra_t m;

    uart_puts("\r\n--- BARRIDO 0 -> 3300 -> 0 mV (pasos de 10 mV) ---\r\n");
    for (int fase = 0; fase < 2; fase++) {
        uart_puts(fase == 0 ? "Subiendo:\r\n" : "Bajando:\r\n");
        for (int i = 0; i <= 330; i++) {
            int32_t obj = (fase == 0) ? i * 10 : 3300 - i * 10;
            fijar_mv(obj);
            espera_ms(i == 0 ? 300 : 50);
            medir(&m);
            for (int k = 0; k < 3; k++) {
                if (m.c[k] != prev_c[k] && prev_c[k] != -2) {
                    snprintf(s, sizeof(s), "  C%d: %c -> %c con VUV=%ld mV (U%d=%ld mV)\r\n",
                             k + 1, d2c(prev_c[k]), d2c(m.c[k]), (long)m.vuv, k + 1, (long)m.u[k]);
                    uart_puts(s);
                }
                prev_c[k] = m.c[k];
            }
            if (m.y0 != prev_y0 && prev_y0 != -2) {
                snprintf(s, sizeof(s), "  Y0: %c -> %c con VUV=%ld mV\r\n",
                         d2c(prev_y0), d2c(m.y0), (long)m.vuv);
                uart_puts(s);
            }
            prev_y0 = m.y0;
            const char *z = zona(&m);
            if (strcmp(z, prev_z) != 0) {
                snprintf(s, sizeof(s), "  => LED esperado: %s (VUV=%ld mV)\r\n", z, (long)m.vuv);
                uart_puts(s);
                prev_z = z;
            }
            if (fallas(&m, err, sizeof(err))) {
                if (n_fallas == 0) snprintf(primera, sizeof(primera), "VUV=%ld mV:%s", (long)m.vuv, err);
                n_fallas++;
            }
        }
    }
    snprintf(s, sizeof(s), "--- FIN: %d muestras con fallas de %d ---\r\n", n_fallas, 2 * 331);
    uart_puts(s);
    if (n_fallas) { uart_puts("Primera falla: "); uart_puts(primera); uart_puts("\r\n"); }
    fijar_mv(0);
}

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    GPIO_Init();
    USART2_Init();
    ADC1_Init();
    TIM4_Init();

    uart_puts("\r\n=== Diagnostico del clasificador UV ===\r\n"
              "Comandos: 'v <mV>' fija V_UV, 'b' barrido, 'r' reinicia rango\r\n");

    int32_t vmin = 99999, vmax = -1;
    uint32_t t_rep = HAL_GetTick();
    char s[220], err[400], linea[24];
    int len = 0;
    muestra_t m;

    for (;;) {
        latido();

        uint8_t ch;
        if (HAL_UART_Receive(&huart2, &ch, 1, 0) == HAL_OK) {
            if (ch == '\r' || ch == '\n') {
                linea[len] = '\0';
                if (linea[0] == 'v') {
                    int32_t mv = atoi(linea + 1);
                    fijar_mv(mv);
                    snprintf(s, sizeof(s), "V_UV de prueba fijado en %ld mV\r\n", (long)mv);
                    uart_puts(s);
                    vmin = 99999; vmax = -1;
                } else if (linea[0] == 'b') {
                    barrido();
                    vmin = 99999; vmax = -1;
                } else if (linea[0] == 'r') {
                    vmin = 99999; vmax = -1;
                }
                len = 0;
            } else if (len < (int)sizeof(linea) - 1) {
                linea[len++] = (char)ch;
            }
        }

        /* Cada 20 ms: registra en qué V_UV cambia cada comparador (mide la histéresis). */
        static uint32_t t_rap = 0;
        static int ant[3] = { -2, -2, -2 };
        if (HAL_GetTick() - t_rap >= 5) {
            t_rap = HAL_GetTick();
            int cr[3] = { leer_dig(GPIOB, GPIO_PIN_5), leer_dig(GPIOC, GPIO_PIN_12), leer_dig(GPIOB, GPIO_PIN_10) };
            int32_t v = -1;
            for (int k = 0; k < 3; k++) {
                if (cr[k] != ant[k] && ant[k] != -2 && cr[k] >= 0 && ant[k] >= 0) {
                    /* Se mide S (MCP6002 pin 1, punta A2 = PA4): sin filtro RC, no se atrasa. */
                    if (v < 0) v = adc_mv(ADC_CHANNEL_4);
                    snprintf(s, sizeof(s), ">> C%d %s con S=%ld mV\r\n",
                             k + 1, cr[k] ? "SUBE (0->1)" : "BAJA (1->0)", (long)v);
                    uart_puts(s);
                }
                if (cr[k] >= 0) ant[k] = cr[k];
            }
        }

        if (HAL_GetTick() - t_rep < 500) continue;
        t_rep = HAL_GetTick();

        medir(&m);
        if (m.vuv < vmin) vmin = m.vuv;
        if (m.vuv > vmax) vmax = m.vuv;
        snprintf(s, sizeof(s),
            "VUV=%4ld U1=%4ld U2=%4ld U3=%4ld rango=%ld-%ld | C=%c%c%c esp=%c%c%c"
            " | Y0=%c esp=%c | LED que debe prender: %s |",
            (long)m.vuv, (long)m.u[0], (long)m.u[1], (long)m.u[2], (long)vmin, (long)vmax,
            d2c(m.c[0]), d2c(m.c[1]), d2c(m.c[2]), d2c(m.ce[0]), d2c(m.ce[1]), d2c(m.ce[2]),
            d2c(m.y0), d2c(m.le[4]), zona(&m));
        uart_puts(s);
        snprintf(s, sizeof(s), " [VDDA=%ld mV]", (long)vdda_mv());
        uart_puts(s);
        uart_puts(fallas(&m, err, sizeof(err)) ? err : " OK");
        uart_puts("\r\n");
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
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();

    g.Pin   = GPIO_PIN_5;                 /* LD2 */
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOA, &g);
    g.Pin = GPIO_PIN_1;                   /* LED blinky externo en PH1 */
    HAL_GPIO_Init(GPIOH, &g);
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
}

static void ADC1_Init(void)
{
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
}

void HAL_ADC_MspInit(ADC_HandleTypeDef *h)
{
    if (h->Instance != ADC1) return;
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_ADC1_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    g.Mode = GPIO_MODE_ANALOG;
    g.Pull = GPIO_NOPULL;
    g.Pin  = GPIO_PIN_0 | GPIO_PIN_4;     /* PA0 = V_UV real, PA4 = U1 */
    HAL_GPIO_Init(GPIOA, &g);
    g.Pin  = GPIO_PIN_0 | GPIO_PIN_1;     /* PC1 = U2, PC0 = U3 */
    HAL_GPIO_Init(GPIOC, &g);
}

/* PWM de 20 kHz en PB7 (TIM4_CH2, AF2). TIM4 cuelga de APB1: reloj de timer = 100 MHz. */
static void TIM4_Init(void)
{
    TIM_OC_InitTypeDef oc = {0};
    GPIO_InitTypeDef   g  = {0};

    __HAL_RCC_TIM4_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    g.Pin       = GPIO_PIN_7;
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_NOPULL;
    g.Speed     = GPIO_SPEED_FREQ_LOW;
    g.Alternate = GPIO_AF2_TIM4;
    HAL_GPIO_Init(GPIOB, &g);

    htim4.Instance           = TIM4;
    htim4.Init.Prescaler     = 0;
    htim4.Init.CounterMode   = TIM_COUNTERMODE_UP;
    htim4.Init.Period        = PWM_ARR;
    htim4.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    if (HAL_TIM_PWM_Init(&htim4) != HAL_OK) Error_Handler();

    oc.OCMode     = TIM_OCMODE_PWM1;
    oc.Pulse      = 0;
    oc.OCPolarity = TIM_OCPOLARITY_HIGH;
    oc.OCFastMode = TIM_OCFAST_DISABLE;
    if (HAL_TIM_PWM_ConfigChannel(&htim4, &oc, TIM_CHANNEL_2) != HAL_OK) Error_Handler();
    if (HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_2) != HAL_OK) Error_Handler();
}

void Error_Handler(void)
{
    __disable_irq();
    for (;;) { }
}
