#ifndef MCO_H
#define MCO_H

#include <stdbool.h>
#include <stdint.h>

/* Señales internas que el examen exige poder observar en MCO1 (PA8). */
typedef enum {
    MCO_SRC_HSI,   /* Oscilador interno de 16 MHz. */
    MCO_SRC_LSE,   /* Cristal externo de 32.768 kHz. */
    MCO_SRC_PLL    /* Salida del PLL principal: 100 MHz antes del preescaler. */
} mco_src_t;

/* El hardware admite preescaler de 1 a 5 (RCC_CFGR, MCO1PRE). */
#define MCO_DIV_MIN  1U
#define MCO_DIV_MAX  5U

/* Activa PA8 como MCO1 con la fuente y el preescaler indicados; false si la petición no es válida. */
bool        mco_set(mco_src_t src, uint32_t div);

/* Estado vigente de la salida, útil para los comandos de consulta. */
mco_src_t   mco_get_src(void);
uint32_t    mco_get_div(void);

/* Frecuencia teórica que debe medirse en PA8, en Hz. */
uint32_t    mco_get_freq_hz(void);

/* Nombre legible de una fuente ("HSI", "LSE", "PLL"). */
const char *mco_src_name(mco_src_t src);

#endif
