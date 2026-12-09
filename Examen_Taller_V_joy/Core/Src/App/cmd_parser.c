
/* Convierte una línea mutable en tokens y asigna un identificador al primer token reconocido. */
#include <string.h>
#include "cmd_parser.h"

typedef struct {
    const char *name; /* Texto literal que reconoce el usuario como nombre de comando. */
    cmd_id_t    id;   /* Identificador usado por el despachador de órdenes. */
} cmd_entry_t;

/* Correspondencia cerrada entre los nombres admitidos y sus identificadores internos. */
static const cmd_entry_t cmd_table[] = {
    { "help",  CMD_HELP  },
    { "info",  CMD_INFO  },
    { "mco",   CMD_MCO   },
    { "rtc",   CMD_RTC   },
    { "adc",   CMD_ADC   },
    { "led",   CMD_LED   },
    { "joy",   CMD_JOY   },
    { "display", CMD_DISPLAY },
};

#define CMD_TABLE_LEN  (sizeof cmd_table / sizeof cmd_table[0])

/* Predicado privado para los caracteres que separan tokens en una línea serial. */
static bool is_separator(char c);


/* Divide line en el mismo búfer: cada delimitador se reemplaza por NUL y los punteros apuntan allí. */
bool cmd_parse(char *line, cmd_t *cmd)
{
    const char *words[CMD_MAX_ARGS + 1U];
    uint8_t word_count = 0U;
    char *cursor = line;

    cmd->too_many_args = false; /* Se recalcula en cada llamada para no conservar el estado anterior. */

    /* Guarda como máximo el nombre y CMD_MAX_ARGS argumentos; los delimitadores repetidos se omiten. */
    while (*cursor != '\0') {
        if (is_separator(*cursor)) {
            *cursor = '\0';
            cursor++;
        } else if (word_count == (CMD_MAX_ARGS + 1U)) {
            cmd->too_many_args = true;
            break;
        } else {
            words[word_count] = cursor;
            word_count++;
            while ((*cursor != '\0') && !is_separator(*cursor)) {
                cursor++;
            }
        }
    }
    if (word_count == 0U) {
        /* Una línea vacía o formada solo por separadores no representa una orden. */
        return false;
    }

    /* El primer token conserva el texto recibido y obtiene CMD_UNKNOWN como valor inicial seguro. */
    cmd->name = words[0];
    cmd->id = CMD_UNKNOWN;
    /* La comparación exacta evita aceptar prefijos o variantes parciales de un comando. */
    for (size_t i = 0U; i < CMD_TABLE_LEN; i++) {
        if (strcmp(words[0], cmd_table[i].name) == 0) {
            cmd->id = cmd_table[i].id;
            break;
        }
    }

    /* Los tokens posteriores se exponen como argumentos sin copiar su contenido. */
    cmd->argc = (uint8_t)(word_count - 1U);
    for (uint8_t i = 0U; i < cmd->argc; i++) {
        cmd->argv[i] = words[i + 1U];
    }
    return true;
}


/* Reconoce espacio, tabulación y los dos finales de línea habituales de UART. */
static bool is_separator(char c)
{
    return (c == ' ') || (c == '\t') || (c == '\r') || (c == '\n');
}
