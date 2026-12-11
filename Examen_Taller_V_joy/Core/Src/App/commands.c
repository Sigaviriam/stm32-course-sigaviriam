
/* Despacha identificadores ya analizados y prepara respuestas acotadas para la capa de transporte. */
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "stm32f4xx_hal.h"
#include "commands.h"
#include "adc_acq.h"
#include "ds1307.h"
#include "heartbeat.h"
#include "ws2812.h"
#include "mco.h"
#include "system.h"
#include "joystick.h"
#include "ui.h"
#include "oled.h"

/* Líneas que muestra help, una por comando. */
static const char *const help_lines[] = {
    "commands:",
    "  help                    list the available commands",
    "  info                    show clocks, uptime, LED and MCO1 state",
    "  mco                     show the MCO1 source and prescaler",
    "  mco src <hsi|lse|pll>   select the signal on MCO1 (PA8)",
    "  mco div <1..5>          select the MCO1 prescaler",
    "  rtc time HH:MM:SS       set the time (24 h) and start the clock",
    "  rtc date DD/MM/YY       set the date (YY or YYYY, years 2000 to 2099)",
    "  rtc get                 show date, weekday, time and clock state",
    "  rtc status              check the DS1307 and whether its clock runs",
    "  adc rate <Hz>           set the sampling rate per channel (1000 to 100000)",
    "  adc start               one capture of 512 samples per channel",
    "  adc live                capture continuously (for the display)",
    "  adc stop                stop the acquisition",
    "  adc dump                print the 512 samples of both channels",
    "  adc status              show state, rate, min/max/mean and frequency",
    "  led                     show the colors and brightness of the strip",
    "  led <n|all> <r> <g> <b> set LED n (1 to 4) or all, each value 0 to 255",
    "  led brightness <0..100> set the brightness (the strip caps it at 40 % of full scale)",
    "  led off                 turn every LED off",
    "  joy                     show the dot X/Y (origin at the center) and the raw axes",
    "  joy cal                 measure the joystick center again (leave it released)",
    "  joy stream <on|off>     print X/Y every time they change",
    "  display                 show the OLED mode (in color mode also hue, saturation and RGB)",
    "  display <signal|joystick|color|toggle>  select the OLED mode (the joystick SW cycles them)",
    "  display roll            signal mode as a scrolling recorder (2.56 s, for slow signals)",
};

#define HELP_LINES_LEN  (sizeof help_lines / sizeof help_lines[0])

/* Rutinas locales, una por orden, para mantener el despachador corto y legible. */
static void cmd_help(char *reply, size_t size);
static void cmd_info(char *reply, size_t size);
static void cmd_mco(const cmd_t *cmd, char *reply, size_t size);
static void mco_report(const char *prefix, char *reply, size_t size);
static void cmd_rtc(const cmd_t *cmd, char *reply, size_t size);
static void cmd_adc(const cmd_t *cmd, char *reply, size_t size);
static void adc_status(char *reply, size_t size);
static void cmd_led(const cmd_t *cmd, char *reply, size_t size);
static void cmd_joy(const cmd_t *cmd, char *reply, size_t size);
static void cmd_display(const cmd_t *cmd, char *reply, size_t size);
static bool parse_u8(const char *text, uint8_t *value);
static void rtc_set_time(const char *text, char *reply, size_t size);
static void rtc_set_date(const char *text, char *reply, size_t size);
static void rtc_get(char *reply, size_t size);
static void rtc_status(char *reply, size_t size);
static bool parse_triplet(const char *text, char sep, long values[3]);


