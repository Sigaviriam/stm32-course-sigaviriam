
#ifndef JOYSTICK_MATH_H
#define JOYSTICK_MATH_H

#include <stdint.h>

/* Cálculos del joystick sin hardware: normalización de ejes y movimiento del punto dentro del rectángulo. */

/* Un eje normalizado va de -JOY_NORM_MAX a +JOY_NORM_MAX; la zona muerta alrededor del centro da 0. */
#define JOY_NORM_MAX        1000
#define JOY_DEADZONE_RAW    250U    /* Cuentas del ADC alrededor del centro que se ignoran. */
/* Velocidad máxima del punto: 1.5 píxeles por actualización (24/16) con el joystick a fondo. */
#define JOY_SPEED_MAX_Q4    24
#define JOY_FRAC_BITS       4

typedef struct {
    int16_t x_q4;        /* Posición del punto en 1/16 de píxel, medida desde la esquina del área de movimiento. */
    int16_t y_q4;
    int16_t x_max_q4;    /* Límite superior de cada coordenada (el mínimo es 0). */
    int16_t y_max_q4;
} joy_dot_t;

/* Convierte una lectura cruda a -1000..+1000 respecto del centro calibrado, con zona muerta. */
int16_t joy_axis_norm(uint16_t raw, uint16_t center);

/* Prepara un área de move_w x move_h posiciones (píxeles) y pone el punto en el centro. */
void joy_dot_init(joy_dot_t *dot, uint8_t move_w, uint8_t move_h);

/* Un paso de movimiento; ny positivo significa mover el punto hacia arriba. El punto se detiene en los bordes. */
void joy_dot_step(joy_dot_t *dot, int16_t nx, int16_t ny);

/* Coordenadas en píxeles con origen en el centro del área: X crece a la derecha, Y hacia arriba. */
int16_t joy_dot_x(const joy_dot_t *dot);
int16_t joy_dot_y(const joy_dot_t *dot);

#endif
