#ifndef HEARTBEAT_H
#define HEARTBEAT_H

#include <stdbool.h>
#include <stdint.h>

/* Periodo mínimo y máximo admitidos por heartbeat_set_period, expresados en milisegundos. */
#define HEARTBEAT_MIN_MS    50U
#define HEARTBEAT_MAX_MS  5000U

/* Configura TIM5 y PH1; cada toggle_ms transcurrido cambia el nivel del LED. */
void     heartbeat_init(uint32_t toggle_ms);

/* Modifica el intervalo dentro de los límites definidos y señala si la solicitud fue aceptada. */
bool     heartbeat_set_period(uint32_t toggle_ms);
/* Lee el periodo actualmente configurado, en milisegundos. */
uint32_t heartbeat_get_period(void);

#endif
