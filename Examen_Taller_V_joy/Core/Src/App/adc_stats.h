
#ifndef ADC_STATS_H
#define ADC_STATS_H

#include <stdint.h>

/* Resumen de un arreglo de muestras de 12 bits; sirve para verificar la señal del generador. */
typedef struct {
    uint16_t min;       /* Muestra más baja. */
    uint16_t max;       /* Muestra más alta. */
    uint16_t mean;      /* Valor medio (nivel de continua). */
    uint32_t freq_hz;   /* Frecuencia estimada de la señal; 0 si no hay señal periódica detectable. */
} adc_stats_t;

/* Calcula mín, máx, media y frecuencia (por cruces ascendentes de la media) de n muestras tomadas a fs_hz. */
void adc_stats_compute(const uint16_t *samples, uint16_t n, uint32_t fs_hz, adc_stats_t *out);

#endif
