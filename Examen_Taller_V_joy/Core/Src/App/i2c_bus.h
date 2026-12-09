
#ifndef I2C_BUS_H
#define I2C_BUS_H

#include <stdbool.h>
#include <stdint.h>

/* Bus I2C1 (PB8 = SCL, PB9 = SDA) compartido por el Tiny RTC (0x68) y, más adelante, el OLED (0x3C). */
/* Opera a 100 kHz porque ese es el máximo del DS1307. */

/* Resultado de una transacción; permite distinguir un dispositivo ausente de un fallo del bus. */
typedef enum {
    I2C_BUS_OK,        /* La transferencia terminó sin errores. */
    I2C_BUS_NACK,      /* El dispositivo no respondió (apagado, mal cableado o dirección errónea). */
    I2C_BUS_ERROR,     /* Otro error del bus (arbitraje, desbordamiento, etc.). */
    I2C_BUS_TIMEOUT    /* La transferencia no terminó a tiempo; el bus se reinicia. */
} i2c_bus_status_t;

/* Configura I2C1 a 100 kHz, sus pines, los dos streams DMA y las interrupciones. */
void i2c_bus_init(void);

/* Lee len bytes empezando en el registro reg del dispositivo addr7 (dirección de 7 bits), con DMA. */
i2c_bus_status_t i2c_bus_mem_read(uint8_t addr7, uint8_t reg, uint8_t *data, uint16_t len);

/* Escribe len bytes empezando en el registro reg del dispositivo addr7 (dirección de 7 bits), con DMA. */
i2c_bus_status_t i2c_bus_mem_write(uint8_t addr7, uint8_t reg, const uint8_t *data, uint16_t len);

/* Envía len bytes al dispositivo addr7 y termina con STOP (sin registro de por medio), con DMA. */
i2c_bus_status_t i2c_bus_write(uint8_t addr7, const uint8_t *data, uint16_t len);

/* Lee len bytes del dispositivo addr7 en una transacción propia (START, dirección de lectura, datos, STOP), con DMA. */
i2c_bus_status_t i2c_bus_read(uint8_t addr7, uint8_t *data, uint16_t len);

/* Texto corto del resultado para los mensajes de los comandos. */
const char *i2c_bus_status_name(i2c_bus_status_t status);

#endif
