
#ifndef WS2812_ENCODE_H
#define WS2812_ENCODE_H

#include <stdint.h>

/* Tira de 4 LEDs WS2812B; cada LED necesita 24 bits (G, R, B, con el bit más significativo primero). */
#define WS2812_LEDS         4U
#define WS2812_BITS         (WS2812_LEDS * 24U)

/* Con el timer a 100 MHz, ARR = 124 da 125 cuentas = 1.25 us = 800 kHz, la velocidad de la WS2812B. */
#define WS2812_PERIOD_TICKS 125U
#define WS2812_T0H_TICKS    40U    /* Bit 0: alto 0.40 us. */
#define WS2812_T1H_TICKS    80U    /* Bit 1: alto 0.80 us. */

/* El reset de la tira exige más de 50 us en bajo: 50 periodos de 1.25 us dan 62.5 us. */
#define WS2812_RESET_SLOTS  50U
#define WS2812_BUF_LEN      (WS2812_BITS + WS2812_RESET_SLOTS)

/* Tope de brillo en software (porcentaje de la escala completa) para no exceder la corriente del USB. */
#define WS2812_MAX_PCT      40U

/* Escala un valor de 0 a 255 por el brillo pedido (0 a 100 %) y por el tope WS2812_MAX_PCT. */
uint8_t ws2812_scale(uint8_t value, uint8_t brightness_pct);

/* Llena buf (WS2812_BUF_LEN palabras) con los anchos de pulso de cada bit, en orden GRB, más el reset en ceros. */
void ws2812_encode(const uint8_t rgb[WS2812_LEDS][3], uint8_t brightness_pct, uint16_t *buf);

#endif
