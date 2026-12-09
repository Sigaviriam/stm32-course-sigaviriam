
#ifndef COMMANDS_H
#define COMMANDS_H

#include <stddef.h>
#include "cmd_parser.h"

/* Tamaño recomendado para el búfer de respuesta: debe caber la lista completa de help. */
#define COMMANDS_REPLY_SIZE  2048U

/* Procesa un cmd_t y almacena la respuesta terminada en NUL, sin añadir CR/LF final. */
/* reply_size establece el límite de escritura para evitar exceder el búfer del llamador. */
void commands_execute(const cmd_t *cmd, char *reply, size_t reply_size);

#endif
