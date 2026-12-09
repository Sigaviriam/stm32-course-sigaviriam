
#ifndef FONT5X7_H
#define FONT5X7_H

#include <stdint.h>

/* Fuente de 5 columnas por 7 filas para ASCII 32 a 122; cada byte es una columna y el bit 0 es la fila superior. */
#define FONT5X7_WIDTH    5U
#define FONT5X7_HEIGHT   7U
/* Avance horizontal por carácter: 5 columnas más 1 de separación. */
#define FONT5X7_ADVANCE  6U

/* Devuelve las 5 columnas del carácter c; los caracteres fuera de rango se dibujan como '?'. */
const uint8_t *font5x7_glyph(char c);

#endif