/* Genera una respuesta para cada orden; el envío por UART lo realiza la capa de transporte. */
void commands_execute(const cmd_t *cmd, char *reply, size_t size)
{
    /* El parser marca el exceso de palabras aunque haya guardado solo la capacidad disponible. */
    if (cmd->too_many_args) {
        (void)snprintf(reply, size, "error: too many arguments");
        return;
    }
    /* La selección se hace por ID para evitar repetir comparaciones de cadenas en cada handler. */
    switch (cmd->id) {
    case CMD_HELP:
        cmd_help(reply, size);
        break;
    case CMD_INFO:
        cmd_info(reply, size);
        break;
    case CMD_MCO:
        cmd_mco(cmd, reply, size);
        break;
    case CMD_RTC:
        cmd_rtc(cmd, reply, size);
        break;
    case CMD_ADC:
        cmd_adc(cmd, reply, size);
        break;
    case CMD_LED:
        cmd_led(cmd, reply, size);
        break;
    case CMD_JOY:
        cmd_joy(cmd, reply, size);
        break;
    case CMD_DISPLAY:
        cmd_display(cmd, reply, size);
        break;
    case CMD_UNKNOWN:
    default:
        (void)snprintf(reply, size, "error: unknown command '%s' (type help)", cmd->name);
        break;
    }
}


static void cmd_help(char *reply, size_t size)
{
    size_t used = 0U;

    /* Empieza con respuesta vacía; cada línea se agrega separada por CR/LF mientras quepa. */
    reply[0] = '\0';
    for (size_t i = 0U; i < HELP_LINES_LEN; i++) {
        int written = snprintf(&reply[used], size - used, "%s%s",
                               (i == 0U) ? "" : "\r\n", help_lines[i]);
        /* Si el destino se llenó o snprintf falló, no se avanza el índice fuera del arreglo. */
        if ((written < 0) || ((size_t)written >= (size - used))) {
            break;
        }
        used += (size_t)written;
    }
}


static void cmd_info(char *reply, size_t size)
{
    /* Resume el estado que el examen pide verificar: reloj de 100 MHz, LED a 250 ms y salida MCO1. */
    (void)snprintf(reply, size,
                   "sysclk %lu Hz, pclk1 %lu Hz, pclk2 %lu Hz\r\n"
                   "uptime %lu ms, blink %lu ms\r\n"
                   "LSE %s, MCO1 %s/%lu = %lu Hz",
                   (unsigned long)SystemCoreClock,
                   (unsigned long)HAL_RCC_GetPCLK1Freq(),
                   (unsigned long)HAL_RCC_GetPCLK2Freq(),
                   (unsigned long)HAL_GetTick(),
                   (unsigned long)heartbeat_get_period(),
                   system_lse_ready() ? "ok" : "not ready",
                   mco_src_name(mco_get_src()),
                   (unsigned long)mco_get_div(),
                   (unsigned long)mco_get_freq_hz());
}


static void cmd_mco(const cmd_t *cmd, char *reply, size_t size)
{
    char *end = NULL;
    long div;
    mco_src_t src;

    /* Sin argumentos solo consulta el estado vigente de la salida. */
    if (cmd->argc == 0U) {
        mco_report("MCO1", reply, size);
        return;
    }
    /* Las dos formas de configurar son "src <fuente>" y "div <1..5>", siempre con un único valor. */
    if (cmd->argc != 2U) {
        (void)snprintf(reply, size, "usage: mco | mco src <hsi|lse|pll> | mco div <1..5>");
        return;
    }

    if (strcasecmp(cmd->argv[0], "src") == 0) {
        /* Reconoce las tres señales pedidas por el examen, sin distinguir mayúsculas. */
        if (strcasecmp(cmd->argv[1], "hsi") == 0) {
            src = MCO_SRC_HSI;
        } else if (strcasecmp(cmd->argv[1], "lse") == 0) {
            src = MCO_SRC_LSE;
        } else if (strcasecmp(cmd->argv[1], "pll") == 0) {
            src = MCO_SRC_PLL;
        } else {
            (void)snprintf(reply, size, "error: unknown source '%s' (hsi, lse or pll)", cmd->argv[1]);
            return;
        }
        /* Cambia la fuente conservando el preescaler vigente; mco_set rechaza LSE si no arrancó. */
        if (!mco_set(src, mco_get_div())) {
            (void)snprintf(reply, size, "error: LSE is not running, MCO1 unchanged");
            return;
        }
        mco_report("ok: MCO1", reply, size);
    } else if (strcasecmp(cmd->argv[0], "div") == 0) {
        /* strtol permite comprobar tanto la conversión decimal como el punto donde termina el número. */
        div = strtol(cmd->argv[1], &end, 10);
        if ((end == cmd->argv[1]) || (*end != '\0')) {
            (void)snprintf(reply, size, "error: '%s' is not a number", cmd->argv[1]);
        } else if ((div < (long)MCO_DIV_MIN) || (div > (long)MCO_DIV_MAX) ||
                   !mco_set(mco_get_src(), (uint32_t)div)) {
            (void)snprintf(reply, size, "error: mco div accepts %u to %u", MCO_DIV_MIN, MCO_DIV_MAX);
        } else {
            mco_report("ok: MCO1", reply, size);
        }
    } else {
        (void)snprintf(reply, size, "error: unknown option '%s' (src or div)", cmd->argv[0]);
    }
}


