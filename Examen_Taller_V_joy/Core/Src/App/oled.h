
#ifndef OLED_H
#define OLED_H

#include <stdbool.h>
#include <stdint.h>

/* Pantalla OLED SSD1306 de 128 x 64 por I2C1 (0x3C o 0x3D), con un búfer de imagen en RAM y envío por páginas. */
/* Direcciones posibles del módulo (7 bits): 0x3C es la habitual y 0x3D la alterna. */
#define OLED_ADDR_A 0x3CU
#define OLED_ADDR_B 0x3DU
#define OLED_WIDTH  128U
#define OLED_HEIGHT 64U
#define OLED_PAGES  (OLED_HEIGHT / 8U)

/* Algunos módulos de 1.3" usan el controlador SH1106, que desplaza la columna 2 posiciones: poner 2U en ese caso. */
#define OLED_COLUMN_OFFSET  0U

/* 1 = imagen girada 180 grados; 0 = orientación normal. */
#define OLED_ROTATE_180     1

/* Píxeles que se corre toda la imagen hacia la derecha (0 = sin corrimiento). */
#define OLED_SHIFT_X        3U

/* Envía la secuencia de arranque del SSD1306; false si la pantalla no responde en el bus. */
bool oled_init(void);

/* Dibujo en el búfer (no toca el bus). Origen arriba a la izquierda; lo que cae fuera de la pantalla se recorta. */
void oled_clear(void);
void oled_pixel(int16_t x, int16_t y, bool on);
void oled_vline(int16_t x, int16_t y0, int16_t y1, bool on);
void oled_rect(int16_t x, int16_t y, int16_t w, int16_t h, bool on);
void oled_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, bool on);
/* Texto con la fuente 5x7: (x, y) es la esquina superior izquierda y cada carácter avanza 6 píxeles. */
void oled_text(int16_t x, int16_t y, const char *text);

/* Envía como máximo una página (128 bytes) que difiera de lo ya mostrado; se llama en cada vuelta del bucle. */
void oled_poll(void);

/* Estado de la comunicación con la pantalla y acceso de solo lectura al búfer (útil para pruebas). */
bool oled_is_ok(void);
const uint8_t *oled_framebuffer(void);

#endif
