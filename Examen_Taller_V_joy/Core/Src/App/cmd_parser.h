
#ifndef CMD_PARSER_H
#define CMD_PARSER_H

#include <stdbool.h>
#include <stdint.h>

/* Capacidad máxima de parámetros que acompaña al nombre del comando. */
#define CMD_MAX_ARGS  4U

/* Clases de orden entendidas por el despachador; CMD_UNKNOWN cubre nombres no registrados. */
/* Identificadores de los comandos de la consola (help, info, mco, rtc, adc, led, joy, display). */
typedef enum {
    CMD_HELP,
    CMD_INFO,
    CMD_MCO,
    CMD_RTC,
    CMD_ADC,
    CMD_LED,
    CMD_JOY,
    CMD_DISPLAY,
    CMD_UNKNOWN
} cmd_id_t;

typedef struct {
    cmd_id_t    id;       /* Resultado de buscar name en la tabla de comandos. */
    const char *name;     /* Dirección del nombre dentro de la línea tokenizada. */
    uint8_t     argc;     /* Número de argumentos válidos almacenados en argv. */
    const char *argv[CMD_MAX_ARGS]; /* Direcciones de argumentos dentro del búfer original. */
    /* Se activa si la entrada contiene más palabras de las que admite la estructura. */
    bool        too_many_args;
} cmd_t;

/* Modifica line para insertar terminadores NUL; retorna false cuando no encuentra palabras. */
bool cmd_parse(char *line, cmd_t *cmd);

#endif