static void mco_report(const char *prefix, char *reply, size_t size)
{
    /* Muestra la combinación activa y la frecuencia que debe medirse en PA8. */
    (void)snprintf(reply, size, "%s = %s/%lu = %lu Hz%s",
                   prefix,
                   mco_src_name(mco_get_src()),
                   (unsigned long)mco_get_div(),
                   (unsigned long)mco_get_freq_hz(),
                   (mco_get_freq_hz() >= SYSTEM_CORE_HZ) ? " (very fast for a pin, use div 2 or more)" : "");
}


static void cmd_rtc(const cmd_t *cmd, char *reply, size_t size)
{
    /* get y status no llevan valor; time y date reciben exactamente uno. */
    if ((cmd->argc == 1U) && (strcasecmp(cmd->argv[0], "get") == 0)) {
        rtc_get(reply, size);
    } else if ((cmd->argc == 1U) && (strcasecmp(cmd->argv[0], "status") == 0)) {
        rtc_status(reply, size);
    } else if ((cmd->argc == 2U) && (strcasecmp(cmd->argv[0], "time") == 0)) {
        rtc_set_time(cmd->argv[1], reply, size);
    } else if ((cmd->argc == 2U) && (strcasecmp(cmd->argv[0], "date") == 0)) {
        rtc_set_date(cmd->argv[1], reply, size);
    } else {
        (void)snprintf(reply, size, "usage: rtc time HH:MM:SS | rtc date DD/MM/YY | rtc get | rtc status");
    }
}


static void rtc_set_time(const char *text, char *reply, size_t size)
{
    long v[3];
    i2c_bus_status_t status;

    /* Exige tres números separados por dos puntos y revisa los rangos antes de tocar el chip. */
    if (!parse_triplet(text, ':', v)) {
        (void)snprintf(reply, size, "usage: rtc time HH:MM:SS");
        return;
    }
    if ((v[0] > 23L) || (v[1] > 59L) || (v[2] > 59L) ||
        !ds1307_valid_time((uint8_t)v[0], (uint8_t)v[1], (uint8_t)v[2])) {
        (void)snprintf(reply, size, "error: time out of range (00:00:00 to 23:59:59)");
        return;
    }
    status = ds1307_set_time((uint8_t)v[0], (uint8_t)v[1], (uint8_t)v[2]);
    if (status != I2C_BUS_OK) {
        (void)snprintf(reply, size, "error: DS1307 %s", i2c_bus_status_name(status));
    } else {
        (void)snprintf(reply, size, "ok: time set to %02ld:%02ld:%02ld, clock running", v[0], v[1], v[2]);
    }
}


