
/* ADC1 en 2 canales con disparo por TIM2_TRGO (EXTEN/EXTSEL), DMA2 circular y arreglos de 512 muestras por canal. */
#include <stdio.h>
#include <string.h>
#include "stm32f4xx_hal.h"
#include "adc_acq.h"
#include "system.h"
#include "uart_cli.h"

/* El DMA llena un búfer intercalado (canal 1, canal 2, canal 1, ...) de 2 x 512 palabras de 16 bits. */
#define DMA_WORDS        (2U * ADC_ACQ_SAMPLES)

/* Cada tanda del volcado envía hasta 32 líneas (unos 500 bytes) cuando la cola de salida tiene espacio. */
#define DUMP_LINES_PER_BATCH  32U
#define DUMP_MIN_FREE_BYTES   640U

/* Recursos HAL y búferes. dma_buf lo escribe el DMA; ch1 y ch2 son los arreglos de 512 datos de la rúbrica. */
static ADC_HandleTypeDef hadc1;
static DMA_HandleTypeDef hdma_adc1;
static TIM_HandleTypeDef htim2;
static uint16_t dma_buf[DMA_WORDS];
static uint16_t ch1[ADC_ACQ_SAMPLES];
static uint16_t ch2[ADC_ACQ_SAMPLES];

/* Copia coherente de ch1/ch2 para estadísticas y volcado, de modo que ninguna ISR la modifique mientras se lee. */
static uint16_t snap1[ADC_ACQ_SAMPLES];
static uint16_t snap2[ADC_ACQ_SAMPLES];

/* Estado compartido entre las ISR y el ciclo principal. */
static volatile adc_state_t state = ADC_STATE_IDLE;
static volatile uint32_t frames = 0U;
static volatile uint32_t overruns = 0U;
static volatile bool restart_pending = false;
static bool initialized = false;
static uint32_t timer_arr = 0U;     /* Valor actual de TIM2_ARR; la frecuencia es reloj / (ARR + 1). */

/* Estado del volcado en tandas. */
static bool dump_active = false;
static bool dump_header_sent = false;
static uint16_t dump_index = 0U;
static uint32_t dump_rate_hz = 0U;

static uint32_t timer_clock_hz(void);
static bool begin_capture(adc_state_t new_state);
static void take_snapshot(void);


void adc_acq_init(void)
{
    ADC_ChannelConfTypeDef channel = {0};

    /* TIM2 solo cuenta y emite TRGO en cada desbordamiento: el ADC se dispara por hardware, sin interrupción del timer. */
    __HAL_RCC_TIM2_CLK_ENABLE();
    htim2.Instance               = TIM2;
    htim2.Init.Prescaler         = 0U;
    htim2.Init.CounterMode       = TIM_COUNTERMODE_UP;
    htim2.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    timer_arr = (timer_clock_hz() / ADC_ACQ_RATE_DEF) - 1U;
    htim2.Init.Period            = timer_arr;
    if (HAL_TIM_Base_Init(&htim2) != HAL_OK) {
        Error_Handler();
    }
    {
        TIM_MasterConfigTypeDef master = {0};

        /* MMS = 010: el evento de actualización (UEV) sale como TRGO hacia el ADC. */
        master.MasterOutputTrigger = TIM_TRGO_UPDATE;
        master.MasterSlaveMode     = TIM_MASTERSLAVEMODE_DISABLE;
        if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &master) != HAL_OK) {
            Error_Handler();
        }
    }

    /* ADC1: reloj PCLK2/4 = 25 MHz, 12 bits, modo scan de 2 conversiones por disparo, DMA continuo. */
    hadc1.Instance                   = ADC1;
    hadc1.Init.ClockPrescaler        = ADC_CLOCKPRESCALER_PCLK_DIV4;
    hadc1.Init.Resolution            = ADC_RESOLUTION_12B;
    hadc1.Init.ScanConvMode          = ENABLE;
    hadc1.Init.ContinuousConvMode    = DISABLE;   /* Cada disparo del timer convierte la secuencia completa una vez. */
    hadc1.Init.DiscontinuousConvMode = DISABLE;
    hadc1.Init.NbrOfDiscConversion   = 0U;
    /* EXTEN = 01 (flanco ascendente) y EXTSEL = 0110 (TIM2 TRGO) en ADC_CR2; la HAL los escribe aquí. */
    hadc1.Init.ExternalTrigConvEdge  = ADC_EXTERNALTRIGCONVEDGE_RISING;
    hadc1.Init.ExternalTrigConv      = ADC_EXTERNALTRIGCONV_T2_TRGO;
    hadc1.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
    hadc1.Init.NbrOfConversion       = 2U;
    hadc1.Init.DMAContinuousRequests = ENABLE;    /* DDS = 1: el DMA sigue recibiendo peticiones en modo circular. */
    hadc1.Init.EOCSelection          = ADC_EOC_SEQ_CONV;
    if (HAL_ADC_Init(&hadc1) != HAL_OK) {         /* Llama a HAL_ADC_MspInit para pines, DMA e IRQ. */
        Error_Handler();
    }

    /* Rango 1 = canal 0 (PA0) y rango 2 = canal 1 (PA1); 56 ciclos de muestreo toleran el 1 kOhm en serie del generador. */
    channel.Channel      = ADC_CHANNEL_0;
    channel.Rank         = 1U;
    channel.SamplingTime = ADC_SAMPLETIME_56CYCLES;
    if (HAL_ADC_ConfigChannel(&hadc1, &channel) != HAL_OK) {
        Error_Handler();
    }
    channel.Channel      = ADC_CHANNEL_1;
    channel.Rank         = 2U;
    if (HAL_ADC_ConfigChannel(&hadc1, &channel) != HAL_OK) {
        Error_Handler();
    }
    initialized = true;
}


