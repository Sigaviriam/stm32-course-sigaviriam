
/* Estadísticas de un bloque de muestras: sin dependencias de hardware, para poder probarlas en el PC. */
#include <stdbool.h>
#include "adc_stats.h"

/* Amplitud pico a pico mínima (en cuentas) para considerar que hay señal y no solo ruido del ADC. */
#define MIN_SWING_COUNTS  100U


void adc_stats_compute(const uint16_t *samples, uint16_t n, uint32_t fs_hz, adc_stats_t *out)
{
    uint32_t sum = 0U;
    uint16_t min = 0xFFFFU;
    uint16_t max = 0U;
    uint16_t hyst;
    uint16_t first = 0U;
    uint16_t last = 0U;
    uint16_t crossings = 0U;
    bool armed = false;

    out->freq_hz = 0U;
    if (n == 0U) {
        out->min = 0U;
        out->max = 0U;
        out->mean = 0U;
        return;
    }

    /* Una sola pasada para el mínimo, el máximo y la suma. */
    for (uint16_t i = 0U; i < n; i++) {
        if (samples[i] < min) {
            min = samples[i];
        }
        if (samples[i] > max) {
            max = samples[i];
        }
        sum += samples[i];
    }
    out->min = min;
    out->max = max;
    out->mean = (uint16_t)(sum / n);

    /* Con poca amplitud solo se vería ruido; no se intenta medir frecuencia. */
    if ((uint16_t)(max - min) < MIN_SWING_COUNTS) {
        return;
    }

    /* Cruce ascendente por la media con histéresis de 1/8 de la amplitud, para que el ruido no cuente cruces falsos. */
    hyst = (uint16_t)((max - min) / 8U);
    for (uint16_t i = 0U; i < n; i++) {
        if (samples[i] < (uint16_t)(out->mean - hyst)) {
            armed = true;
        } else if (armed && (samples[i] >= (uint16_t)(out->mean + hyst))) {
            if (crossings == 0U) {
                first = i;
            }
            last = i;
            crossings++;
            armed = false;
        }
    }

    /* N cruces delimitan N-1 periodos completos entre el primero y el último. */
    if ((crossings >= 2U) && (last > first)) {
        out->freq_hz = (uint32_t)(((uint64_t)(crossings - 1U) * fs_hz + ((last - first) / 2U)) / (last - first));
    }
}
