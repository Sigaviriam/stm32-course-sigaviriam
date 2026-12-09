
/* Consola serial: recibe por DMA con dos bloques, ensambla comandos y transmite respuestas por DMA. */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "stm32f4xx_hal.h"
#include "uart_cli.h"
#include "system.h"
#include "cmd_parser.h"
#include "commands.h"

/* Capacidades en bytes: bloques RX alternados, cola TX y línea de comando con NUL adicional. */
#define RX_BLOCK_SIZE   32U
#define TX_BUF_SIZE     3072U
#define LINE_MAX_LEN    63U

/* Un bloque permanece ocupado desde que termina DMA hasta que uart_cli_poll procesa sus bytes. */
typedef struct {
    uint8_t data[RX_BLOCK_SIZE]; /* Destino DMA para una recepción de hasta 32 bytes. */
    volatile uint16_t size;      /* Longitud válida entregada por el callback de HAL. */
    volatile bool ready;         /* Publica al hilo principal que hay datos para consumir. */
} rx_block_t;

/* Handles HAL, estado de los dos bloques y sincronización entre ISR y ciclo principal. */
static UART_HandleTypeDef huart2;
static DMA_HandleTypeDef hdma_usart2_rx;
static DMA_HandleTypeDef hdma_usart2_tx;
static rx_block_t rx_block[2];              /* Almacenamiento alternado A/B para desacoplar DMA del parser. */
static volatile uint8_t rx_dma_index = 0U;  /* Bloque que recibirá la próxima transferencia. */
static volatile bool rx_paused = false;     /* La recepción se detiene si ambos bloques están sin leer. */
static volatile uint32_t rx_pause_count = 0U;
static volatile uint32_t rx_error_count = 0U;
static volatile uint32_t rx_last_error = 0U;

/* tx_fill acumula mensajes; tx_dma_buf conserva los bytes durante la transferencia activa. */
static uint8_t tx_fill[TX_BUF_SIZE];
static uint16_t tx_fill_len = 0U;
static uint8_t tx_dma_buf[TX_BUF_SIZE];
static volatile bool tx_busy = false;

/* Estado del ensamblador de comandos, actualizado al consumir bytes desde los bloques RX. */
static char line[LINE_MAX_LEN + 1U];
static uint16_t line_len = 0U;
static bool line_too_long = false;

/* Primitivas privadas para control UART/DMA, cola de salida y despacho de líneas. */
static void uart2_start_rx(void);
static void uart2_send_bytes(const uint8_t *data, uint16_t length);
static void uart2_flush(void);
static void line_add_byte(uint8_t new_byte);
static void line_execute(void);


void uart_cli_init(void)
{
    /* UART bidireccional a 115200 baudios, formato 8N1 y sin control de flujo por hardware. */
    huart2.Instance          = USART2;
    huart2.Init.BaudRate     = 115200U;
    huart2.Init.WordLength   = UART_WORDLENGTH_8B;
    huart2.Init.StopBits     = UART_STOPBITS_1;
    huart2.Init.Parity       = UART_PARITY_NONE;
    huart2.Init.Mode         = UART_MODE_TX_RX;
    huart2.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
    huart2.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&huart2) != HAL_OK) {   /* Llama a HAL_UART_MspInit para pines y DMA. */
        Error_Handler();
    }

    /* Anuncia la consola y arma el primer bloque de recepción. */
    uart_cli_print("\r\nTaller V exam - type help\r\n> ");
    uart2_start_rx();
}


void uart_cli_poll(void)
{
    static uint8_t read_index = 0U;
    static uint32_t reported_errors = 0U;
    static uint32_t reported_pauses = 0U;
    char msg[64];

    /* Solo se procesa el bloque indicado por read_index y marcado como completo por la ISR. */
    if (rx_block[read_index].ready) {
        bool restart_aux;

        for (uint16_t i = 0U; i < rx_block[read_index].size; i++) {
            line_add_byte(rx_block[read_index].data[i]);
        }

        /* Libera el bloque de forma atómica respecto al callback que podría volver a usarlo. */
        __disable_irq();
        rx_block[read_index].ready = false;
        restart_aux = rx_paused;
        rx_paused = false;
        __enable_irq();

        if (restart_aux) {
            rx_dma_index = read_index;
            uart2_start_rx();
        }
        /* Alterna A/B para conservar el orden de llegada de las transferencias. */
        read_index = (uint8_t)(1U - read_index);
    }

    /* Los contadores permiten emitir un aviso una vez por cada nuevo error o pausa de recepción. */
    if (rx_error_count != reported_errors) {
        reported_errors = rx_error_count;
        (void)snprintf(msg, sizeof msg, "\r\n[uart error 0x%02lX, reception restarted]\r\n",
                       (unsigned long)rx_last_error);
        uart_cli_print(msg);
    }
    if (rx_pause_count != reported_pauses) {
        reported_pauses = rx_pause_count;
        uart_cli_print("\r\n[reception paused: both blocks busy, data lost]\r\n");
    }

    /* Envía por DMA todo el texto acumulado cuando el transmisor queda disponible. */
    uart2_flush();
}