bool adc_acq_set_rate(uint32_t hz)
{
    uint32_t clock_hz = timer_clock_hz();

    if (!initialized || (hz < ADC_ACQ_RATE_MIN) || (hz > ADC_ACQ_RATE_MAX)) {
        return false;
    }
    /* ARR = reloj / fs - 1, redondeado; el contador se pone a cero para que el nuevo periodo valga desde ya. */
    timer_arr = ((clock_hz + (hz / 2U)) / hz) - 1U;
    __HAL_TIM_SET_COUNTER(&htim2, 0U);
    __HAL_TIM_SET_AUTORELOAD(&htim2, timer_arr);
    return true;
}


uint32_t adc_acq_get_rate(void)
{
    /* La frecuencia real depende del entero ARR + 1. */
    return timer_clock_hz() / (timer_arr + 1U);
}


bool adc_acq_start_capture(void)
{
    return begin_capture(ADC_STATE_CAPTURING);
}


bool adc_acq_start_live(void)
{
    return begin_capture(ADC_STATE_LIVE);
}


void adc_acq_stop(void)
{
    if (!initialized) {
        return;
    }
    (void)HAL_TIM_Base_Stop(&htim2);
    (void)HAL_ADC_Stop_DMA(&hadc1);
    state = ADC_STATE_IDLE;
}


adc_state_t adc_acq_get_state(void)
{
    return state;
}


uint32_t adc_acq_get_frames(void)
{
    return frames;
}


uint32_t adc_acq_get_overruns(void)
{
    return overruns;
}


bool adc_acq_get_stats(adc_stats_t stats[2])
{
    if ((!initialized) || (frames == 0U)) {
        return false;
    }
    /* Mientras se vuelca se conserva la copia existente; en otro caso se toma una nueva. */
    if (!dump_active) {
        take_snapshot();
    }
    adc_stats_compute(snap1, ADC_ACQ_SAMPLES, adc_acq_get_rate(), &stats[0]);
    adc_stats_compute(snap2, ADC_ACQ_SAMPLES, adc_acq_get_rate(), &stats[1]);
    return true;
}


