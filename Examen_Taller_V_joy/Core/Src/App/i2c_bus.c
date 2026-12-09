
/* Bus I2C1 con transferencias por DMA e interrupciones; cada llamada espera su fin antes de retornar. */
#include "stm32f4xx_hal.h"
#include "i2c_bus.h"
#include "system.h"

/* Una transacción de unos pocos bytes dura menos de 2 ms a 100 kHz; 50 ms cubre cualquier fallo razonable. */
#define I2C_BUS_TIMEOUT_MS  50U

/* Handles HAL y banderas que las ISR publican al hilo principal. */
static I2C_HandleTypeDef hi2c1;
static DMA_HandleTypeDef hdma_i2c1_rx;
static DMA_HandleTypeDef hdma_i2c1_tx;
static volatile bool transfer_done = false;   /* El callback de fin de transferencia la activa. */
static volatile bool transfer_error = false;  /* El callback de error la activa. */
static bool bus_ready = false;                /* Solo es válido usar el bus después de i2c_bus_init. */

/* Espera el resultado de la transferencia ya iniciada y la traduce a un estado del bus. */
static i2c_bus_status_t wait_result(void);
/* Reinicia el periférico cuando una transferencia queda colgada. */
static void bus_recover(void);
/* Libera un esclavo que quedó sosteniendo SDA en bajo (p. ej. tras un reset a mitad de una lectura). */
static void bus_clear(void);
static void bus_delay(void);


void i2c_bus_init(void)
{
    /* Si el micro se reinició durante una lectura, el DS1307 o la pantalla pueden seguir sosteniendo SDA: se liberan antes de configurar. */
    bus_clear();

    /* Modo estándar (100 kHz) con direcciones de 7 bits; este micro actúa solo como maestro. */
    hi2c1.Instance             = I2C1;
    hi2c1.Init.ClockSpeed      = 100000U;
    hi2c1.Init.DutyCycle       = I2C_DUTYCYCLE_2;
    hi2c1.Init.OwnAddress1     = 0U;
    hi2c1.Init.AddressingMode  = I2C_ADDRESSINGMODE_7BIT;
    hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
    hi2c1.Init.OwnAddress2     = 0U;
    hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
    hi2c1.Init.NoStretchMode   = I2C_NOSTRETCH_DISABLE;
    if (HAL_I2C_Init(&hi2c1) != HAL_OK) {   /* Llama a HAL_I2C_MspInit para pines, DMA e IRQ. */
        Error_Handler();
    }
    bus_ready = true;
}


i2c_bus_status_t i2c_bus_mem_read(uint8_t addr7, uint8_t reg, uint8_t *data, uint16_t len)
{
    /* Las apps que no inicializan el bus comparten commands.c; allí un comando rtc debe fallar sin tocar la HAL. */
    if (!bus_ready) {
        return I2C_BUS_ERROR;
    }
    transfer_done = false;
    transfer_error = false;

    /* HAL espera la dirección ya desplazada un bit; el DMA copia los bytes recibidos a data. */
    if (HAL_I2C_Mem_Read_DMA(&hi2c1, (uint16_t)(addr7 << 1), reg, I2C_MEMADD_SIZE_8BIT,
                             data, len) != HAL_OK) {
        bus_recover();
        return I2C_BUS_ERROR;
    }
    return wait_result();
}


i2c_bus_status_t i2c_bus_mem_write(uint8_t addr7, uint8_t reg, const uint8_t *data, uint16_t len)
{
    if (!bus_ready) {
        return I2C_BUS_ERROR;
    }
    transfer_done = false;
    transfer_error = false;

    /* HAL no declara const el búfer de origen aunque no lo modifica. */
    if (HAL_I2C_Mem_Write_DMA(&hi2c1, (uint16_t)(addr7 << 1), reg, I2C_MEMADD_SIZE_8BIT,
                              (uint8_t *)(uintptr_t)data, len) != HAL_OK) {
        bus_recover();
        return I2C_BUS_ERROR;
    }
    return wait_result();
}


i2c_bus_status_t i2c_bus_write(uint8_t addr7, const uint8_t *data, uint16_t len)
{
    if (!bus_ready) {
        return I2C_BUS_ERROR;
    }
    transfer_done = false;
    transfer_error = false;

    /* Sin opciones de trama, HAL cierra la transferencia con STOP al enviar el último byte. */
    if (HAL_I2C_Master_Transmit_DMA(&hi2c1, (uint16_t)(addr7 << 1), (uint8_t *)(uintptr_t)data, len) != HAL_OK) {
        bus_recover();
        return I2C_BUS_ERROR;
    }
    return wait_result();
}


