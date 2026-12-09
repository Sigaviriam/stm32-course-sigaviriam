
/* Salida de reloj MCO1 en PA8: permite medir con osciloscopio HSI, LSE y PLL, con preescaler de 1 a 5. */
#include "stm32f4xx_hal.h"
#include "mco.h"
#include "system.h"

/* Frecuencias nominales de cada fuente; el PLL sigue a SYSTEM_CORE_HZ porque SYSCLK sale de él. */
#define MCO_HSI_HZ   HSI_VALUE
#define MCO_LSE_HZ   LSE_VALUE
#define MCO_PLL_HZ   SYSTEM_CORE_HZ

/* Estado vigente de la salida; mco_set lo actualiza solo cuando el hardware ya quedó configurado. */
static mco_src_t mco_src = MCO_SRC_HSI;
static uint32_t  mco_div = 1U;

/* Traducen los parámetros del módulo a las constantes de la HAL. */
static uint32_t hal_source(mco_src_t src);
static uint32_t hal_divider(uint32_t div);


bool mco_set(mco_src_t src, uint32_t div)
{
    /* Rechaza preescalers fuera del rango del hardware y fuentes desconocidas. */
    if ((div < MCO_DIV_MIN) || (div > MCO_DIV_MAX) || (src > MCO_SRC_PLL)) {
        return false;
    }
    /* El LSE solo puede mostrarse si arrancó; de lo contrario PA8 quedaría sin señal. */
    if ((src == MCO_SRC_LSE) && !system_lse_ready()) {
        return false;
    }

    /* La HAL habilita GPIOA, pone PA8 en AF0 con velocidad muy alta y programa MCO1 y MCO1PRE. */
    HAL_RCC_MCOConfig(RCC_MCO1, hal_source(src), hal_divider(div));
    mco_src = src;
    mco_div = div;
    return true;
}


mco_src_t mco_get_src(void)
{
    /* Última fuente aceptada por mco_set. */
    return mco_src;
}


uint32_t mco_get_div(void)
{
    /* Último preescaler aceptado por mco_set. */
    return mco_div;
}


uint32_t mco_get_freq_hz(void)
{
    uint32_t base_hz;

    /* Frecuencia de la fuente seleccionada, antes de dividir. */
    switch (mco_src) {
    case MCO_SRC_LSE:
        base_hz = MCO_LSE_HZ;
        break;
    case MCO_SRC_PLL:
        base_hz = MCO_PLL_HZ;
        break;
    case MCO_SRC_HSI:
    default:
        base_hz = MCO_HSI_HZ;
        break;
    }
    return base_hz / mco_div;
}


const char *mco_src_name(mco_src_t src)
{
    /* Texto usado en los mensajes de los comandos. */
    switch (src) {
    case MCO_SRC_HSI:
        return "HSI";
    case MCO_SRC_LSE:
        return "LSE";
    case MCO_SRC_PLL:
        return "PLL";
    default:
        return "?";
    }
}


static uint32_t hal_source(mco_src_t src)
{
    /* Correspondencia con los valores de MCO1[1:0]. */
    switch (src) {
    case MCO_SRC_LSE:
        return RCC_MCO1SOURCE_LSE;
    case MCO_SRC_PLL:
        return RCC_MCO1SOURCE_PLLCLK;
    case MCO_SRC_HSI:
    default:
        return RCC_MCO1SOURCE_HSI;
    }
}


static uint32_t hal_divider(uint32_t div)
{
    /* Correspondencia con los valores de MCO1PRE[2:0]: 0xx sin división, 100 a 111 dividen por 2 a 5. */
    switch (div) {
    case 2U:
        return RCC_MCODIV_2;
    case 3U:
        return RCC_MCODIV_3;
    case 4U:
        return RCC_MCODIV_4;
    case 5U:
        return RCC_MCODIV_5;
    case 1U:
    default:
        return RCC_MCODIV_1;
    }
}
