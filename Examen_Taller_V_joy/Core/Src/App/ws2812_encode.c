
/* Conversión de colores RGB a los anchos de pulso que recibe el comparador del timer; sin hardware, probable en el PC. */
#include "ws2812_encode.h"


uint8_t ws2812_scale(uint8_t value, uint8_t brightness_pct)
{
    uint32_t pct = (brightness_pct > 100U) ? 100U : brightness_pct;

    /* value x brillo x tope / (100 x 100), redondeado al entero más cercano. */
    return (uint8_t)(((uint32_t)value * pct * WS2812_MAX_PCT + 5000U) / 10000U);
}


void ws2812_encode(const uint8_t rgb[WS2812_LEDS][3], uint8_t brightness_pct, uint16_t *buf)
{
    uint32_t index = 0U;

    for (uint32_t led = 0U; led < WS2812_LEDS; led++) {
        /* La WS2812B espera verde, rojo y azul (no RGB); los comandos reciben RGB y aquí se reordena. */
        const uint8_t order[3] = {
            ws2812_scale(rgb[led][1], brightness_pct),
            ws2812_scale(rgb[led][0], brightness_pct),
            ws2812_scale(rgb[led][2], brightness_pct)
        };
        for (uint32_t c = 0U; c < 3U; c++) {
            for (int8_t bit = 7; bit >= 0; bit--) {
                buf[index] = (((order[c] >> bit) & 1U) != 0U) ? WS2812_T1H_TICKS : WS2812_T0H_TICKS;
                index++;
            }
        }
    }
    /* Después de los datos, el comparador en 0 mantiene la línea en bajo durante el reset. */
    for (uint32_t i = 0U; i < WS2812_RESET_SLOTS; i++) {
        buf[index] = 0U;
        index++;
    }
}