adc_dump_result_t adc_acq_dump_request(void)
{
    if (!initialized) {
        return ADC_DUMP_UNAVAILABLE;
    }
    if (frames == 0U) {
        return ADC_DUMP_NO_DATA;
    }
    if (dump_active || (state == ADC_STATE_CAPTURING)) {
        return ADC_DUMP_BUSY;
    }
    take_snapshot();
    dump_rate_hz = adc_acq_get_rate();
    dump_index = 0U;
    dump_header_sent = false;
    dump_active = true;
    return ADC_DUMP_OK;
}


void adc_acq_poll(void)
{
    static char line[DUMP_MIN_FREE_BYTES];

    /* Un desbordamiento del ADC puede desalinear los canales dentro del búfer: se reinicia la captura. */
    if (restart_pending) {
        adc_state_t resume = state;

        restart_pending = false;
        if ((resume == ADC_STATE_CAPTURING) || (resume == ADC_STATE_LIVE)) {
            (void)begin_capture(resume);
        }
    }

    /* El volcado solo avanza cuando la cola de transmisión tiene espacio, para no perder líneas. */
    if (!dump_active || (uart_cli_tx_free() < DUMP_MIN_FREE_BYTES)) {
        return;
    }
    if (!dump_header_sent) {
        (void)snprintf(line, sizeof line,
                       "# adc dump: %u samples per channel, fs = %lu Hz, 12 bit raw (0..4095)\r\n"
                       "# columns: n, ch1 (PA0), ch2 (PA1)\r\n",
                       (unsigned)ADC_ACQ_SAMPLES, (unsigned long)dump_rate_hz);
        uart_cli_print(line);
        dump_header_sent = true;
        return;
    }
    {
        size_t used = 0U;
        uint16_t count = 0U;

        /* Arma una tanda de líneas "n,ch1,ch2" dentro del búfer de trabajo. */
        line[0] = '\0';
        while ((dump_index < ADC_ACQ_SAMPLES) && (count < DUMP_LINES_PER_BATCH)) {
            int written = snprintf(&line[used], sizeof line - used, "%u,%u,%u\r\n",
                                   (unsigned)dump_index, (unsigned)snap1[dump_index], (unsigned)snap2[dump_index]);
            if ((written < 0) || ((size_t)written >= (sizeof line - used))) {
                break;
            }
            used += (size_t)written;
            dump_index++;
            count++;
        }
        uart_cli_print(line);
    }
    if (dump_index >= ADC_ACQ_SAMPLES) {
        uart_cli_print("# end\r\n");
        dump_active = false;
    }
}


bool adc_acq_joy_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    ADC_InjectionConfTypeDef inj = {0};

    if (!initialized) {
        return false;
    }

    /* PC0 y PC1 (ADC1_IN10 e IN11) quedan en modo analógico. */
    __HAL_RCC_GPIOC_CLK_ENABLE();
    gpio.Pin  = GPIO_PIN_0 | GPIO_PIN_1;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOC, &gpio);

    /* Grupo inyectado de 2 conversiones sin disparo externo: se inicia con JSWSTART desde el programa. */
    inj.InjectedChannel               = ADC_CHANNEL_10;
    inj.InjectedRank                  = 1U;
    inj.InjectedNbrOfConversion       = 2U;
    inj.InjectedSamplingTime          = ADC_SAMPLETIME_84CYCLES;   /* El potenciómetro del módulo tiene unos 10 kOhm. */
    inj.InjectedOffset                = 0U;
    inj.ExternalTrigInjecConvEdge     = ADC_EXTERNALTRIGINJECCONVEDGE_NONE;
    inj.ExternalTrigInjecConv         = ADC_INJECTED_SOFTWARE_START;
    inj.AutoInjectedConv              = DISABLE;
    inj.InjectedDiscontinuousConvMode = DISABLE;
    if (HAL_ADCEx_InjectedConfigChannel(&hadc1, &inj) != HAL_OK) {
        return false;
    }
    inj.InjectedChannel               = ADC_CHANNEL_11;
    inj.InjectedRank                  = 2U;
    return (HAL_ADCEx_InjectedConfigChannel(&hadc1, &inj) == HAL_OK);
}


