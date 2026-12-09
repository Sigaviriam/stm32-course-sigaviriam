
#include <stdio.h>
#include "stm32f4xx_hal.h"
#include "joystick.h"
#include "joystick_math.h"
#include "adc_acq.h"
#include "uart_cli.h"

#define JOY_PERIOD_MS        20U     /* 50 lecturas por segundo. */
#define SW_SETTLE_MS         20U     /* Espera tras el flanco antes de confirmar que el pulsador sigue presionado. */
#define SW_LOCKOUT_MS        300U    /* Tiempo mínimo entre dos pulsaciones aceptadas. */
#define CAL_SAMPLES          16U

static joy_dot_t dot;
static uint16_t raw_x = 2048U;
static uint16_t raw_y = 2048U;
static uint16_t center_x = 2048U;
static uint16_t center_y = 2048U;
static bool raw_valid = false;
static uint32_t last_read_ms = 0U;
static int16_t last_print_x = 0;
static int16_t last_print_y = 0;
static bool stream = false;
static int16_t axis_x = 0;   /* Último eje normalizado (-1000 a +1000), ya invertido o intercambiado. */
static int16_t axis_y = 0;

/* Pulsador: la ISR solo anota el flanco; la confirmación y el antirrebote se hacen en el ciclo principal. */
static volatile uint32_t sw_edge_ms = 0U;
static volatile bool sw_edge = false;
static uint32_t sw_last_accept_ms = 0U;
static bool sw_press = false;


void joystick_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    /* PC4: entrada con pull-up y interrupción por flanco de bajada (el módulo conecta SW a GND al presionar). */
    __HAL_RCC_GPIOC_CLK_ENABLE();
    gpio.Pin  = GPIO_PIN_4;
    gpio.Mode = GPIO_MODE_IT_FALLING;
    gpio.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(GPIOC, &gpio);
    HAL_NVIC_SetPriority(EXTI4_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(EXTI4_IRQn);

    if (!adc_acq_joy_init()) {
        return;
    }
    joy_dot_init(&dot, JOY_AREA_W, JOY_AREA_H);
    (void)joystick_calibrate();
}


bool joystick_calibrate(void)
{
    uint32_t sum_x = 0U;
    uint32_t sum_y = 0U;

    /* El centro de reposo no es exactamente 2048: se promedian varias lecturas con el joystick suelto. */
    for (uint8_t i = 0U; i < CAL_SAMPLES; i++) {
        uint16_t x;
        uint16_t y;

        if (!adc_acq_joy_read(&x, &y)) {
            return false;
        }
        sum_x += x;
        sum_y += y;
    }
    center_x = (uint16_t)(sum_x / CAL_SAMPLES);
    center_y = (uint16_t)(sum_y / CAL_SAMPLES);
    raw_x = center_x;
    raw_y = center_y;
    raw_valid = true;
    return true;
}


void joystick_poll(void)
{
    uint32_t now_ms = HAL_GetTick();

    /* Pulsador: se acepta si, pasado el tiempo de asentamiento, la línea sigue en bajo y ya pasó el bloqueo. */
    if (sw_edge && ((now_ms - sw_edge_ms) >= SW_SETTLE_MS)) {
        sw_edge = false;
        if ((HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_4) == GPIO_PIN_RESET) &&
            ((now_ms - sw_last_accept_ms) >= SW_LOCKOUT_MS)) {
            sw_last_accept_ms = now_ms;
            sw_press = true;
        }
    }

    if ((now_ms - last_read_ms) < JOY_PERIOD_MS) {
        return;
    }
    last_read_ms = now_ms;

    /* Con una captura regular en curso no se lee el joystick: el punto simplemente se queda quieto. */
    if (!adc_acq_joy_read(&raw_x, &raw_y)) {
        return;
    }
    raw_valid = true;
    {
        int16_t nx = joy_axis_norm(raw_x, center_x);
        int16_t ny = joy_axis_norm(raw_y, center_y);

#if JOY_INVERT_X
        nx = (int16_t)-nx;
#endif
#if JOY_INVERT_Y
        ny = (int16_t)-ny;
#endif
#if JOY_SWAP_XY
        {
            /* Ejes intercambiados: el movimiento en Y del joystick mueve el punto en X y viceversa. */
            int16_t tmp = nx;
            nx = ny;
            ny = tmp;
        }
#endif
        axis_x = nx;
        axis_y = ny;
        joy_dot_step(&dot, nx, ny);
    }

    /* Salida opcional por la consola, solo cuando cambian las coordenadas y la cola tiene espacio. */
    if (stream && ((joystick_x() != last_print_x) || (joystick_y() != last_print_y)) && (uart_cli_tx_free() > 128U)) {
        char text[32];

        last_print_x = joystick_x();
        last_print_y = joystick_y();
        (void)snprintf(text, sizeof text, "joy: X=%+d Y=%+d\r\n", (int)last_print_x, (int)last_print_y);
        uart_cli_print(text);
    }
}


bool joystick_take_press(void)
{
    bool pressed = sw_press;

    sw_press = false;
    return pressed;
}


void joystick_center_dot(void)
{
    joy_dot_init(&dot, JOY_AREA_W, JOY_AREA_H);
}


int16_t joystick_x(void)
{
    return joy_dot_x(&dot);
}


int16_t joystick_y(void)
{
    return joy_dot_y(&dot);
}


void joystick_get_raw(uint16_t *x, uint16_t *y, uint16_t *cx, uint16_t *cy)
{
    *x = raw_x;
    *y = raw_y;
    *cx = center_x;
    *cy = center_y;
}


void joystick_get_axes(int16_t *x, int16_t *y)
{
    *x = axis_x;
    *y = axis_y;
}


bool joystick_raw_valid(void)
{
    return raw_valid;
}


void joystick_set_stream(bool on)
{
    stream = on;
    last_print_x = (int16_t)(joystick_x() + 1);   /* Fuerza una primera línea al activarlo. */
}


bool joystick_get_stream(void)
{
    return stream;
}


void EXTI4_IRQHandler(void)
{
    HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_4);
}


void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
    if (pin == GPIO_PIN_4) {
        sw_edge_ms = HAL_GetTick();
        sw_edge = true;
    }
}