static void rtc_set_date(const char *text, char *reply, size_t size)
{
    long v[3];
    long year;
    i2c_bus_status_t status;

    /* Exige día, mes y año separados por barras; el año puede venir con 2 o con 4 dígitos. */
    if (!parse_triplet(text, '/', v)) {
        (void)snprintf(reply, size, "usage: rtc date DD/MM/YY");
        return;
    }
    year = (v[2] < 100L) ? (v[2] + (long)DS1307_YEAR_BASE) : v[2];
    if ((v[0] > 31L) || (v[1] > 12L) || (year > 2099L) ||
        !ds1307_valid_date((uint8_t)v[0], (uint8_t)v[1], (uint16_t)year)) {
        (void)snprintf(reply, size, "error: invalid date (years 2000 to 2099, day must exist in that month)");
        return;
    }
    status = ds1307_set_date((uint8_t)v[0], (uint8_t)v[1], (uint16_t)year);
    if (status != I2C_BUS_OK) {
        (void)snprintf(reply, size, "error: DS1307 %s", i2c_bus_status_name(status));
    } else {
        (void)snprintf(reply, size, "ok: date set to %02ld/%02ld/%04ld", v[0], v[1], year);
    }
}


static void rtc_get(char *reply, size_t size)
{
    ds1307_time_t t;
    i2c_bus_status_t status = ds1307_read(&t);

    if (status != I2C_BUS_OK) {
        (void)snprintf(reply, size, "error: DS1307 %s", i2c_bus_status_name(status));
        return;
    }
    /* Presenta toda la información del reloj: fecha, día de la semana, hora, formato y estado del oscilador. */
    (void)snprintf(reply, size,
                   "date: %s %02u/%02u/%04u\r\n"
                   "time: %02u:%02u:%02u%s\r\n"
                   "clock: %s, control register 0x%02X",
                   ds1307_weekday_name(t.weekday),
                   (unsigned)t.day, (unsigned)t.month, (unsigned)t.year,
                   (unsigned)t.hour, (unsigned)t.minute, (unsigned)t.second,
                   t.format_12h ? " (chip is in 12 h mode, shown as 24 h)" : " (24 h)",
                   t.halted ? "HALTED (CH=1)" : "running (CH=0)",
                   (unsigned)t.control);
}


static void rtc_status(char *reply, size_t size)
{
    ds1307_time_t t;
    i2c_bus_status_t status = ds1307_read(&t);

    /* Distingue tres casos: sin comunicación, reloj detenido y funcionamiento normal. */
    if (status != I2C_BUS_OK) {
        (void)snprintf(reply, size, "error: DS1307 at 0x%02X: %s (check wiring, power and pull-ups)",
                       (unsigned)DS1307_ADDR, i2c_bus_status_name(status));
    } else if (t.halted) {
        (void)snprintf(reply, size, "DS1307 at 0x%02X: ok, but the clock is HALTED (CH=1); use rtc time to start it",
                       (unsigned)DS1307_ADDR);
    } else if (!ds1307_valid_date(t.day, t.month, t.year)) {
        (void)snprintf(reply, size, "DS1307 at 0x%02X: ok, clock running, but the date is not set; use rtc date",
                       (unsigned)DS1307_ADDR);
    } else {
        (void)snprintf(reply, size, "DS1307 at 0x%02X: ok, clock running", (unsigned)DS1307_ADDR);
    }
}


static bool parse_triplet(const char *text, char sep, long values[3])
{
    const char *cursor = text;

    /* Cada campo debe empezar con un dígito (se rechazan signos y espacios) y estar separado por sep. */
    for (uint8_t i = 0U; i < 3U; i++) {
        char *end = NULL;

        if (!isdigit((unsigned char)*cursor)) {
            return false;
        }
        values[i] = strtol(cursor, &end, 10);
        cursor = end;
        if (i < 2U) {
            if (*cursor != sep) {
                return false;
            }
            cursor++;
        }
    }
    /* No debe quedar texto después del tercer número. */
    return (*cursor == '\0');
}