i2c_bus_status_t i2c_bus_read(uint8_t addr7, uint8_t *data, uint16_t len)
{
    if (!bus_ready) {
        return I2C_BUS_ERROR;
    }
    transfer_done = false;
    transfer_error = false;

    /* START, dirección con el bit de lectura, len bytes (el último con NACK) y STOP. */
    if (HAL_I2C_Master_Receive_DMA(&hi2c1, (uint16_t)(addr7 << 1), data, len) != HAL_OK) {
        bus_recover();
        return I2C_BUS_ERROR;
    }
    return wait_result();
}


const char *i2c_bus_status_name(i2c_bus_status_t status)
{
    /* Texto usado en los mensajes de los comandos. */
    switch (status) {
    case I2C_BUS_OK:
        return "ok";
    case I2C_BUS_NACK:
        return "no response (NACK)";
    case I2C_BUS_TIMEOUT:
        return "timeout";
    case I2C_BUS_ERROR:
    default:
        return "bus error";
    }
}


/* Vectores externos: cada manejador entrega la fuente correspondiente a HAL. */
void I2C1_EV_IRQHandler(void)
{
    HAL_I2C_EV_IRQHandler(&hi2c1);
}


void I2C1_ER_IRQHandler(void)
{
    HAL_I2C_ER_IRQHandler(&hi2c1);
}


void DMA1_Stream0_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_i2c1_rx);
}


void DMA1_Stream1_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_i2c1_tx);
}


void HAL_I2C_MspInit(I2C_HandleTypeDef *hi2c)
{
    GPIO_InitTypeDef gpio = {0};

    if (hi2c->Instance != I2C1) {
        return;
    }

    /* Habilita relojes y configura PB8 (SCL) y PB9 (SDA) como colector abierto con la función alternativa AF4. */
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_I2C1_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    gpio.Pin       = GPIO_PIN_8 | GPIO_PIN_9;
    gpio.Mode      = GPIO_MODE_AF_OD;
    gpio.Pull      = GPIO_PULLUP;     /* Los módulos traen sus propias resistencias; esta ayuda es débil. */
    gpio.Speed     = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = GPIO_AF4_I2C1;
    HAL_GPIO_Init(GPIOB, &gpio);

    /* DMA1 Stream0/Canal 1 copia datos de I2C1 a la memoria (lecturas). */
    hdma_i2c1_rx.Instance                 = DMA1_Stream0;
    hdma_i2c1_rx.Init.Channel             = DMA_CHANNEL_1;
    hdma_i2c1_rx.Init.Direction           = DMA_PERIPH_TO_MEMORY;
    hdma_i2c1_rx.Init.PeriphInc           = DMA_PINC_DISABLE;
    hdma_i2c1_rx.Init.MemInc              = DMA_MINC_ENABLE;
    hdma_i2c1_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_i2c1_rx.Init.MemDataAlignment    = DMA_MDATAALIGN_BYTE;
    hdma_i2c1_rx.Init.Mode                = DMA_NORMAL;
    hdma_i2c1_rx.Init.Priority            = DMA_PRIORITY_LOW;
    hdma_i2c1_rx.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_i2c1_rx) != HAL_OK) {
        Error_Handler();
    }
    __HAL_LINKDMA(hi2c, hdmarx, hdma_i2c1_rx);

    /* DMA1 Stream1/Canal 0 envía bytes desde la memoria hacia I2C1 (escrituras). */
    /* El Stream6/Canal1 también serviría, pero lo ocupa USART2_TX. */
    hdma_i2c1_tx.Instance                 = DMA1_Stream1;
    hdma_i2c1_tx.Init.Channel             = DMA_CHANNEL_0;
    hdma_i2c1_tx.Init.Direction           = DMA_MEMORY_TO_PERIPH;
    hdma_i2c1_tx.Init.PeriphInc           = DMA_PINC_DISABLE;
    hdma_i2c1_tx.Init.MemInc              = DMA_MINC_ENABLE;
    hdma_i2c1_tx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_i2c1_tx.Init.MemDataAlignment    = DMA_MDATAALIGN_BYTE;
    hdma_i2c1_tx.Init.Mode                = DMA_NORMAL;
    hdma_i2c1_tx.Init.Priority            = DMA_PRIORITY_LOW;
    hdma_i2c1_tx.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_i2c1_tx) != HAL_OK) {
        Error_Handler();
    }
    __HAL_LINKDMA(hi2c, hdmatx, hdma_i2c1_tx);

    /* Habilita las IRQ de eventos, de errores y de ambos streams con prioridad NVIC 2. */
    HAL_NVIC_SetPriority(DMA1_Stream0_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream0_IRQn);
    HAL_NVIC_SetPriority(DMA1_Stream1_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream1_IRQn);
    HAL_NVIC_SetPriority(I2C1_EV_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(I2C1_EV_IRQn);
    HAL_NVIC_SetPriority(I2C1_ER_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(I2C1_ER_IRQn);
}


void HAL_I2C_MspDeInit(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance != I2C1) {
        return;
    }

    /* Libera pines, streams, interrupciones y reloj para que bus_recover pueda volver a inicializar todo. */
    HAL_NVIC_DisableIRQ(I2C1_EV_IRQn);
    HAL_NVIC_DisableIRQ(I2C1_ER_IRQn);
    HAL_NVIC_DisableIRQ(DMA1_Stream0_IRQn);
    HAL_NVIC_DisableIRQ(DMA1_Stream1_IRQn);
    (void)HAL_DMA_DeInit(&hdma_i2c1_rx);
    (void)HAL_DMA_DeInit(&hdma_i2c1_tx);
    HAL_GPIO_DeInit(GPIOB, GPIO_PIN_8 | GPIO_PIN_9);
    __HAL_RCC_I2C1_CLK_DISABLE();
}


