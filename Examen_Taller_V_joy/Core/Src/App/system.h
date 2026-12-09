#ifndef SYSTEM_H
#define SYSTEM_H

#include <stdbool.h>

/* Frecuencia objetivo del núcleo exigida por el examen. */
#define SYSTEM_CORE_HZ  100000000UL

/* Configura HSI + PLL a 100 MHz, ajusta los divisores de bus y arranca el LSE. */
void SystemClock_Config(void);

/* Informa si el oscilador LSE (32.768 kHz) arrancó; sin él no se puede sacar LSE por MCO1. */
bool system_lse_ready(void);

/* Estado de detención común cuando falla una inicialización esencial del hardware. */
void Error_Handler(void);

#endif
