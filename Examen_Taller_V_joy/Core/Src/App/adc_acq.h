
#ifndef ADC_ACQ_H
#define ADC_ACQ_H

#include <stdbool.h>
#include <stdint.h>
#include "adc_stats.h"

/* Adquisición de 2 canales (PA0 = canal 1, PA1 = canal 2) a 12 bits con ADC1, disparada por TIM2_TRGO y DMA2. */

/* Muestras por canal en cada arreglo (lo exige la rúbrica). */
#define ADC_ACQ_SAMPLES    512U

/* Límites de la frecuencia de muestreo por canal; el ADC convierte los 2 canales en unos 5.5 us. */
#define ADC_ACQ_RATE_MIN   1000U
#define ADC_ACQ_RATE_MAX   100000U
#define ADC_ACQ_RATE_DEF   48000U

typedef enum {
    ADC_STATE_IDLE,       /* Detenido, sin captura en curso. */
    ADC_STATE_CAPTURING,  /* Captura única en curso. */
    ADC_STATE_CAPTURED,   /* Captura única terminada; los arreglos conservan esos 512 datos. */
    ADC_STATE_LIVE        /* Captura continua: los arreglos se renuevan en cada bloque de 512 muestras. */
} adc_state_t;

typedef enum {
    ADC_DUMP_OK,          /* El volcado quedó programado. */
    ADC_DUMP_NO_DATA,     /* Todavía no hay ninguna captura. */
    ADC_DUMP_BUSY,        /* Hay una captura o un volcado en curso. */
    ADC_DUMP_UNAVAILABLE  /* El ADC no se inicializó en esta aplicación. */
} adc_dump_result_t;

/* Configura GPIO, ADC1, DMA2 Stream 0 y TIM2; deja todo detenido hasta la primera captura. */
void adc_acq_init(void);

/* Cambia la frecuencia de muestreo (Hz) por canal; false si está fuera de rango o el ADC no está listo. */
bool adc_acq_set_rate(uint32_t hz);
/* Frecuencia real de muestreo que produce el timer (puede diferir un poco de la pedida). */
uint32_t adc_acq_get_rate(void);

/* Captura única de 512 muestras por canal; false si no pudo arrancar. */
bool adc_acq_start_capture(void);
/* Captura continua para la pantalla; false si no pudo arrancar. */
bool adc_acq_start_live(void);
/* Detiene el timer y el DMA. */
void adc_acq_stop(void);

adc_state_t adc_acq_get_state(void);
/* Bloques de 512 muestras completados desde el arranque y desbordamientos del ADC detectados. */
uint32_t adc_acq_get_frames(void);
uint32_t adc_acq_get_overruns(void);

/* Calcula estadísticas de ambos canales sobre una copia coherente; false si no hay datos. */
bool adc_acq_get_stats(adc_stats_t stats[2]);

/* Programa el envío de los 512 datos de cada canal por la consola (se transmite en tandas). */
adc_dump_result_t adc_acq_dump_request(void);

/* Se llama en cada vuelta del bucle principal: recupera desbordamientos y avanza el volcado. */
void adc_acq_poll(void);

/* Joystick: PC0 (VRx) y PC1 (VRy) se leen con el grupo inyectado de ADC1 (disparo por software). */
bool adc_acq_joy_init(void);
/* Una lectura de ambos ejes (0..4095); false si hay una captura regular en curso o el ADC no está listo. */
bool adc_acq_joy_read(uint16_t *x, uint16_t *y);

/* Copia coherente de las primeras count muestras (máx. 512) de cada canal; devuelve en *frame el número de bloque. */
bool adc_acq_copy_latest(uint16_t *dst1, uint16_t *dst2, uint16_t count, uint32_t *frame);

/* Promedio de las últimas n parejas que el DMA ya escribió (máx. 32), sin esperar a que se complete el bloque;
   false si no hay captura continua. */
bool adc_acq_latest(uint16_t *v1, uint16_t *v2, uint16_t n);

/* Texto del estado para los mensajes. */
const char *adc_acq_state_name(adc_state_t state);

#endif
