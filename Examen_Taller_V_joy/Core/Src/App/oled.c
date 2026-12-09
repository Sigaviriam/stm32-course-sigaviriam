
/* Controlador SSD1306: búfer de 1024 bytes en RAM; solo se transmiten las páginas que cambiaron respecto a lo ya enviado. */
#include <string.h>
#include "stm32f4xx_hal.h"
#include "oled.h"
#include "font5x7.h"
#include "i2c_bus.h"

/* Primer byte de cada transacción: 0x00 indica que lo siguiente son comandos y 0x40 que son datos de imagen. */
#define CONTROL_COMMAND  0x00U
#define CONTROL_DATA     0x40U

/* Giro de 180 grados: segmentos 0xA0 y líneas COM 0xC0 (normal: 0xA1 y 0xC8). */
#if OLED_ROTATE_180
#define OLED_SEGMENT_REMAP  0xA0
#define OLED_COM_DIRECTION  0xC0
#else
#define OLED_SEGMENT_REMAP  0xA1
#define OLED_COM_DIRECTION  0xC8
#endif

/* Si la pantalla deja de responder se reintenta el arranque cada 2 s, para no bloquear el bucle con timeouts continuos. */
#define RETRY_PERIOD_MS  2000U

static uint8_t fb[OLED_PAGES * OLED_WIDTH];       /* Imagen que dibuja el programa. */
static uint8_t shadow[OLED_PAGES * OLED_WIDTH];   /* Lo último que se envió a cada página. */
static uint8_t forced = 0xFFU;                    /* Bit por página: obliga a enviarla aunque coincida con shadow. */
static uint8_t next_page = 0U;
static uint8_t addr = OLED_ADDR_A;                /* Dirección que respondió en el último arranque. */
static bool ok = false;
static uint32_t last_try_ms = 0U;


bool oled_init(void)
{
    /* Apagar, reloj 0x80, 64 líneas, sin desplazamiento, carga de la bomba de voltaje interna, modo de páginas,
       giro de segmentos y de líneas COM, contraste, y por último encender mostrando el contenido de la RAM. */
    static const uint8_t init_sequence[] = {
        0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0x8D, 0x14, 0x20, 0x02,
        OLED_SEGMENT_REMAP, OLED_COM_DIRECTION, 0xDA, 0x12, 0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6, 0xAF
    };

    last_try_ms = HAL_GetTick();
    /* Se prueba primero la dirección que ya funcionó y después la otra; el primer NACK descarta la dirección. */
    ok = (i2c_bus_mem_write(addr, CONTROL_COMMAND, init_sequence, (uint16_t)sizeof init_sequence) == I2C_BUS_OK);
    if (!ok) {
        addr = (addr == OLED_ADDR_A) ? OLED_ADDR_B : OLED_ADDR_A;
        ok = (i2c_bus_mem_write(addr, CONTROL_COMMAND, init_sequence, (uint16_t)sizeof init_sequence) == I2C_BUS_OK);
    }
    forced = 0xFFU;   /* Tras un arranque hay que reenviar todas las páginas. */
    return ok;
}


void oled_clear(void)
{
    memset(fb, 0, sizeof fb);
}


void oled_pixel(int16_t x, int16_t y, bool on)
{
    uint16_t index;

    if ((x < 0) || (x >= (int16_t)OLED_WIDTH) || (y < 0) || (y >= (int16_t)OLED_HEIGHT)) {
        return;
    }
    /* Páginas de 8 filas: el byte es la columna x de la página y/8 y el bit y%8 es la fila dentro de ella. */
    index = (uint16_t)(((uint16_t)y / 8U) * OLED_WIDTH + (uint16_t)x);
    if (on) {
        fb[index] |= (uint8_t)(1U << ((uint16_t)y % 8U));
    } else {
        fb[index] &= (uint8_t)~(1U << ((uint16_t)y % 8U));
    }
}


