
/* Driver de la WS2812B: TIM3_CH1 genera los pulsos de 800 kHz y DMA1 Stream 4 actualiza el comparador en cada bit. */
#include <string.h>
#include "stm32f4xx_hal.h"
#include "ws2812.h"
#include "system.h"

/* El brillo efectivo se acerca al pedido de a 5 puntos cada 20 ms, para evitar saltos bruscos de corriente. */
#define RAMP_STEP_PCT    5U
#define RAMP_PERIOD_MS   20U

/* La tira se reenvía aunque no haya cambios: si un ruido en la línea de datos enciende algún LED, se corrige en menos de 250 ms. */
#define REFRESH_MS       250U

static TIM_HandleTypeDef htim3;
static DMA_HandleTypeDef hdma_tim3_ch1;
static uint16_t pulse_buf[WS2812_BUF_LEN];        /* Lo lee el DMA mientras dura la transferencia. */
static uint8_t colors[WS2812_LEDS][3];            /* Colores pedidos por el usuario, en RGB. */
static uint8_t brightness_target = 50U;           /* Brillo pedido por el usuario. */
static uint8_t brightness_now = 0U;               /* Brillo realmente aplicado; sube de a pasos hasta el pedido. */
static uint32_t last_ramp_ms = 0U;
static uint32_t last_send_ms = 0U;
static bool dirty = true;                         /* Hay un cambio sin enviar a la tira. */
static volatile bool busy = false;                /* Hay una transferencia DMA en curso. */
static volatile bool done = false;                /* El DMA terminó y falta detener el timer desde el ciclo principal. */
static bool initialized = false;


void ws2812_init(void)
{
    TIM_OC_InitTypeDef oc = {0};
    uint32_t clock_hz;

    /* TIM3 está en APB1: su reloj es 2 x PCLK1 = 100 MHz porque APB1 va dividido por 2. */
    clock_hz = 2U * HAL_RCC_GetPCLK1Freq();
    htim3.Instance               = TIM3;
    htim3.Init.Prescaler         = 0U;
    htim3.Init.CounterMode       = TIM_COUNTERMODE_UP;
    htim3.Init.Period            = ((clock_hz / 800000U) - 1U);   /* 100 MHz / 800 kHz - 1 = 124. */
    htim3.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    if (HAL_TIM_PWM_Init(&htim3) != HAL_OK) {   /* Llama a HAL_TIM_PWM_MspInit para PA6 y el DMA. */
        Error_Handler();
    }

    /* PWM1 con polaridad alta: la salida está en alto mientras CNT < CCR1, así CCR1 es el ancho del pulso. */
    oc.OCMode     = TIM_OCMODE_PWM1;
    oc.Pulse      = 0U;
    oc.OCPolarity = TIM_OCPOLARITY_HIGH;
    oc.OCFastMode = TIM_OCFAST_DISABLE;
    if (HAL_TIM_PWM_ConfigChannel(&htim3, &oc, TIM_CHANNEL_1) != HAL_OK) {
        Error_Handler();
    }

    /* La tira arranca apagada; el primer envío ocurre en ws2812_poll. */
    memset(colors, 0, sizeof colors);
    initialized = true;
}


bool ws2812_set_color(uint8_t n, uint8_t r, uint8_t g, uint8_t b)
{
    if ((!initialized) || (n < 1U) || (n > WS2812_LEDS)) {
        return false;
    }
    colors[n - 1U][0] = r;
    colors[n - 1U][1] = g;
    colors[n - 1U][2] = b;
    dirty = true;
    return true;
}


void ws2812_set_all(uint8_t r, uint8_t g, uint8_t b)
{
    for (uint8_t n = 1U; n <= WS2812_LEDS; n++) {
        (void)ws2812_set_color(n, r, g, b);
    }
}


bool ws2812_set_brightness(uint8_t percent)
{
    if ((!initialized) || (percent > 100U)) {
        return false;
    }
    brightness_target = percent;
    return true;
}


uint8_t ws2812_get_brightness(void)
{
    return brightness_target;
}


bool ws2812_get_color(uint8_t n, uint8_t *r, uint8_t *g, uint8_t *b)
{
    if ((n < 1U) || (n > WS2812_LEDS)) {
        return false;
    }
    *r = colors[n - 1U][0];
    *g = colors[n - 1U][1];
    *b = colors[n - 1U][2];
    return true;
}


