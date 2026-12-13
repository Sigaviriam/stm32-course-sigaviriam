/* Prueba de servos SG90 / SG92R-180 con TIM1 a 50 Hz.
 *   Servo 1 = PA8 (TIM1_CH1, D7), Servo 2 = PA9 (TIM1_CH2, D8), Servo 3 = PA10 (TIM1_CH3, D2).
 * Comandos por USART2 (115200 8N1), terminados en Enter:
 *   "1 90"  -> servo 1 a 90°   (ángulo 0..180)
 *   "2 b"   -> barrido del servo 2: 0 -> 180 -> 90 en pasos de 10°
 *   "?"     -> muestra la posición de los tres
 * LD2 (PA5) cambia de estado cada 250 ms para indicar que el programa corre (si se reinicia, se nota). */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "stm32f4xx_hal.h"

/* Rango de pulso. El SG90 suele cubrir ~180° entre 500 y 2400 µs; si zumba en los extremos, estrechar. */
#define PULSO_MIN_US  500
#define PULSO_MAX_US  2400

static TIM_HandleTypeDef  htim1;
static UART_HandleTypeDef huart2;
static int angulo[3] = {90, 90, 90};
static const uint32_t canal[3] = {TIM_CHANNEL_1, TIM_CHANNEL_2, TIM_CHANNEL_3};

void Error_Handler(void);
static void SystemClock_Config(void);
static void GPIO_Init(void);
static void USART2_Init(void);
static void TIM1_Init(void);

void SysTick_Handler(void) { HAL_IncTick(); }

static void print(const char *fmt, int a, int b)
{
    char s[96];
    int n = snprintf(s, sizeof(s), fmt, a, b);
    HAL_UART_Transmit(&huart2, (uint8_t *)s, (uint16_t)n, 100);
}

static void servo_set(int idx, int grados)
{
    if (grados < 0) grados = 0;
    if (grados > 180) grados = 180;
    angulo[idx] = grados;
    uint32_t us = PULSO_MIN_US + (uint32_t)grados * (PULSO_MAX_US - PULSO_MIN_US) / 180U;
    __HAL_TIM_SET_COMPARE(&htim1, canal[idx], us);   /* 1 tick = 1 µs */
    print("Servo %d -> %d grados", idx + 1, grados);
    print(" (%d us)\r\n", (int)us, 0);
}

static void servo_barrido(int idx)
{
    for (int g = 0; g <= 180; g += 10) { servo_set(idx, g); HAL_Delay(g == 0 ? 600 : 250); }
    HAL_Delay(400);
    servo_set(idx, 90);
}

static void procesar(char *linea)
{
    if (linea[0] == '?') {
        for (int i = 0; i < 3; i++) print("Servo %d: %d grados\r\n", i + 1, angulo[i]);
        return;
    }
    char *p = linea;
    int num = (int)strtol(p, &p, 10);
    while (*p == ' ') p++;
    if (num < 1 || num > 3 || *p == '\0') {
        print("Comando no valido. Uso: \"1 90\", \"2 b\" o \"?\"\r\n", 0, 0);
        return;
    }
    if (*p == 'b' || *p == 'B') servo_barrido(num - 1);
    else servo_set(num - 1, (int)strtol(p, NULL, 10));
}

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    GPIO_Init();
    USART2_Init();
    TIM1_Init();

    print("\r\n=== Prueba de servos (TIM1 50 Hz) ===\r\n"
          "Servo1=PA8(D7) Servo2=PA9(D8) Servo3=PA10(D2). Todos en 90.\r\n", 0, 0);
    print("Comandos: \"1 90\", \"2 b\" (barrido), \"?\"\r\n", 0, 0);

    char linea[24];
    int len = 0;
    uint32_t t_led = HAL_GetTick();

    for (;;) {
        /* Lectura por sondeo, un byte a la vez */
        uint8_t c;
        if (HAL_UART_Receive(&huart2, &c, 1, 10) == HAL_OK) {
            if (c == '\r' || c == '\n') {
                if (len > 0) { linea[len] = '\0'; procesar(linea); len = 0; }
            } else if (len < (int)sizeof(linea) - 1) {
                linea[len++] = (char)c;
            }
        }
        if (HAL_GetTick() - t_led >= 250) {
            t_led = HAL_GetTick();
            HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);
            HAL_GPIO_TogglePin(GPIOH, GPIO_PIN_1);   /* LED blinky externo */
        }
    }
}

/* TIM1 en APB2: 100 MHz. PSC = 99 -> 1 MHz (1 µs por tick). ARR = 19999 -> 20 ms (50 Hz). */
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
    oc.Pulse        = PULSO_MIN_US + 90U * (PULSO_MAX_US - PULSO_MIN_US) / 180U;
    oc.OCPolarity   = TIM_OCPOLARITY_HIGH;
    oc.OCNPolarity  = TIM_OCNPOLARITY_HIGH;
    oc.OCFastMode   = TIM_OCFAST_DISABLE;
    oc.OCIdleState  = TIM_OCIDLESTATE_RESET;
    oc.OCNIdleState = TIM_OCNIDLESTATE_RESET;
    for (int i = 0; i < 3; i++)
        if (HAL_TIM_PWM_ConfigChannel(&htim1, &oc, canal[i]) != HAL_OK) Error_Handler();

    /* TIM1 es un temporizador avanzado: sin MOE las salidas no se activan */
    bdt.OffStateRunMode  = TIM_OSSR_DISABLE;
    bdt.OffStateIDLEMode = TIM_OSSI_DISABLE;
    bdt.LockLevel        = TIM_LOCKLEVEL_OFF;
    bdt.DeadTime         = 0;
    bdt.BreakState       = TIM_BREAK_DISABLE;
    bdt.BreakPolarity    = TIM_BREAKPOLARITY_HIGH;
    bdt.AutomaticOutput  = TIM_AUTOMATICOUTPUT_DISABLE;
    if (HAL_TIMEx_ConfigBreakDeadTime(&htim1, &bdt) != HAL_OK) Error_Handler();

    for (int i = 0; i < 3; i++)
        if (HAL_TIM_PWM_Start(&htim1, canal[i]) != HAL_OK) Error_Handler();
}

void HAL_TIM_PWM_MspInit(TIM_HandleTypeDef *h)
{
    if (h->Instance != TIM1) return;
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_TIM1_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    g.Pin       = GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10;
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_NOPULL;
    g.Speed     = GPIO_SPEED_FREQ_LOW;
    g.Alternate = GPIO_AF1_TIM1;
    HAL_GPIO_Init(GPIOA, &g);
}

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
    g.Pin   = GPIO_PIN_5;
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOA, &g);

    /* PH1 (OSC_OUT) queda libre porque el reloj viene del HSI */
    __HAL_RCC_GPIOH_CLK_ENABLE();
    g.Pin = GPIO_PIN_1;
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
    g.Pin       = GPIO_PIN_2 | GPIO_PIN_3;
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_PULLUP;
    g.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = GPIO_AF7_USART2;
    HAL_GPIO_Init(GPIOA, &g);
}

void Error_Handler(void)
{
    __disable_irq();
    for (;;) { }
}