void oled_vline(int16_t x, int16_t y0, int16_t y1, bool on)
{
    int16_t from = (y0 < y1) ? y0 : y1;
    int16_t to = (y0 < y1) ? y1 : y0;

    for (int16_t y = from; y <= to; y++) {
        oled_pixel(x, y, on);
    }
}


void oled_rect(int16_t x, int16_t y, int16_t w, int16_t h, bool on)
{
    /* Contorno de 1 píxel: dos lados horizontales y dos verticales. */
    for (int16_t i = 0; i < w; i++) {
        oled_pixel((int16_t)(x + i), y, on);
        oled_pixel((int16_t)(x + i), (int16_t)(y + h - 1), on);
    }
    for (int16_t j = 0; j < h; j++) {
        oled_pixel(x, (int16_t)(y + j), on);
        oled_pixel((int16_t)(x + w - 1), (int16_t)(y + j), on);
    }
}


void oled_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, bool on)
{
    for (int16_t j = 0; j < h; j++) {
        for (int16_t i = 0; i < w; i++) {
            oled_pixel((int16_t)(x + i), (int16_t)(y + j), on);
        }
    }
}


void oled_text(int16_t x, int16_t y, const char *text)
{
    for (; *text != '\0'; text++) {
        const uint8_t *glyph = font5x7_glyph(*text);

        /* Cada byte de la fuente es una columna; el bit 0 es la fila superior. */
        for (uint8_t col = 0U; col < FONT5X7_WIDTH; col++) {
            for (uint8_t row = 0U; row < FONT5X7_HEIGHT; row++) {
                if ((glyph[col] & (1U << row)) != 0U) {
                    oled_pixel((int16_t)(x + col), (int16_t)(y + row), true);
                }
            }
        }
        x = (int16_t)(x + (int16_t)FONT5X7_ADVANCE);
    }
}


void oled_poll(void)
{
    uint32_t now_ms = HAL_GetTick();

    /* Sin respuesta de la pantalla: reintentar el arranque de vez en cuando. */
    if (!ok) {
        if ((now_ms - last_try_ms) >= RETRY_PERIOD_MS) {
            (void)oled_init();
        }
        return;
    }

    /* Busca, desde la página siguiente a la última enviada, una que haya cambiado y la envía; una por llamada. */
    for (uint8_t i = 0U; i < OLED_PAGES; i++) {
        uint8_t page = (uint8_t)((next_page + i) % OLED_PAGES);
        const uint8_t *data = &fb[page * OLED_WIDTH];
        bool changed = ((forced & (1U << page)) != 0U) || (memcmp(data, &shadow[page * OLED_WIDTH], OLED_WIDTH) != 0);

        if (changed) {
            /* Dirección de página y de columna (nibble bajo y alto), y a continuación las 128 columnas. */
            uint8_t address[3] = {
                (uint8_t)(0xB0U | page),
                (uint8_t)(0x00U | (OLED_COLUMN_OFFSET & 0x0FU)),
                (uint8_t)(0x10U | (OLED_COLUMN_OFFSET >> 4))
            };

            /* Desplazamiento horizontal: OLED_SHIFT_X columnas en blanco a la izquierda; se pierden las últimas. */
            uint8_t line[OLED_WIDTH];
            memset(line, 0, OLED_SHIFT_X);
            memcpy(&line[OLED_SHIFT_X], data, OLED_WIDTH - OLED_SHIFT_X);

            if ((i2c_bus_mem_write(addr, CONTROL_COMMAND, address, 3U) == I2C_BUS_OK) &&
                (i2c_bus_mem_write(addr, CONTROL_DATA, line, (uint16_t)OLED_WIDTH) == I2C_BUS_OK)) {
                memcpy(&shadow[page * OLED_WIDTH], data, OLED_WIDTH);
                forced &= (uint8_t)~(1U << page);
            } else {
                ok = false;
                last_try_ms = now_ms;
            }
            next_page = (uint8_t)((page + 1U) % OLED_PAGES);
            return;
        }
    }
}


bool oled_is_ok(void)
{
    return ok;
}


const uint8_t *oled_framebuffer(void)
{
    return fb;
}
