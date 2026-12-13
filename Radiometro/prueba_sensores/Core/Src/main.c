/* Prueba de sensores del radiómetro: UV (GY-ML8511 acondicionado, PA0) e IR (MLX90614, I2C1 PB8/PB9).
 * Imprime cada 500 ms por USART2 (ST-LINK VCP, 115200 8N1). LD2 (PA5) parpadea en cada lectura. */
#include <stdio.h>
#include "stm32f4xx_hal.h"

#define VREF_MV    3300           /* 3V3 de la Nucleo; poner el valor medido con multímetro */
#define VZ_MV      144            /* V_z medido en el nodo del ADC con el sensor tapado, en mV */
#define GANANCIA   3
#define N_PROM     16             /* conversiones promediadas por lectura */
#define MLX_ADDR   (0x5A << 1)
#define MLX_TA     0x06           /* temperatura ambiente */
#define MLX_TOBJ   0x07           /* temperatura del objeto */

static ADC_HandleTypeDef  hadc1;
static I2C_HandleTypeDef  hi2c1;
static UART_HandleTypeDef huart2;

void Error_Handler(void);
static void SystemClock_Config(void);
static void GPIO_Init(void);
static void USART2_Init(void);
static void I2C1_Init(void);
static void ADC1_Init(void);

void SysTick_Handler(void) { HAL_IncTick(); }

static void uart_puts(const char *s, int n)
{
    HAL_UART_Transmit(&huart2, (uint8_t *)s, (uint16_t)n, 100);
}

/* Formatea centésimas con signo correcto: -50 -> "-0.50" */
static void fmt_centi(char *dst, size_t len, int32_t c)
{
    const char *sg = (c < 0) ? "-" : "";
    int32_t a = (c < 0) ? -c : c;
    snprintf(dst, len, "%s%ld.%02ld", sg, (long)(a / 100), (long)(a % 100));
}

static int mlx_read_centi(uint8_t reg, int32_t *centi)
{
    uint8_t b[3];
    if (HAL_I2C_Mem_Read(&hi2c1, MLX_ADDR, reg, I2C_MEMADD_SIZE_8BIT, b, 3, 100) != HAL_OK)
        return -1;
    uint16_t raw = (uint16_t)((b[1] << 8) | b[0]);
    if (raw & 0x8000) return -2;           /* bit de error */
    *centi = (int32_t)raw * 2 - 27315;     /* 0,02 K por LSB -> centésimas de °C */
    return 0;
}

/* Promedia N_PROM conversiones de PA0; devuelve -1 si alguna falla. */
static int32_t adc_read_avg(void)
{
    uint32_t acc = 0;
    for (int i = 0; i < N_PROM; i++) {
        HAL_ADC_Start(&hadc1);
        if (HAL_ADC_PollForConversion(&hadc1, 10) != HAL_OK) {
            HAL_ADC_Stop(&hadc1);
            return -1;
        }
        acc += HAL_ADC_GetValue(&hadc1);
        HAL_ADC_Stop(&hadc1);
    }
    return (int32_t)((acc + N_PROM / 2) / N_PROM);
}

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    GPIO_Init();
    USART2_Init();
    I2C1_Init();
    ADC1_Init();

    char s[160];
    int n = snprintf(s, sizeof(s), "\r\n=== Radiometro: prueba UV + IR ===\r\n");
    uart_puts(s, n);

    /* Búsqueda de dispositivos I2C: debe aparecer 0x5A */
    int encontrados = 0;
    for (uint8_t a = 1; a < 127; a++) {
        if (HAL_I2C_IsDeviceReady(&hi2c1, (uint16_t)(a << 1), 1, 10) == HAL_OK) {
            n = snprintf(s, sizeof(s), "I2C: encontrado 0x%02X\r\n", a);
            uart_puts(s, n);
            encontrados++;
        }
    }
    n = snprintf(s, sizeof(s), "I2C: fin del escaneo (%d dispositivos)\r\n", encontrados);
    uart_puts(s, n);

    HAL_Delay(250);   /* el MLX90614 entrega su primer dato ~250 ms tras encender */

    for (;;) {
        /* --- Canal UV --- */
        int32_t raw = adc_read_avg();
        int32_t mv_acond = (raw < 0) ? -1 : (raw * VREF_MV + 2047) / 4095;
        int32_t dv_sensor = (mv_acond - VZ_MV) / GANANCIA;

        /* --- Canal IR --- */
        int32_t ta = 0, to = 0;
        int r1 = mlx_read_centi(MLX_TA, &ta);
        int r2 = mlx_read_centi(MLX_TOBJ, &to);

        if (r1 == 0 && r2 == 0) {
            char sta[12], sto[12];
            fmt_centi(sta, sizeof(sta), ta);
            fmt_centi(sto, sizeof(sto), to);
            n = snprintf(s, sizeof(s),
                "RAW=%ld Vacond=%ld mV dV=%ld mV | TAMB=%s TIR=%s C\r\n",
                (long)raw, (long)mv_acond, (long)dv_sensor, sta, sto);
        } else {
            n = snprintf(s, sizeof(s),
                "RAW=%ld Vacond=%ld mV dV=%ld mV | MLX ERR %d %d\r\n",
                (long)raw, (long)mv_acond, (long)dv_sensor, r1, r2);
        }
        uart_puts(s, n);
        HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);
        HAL_Delay(500);
    }
}

/* 100 MHz desde HSI: 16/8 = 2 MHz al VCO, x100 = 200 MHz, /2 = 100 MHz. APB1 = 50 MHz, APB2 = 100 MHz. */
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
    g.Pin   = GPIO_PIN_5;                 /* LD2 */
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOA, &g);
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
    /* STOP: SDA sube mientras SCL está en alto */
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
    /* Reset del periférico por si quedó BUSY */
    __HAL_RCC_I2C1_FORCE_RESET();
    __HAL_RCC_I2C1_RELEASE_RESET();
}

static void ADC1_Init(void)
{
    ADC_ChannelConfTypeDef ch = {0};
    hadc1.Instance                   = ADC1;
    hadc1.Init.ClockPrescaler        = ADC_CLOCK_SYNC_PCLK_DIV4;   /* 100/4 = 25 MHz (máx. 36) */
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

void Error_Handler(void)
{
    __disable_irq();
    for (;;) { }
}
