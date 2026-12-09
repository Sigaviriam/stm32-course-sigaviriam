#ifndef COLOR_WHEEL_H
#define COLOR_WHEEL_H

#include <stdint.h>

/* Esfera cromática vista desde arriba (círculo HSV con valor máximo): el ángulo del joystick es el tono y la
   distancia al centro es la saturación. Centro = blanco; borde = color puro. Sin hardware, para probarla en un PC. */

/* Alcance de cada eje normalizado (igual que JOY_NORM_MAX): -1000 a +1000. */
#define COLOR_WHEEL_RADIUS  1000

typedef struct {
    uint16_t hue;          /* Tono en grados, 0 a 359: 0 rojo, 60 amarillo, 120 verde, 180 cian, 240 azul, 300 magenta. */
    uint8_t  saturation;   /* 0 a 100 %. */
    uint8_t  r;
    uint8_t  g;
    uint8_t  b;
} color_wheel_t;

/* Convierte la posición (x a la derecha, y hacia arriba, cada una de -1000 a +1000) en tono, saturación y RGB.
   El tono avanza en sentido antihorario desde la derecha; fuera del círculo la saturación se limita al 100 %. */
void color_wheel_from_xy(int16_t x, int16_t y, color_wheel_t *out);

/* Raíz cuadrada entera (parte entera); la usa también la pantalla para llevar el punto al borde del círculo. */
uint32_t color_wheel_isqrt(uint32_t value);

#endif