void ws2812_poll(void)
{
    uint32_t now_ms = HAL_GetTick();

    if (!initialized) {
        return;
    }

    /* El DMA terminó: se detiene el timer y la línea queda en bajo, que es el reset de la tira. */
    if (done) {
        (void)HAL_TIM_PWM_Stop_DMA(&htim3, TIM_CHANNEL_1);
        done = false;
        busy = false;
    }

    /* Acerca el brillo aplicado al pedido en pasos pequeños; cada paso obliga a reenviar la tira. */
    if ((brightness_now != brightness_target) && ((now_ms - last_ramp_ms) >= RAMP_PERIOD_MS)) {
        last_ramp_ms = now_ms;
        if (brightness_now < brightness_target) {
            uint32_t gap = (uint32_t)brightness_target - (uint32_t)brightness_now;

            brightness_now = (uint8_t)((gap > RAMP_STEP_PCT) ? ((uint32_t)brightness_now + RAMP_STEP_PCT) : brightness_target);
        } else {
            uint32_t gap = (uint32_t)brightness_now - (uint32_t)brightness_target;

            brightness_now = (uint8_t)((gap > RAMP_STEP_PCT) ? ((uint32_t)brightness_now - RAMP_STEP_PCT) : brightness_target);
        }
        dirty = true;
    }

    if ((now_ms - last_send_ms) >= REFRESH_MS) {
        dirty = true;
    }

    /* Solo se inicia una transferencia nueva cuando la anterior terminó. */
    if (dirty && !busy) {
        last_send_ms = now_ms;
        ws2812_encode(colors, brightness_now, pulse_buf);
        busy = true;
        dirty = false;
        if (HAL_TIM_PWM_Start_DMA(&htim3, TIM_CHANNEL_1, (uint32_t *)pulse_buf, WS2812_BUF_LEN) != HAL_OK) {
            busy = false;
            dirty = true;   /* Se reintenta en la siguiente vuelta. */
        }
    }
}


/* Vector externo del stream que alimenta el comparador. */
void DMA1_Stream4_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_tim3_ch1);
}


void HAL_TIM_PWM_MspInit(TIM_HandleTypeDef *htim)
{
    GPIO_InitTypeDef gpio = {0};

    if (htim->Instance != TIM3) {
        return;
    }

    /* Relojes de TIM3, GPIOA y DMA1; PA6 pasa a TIM3_CH1 con la función alterna AF2. */
    __HAL_RCC_TIM3_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    gpio.Pin       = GPIO_PIN_6;
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_PULLDOWN;   /* Mantiene la línea en bajo (reset de la tira) si el timer deja de manejarla. */
    gpio.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;   /* Flancos rápidos: la señal es de 800 kHz con pulsos de 0.4 us. */
    gpio.Alternate = GPIO_AF2_TIM3;
    HAL_GPIO_Init(GPIOA, &gpio);

    /* DMA1 Stream4/Canal 5 es la petición TIM3_CH1 (RM0383, tabla 27); cada petición lleva una palabra de 16 bits a CCR1. */
    hdma_tim3_ch1.Instance                 = DMA1_Stream4;
    hdma_tim3_ch1.Init.Channel             = DMA_CHANNEL_5;
    hdma_tim3_ch1.Init.Direction           = DMA_MEMORY_TO_PERIPH;
    hdma_tim3_ch1.Init.PeriphInc           = DMA_PINC_DISABLE;
    hdma_tim3_ch1.Init.MemInc              = DMA_MINC_ENABLE;
    hdma_tim3_ch1.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_tim3_ch1.Init.MemDataAlignment    = DMA_MDATAALIGN_HALFWORD;
    hdma_tim3_ch1.Init.Mode                = DMA_NORMAL;
    hdma_tim3_ch1.Init.Priority            = DMA_PRIORITY_VERY_HIGH;   /* Un retraso del DMA deforma los pulsos. */
    hdma_tim3_ch1.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_tim3_ch1) != HAL_OK) {
        Error_Handler();
    }
    __HAL_LINKDMA(htim, hdma[TIM_DMA_ID_CC1], hdma_tim3_ch1);

    /* Prioridad NVIC 1, junto al ADC: solo atiende el fin de la transferencia. */
    HAL_NVIC_SetPriority(DMA1_Stream4_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream4_IRQn);
}


void HAL_TIM_PWM_PulseFinishedCallback(TIM_HandleTypeDef *htim)
{
    /* Se entregaron todas las palabras (datos y reset); ws2812_poll detiene el timer fuera de la ISR. */
    if (htim->Instance == TIM3) {
        done = true;
    }
}
