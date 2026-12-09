
#ifndef UART_CLI_H
#define UART_CLI_H

#include <stdint.h>

/* Consola por USART2 (PA2/PA3, puerto virtual del ST-LINK) con recepción y transmisión por DMA. */

/* Configura USART2 a 115200 8N1, sus streams DMA y arma la primera recepción. */
void uart_cli_init(void);

/* Consume los bloques recibidos, ejecuta los comandos completos y envía por DMA las respuestas. */
void uart_cli_poll(void);

/* Encola texto para transmitirlo; se descarta completo si no cabe en la cola de salida. */
void uart_cli_print(const char *text);

/* Bytes libres en la cola de salida; permite enviar datos largos en tandas sin perder mensajes. */
uint16_t uart_cli_tx_free(void);

#endif