void uart_cli_print(const char *text)
{
    /* Encola todos los caracteres hasta el NUL de la cadena, sin iniciar DMA en este punto. */
    uart2_send_bytes((const uint8_t *)text, (uint16_t)strlen(text));
}


uint16_t uart_cli_tx_free(void)
{
    /* La cola de acumulación solo se modifica desde el ciclo principal, igual que quien llama a esta función. */
    return (uint16_t)(TX_BUF_SIZE - tx_fill_len);
}


/* Vectores externos: cada manejador entrega la fuente correspondiente a HAL. */
void USART2_IRQHandler(void)
{
    HAL_UART_IRQHandler(&huart2);
}


void DMA1_Stream5_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_usart2_rx);
}


void DMA1_Stream6_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_usart2_tx);
}


void HAL_UART_MspInit(UART_HandleTypeDef *huart)
{
    GPIO_InitTypeDef gpio = {0};

    if (huart->Instance != USART2) {
        return;
    }

    /* Habilita relojes y configura PA2/PA3 para USART2 mediante la función alternativa AF7. */
    __HAL_RCC_USART2_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    gpio.Pin       = GPIO_PIN_2 | GPIO_PIN_3;
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_PULLUP;
    gpio.Speed     = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = GPIO_AF7_USART2;
    HAL_GPIO_Init(GPIOA, &gpio);

    /* DMA1 Stream5/Canal 4 copia datos de USART2 al bloque de recepción actual. */
    hdma_usart2_rx.Instance                 = DMA1_Stream5;
    hdma_usart2_rx.Init.Channel             = DMA_CHANNEL_4;
    hdma_usart2_rx.Init.Direction           = DMA_PERIPH_TO_MEMORY;
    hdma_usart2_rx.Init.PeriphInc           = DMA_PINC_DISABLE; /* La dirección del registro UART no cambia. */
    hdma_usart2_rx.Init.MemInc              = DMA_MINC_ENABLE;  /* El destino avanza dentro del bloque. */
    hdma_usart2_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_usart2_rx.Init.MemDataAlignment    = DMA_MDATAALIGN_BYTE;
    hdma_usart2_rx.Init.Mode                = DMA_NORMAL;       /* El callback vuelve a iniciar cada transferencia. */
    hdma_usart2_rx.Init.Priority            = DMA_PRIORITY_HIGH;
    hdma_usart2_rx.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_usart2_rx) != HAL_OK) {
        Error_Handler();
    }
    __HAL_LINKDMA(huart, hdmarx, hdma_usart2_rx);

    /* DMA1 Stream6/Canal 4 envía bytes desde la memoria dedicada hacia USART2. */
    hdma_usart2_tx.Instance                 = DMA1_Stream6;
    hdma_usart2_tx.Init.Channel             = DMA_CHANNEL_4;
    hdma_usart2_tx.Init.Direction           = DMA_MEMORY_TO_PERIPH;
    hdma_usart2_tx.Init.PeriphInc           = DMA_PINC_DISABLE; /* El registro de salida UART es fijo. */
    hdma_usart2_tx.Init.MemInc              = DMA_MINC_ENABLE;  /* La fuente recorre tx_dma_buf. */
    hdma_usart2_tx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_usart2_tx.Init.MemDataAlignment    = DMA_MDATAALIGN_BYTE;
    hdma_usart2_tx.Init.Mode                = DMA_NORMAL;
    hdma_usart2_tx.Init.Priority            = DMA_PRIORITY_LOW;
    hdma_usart2_tx.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_usart2_tx) != HAL_OK) {
        Error_Handler();
    }
    __HAL_LINKDMA(huart, hdmatx, hdma_usart2_tx);

    /* Habilita las IRQ de ambos streams y de USART2 con prioridad NVIC 2. */
    HAL_NVIC_SetPriority(DMA1_Stream5_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream5_IRQn);
    HAL_NVIC_SetPriority(DMA1_Stream6_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream6_IRQn);
    HAL_NVIC_SetPriority(USART2_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
}


