
#ifndef UI_H
#define UI_H

#include <stdbool.h>
#include "color_wheel.h"

/* Pantalla del examen: arriba siempre fecha y hora del RTC y el estado de la tira; abajo, según el modo, la señal ADC o el joystick. */
typedef enum {
    UI_MODE_SIGNAL,    /* Dos señales del ADC en vivo, apiladas. */
    UI_MODE_JOYSTICK,  /* Rectángulo con el punto controlado por el joystick y sus coordenadas. */
    UI_MODE_COLOR      /* Esfera cromática: la inclinación del joystick fija el color de toda la tira. */
} ui_mode_t;

/* Prepara la pantalla y arranca en el modo señal con captura continua; requiere i2c, adc, ws2812 y joystick ya iniciados. */
void ui_init(void);

/* Atiende el pulsador, lee el RTC una vez por segundo, redibuja y envía a la pantalla. Se llama en cada vuelta del bucle. */
void ui_poll(void);

bool ui_is_ready(void);
ui_mode_t ui_get_mode(void);
void ui_set_mode(ui_mode_t mode);
const char *ui_mode_name(ui_mode_t mode);

/* Vista del modo señal: false = osciloscopio (2 canales con disparo), true = registrador que se desplaza (2.56 s).
   También pasa al modo señal. */
void ui_set_signal_view(bool roll);
bool ui_get_signal_roll(void);

/* Modo siguiente en el ciclo signal -> joystick -> color -> signal (el que usa SW y display toggle). */
ui_mode_t ui_next_mode(ui_mode_t mode);

/* Último color calculado en el modo color; false si ese modo aún no se ha usado. */
bool ui_get_color(color_wheel_t *color);

#endif