static void cmd_adc(const cmd_t *cmd, char *reply, size_t size)
{
    char *end = NULL;
    long rate;
    adc_dump_result_t dump;

    /* rate lleva un valor; los demás subcomandos no llevan argumentos. */
    if ((cmd->argc == 2U) && (strcasecmp(cmd->argv[0], "rate") == 0)) {
        rate = strtol(cmd->argv[1], &end, 10);
        if ((end == cmd->argv[1]) || (*end != '\0')) {
            (void)snprintf(reply, size, "error: '%s' is not a number", cmd->argv[1]);
        } else if ((rate < (long)ADC_ACQ_RATE_MIN) || (rate > (long)ADC_ACQ_RATE_MAX) ||
                   !adc_acq_set_rate((uint32_t)rate)) {
            (void)snprintf(reply, size, "error: adc rate accepts %u to %u Hz (is the ADC running in this application?)",
                           ADC_ACQ_RATE_MIN, ADC_ACQ_RATE_MAX);
        } else {
            (void)snprintf(reply, size, "ok: sampling at %lu Hz per channel (asked %ld Hz)",
                           (unsigned long)adc_acq_get_rate(), rate);
        }
    } else if (cmd->argc != 1U) {
        (void)snprintf(reply, size, "usage: adc rate <Hz> | start | live | stop | dump | status");
    } else if (strcasecmp(cmd->argv[0], "start") == 0) {
        if (adc_acq_start_capture()) {
            (void)snprintf(reply, size, "ok: capturing %u samples per channel at %lu Hz; then use adc dump",
                           ADC_ACQ_SAMPLES, (unsigned long)adc_acq_get_rate());
        } else {
            (void)snprintf(reply, size, "error: ADC is not available in this application");
        }
    } else if (strcasecmp(cmd->argv[0], "live") == 0) {
        if (adc_acq_start_live()) {
            (void)snprintf(reply, size, "ok: continuous capture at %lu Hz", (unsigned long)adc_acq_get_rate());
        } else {
            (void)snprintf(reply, size, "error: ADC is not available in this application");
        }
    } else if (strcasecmp(cmd->argv[0], "stop") == 0) {
        adc_acq_stop();
        (void)snprintf(reply, size, "ok: acquisition stopped");
    } else if (strcasecmp(cmd->argv[0], "dump") == 0) {
        dump = adc_acq_dump_request();
        if (dump == ADC_DUMP_OK) {
            (void)snprintf(reply, size, "ok: sending %u samples per channel", ADC_ACQ_SAMPLES);
        } else if (dump == ADC_DUMP_NO_DATA) {
            (void)snprintf(reply, size, "error: no data yet, use adc start first");
        } else if (dump == ADC_DUMP_BUSY) {
            (void)snprintf(reply, size, "error: a capture or a dump is in progress, try again in a moment");
        } else {
            (void)snprintf(reply, size, "error: ADC is not available in this application");
        }
    } else if (strcasecmp(cmd->argv[0], "status") == 0) {
        adc_status(reply, size);
    } else {
        (void)snprintf(reply, size, "usage: adc rate <Hz> | start | live | stop | dump | status");
    }
}


static void adc_status(char *reply, size_t size)
{
    adc_stats_t st[2];
    size_t used;

    /* Primera línea: estado, frecuencia real de muestreo, bloques completos y desbordamientos del ADC. */
    used = (size_t)snprintf(reply, size, "adc: %s, %lu Hz per channel, 12 bit, %lu blocks, %lu overruns",
                            adc_acq_state_name(adc_acq_get_state()),
                            (unsigned long)adc_acq_get_rate(),
                            (unsigned long)adc_acq_get_frames(),
                            (unsigned long)adc_acq_get_overruns());
    if (used >= size) {
        return;
    }
    /* Con datos, agrega mínimo, máximo, media y frecuencia estimada de cada canal. */
    if (!adc_acq_get_stats(st)) {
        (void)snprintf(&reply[used], size - used, "\r\nno data yet, use adc start");
        return;
    }
    (void)snprintf(&reply[used], size - used,
                   "\r\nch1 (PA0): min %u, max %u, mean %u, freq %lu Hz"
                   "\r\nch2 (PA1): min %u, max %u, mean %u, freq %lu Hz",
                   (unsigned)st[0].min, (unsigned)st[0].max, (unsigned)st[0].mean, (unsigned long)st[0].freq_hz,
                   (unsigned)st[1].min, (unsigned)st[1].max, (unsigned)st[1].mean, (unsigned long)st[1].freq_hz);
}