void HAL_I2C_MemRxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    /* El DMA entregó todos los bytes de la lectura. */
    if (hi2c->Instance == I2C1) {
        transfer_done = true;
    }
}


void HAL_I2C_MemTxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    /* El DMA envió todos los bytes de la escritura y el dispositivo los aceptó. */
    if (hi2c->Instance == I2C1) {
        transfer_done = true;
    }
}


void HAL_I2C_MasterTxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    /* Fin de una escritura simple (i2c_bus_write). */
    if (hi2c->Instance == I2C1) {
        transfer_done = true;
    }
}


void HAL_I2C_MasterRxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    /* Fin de una lectura simple (i2c_bus_read). */
    if (hi2c->Instance == I2C1) {
        transfer_done = true;
    }
}


void HAL_I2C_ErrorCallback(I2C_HandleTypeDef *hi2c)
{
    /* HAL ya abortó la transferencia; el hilo principal decide qué reportar según el código de error. */
    if (hi2c->Instance == I2C1) {
        transfer_error = true;
    }
}


static i2c_bus_status_t wait_result(void)
{
    uint32_t start_ms = HAL_GetTick();

    /* Espera activa corta: el DMA y las IRQ mueven los datos; solo se vigila el fin o el fallo. */
    while (!transfer_done && !transfer_error) {
        if ((HAL_GetTick() - start_ms) > I2C_BUS_TIMEOUT_MS) {
            bus_recover();
            return I2C_BUS_TIMEOUT;
        }
    }
    if (transfer_done) {
        return I2C_BUS_OK;
    }

    /* AF (acknowledge failure) significa que nadie respondió a esa dirección. */
    if ((HAL_I2C_GetError(&hi2c1) & HAL_I2C_ERROR_AF) != 0U) {
        return I2C_BUS_NACK;
    }
    return I2C_BUS_ERROR;
}


static void bus_recover(void)
{
    /* Apagar y volver a configurar el periférico libera BUSY y los streams tras un fallo. */
    (void)HAL_I2C_DeInit(&hi2c1);
    bus_clear();
    /* El reset por RCC borra banderas pegadas dentro del periférico, como BUSY. */
    __HAL_RCC_I2C1_FORCE_RESET();
    __HAL_RCC_I2C1_RELEASE_RESET();
    if (HAL_I2C_Init(&hi2c1) != HAL_OK) {
        Error_Handler();
    }
}


static void bus_clear(void)
{
    GPIO_InitTypeDef gpio = {0};

    /* Los dos pines pasan a GPIO de colector abierto; las resistencias del módulo suben las líneas. */
    __HAL_RCC_GPIOB_CLK_ENABLE();
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8 | GPIO_PIN_9, GPIO_PIN_SET);
    gpio.Pin   = GPIO_PIN_8 | GPIO_PIN_9;
    gpio.Mode  = GPIO_MODE_OUTPUT_OD;
    gpio.Pull  = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOB, &gpio);
    bus_delay();

    /* Los pulsos solo se envían si un esclavo sostiene SDA en bajo. Con el bus libre no hacen falta y son
       peligrosos: un DS1307 que quedó en modo recepción los tomaría como el byte 0xFF y lo escribiría en
       el registro apuntado (en 0x00 eso pone CH = 1 y detiene el reloj). Basta entonces con el STOP. */
    for (uint8_t i = 0U; (i < 9U) && (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_9) == GPIO_PIN_RESET); i++) {
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8, GPIO_PIN_RESET);
        bus_delay();
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_8, GPIO_PIN_SET);
        bus_delay();
    }

    /* Condición STOP: SDA sube mientras SCL está en alto, y todos los esclavos quedan en reposo. */
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_9, GPIO_PIN_RESET);
    bus_delay();
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_9, GPIO_PIN_SET);
    bus_delay();
}


static void bus_delay(void)
{
    /* Unos 10 us a 100 MHz (medio periodo de 50 kHz, más lento que el bus normal). */
    for (volatile uint32_t i = 0U; i < 250U; i++) {
    }
}