bool adc_acq_joy_read(uint16_t *x, uint16_t *y)
{
    bool ok;

    /* Según el RM0383 (11.3.9), un JSWSTART durante una conversión regular la reinicia: por eso nunca se mezclan. */
    if (!initialized || (state == ADC_STATE_CAPTURING) || (state == ADC_STATE_LIVE)) {
        return false;
    }
    ok = (HAL_ADCEx_InjectedStart(&hadc1) == HAL_OK) &&
         (HAL_ADCEx_InjectedPollForConversion(&hadc1, 5U) == HAL_OK);
    if (ok) {
        *x = (uint16_t)HAL_ADCEx_InjectedGetValue(&hadc1, ADC_INJECTED_RANK_1);
        *y = (uint16_t)HAL_ADCEx_InjectedGetValue(&hadc1, ADC_INJECTED_RANK_2);
    }
    /* Apaga el ADC al terminar para que la siguiente captura regular lo active desde cero. */
    (void)HAL_ADCEx_InjectedStop(&hadc1);
    return ok;
}


bool adc_acq_copy_latest(uint16_t *dst1, uint16_t *dst2, uint16_t count, uint32_t *frame)
{
    if (!initialized || (frames == 0U)) {
        return false;
    }
    if (count > ADC_ACQ_SAMPLES) {
        count = ADC_ACQ_SAMPLES;
    }
    /* Copia corta con las interrupciones bloqueadas, para no mezclar dos bloques. */
    __disable_irq();
    memcpy(dst1, ch1, (size_t)count * sizeof(uint16_t));
    memcpy(dst2, ch2, (size_t)count * sizeof(uint16_t));
    *frame = frames;
    __enable_irq();
    return true;
}


bool adc_acq_latest(uint16_t *v1, uint16_t *v2, uint16_t n)
{
    uint32_t written;
    uint32_t pos;
    uint32_t sum1 = 0U;
    uint32_t sum2 = 0U;

    if (!initialized || (state != ADC_STATE_LIVE) || (n == 0U)) {
        return false;
    }
    if (n > 32U) {
        n = 32U;
    }
    /* NDTR cuenta las palabras que faltan en la vuelta actual; DMA_WORDS - NDTR es la siguiente posición a escribir.
       Se redondea a par y se retrocede una pareja para no tomar un canal 1 cuyo canal 2 aún no llegó. */
    written = DMA_WORDS - __HAL_DMA_GET_COUNTER(&hdma_adc1);
    pos = (written & ~1UL) + DMA_WORDS;
    for (uint16_t i = 0U; i < n; i++) {
        pos -= 2U;
        sum1 += dma_buf[pos % DMA_WORDS];
        sum2 += dma_buf[(pos % DMA_WORDS) + 1U];
    }
    *v1 = (uint16_t)(sum1 / n);
    *v2 = (uint16_t)(sum2 / n);
    return true;
}


const char *adc_acq_state_name(adc_state_t s)
{
    /* Texto usado en los mensajes de los comandos. */
    switch (s) {
    case ADC_STATE_CAPTURING:
        return "capturing";
    case ADC_STATE_CAPTURED:
        return "captured";
    case ADC_STATE_LIVE:
        return "live";
    case ADC_STATE_IDLE:
    default:
        return "idle";
    }
}


/* Vectores externos: el ADC solo interrumpe por desbordamiento; el DMA avisa de cada bloque completo. */
void ADC_IRQHandler(void)
{
    HAL_ADC_IRQHandler(&hadc1);
}


void DMA2_Stream0_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_adc1);
}


