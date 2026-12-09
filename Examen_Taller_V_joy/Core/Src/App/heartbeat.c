
/* Servicio de actividad: TIM5 produce una interrupción por intervalo y alterna el LED de GPIOH. */
#include "stm32f411xe.h"
#include "stm32f4xx_hal.h"
#include "heartbeat.h"
#include "system.h"

/* Selección de hardware y escala temporal interna del contador del heartbeat. */
#define HB_TIM       TIM5
#define HB_TICK_HZ   10000U
#define HB_LED_PORT  GPIOH
#define HB_LED_PIN   GPIO_PIN_1


/* Estado HAL privado; el periodo es volatile porque se consulta desde contexto principal y se actualiza en ejecución. */
static TIM_HandleTypeDef htim_hb;
static volatile uint32_t hb_period_ms;


/* En STM32F4 el reloj de los temporizadores APB1 se duplica si el prescaler APB1 no es DIV1. */
static uint32_t hb_timer_clock_hz(void)
{
    uint32_t pclk1 = HAL_RCC_GetPCLK1Freq();
    if ((RCC->CFGR & RCC_CFGR_PPRE1) == RCC_CFGR_PPRE1_DIV1) {
        return pclk1;
    }
    return 2U * pclk1;
}

void heartbeat_init(uint32_t toggle_ms)
{
    GPIO_InitTypeDef gpio = {0};

    /* Habilita los relojes de puerto H y TIM5 antes de configurar sus registros. */
    __HAL_RCC_GPIOH_CLK_ENABLE();
    __HAL_RCC_TIM5_CLK_ENABLE();

    /* PH1 se usa como salida push-pull, sin pull interno y con velocidad baja. */
    gpio.Pin   = HB_LED_PIN;
    gpio.Mode  = GPIO_MODE_OUTPUT_PP;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(HB_LED_PORT, &gpio);

    /* El prescaler establece 10 kHz; el autoreload convierte toggle_ms en 10 cuentas por milisegundo. */
    hb_period_ms = toggle_ms;
    htim_hb.Instance               = HB_TIM;
    htim_hb.Init.Prescaler         = (hb_timer_clock_hz() / HB_TICK_HZ) - 1U;
    htim_hb.Init.CounterMode       = TIM_COUNTERMODE_UP;
    htim_hb.Init.Period            = (toggle_ms * (HB_TICK_HZ / 1000U)) - 1U;
    htim_hb.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    htim_hb.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    if (HAL_TIM_Base_Init(&htim_hb) != HAL_OK) {
        Error_Handler();
    }

    /* La IRQ tiene prioridad 3 y HAL_TIM_IRQHandler distribuye después el evento al callback HAL. */
    HAL_NVIC_SetPriority(TIM5_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(TIM5_IRQn);
    if (HAL_TIM_Base_Start_IT(&htim_hb) != HAL_OK) {
        Error_Handler();
    }
}

bool heartbeat_set_period(uint32_t toggle_ms)
{
    /* Los límites públicos (50–5000 ms) descartan parpadeo demasiado rápido o demasiado lento. */
    if ((toggle_ms < HEARTBEAT_MIN_MS) || (toggle_ms > HEARTBEAT_MAX_MS)) {
        return false;
    }
    /* Actualiza el periodo consultable y el registro ARR; el contador sigue funcionando en modo interrupción. */
    hb_period_ms = toggle_ms;
    __HAL_TIM_SET_AUTORELOAD(&htim_hb, (toggle_ms * (HB_TICK_HZ / 1000U)) - 1U);
    return true;
}

uint32_t heartbeat_get_period(void)
{
    /* Devuelve el último intervalo aceptado por init o set_period. */
    return hb_period_ms;
}

/* Vector de interrupción de TIM5: delega el reconocimiento del evento a la HAL. */
void TIM5_IRQHandler(void)
{
    HAL_TIM_IRQHandler(&htim_hb);
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    /* Ignora otros temporizadores y conmuta PH1 solo para el evento de TIM5. */
    if (htim->Instance == HB_TIM) {
        HAL_GPIO_TogglePin(HB_LED_PORT, HB_LED_PIN);
    }
}
