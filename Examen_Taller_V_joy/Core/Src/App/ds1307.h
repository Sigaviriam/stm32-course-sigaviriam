
#ifndef DS1307_H
#define DS1307_H

#include <stdbool.h>
#include <stdint.h>
#include "i2c_bus.h"

/* Reloj de tiempo real DS1307 del módulo Tiny RTC: dirección I2C de 7 bits y registros en BCD. */
#define DS1307_ADDR  0x68U

/* Rango de años admitido: el DS1307 guarda solo dos dígitos, que este driver interpreta como 2000 a 2099. */
#define DS1307_YEAR_BASE  2000U

/* Lectura completa del reloj, ya convertida de BCD a binario. */
typedef struct {
    uint8_t  hour;          /* 0 a 23 (siempre se configura en formato de 24 horas). */
    uint8_t  minute;        /* 0 a 59. */
    uint8_t  second;        /* 0 a 59. */
    uint8_t  weekday;       /* 1 = lunes ... 7 = domingo; se calcula a partir de la fecha. */
    uint8_t  day;           /* 1 a 31. */
    uint8_t  month;         /* 1 a 12. */
    uint16_t year;          /* 2000 a 2099. */
    bool     halted;        /* Bit CH: el oscilador está detenido y la hora no avanza. */
    bool     format_12h;    /* Bit 12/24 del registro de horas; el driver la deja en 24 h. */
    uint8_t  control;       /* Registro de control (salida SQW/OUT), tal como está en el chip. */
} ds1307_time_t;

/* Lee los 8 registros (hora, fecha y control) en una sola transacción. */
i2c_bus_status_t ds1307_read(ds1307_time_t *t);

/* Escribe hora, minutos y segundos en formato de 24 h y arranca el oscilador (CH = 0). */
i2c_bus_status_t ds1307_set_time(uint8_t hour, uint8_t minute, uint8_t second);

/* Escribe día, mes y año (2000 a 2099) y calcula el día de la semana. */
i2c_bus_status_t ds1307_set_date(uint8_t day, uint8_t month, uint16_t year);

/* Validaciones sin tocar el bus, útiles para los comandos. */
bool ds1307_valid_time(uint8_t hour, uint8_t minute, uint8_t second);
bool ds1307_valid_date(uint8_t day, uint8_t month, uint16_t year);

/* Nombre corto del día de la semana ("Mon" a "Sun"); "?" si el número no es válido. */
const char *ds1307_weekday_name(uint8_t weekday);

#endif