void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
    /* Ignora HT; los eventos de fin/IDLE publican el bloque recibido y buscan el bloque alterno libre. */
    if ((huart->Instance == USART2) &&
        (HAL_UARTEx_GetRxEventType(huart) != HAL_UART_RXEVENT_HT)) {
        uint8_t filled_index = rx_dma_index;
        uint8_t other_index = (uint8_t)(1U - filled_index);

        rx_block[filled_index].size = Size;
        rx_block[filled_index].ready = true; /* El ciclo principal interpretará el contenido fuera de ISR. */
        if (!rx_block[other_index].ready) {
            rx_dma_index = other_index; /* El siguiente DMA escribe en el otro bloque antes de rearmarse. */
            uart2_start_rx();
        } else {
            /* Si el otro bloque sigue pendiente, se pausa DMA para evitar sobrescritura de datos no leídos. */
            rx_paused = true;
            rx_pause_count++;
        }
    }
}


void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
    /* DMA terminó de leer el búfer de transmisión y ya puede iniciarse otro envío. */
    if (huart->Instance == USART2) {
        tx_busy = false;
    }
}


void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    /* Registra el error; libera TX si HAL regresó a READY y rearma RX si no está pausada. */
    if (huart->Instance == USART2) {
        rx_last_error = HAL_UART_GetError(huart);
        rx_error_count++;
        if (huart->gState == HAL_UART_STATE_READY) {
            tx_busy = false; /* No hay transferencia activa según el estado global del UART. */
        }
        if (!rx_paused) {
            uart2_start_rx(); /* Recupera la recepción conservando la política de pausa por bloques ocupados. */
        }
    }
}


static void uart2_start_rx(void)
{
    /* Arma Receive-to-IDLE sobre el bloque actual; HT se desactiva para publicar solo eventos finales. */
    if (HAL_UARTEx_ReceiveToIdle_DMA(&huart2, rx_block[rx_dma_index].data,
                                     RX_BLOCK_SIZE) == HAL_OK) {
        __HAL_DMA_DISABLE_IT(&hdma_usart2_rx, DMA_IT_HT);
    }
}


static void uart2_send_bytes(const uint8_t *data, uint16_t length)
{
    /* Agrega el mensaje completo a tx_fill o lo descarta si el espacio disponible no basta. */
    if (length > (TX_BUF_SIZE - tx_fill_len)) {
        return;
    }
    memcpy(&tx_fill[tx_fill_len], data, length);
    tx_fill_len = (uint16_t)(tx_fill_len + length);
}


static void uart2_flush(void)
{
    /* Mantiene memoria estable para DMA, evita solapar transferencias y recupera tx_busy si HAL falla. */
    if ((!tx_busy) && (tx_fill_len > 0U)) {
        memcpy(tx_dma_buf, tx_fill, tx_fill_len);
        tx_busy = true; /* Impide que otra llamada copie sobre tx_dma_buf antes del callback. */
        if (HAL_UART_Transmit_DMA(&huart2, tx_dma_buf, tx_fill_len) == HAL_OK) {
            tx_fill_len = 0U;
        } else {
            tx_busy = false; /* Inicio rechazado: el siguiente ciclo puede volver a intentarlo. */
        }
    }
}


static void line_add_byte(uint8_t new_byte)
{
    /* Construye el comando y normaliza CR, LF y CRLF a un solo fin de línea. */
    static uint8_t previous_byte = 0U;

    if ((new_byte == '\n') && (previous_byte == '\r')) {
        previous_byte = new_byte;
        return;
    }
    previous_byte = new_byte;

    if ((new_byte == '\r') || (new_byte == '\n')) {
        uart_cli_print("\r\n");
        line_execute();
        uart_cli_print("> ");
    } else if ((new_byte == 0x08U) || (new_byte == 0x7FU)) {
        /* Retroceso o Supr: borra el último carácter de la línea y de la pantalla del terminal. */
        if ((line_len > 0U) && !line_too_long) {
            line_len--;
            uart_cli_print("\b \b");
        }
    } else if ((new_byte < 0x20U) || (new_byte > 0x7EU)) {
        /* Los demás bytes de control o no ASCII no forman parte de un comando y se ignoran. */
    } else if (line_len < LINE_MAX_LEN) {
        line[line_len] = (char)new_byte;
        line_len++;
        uart2_send_bytes(&new_byte, 1U); /* Eco local para que el usuario vea lo que escribe. */
    } else {
        /* Marca desbordamiento y deja de añadir caracteres hasta que llegue el terminador. */
        line_too_long = true;
    }
}


static void line_execute(void)
{
    cmd_t cmd;
    /* Estático: la respuesta de help es larga y no debe ocupar la pila de la función. */
    static char reply[COMMANDS_REPLY_SIZE];

    /* Rechaza líneas excedidas; de lo contrario tokeniza, ejecuta y encola la respuesta resultante. */
    if (line_too_long) {
        uart_cli_print("error: line too long\r\n");
    } else {
        line[line_len] = '\0';
        if (cmd_parse(line, &cmd)) {
            commands_execute(&cmd, reply, sizeof reply);
            uart_cli_print(reply);
            uart_cli_print("\r\n");
        }
    }
    line_len = 0U;
    line_too_long = false;
}
