
#ifndef WS2812_H
#define WS2812_H

#include <stdbool.h>
#include <stdint.h>
#include "ws2812_encode.h"

/* Tira WS2812B en PA6 (TIM3_CH1, DMA1 Stream 4 canal 5), alimentada a través del 74HCT245. */

/* Configura PA6, TIM3 a 800 kHz y el DMA; la tira arranca apagada y con el brillo en 50 %. */
void ws2812_init(void);

/* Fija el color (0 a 255 por componente) del LED n (1 a WS2812_LEDS); false si n o el módulo no son válidos. */
bool ws2812_set_color(uint8_t n, uint8_t r, uint8_t g, uint8_t b);
/* Igual para todos los LEDs. */
void ws2812_set_all(uint8_t r, uint8_t g, uint8_t b);

/* Brillo pedido de 0 a 100 %; el tope interno lo limita al 40 % de la escala (ver WS2812_MAX_PCT). */
bool ws2812_set_brightness(uint8_t percent);
uint8_t ws2812_get_brightness(void);

/* Lee el color programado de un LED (1 a WS2812_LEDS). */
bool ws2812_get_color(uint8_t n, uint8_t *r, uint8_t *g, uint8_t *b);

/* Se llama en cada vuelta del bucle principal: sube el brillo gradualmente y reenvía la tira cuando hay cambios. */
void ws2812_poll(void);

#endif
