
#ifndef JOYSTICK_H
#define JOYSTICK_H

#include <stdbool.h>
#include <stdint.h>

/* Joystick analógico: VRx en PC0, VRy en PC1 (grupo inyectado de ADC1) y pulsador SW en PC4 (EXTI4). */

/* Si el punto se mueve al revés de lo esperado, cambiar estos signos (depende de cómo quedó montado el módulo). */
#define JOY_INVERT_X   0
#define JOY_INVERT_Y   0
/* 1 = intercambia los ejes: Y positivo del joystick mueve el punto a X positivo, Y negativo a X negativo. */
#define JOY_SWAP_XY    1

/* Área de movimiento del punto (píxeles); la pantalla dibuja el rectángulo alrededor de esta zona. */
#define JOY_AREA_W     71U
#define JOY_AREA_H     35U

/* Configura PC4 con interrupción y el grupo inyectado, y calibra el centro. */
void joystick_init(void);

/* Lee los ejes cada 20 ms (si el ADC no está capturando), mueve el punto y atiende el pulsador. */
void joystick_poll(void);

/* true una sola vez por cada pulsación válida de SW. */
bool joystick_take_press(void);

/* Pone el punto en el centro. */
void joystick_center_dot(void);

/* Vuelve a medir el centro de reposo (el joystick debe estar suelto); false si no se pudo leer el ADC. */
bool joystick_calibrate(void);

/* Coordenadas con origen en el centro: X a la derecha, Y hacia arriba. */
int16_t joystick_x(void);
int16_t joystick_y(void);

/* Inclinación actual de la palanca, -1000 a +1000 por eje (0 dentro de la zona muerta), con la misma orientación que el punto. */
void joystick_get_axes(int16_t *x, int16_t *y);

/* Últimas lecturas crudas y centro calibrado, para los mensajes de diagnóstico. */
void joystick_get_raw(uint16_t *x, uint16_t *y, uint16_t *center_x, uint16_t *center_y);
bool joystick_raw_valid(void);

/* Si está activo, cada cambio de coordenadas se imprime por la consola. */
void joystick_set_stream(bool on);
bool joystick_get_stream(void);

#endif
