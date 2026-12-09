
/* Aplicación del examen: consola UART, MCO, RTC, ADC con disparo por timer, tira WS2812B, pantalla OLED y joystick. La OLED muestra fecha y hora del RTC, el estado de la tira y dos modos (señal ADC en vivo / joystick) que alterna SW. */
#include "stm32f4xx_hal.h"
#include "app.h"
#include "system.h"
#include "mco.h"
#include "uart_cli.h"
#include "i2c_bus.h"
#include "adc_acq.h"
#include "ws2812.h"
#include "joystick.h"
#include "ui.h"

/* 1 = usar la tira WS2812B; 0 = no inicializarla (se prueba sin la tira conectada y sin el 74HCT245).
   Con 0 el comando led responde "the strip is not available" y la pantalla dibuja los cuatro cuadros vacíos. */
#define APP_USE_STRIP  1


void app_init(void)
{
    /* Control de cordura del reloj: sin 100 MHz las mediciones del examen no tendrían sentido. */
    if (SystemCoreClock != SYSTEM_CORE_HZ) {
        Error_Handler();
    }

    if (!mco_set(MCO_SRC_HSI, 1U)) {
        Error_Handler();
    }

    /* I2C1 lo comparten el DS1307 y la pantalla; el ADC debe existir antes de configurar el joystick (grupo inyectado). */
    i2c_bus_init();
    adc_acq_init();
#if APP_USE_STRIP
    ws2812_init();
#endif
    joystick_init();

    /* La consola se activa antes que la pantalla para que los avisos salgan aunque la OLED no responda. */
    uart_cli_init();
    ui_init();
}


void app_loop(void)
{
    uart_cli_poll();
    adc_acq_poll();
    ws2812_poll();
    joystick_poll();

    /* Una sola transacción I2C por vuelta (lectura del RTC o una página de la pantalla). */
    ui_poll();
}
