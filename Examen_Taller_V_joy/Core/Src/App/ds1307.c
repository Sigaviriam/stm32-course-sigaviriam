
/* Driver del DS1307: conversión BCD, validación de fecha y hora, cálculo del día de la semana. */
#include "ds1307.h"

/* Mapa de registros del DS1307 (hoja de datos): 0x00 a 0x06 reloj y calendario, 0x07 control. */
#define REG_SECONDS   0x00U
#define REG_DATE      0x04U
#define REG_COUNT     8U

/* Bits de interés dentro de los registros. */
#define SECONDS_CH    0x80U   /* Clock Halt: 1 detiene el oscilador. */
#define HOURS_12H     0x40U   /* 1 = formato de 12 h; 0 = formato de 24 h. */

static uint8_t bcd_to_bin(uint8_t bcd);
static uint8_t bin_to_bcd(uint8_t bin);
static bool    is_leap(uint16_t year);
static uint8_t days_in_month(uint8_t month, uint16_t year);
static uint8_t weekday_of(uint8_t day, uint8_t month, uint16_t year);


i2c_bus_status_t ds1307_read(ds1307_time_t *t)
{
    uint8_t pointer = REG_SECONDS;   /* En RAM, como los demás búferes que recorre el DMA. */
    uint8_t reg[REG_COUNT];
    i2c_bus_status_t status;

    /* El puntero se fija en una transacción cerrada con STOP y la lectura va en otra. Con un START repetido,
       si el chip no lo detecta (flancos lentos, conexión en caliente) sigue en modo escritura y guarda la
       dirección de lectura 0xD1 en el registro 0x00: CH = 1 y segundos = 51. Tras un STOP eso no ocurre. */
    status = i2c_bus_write(DS1307_ADDR, &pointer, 1U);
    if (status != I2C_BUS_OK) {
        return status;
    }

    /* Una sola lectura de 8 bytes evita que los segundos cambien entre registros. */
    status = i2c_bus_read(DS1307_ADDR, reg, REG_COUNT);
    if (status != I2C_BUS_OK) {
        return status;
    }

    /* El bit CH comparte registro con los segundos y el bit 12/24 comparte registro con las horas. */
    t->halted     = ((reg[0] & SECONDS_CH) != 0U);
    t->format_12h = ((reg[2] & HOURS_12H) != 0U);
    t->second     = bcd_to_bin(reg[0] & 0x7FU);
    t->minute     = bcd_to_bin(reg[1] & 0x7FU);
    if (t->format_12h) {
        /* En 12 h el bit 5 indica PM; se convierte a 24 h para presentar siempre el mismo formato. */
        uint8_t hour12 = bcd_to_bin(reg[2] & 0x1FU);
        bool pm = ((reg[2] & 0x20U) != 0U);
        t->hour = (uint8_t)((hour12 % 12U) + (pm ? 12U : 0U));
    } else {
        t->hour = bcd_to_bin(reg[2] & 0x3FU);
    }
    t->weekday = reg[3] & 0x07U;
    t->day     = bcd_to_bin(reg[4] & 0x3FU);
    t->month   = bcd_to_bin(reg[5] & 0x1FU);
    t->year    = (uint16_t)(DS1307_YEAR_BASE + bcd_to_bin(reg[6]));
    t->control = reg[7];
    return I2C_BUS_OK;
}


i2c_bus_status_t ds1307_set_time(uint8_t hour, uint8_t minute, uint8_t second)
{
    uint8_t reg[3];

    /* Segundos con CH = 0 (arranca el reloj); horas con el bit 12/24 en 0 (formato de 24 h). */
    reg[0] = bin_to_bcd(second);
    reg[1] = bin_to_bcd(minute);
    reg[2] = bin_to_bcd(hour);
    return i2c_bus_mem_write(DS1307_ADDR, REG_SECONDS, reg, 3U);
}


i2c_bus_status_t ds1307_set_date(uint8_t day, uint8_t month, uint16_t year)
{
    uint8_t reg[4];

    /* Día de la semana, día, mes y año de dos dígitos se escriben en registros consecutivos. */
    reg[0] = weekday_of(day, month, year);
    reg[1] = bin_to_bcd(day);
    reg[2] = bin_to_bcd(month);
    reg[3] = bin_to_bcd((uint8_t)(year - DS1307_YEAR_BASE));
    return i2c_bus_mem_write(DS1307_ADDR, (uint8_t)(REG_DATE - 1U), reg, 4U);
}


bool ds1307_valid_time(uint8_t hour, uint8_t minute, uint8_t second)
{
    /* Formato de 24 horas, sin segundos de salto. */
    return (hour <= 23U) && (minute <= 59U) && (second <= 59U);
}


bool ds1307_valid_date(uint8_t day, uint8_t month, uint16_t year)
{
    /* Rechaza meses fuera de 1 a 12, años fuera de 2000 a 2099 y días que el mes no tiene. */
    if ((month < 1U) || (month > 12U) || (year < DS1307_YEAR_BASE) || (year > (DS1307_YEAR_BASE + 99U))) {
        return false;
    }
    return (day >= 1U) && (day <= days_in_month(month, year));
}


const char *ds1307_weekday_name(uint8_t weekday)
{
    static const char *const names[] = { "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun" };

    /* El chip numera de 1 a 7; otros valores indican un registro sin inicializar. */
    if ((weekday < 1U) || (weekday > 7U)) {
        return "?";
    }
    return names[weekday - 1U];
}


static uint8_t bcd_to_bin(uint8_t bcd)
{
    /* Decenas en el nibble alto y unidades en el bajo. */
    return (uint8_t)(((bcd >> 4) * 10U) + (bcd & 0x0FU));
}


static uint8_t bin_to_bcd(uint8_t bin)
{
    /* Inversa de bcd_to_bin para valores de 0 a 99. */
    return (uint8_t)(((bin / 10U) << 4) | (bin % 10U));
}


static bool is_leap(uint16_t year)
{
    /* Entre 2000 y 2099 basta la divisibilidad por 4 (2000 fue bisiesto y 2100 queda fuera del rango). */
    return (year % 4U) == 0U;
}


static uint8_t days_in_month(uint8_t month, uint16_t year)
{
    static const uint8_t days[] = { 31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U };

    if ((month == 2U) && is_leap(year)) {
        return 29U;
    }
    return days[month - 1U];
}


static uint8_t weekday_of(uint8_t day, uint8_t month, uint16_t year)
{
    /* Método de Sakamoto: devuelve 0 = domingo ... 6 = sábado; enero y febrero cuentan como del año anterior. */
    static const uint8_t offset[] = { 0U, 3U, 2U, 5U, 0U, 3U, 5U, 1U, 4U, 6U, 2U, 4U };
    uint16_t y = (month < 3U) ? (uint16_t)(year - 1U) : year;
    uint8_t sunday_based = (uint8_t)((y + (y / 4U) - (y / 100U) + (y / 400U) + offset[month - 1U] + day) % 7U);

    /* El examen usa 1 = lunes ... 7 = domingo. */
    return (uint8_t)(((sunday_based + 6U) % 7U) + 1U);
}