void HAL_ADC_MspInit(ADC_HandleTypeDef *hadc)
{
    GPIO_InitTypeDef gpio = {0};

    if (hadc->Instance != ADC1) {
        return;
    }

    /* Relojes de ADC1, GPIOA y DMA2; PA0 y PA1 en modo analógico (sin pull ni función alterna). */
    __HAL_RCC_ADC1_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_DMA2_CLK_ENABLE();

    gpio.Pin  = GPIO_PIN_0 | GPIO_PIN_1;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &gpio);

    /* DMA2 Stream0/Canal 0 lleva cada resultado (16 bits) del ADC a dma_buf, en modo circular. */
    hdma_adc1.Instance                 = DMA2_Stream0;
    hdma_adc1.Init.Channel             = DMA_CHANNEL_0;
    hdma_adc1.Init.Direction           = DMA_PERIPH_TO_MEMORY;
    hdma_adc1.Init.PeriphInc           = DMA_PINC_DISABLE;
    hdma_adc1.Init.MemInc              = DMA_MINC_ENABLE;
    hdma_adc1.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_adc1.Init.MemDataAlignment    = DMA_MDATAALIGN_HALFWORD;
    hdma_adc1.Init.Mode                = DMA_CIRCULAR;
    hdma_adc1.Init.Priority            = DMA_PRIORITY_HIGH;
    hdma_adc1.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_adc1) != HAL_OK) {
        Error_Handler();
    }
    __HAL_LINKDMA(hadc, DMA_Handle, hdma_adc1);

    /* Prioridad NVIC 1: más urgente que UART e I2C (2), para copiar el bloque antes de que el DMA lo sobrescriba. */
    HAL_NVIC_SetPriority(DMA2_Stream0_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(DMA2_Stream0_IRQn);
    HAL_NVIC_SetPriority(ADC_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(ADC_IRQn);
}


void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
    if (hadc->Instance != ADC1) {
        return;
    }

    /* El DMA ya vuelve a escribir desde el índice 0, pero lo hace a una muestra cada varios us; esta copia lee mucho más rápido. */
    for (uint16_t i = 0U; i < ADC_ACQ_SAMPLES; i++) {
        ch1[i] = dma_buf[2U * i];
        ch2[i] = dma_buf[(2U * i) + 1U];
    }
    frames++;

    /* En captura única se detiene el timer: los arreglos conservan exactamente esos 512 datos. */
    if (state == ADC_STATE_CAPTURING) {
        (void)HAL_TIM_Base_Stop(&htim2);
        state = ADC_STATE_CAPTURED;
    }
}


void HAL_ADC_ErrorCallback(ADC_HandleTypeDef *hadc)
{
    /* Overrun o error de DMA: la secuencia pudo desalinearse, así que el ciclo principal reinicia la captura. */
    if (hadc->Instance == ADC1) {
        overruns++;
        restart_pending = true;
    }
}


static uint32_t timer_clock_hz(void)
{
    uint32_t pclk1 = HAL_RCC_GetPCLK1Freq();

    /* En STM32F4 el reloj de los timers de APB1 se duplica si el preescaler de APB1 no es 1. */
    if ((RCC->CFGR & RCC_CFGR_PPRE1) == RCC_CFGR_PPRE1_DIV1) {
        return pclk1;
    }
    return 2U * pclk1;
}


static bool begin_capture(adc_state_t new_state)
{
    if (!initialized) {
        return false;
    }

    /* Se detiene todo y se reinicia el DMA para que el primer dato del búfer sea siempre el canal 1. */
    (void)HAL_TIM_Base_Stop(&htim2);
    (void)HAL_ADC_Stop_DMA(&hadc1);
    __HAL_TIM_SET_COUNTER(&htim2, 0U);
    __HAL_TIM_SET_AUTORELOAD(&htim2, timer_arr);
    state = new_state;
    if (HAL_ADC_Start_DMA(&hadc1, (uint32_t *)dma_buf, DMA_WORDS) != HAL_OK) {
        state = ADC_STATE_IDLE;
        return false;
    }
    /* La interrupción de media transferencia no se usa: solo importa el bloque completo. */
    __HAL_DMA_DISABLE_IT(&hdma_adc1, DMA_IT_HT);
    return (HAL_TIM_Base_Start(&htim2) == HAL_OK);
}


static void take_snapshot(void)
{
    /* Sección crítica corta (unos 20 us): el DMA sigue funcionando, solo se retrasa alguna ISR. */
    __disable_irq();
    memcpy(snap1, ch1, sizeof snap1);
    memcpy(snap2, ch2, sizeof snap2);
    __enable_irq();
}