static void cmd_led(const cmd_t *cmd, char *reply, size_t size)
{
    uint8_t n;
    uint8_t v[3];
    size_t used;

    if (cmd->argc == 0U) {
        /* Sin argumentos: color programado de cada LED y brillo pedido con el aplicado tras el tope. */
        used = (size_t)snprintf(reply, size, "strip: brightness %u %% (real output capped at %u %% of full scale)",
                                (unsigned)ws2812_get_brightness(), (unsigned)WS2812_MAX_PCT);
        for (uint8_t i = 1U; (i <= WS2812_LEDS) && (used < size); i++) {
            uint8_t r, g, b;

            (void)ws2812_get_color(i, &r, &g, &b);
            used += (size_t)snprintf(&reply[used], size - used, "\r\nLED %u: R %u G %u B %u",
                                     (unsigned)i, (unsigned)r, (unsigned)g, (unsigned)b);
        }
    } else if ((cmd->argc == 1U) && (strcasecmp(cmd->argv[0], "off") == 0)) {
        ws2812_set_all(0U, 0U, 0U);
        (void)snprintf(reply, size, "ok: all LEDs off");
    } else if ((cmd->argc == 2U) && (strcasecmp(cmd->argv[0], "brightness") == 0)) {
        /* parse_u8 admite 0 a 255; el brillo solo llega hasta 100. */
        if (!parse_u8(cmd->argv[1], &v[0]) || (v[0] > 100U)) {
            (void)snprintf(reply, size, "error: brightness accepts 0 to 100");
        } else if (!ws2812_set_brightness(v[0])) {
            (void)snprintf(reply, size, "error: the strip is not available in this application");
        } else {
            (void)snprintf(reply, size, "ok: brightness %u %%, rising gradually (real output capped at %u %%)",
                           (unsigned)v[0], (unsigned)WS2812_MAX_PCT);
        }
    } else if (cmd->argc == 4U) {
        /* led <n|all> <r> <g> <b>: valida el LED y los tres componentes antes de tocar la tira. */
        bool all = (strcasecmp(cmd->argv[0], "all") == 0);

        if ((!all && (!parse_u8(cmd->argv[0], &n) || (n < 1U) || (n > WS2812_LEDS)))) {
            (void)snprintf(reply, size, "error: LED must be 1 to %u or all", (unsigned)WS2812_LEDS);
        } else if (!parse_u8(cmd->argv[1], &v[0]) || !parse_u8(cmd->argv[2], &v[1]) || !parse_u8(cmd->argv[3], &v[2])) {
            (void)snprintf(reply, size, "error: each color value must be a number from 0 to 255");
        } else {
            if (all) {
                ws2812_set_all(v[0], v[1], v[2]);
            } else if (!ws2812_set_color(n, v[0], v[1], v[2])) {
                (void)snprintf(reply, size, "error: the strip is not available in this application");
                return;
            }
            (void)snprintf(reply, size, "ok: LED %s = R %u G %u B %u",
                           all ? "all" : cmd->argv[0], (unsigned)v[0], (unsigned)v[1], (unsigned)v[2]);
        }
    } else {
        (void)snprintf(reply, size, "usage: led | led <1..4|all> <r> <g> <b> | led brightness <0..100> | led off");
    }
}


static bool parse_u8(const char *text, uint8_t *value)
{
    char *end = NULL;
    long parsed;

    /* Solo dígitos: se rechazan signos, espacios y texto sobrante antes de convertir. */
    if (!isdigit((unsigned char)*text)) {
        return false;
    }
    parsed = strtol(text, &end, 10);
    if ((*end != '\0') || (parsed > 255L)) {
        return false;
    }
    *value = (uint8_t)parsed;
    return true;
}


