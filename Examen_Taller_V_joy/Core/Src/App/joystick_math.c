
#include "joystick_math.h"

/* Limita value al intervalo [low, high]. */
static int16_t clamp16(int32_t value, int32_t low, int32_t high);


int16_t joy_axis_norm(uint16_t raw, uint16_t center)
{
    int32_t delta = (int32_t)raw - (int32_t)center;
    int32_t span;
    int32_t result;

    if ((delta > -(int32_t)JOY_DEADZONE_RAW) && (delta < (int32_t)JOY_DEADZONE_RAW)) {
        return 0;
    }
    /* Recorrido útil hasta el extremo de cada lado; el signo de delta decide cuál. */
    span = (delta > 0) ? (4095 - (int32_t)center) : (int32_t)center;
    span -= (int32_t)JOY_DEADZONE_RAW;
    if (span < 1) {
        span = 1;
    }
    /* Se resta la zona muerta para que la respuesta arranque suavemente desde 0 y llegue a +-1000 en el extremo. */
    delta = (delta > 0) ? (delta - (int32_t)JOY_DEADZONE_RAW) : (delta + (int32_t)JOY_DEADZONE_RAW);
    result = (delta * JOY_NORM_MAX) / span;
    return clamp16(result, -JOY_NORM_MAX, JOY_NORM_MAX);
}


void joy_dot_init(joy_dot_t *dot, uint8_t move_w, uint8_t move_h)
{
    /* Posiciones 0..move_w-1; el centro de un área impar cae exactamente en un píxel. */
    dot->x_max_q4 = (int16_t)(((int32_t)move_w - 1) << JOY_FRAC_BITS);
    dot->y_max_q4 = (int16_t)(((int32_t)move_h - 1) << JOY_FRAC_BITS);
    dot->x_q4 = (int16_t)(dot->x_max_q4 / 2);
    dot->y_q4 = (int16_t)(dot->y_max_q4 / 2);
}


void joy_dot_step(joy_dot_t *dot, int16_t nx, int16_t ny)
{
    int32_t dx = ((int32_t)nx * JOY_SPEED_MAX_Q4) / JOY_NORM_MAX;
    int32_t dy = ((int32_t)ny * JOY_SPEED_MAX_Q4) / JOY_NORM_MAX;

    /* En pantalla Y crece hacia abajo, así que mover "arriba" resta. */
    dot->x_q4 = clamp16((int32_t)dot->x_q4 + dx, 0, dot->x_max_q4);
    dot->y_q4 = clamp16((int32_t)dot->y_q4 - dy, 0, dot->y_max_q4);
}


int16_t joy_dot_x(const joy_dot_t *dot)
{
    /* Se redondea la posición a píxel y se resta el centro. */
    int16_t px = (int16_t)((dot->x_q4 + (1 << (JOY_FRAC_BITS - 1))) >> JOY_FRAC_BITS);
    int16_t center = (int16_t)((dot->x_max_q4 / 2 + (1 << (JOY_FRAC_BITS - 1))) >> JOY_FRAC_BITS);

    return (int16_t)(px - center);
}


int16_t joy_dot_y(const joy_dot_t *dot)
{
    int16_t py = (int16_t)((dot->y_q4 + (1 << (JOY_FRAC_BITS - 1))) >> JOY_FRAC_BITS);
    int16_t center = (int16_t)((dot->y_max_q4 / 2 + (1 << (JOY_FRAC_BITS - 1))) >> JOY_FRAC_BITS);

    /* Y positivo hacia arriba: se invierte respecto de las filas de la pantalla. */
    return (int16_t)(center - py);
}


static int16_t clamp16(int32_t value, int32_t low, int32_t high)
{
    if (value < low) {
        return (int16_t)low;
    }
    if (value > high) {
        return (int16_t)high;
    }
    return (int16_t)value;
}