static void cmd_joy(const cmd_t *cmd, char *reply, size_t size)
{
    uint16_t x;
    uint16_t y;
    uint16_t cx;
    uint16_t cy;

    /* En las aplicaciones anteriores el joystick no se inicializa y no hay lecturas válidas. */
    if (!joystick_raw_valid()) {
        (void)snprintf(reply, size, "error: joystick is not available in this application");
        return;
    }
    if (cmd->argc == 0U) {
        joystick_get_raw(&x, &y, &cx, &cy);
        (void)snprintf(reply, size, "joy: X=%+d Y=%+d (raw %u/%u, center %u/%u, stream %s)",
                       (int)joystick_x(), (int)joystick_y(), (unsigned)x, (unsigned)y, (unsigned)cx, (unsigned)cy,
                       joystick_get_stream() ? "on" : "off");
    } else if ((cmd->argc == 1U) && (strcasecmp(cmd->argv[0], "cal") == 0)) {
        if (joystick_calibrate()) {
            joystick_get_raw(&x, &y, &cx, &cy);
            (void)snprintf(reply, size, "ok: joystick center is now %u/%u", (unsigned)cx, (unsigned)cy);
        } else {
            (void)snprintf(reply, size, "error: the ADC is capturing, stop it first (adc stop)");
        }
    } else if ((cmd->argc == 2U) && (strcasecmp(cmd->argv[0], "stream") == 0) && (strcasecmp(cmd->argv[1], "on") == 0)) {
        joystick_set_stream(true);
        (void)snprintf(reply, size, "ok: joystick stream on");
    } else if ((cmd->argc == 2U) && (strcasecmp(cmd->argv[0], "stream") == 0) && (strcasecmp(cmd->argv[1], "off") == 0)) {
        joystick_set_stream(false);
        (void)snprintf(reply, size, "ok: joystick stream off");
    } else {
        (void)snprintf(reply, size, "usage: joy | joy cal | joy stream <on|off>");
    }
}


static void cmd_display(const cmd_t *cmd, char *reply, size_t size)
{
    if (!ui_is_ready()) {
        (void)snprintf(reply, size, "error: the display is not available in this application");
    } else if ((cmd->argc == 0U) && (ui_get_mode() == UI_MODE_COLOR)) {
        color_wheel_t c;
        int16_t ax;
        int16_t ay;

        (void)ui_get_color(&c);
        joystick_get_axes(&ax, &ay);
        (void)snprintf(reply, size, "display: mode color (OLED %s), stick %+d/%+d, hue %u, saturation %u %%, RGB %u %u %u",
                       oled_is_ok() ? "ok" : "not responding", (int)ax, (int)ay, (unsigned)c.hue,
                       (unsigned)c.saturation, (unsigned)c.r, (unsigned)c.g, (unsigned)c.b);
    } else if (cmd->argc == 0U) {
        (void)snprintf(reply, size, "display: mode %s%s (OLED %s)", ui_mode_name(ui_get_mode()),
                       ((ui_get_mode() == UI_MODE_SIGNAL) && ui_get_signal_roll()) ? " roll" : "",
                       oled_is_ok() ? "ok" : "not responding");
    } else if (cmd->argc != 1U) {
        (void)snprintf(reply, size, "usage: display [signal|roll|joystick|color|toggle]");
    } else if (strcasecmp(cmd->argv[0], "signal") == 0) {
        ui_set_signal_view(false);
        (void)snprintf(reply, size, "ok: display mode signal (live ADC)");
    } else if (strcasecmp(cmd->argv[0], "roll") == 0) {
        ui_set_signal_view(true);
        (void)snprintf(reply, size, "ok: display mode signal roll (one column every %u ms, 2.56 s on screen)", 20U);
    } else if (strcasecmp(cmd->argv[0], "joystick") == 0) {
        ui_set_mode(UI_MODE_JOYSTICK);
        (void)snprintf(reply, size, "ok: display mode joystick");
    } else if (strcasecmp(cmd->argv[0], "color") == 0) {
        ui_set_mode(UI_MODE_COLOR);
        (void)snprintf(reply, size, "ok: display mode color (tilt the joystick to pick the strip color)");
    } else if (strcasecmp(cmd->argv[0], "toggle") == 0) {
        ui_set_mode(ui_next_mode(ui_get_mode()));
        (void)snprintf(reply, size, "ok: display mode %s", ui_mode_name(ui_get_mode()));
    } else {
        (void)snprintf(reply, size, "usage: display [signal|roll|joystick|color|toggle]");
    }
}
