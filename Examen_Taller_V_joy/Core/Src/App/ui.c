
#include <stdio.h>
#include <string.h>
#include "stm32f4xx_hal.h"
#include "ui.h"
#include "oled.h"
#include "ds1307.h"
#include "adc_acq.h"
#include "ws2812.h"
#include "joystick.h"
#include "adc_stats.h"

/* Distribución vertical de la pantalla de 128 x 64. */
#define HEADER_Y         0     /* Fecha y hora. */
#define STATUS_Y         10    /* Estado de la tira y del modo. */
#define SEPARATOR_Y      18
#define CONTENT_Y        20    /* Desde aquí hasta la fila 63. */

/* Modo señal: se muestran 128 muestras por canal, buscando un cruce ascendente por el nivel medio entre las primeras 256. */
#define SHOW_SAMPLES     128U
#define TRIGGER_RANGE    256U
#define COPY_SAMPLES     (TRIGGER_RANGE + SHOW_SAMPLES)
#define TRACE_HEIGHT     21
#define TRACE1_Y         20
#define TRACE2_Y         43
#define FLAT_THRESHOLD   100U  /* Si max - min es menor, la señal se considera plana y no se busca disparo. */

/* Modo joystick: el rectángulo rodea el área del punto (3 x 3 píxeles) con 1 píxel de margen por lado. */
#define RECT_X           0
#define RECT_Y           22
#define RECT_W           ((int16_t)JOY_AREA_W + 4)
#define RECT_H           ((int16_t)JOY_AREA_H + 4)
#define TEXT_X           80

/* Modo color: círculo de la esfera cromática a la izquierda y los valores a la derecha. */
#define WHEEL_CX         21
#define WHEEL_CY         42
#define WHEEL_R          20
#define COLOR_TEXT_X     50

#define RTC_PERIOD_MS        1000U
#define RTC_TRIES            3U      /* Intentos por lectura antes de contarla como fallida. */
#define RTC_MAX_FAILS        3U      /* Lecturas fallidas seguidas antes de mostrar RTC ERROR. */
#define OLED_POWER_UP_MS     100U    /* La pantalla necesita este tiempo tras encender antes de aceptar comandos. */
#define RENDER_SIGNAL_MS     100U
#define RENDER_JOYSTICK_MS   50U

/* Vista roll (registrador): una columna nueva cada 20 ms, así las 128 columnas cubren 2.56 s y se ven movimientos lentos. */
#define ROLL_COLUMNS     128U
#define ROLL_STEP_MS     20U
#define ROLL_AVERAGE     8U    /* Parejas promediadas en cada columna para quitar el ruido del potenciómetro. */
#define FREQ_HOLD_MS     3000U  /* La última frecuencia válida se sigue mostrando este tiempo tras perder la señal. */
#define ROLL_RATE_X10    (10000U / ROLL_STEP_MS)   /* 50 Hz de columnas, en décimas: la frecuencia sale en décimas de Hz. */

static ui_mode_t mode = UI_MODE_SIGNAL;
static bool ready = false;
static ds1307_time_t clock_data;
static bool clock_ok = false;
static uint8_t clock_fails = RTC_MAX_FAILS;   /* Arranca "sin datos" hasta la primera lectura buena. */
static uint32_t last_rtc_ms = 0U;
static uint32_t last_render_ms = 0U;
static uint16_t samples1[ADC_ACQ_SAMPLES];   /* Bloque completo: el disparo usa las primeras 384 y la frecuencia las 512. */
static uint16_t samples2[ADC_ACQ_SAMPLES];
static color_wheel_t color;          /* Último color enviado a la tira en el modo color. */
static bool color_valid = false;     /* false obliga a enviar el próximo color aunque no haya cambiado. */
static bool roll_view = false;       /* En el modo señal: false = osciloscopio con disparo, true = registrador continuo. */
static uint16_t roll1[ROLL_COLUMNS];
static uint16_t roll2[ROLL_COLUMNS];
static uint16_t roll_head = 0U;      /* Posición donde entra la próxima columna (la más antigua del anillo). */
static bool roll_empty = true;
static uint32_t last_roll_ms = 0U;
static uint32_t freq_held[2];        /* Última frecuencia válida de cada canal, en décimas de Hz. */
static uint32_t freq_held_ms[2];     /* Cuándo se midió. */

static void draw_header(void);
static void draw_status(void);
static void draw_signal(void);
static void roll_sample(void);
static void draw_roll(void);
static void draw_dotted_mid(int16_t top);
static void draw_freq(uint8_t ch, int16_t top, uint32_t hz_x10);
static void draw_trace(const uint16_t *data, uint16_t first, int16_t top, uint16_t min, uint16_t max);
static void draw_joystick(void);
static void update_color(void);
static void draw_color(void);
static void draw_circle(int16_t cx, int16_t cy, int16_t r);


void ui_init(void)
{
    HAL_Delay(OLED_POWER_UP_MS);
    (void)oled_init();   /* Si la pantalla no responde, oled_poll reintenta cada 2 s. */
    ready = true;
    last_rtc_ms = HAL_GetTick() - RTC_PERIOD_MS;   /* Fuerza la primera lectura del RTC de inmediato. */
    ui_set_mode(UI_MODE_SIGNAL);
}


bool ui_is_ready(void)
{
    return ready;
}


ui_mode_t ui_get_mode(void)
{
    return mode;
}


void ui_set_mode(ui_mode_t new_mode)
{
    /* El modo color es el único que maneja la tira por sí solo: al salir de él se apaga, para que no quede encendida en los otros modos. */
    if ((mode == UI_MODE_COLOR) && (new_mode != UI_MODE_COLOR)) {
        ws2812_set_all(0U, 0U, 0U);
    }
    mode = new_mode;
    color_valid = false;   /* Al entrar al modo color la tira toma el color de inmediato. */
    if (mode != UI_MODE_SIGNAL) {
        /* La captura continua se detiene para que el joystick pueda usar el ADC; un dato capturado en modo único se conserva. */
        if (adc_acq_get_state() == ADC_STATE_LIVE) {
            adc_acq_stop();
        }
        joystick_center_dot();
    } else if (adc_acq_get_state() == ADC_STATE_IDLE) {
        (void)adc_acq_start_live();
    }
    last_render_ms = HAL_GetTick() - RENDER_SIGNAL_MS;   /* Redibuja enseguida. */
}


void ui_set_signal_view(bool roll)
{
    roll_view = roll;
    roll_empty = true;
    freq_held[0] = 0U;   /* Al cambiar de vista no se arrastra la medida de la otra escala de tiempo. */
    freq_held[1] = 0U;   /* El registro empieza de nuevo con el valor actual. */
    ui_set_mode(UI_MODE_SIGNAL);
}


bool ui_get_signal_roll(void)
{
    return roll_view;
}


const char *ui_mode_name(ui_mode_t m)
{
    if (m == UI_MODE_JOYSTICK) {
        return "joystick";
    }
    return (m == UI_MODE_COLOR) ? "color" : "signal";
}


ui_mode_t ui_next_mode(ui_mode_t m)
{
    if (m == UI_MODE_SIGNAL) {
        return UI_MODE_JOYSTICK;
    }
    return (m == UI_MODE_JOYSTICK) ? UI_MODE_COLOR : UI_MODE_SIGNAL;
}


bool ui_get_color(color_wheel_t *out)
{
    *out = color;
    return color_valid || (mode == UI_MODE_COLOR);
}


void ui_poll(void)
{
    uint32_t now_ms = HAL_GetTick();
    uint32_t period_ms = (mode == UI_MODE_SIGNAL) ? RENDER_SIGNAL_MS : RENDER_JOYSTICK_MS;

    if (!ready) {
        return;
    }

    /* Cada pulsación válida de SW pasa al modo siguiente: señal, joystick, color. */
    if (joystick_take_press()) {
        ui_set_mode(ui_next_mode(mode));
    }

    /* El RTC se consulta una vez por segundo, no en cada redibujado, para no ocupar el bus I2C compartido con la pantalla. */
    if ((now_ms - last_rtc_ms) >= RTC_PERIOD_MS) {
        last_rtc_ms = now_ms;
        ds1307_time_t sample;
        bool got = false;

        /* Un fallo aislado no debe parpadear en pantalla: se reintenta y se conserva la última hora buena. */
        for (uint8_t i = 0U; (i < RTC_TRIES) && !got; i++) {
            got = (ds1307_read(&sample) == I2C_BUS_OK);
        }
        if (got) {
            clock_data = sample;
            clock_fails = 0U;
        } else if (clock_fails < RTC_MAX_FAILS) {
            clock_fails++;
        }
        clock_ok = (clock_fails < RTC_MAX_FAILS);
    }

    /* El registro se alimenta a ritmo fijo, aparte del redibujado (que tarda unos 100 ms por el bus I2C). */
    if ((mode == UI_MODE_SIGNAL) && roll_view && ((now_ms - last_roll_ms) >= ROLL_STEP_MS)) {
        last_roll_ms = now_ms;
        roll_sample();
    }

    if ((now_ms - last_render_ms) >= period_ms) {
        last_render_ms = now_ms;
        oled_clear();
        draw_header();
        draw_status();
        if (mode == UI_MODE_JOYSTICK) {
            draw_joystick();
        } else if (mode == UI_MODE_COLOR) {
            update_color();
            draw_color();
        } else if (roll_view) {
            draw_roll();
        } else {
            draw_signal();
        }
    }
    oled_poll();
}


static void draw_header(void)
{
    char text[24];

    /* "Mon 07/12/26 17:30:05" ocupa 21 caracteres = 126 píxeles. */
    if (!clock_ok) {
        (void)snprintf(text, sizeof text, "RTC ERROR");
    } else if (clock_data.halted) {
        (void)snprintf(text, sizeof text, "RTC STOPPED");
    } else {
        (void)snprintf(text, sizeof text, "%s %02u/%02u/%02u %02u:%02u:%02u",
                       ds1307_weekday_name(clock_data.weekday), (unsigned)clock_data.day, (unsigned)clock_data.month,
                       (unsigned)(clock_data.year % 100U), (unsigned)clock_data.hour, (unsigned)clock_data.minute,
                       (unsigned)clock_data.second);
    }
    oled_text(0, HEADER_Y, text);
}


static void draw_status(void)
{
    char text[16];
    uint8_t brightness = ws2812_get_brightness();

    /* Un cuadro por LED de la tira: lleno si está encendido (color distinto de negro y brillo mayor que 0). La pantalla es monocromática. */
    for (uint8_t n = 1U; n <= 4U; n++) {
        uint8_t r = 0U;
        uint8_t g = 0U;
        uint8_t b = 0U;
        bool lit;

        (void)ws2812_get_color(n, &r, &g, &b);
        lit = ((r | g | b) != 0U) && (brightness > 0U);
        oled_rect((int16_t)((n - 1U) * 9U), STATUS_Y, 7, 7, true);
        if (lit) {
            oled_fill_rect((int16_t)((n - 1U) * 9U), STATUS_Y, 7, 7, true);
        }
    }
    (void)snprintf(text, sizeof text, "B%u%%", (unsigned)brightness);
    oled_text(40, STATUS_Y, text);

    if (mode == UI_MODE_JOYSTICK) {
        oled_text(76, STATUS_Y, "JOYSTICK");
    } else if (mode == UI_MODE_COLOR) {
        oled_text(94, STATUS_Y, "COLOR");
    } else if (roll_view) {
        oled_text(80, STATUS_Y, "ROLL");
    } else {
        (void)snprintf(text, sizeof text, "ADC %luk", (unsigned long)(adc_acq_get_rate() / 1000U));
        oled_text(80, STATUS_Y, text);
    }
    for (int16_t x = 0; x < (int16_t)OLED_WIDTH; x++) {
        oled_pixel(x, SEPARATOR_Y, true);
    }
}


static void draw_signal(void)
{
    uint32_t frame = 0U;
    uint16_t first = 0U;
    uint16_t min = 4095U;
    uint16_t max = 0U;

    if (!adc_acq_copy_latest(samples1, samples2, ADC_ACQ_SAMPLES, &frame)) {
        oled_text(20, 38, "NO ADC DATA");
        return;
    }

    /* Nivel medio del canal 1 como referencia del disparo por software. */
    for (uint16_t i = 0U; i < COPY_SAMPLES; i++) {
        if (samples1[i] < min) {
            min = samples1[i];
        }
        if (samples1[i] > max) {
            max = samples1[i];
        }
    }
    if ((uint32_t)(max - min) >= (uint32_t)FLAT_THRESHOLD) {
        uint16_t mid = (uint16_t)((min + max) / 2U);

        /* Primer cruce ascendente por mid; ambos canales se alinean con el mismo índice (se muestrean en el mismo disparo). */
        for (uint16_t i = 1U; i < TRIGGER_RANGE; i++) {
            if ((samples1[i - 1U] < mid) && (samples1[i] >= mid)) {
                first = i;
                break;
            }
        }
    }

    /* Cada traza usa su propia escala vertical para llenar su franja de 21 filas. */
    draw_trace(samples1, first, TRACE1_Y, 0U, 4095U);
    draw_trace(samples2, first, TRACE2_Y, 0U, 4095U);

    /* Frecuencia del canal 1 (PA0) sobre las 512 muestras ya copiadas, con el mismo cálculo que adc status.
       No se usa adc_acq_get_stats para no renovar cada 100 ms la copia que usan adc status y adc dump. */
    {
        adc_stats_t st;

        adc_stats_compute(samples1, ADC_ACQ_SAMPLES, adc_acq_get_rate(), &st);
        draw_freq(0U, TRACE1_Y, st.freq_hz * 10U);
    }
}


static void roll_sample(void)
{
    uint16_t v1;
    uint16_t v2;

    if (!adc_acq_latest(&v1, &v2, ROLL_AVERAGE)) {
        return;
    }
    /* Al empezar se llena todo el anillo con el primer valor: la traza arranca como una línea plana. */
    if (roll_empty) {
        for (uint16_t i = 0U; i < ROLL_COLUMNS; i++) {
            roll1[i] = v1;
            roll2[i] = v2;
        }
        roll_empty = false;
    }
    roll1[roll_head] = v1;
    roll2[roll_head] = v2;
    roll_head = (uint16_t)((roll_head + 1U) % ROLL_COLUMNS);
}


static void draw_roll(void)
{
    if (roll_empty) {
        oled_text(20, 38, "NO ADC DATA");
        return;
    }
    /* Se ordena el anillo de la columna más antigua (izquierda) a la más nueva (derecha). */
    for (uint16_t i = 0U; i < ROLL_COLUMNS; i++) {
        uint16_t k = (uint16_t)((roll_head + i) % ROLL_COLUMNS);

        samples1[i] = roll1[k];
        samples2[i] = roll2[k];
    }
    draw_dotted_mid(TRACE1_Y);
    draw_dotted_mid(TRACE2_Y);
    draw_trace(samples1, 0U, TRACE1_Y, 0U, 4095U);
    draw_trace(samples2, 0U, TRACE2_Y, 0U, 4095U);

    /* Solo el canal 1 (PA0). Las columnas son muestras a 50 Hz: pasando la frecuencia en décimas, el resultado sale en décimas de Hz. */
    {
        adc_stats_t st;

        adc_stats_compute(samples1, ROLL_COLUMNS, ROLL_RATE_X10, &st);
        draw_freq(0U, TRACE1_Y, st.freq_hz);
    }
}


static void draw_dotted_mid(int16_t top)
{
    /* Referencia punteada en 1.65 V (2048): muestra hacia qué lado se mueve la señal. */
    for (int16_t x = 0; x < (int16_t)OLED_WIDTH; x += 4) {
        oled_pixel(x, (int16_t)(top + (TRACE_HEIGHT / 2)), true);
    }
}


static void draw_freq(uint8_t ch, int16_t top, uint32_t hz_x10)
{
    char text[12];
    int16_t width;
    uint32_t now_ms = HAL_GetTick();

    /* Si en esta ventana no hubo un periodo completo, se conserva unos segundos la última medida para poder leerla. */
    if (hz_x10 != 0U) {
        freq_held[ch] = hz_x10;
        freq_held_ms[ch] = now_ms;
    } else if ((freq_held[ch] != 0U) && ((now_ms - freq_held_ms[ch]) < FREQ_HOLD_MS)) {
        hz_x10 = freq_held[ch];
    } else {
        freq_held[ch] = 0U;
    }

    /* Menos de 100 Hz con un decimal; hasta 10 kHz en Hz enteros; más arriba en kHz con un decimal. */
    if (hz_x10 == 0U) {
        (void)snprintf(text, sizeof text, "--Hz");
    } else if (hz_x10 < 1000U) {
        (void)snprintf(text, sizeof text, "%lu.%luHz", (unsigned long)(hz_x10 / 10U), (unsigned long)(hz_x10 % 10U));
    } else if (hz_x10 < 100000U) {
        (void)snprintf(text, sizeof text, "%luHz", (unsigned long)((hz_x10 + 5U) / 10U));
    } else {
        (void)snprintf(text, sizeof text, "%lu.%lukHz", (unsigned long)(hz_x10 / 10000U),
                       (unsigned long)((hz_x10 / 1000U) % 10U));
    }
    /* Esquina superior derecha de la franja, con fondo apagado para que la traza no tape el texto. */
    width = (int16_t)(6 * (int16_t)strlen(text));
    oled_fill_rect((int16_t)(OLED_WIDTH - width - 1), top, (int16_t)(width + 1), 8, false);
    oled_text((int16_t)(OLED_WIDTH - width), top, text);
}


static void draw_trace(const uint16_t *data, uint16_t first, int16_t top, uint16_t min, uint16_t max)
{
    int16_t previous_y = 0;

    for (uint16_t c = 0U; c < SHOW_SAMPLES; c++) {
        uint32_t value = data[first + c];
        int16_t y;

        if (value < min) {
            value = min;
        }
        if (value > max) {
            value = max;
        }
        /* 0 abajo, 4095 arriba: la fila crece hacia abajo en la pantalla. */
        y = (int16_t)(top + (TRACE_HEIGHT - 1) - (int16_t)(((value - min) * (uint32_t)TRACE_HEIGHT) / ((uint32_t)max - min + 1U)));
        if (c == 0U) {
            oled_pixel((int16_t)c, y, true);
        } else {
            oled_vline((int16_t)c, previous_y, y, true);
        }
        previous_y = y;
    }
}


static void draw_joystick(void)
{
    char text[16];
    int16_t x = joystick_x();
    int16_t y = joystick_y();
    /* Centro del área en pantalla: 2 píxeles dentro del contorno (1 de borde + 1 de radio del punto). */
    int16_t center_x = (int16_t)(RECT_X + 2 + ((int16_t)JOY_AREA_W / 2));
    int16_t center_y = (int16_t)(RECT_Y + 2 + ((int16_t)JOY_AREA_H / 2));

    oled_rect(RECT_X, RECT_Y, RECT_W, RECT_H, true);
    oled_fill_rect((int16_t)(center_x + x - 1), (int16_t)(center_y - y - 1), 3, 3, true);

    (void)snprintf(text, sizeof text, "X:%+d", (int)x);
    oled_text(TEXT_X, 28, text);
    (void)snprintf(text, sizeof text, "Y:%+d", (int)y);
    oled_text(TEXT_X, 40, text);
    (void)snprintf(text, sizeof text, "%ux%u", (unsigned)RECT_W, (unsigned)RECT_H);
    oled_text(TEXT_X, 54, text);
}


static void update_color(void)
{
    int16_t x;
    int16_t y;
    color_wheel_t next;

    /* Cada 50 ms: la inclinación de la palanca da el tono (ángulo) y la saturación (distancia al centro). */
    joystick_get_axes(&x, &y);
    color_wheel_from_xy(x, y, &next);

    /* La tira solo se reenvía cuando el color cambia; el brillo sigue el valor de led brightness. */
    if (!color_valid || (next.r != color.r) || (next.g != color.g) || (next.b != color.b)) {
        ws2812_set_all(next.r, next.g, next.b);
    }
    color = next;
    color_valid = true;
}


static void draw_color(void)
{
    char text[16];
    int16_t x;
    int16_t y;
    int32_t px;
    int32_t py;
    int32_t len2;
    const int32_t full = COLOR_WHEEL_RADIUS;

    /* Contorno de la esfera y una cruz en el centro (blanco). */
    draw_circle(WHEEL_CX, WHEEL_CY, WHEEL_R);
    oled_pixel(WHEEL_CX, WHEEL_CY, true);
    oled_pixel((int16_t)(WHEEL_CX - 2), WHEEL_CY, true);
    oled_pixel((int16_t)(WHEEL_CX + 2), WHEEL_CY, true);
    oled_pixel(WHEEL_CX, (int16_t)(WHEEL_CY - 2), true);
    oled_pixel(WHEEL_CX, (int16_t)(WHEEL_CY + 2), true);

    /* El punto se escala al radio del círculo; en las esquinas del joystick se lleva al borde. */
    joystick_get_axes(&x, &y);
    px = x;
    py = y;
    len2 = (px * px) + (py * py);
    if (len2 > (full * full)) {
        int32_t len = (int32_t)color_wheel_isqrt((uint32_t)len2);
        px = (px * full) / len;
        py = (py * full) / len;
    }
    px = (px * (WHEEL_R - 2)) / full;
    py = (py * (WHEEL_R - 2)) / full;
    oled_fill_rect((int16_t)(WHEEL_CX + px - 1), (int16_t)(WHEEL_CY - py - 1), 3, 3, true);

    (void)snprintf(text, sizeof text, "H:%u S:%u%%", (unsigned)color.hue, (unsigned)color.saturation);
    oled_text(COLOR_TEXT_X, 26, text);
    (void)snprintf(text, sizeof text, "R:%u G:%u", (unsigned)color.r, (unsigned)color.g);
    oled_text(COLOR_TEXT_X, 38, text);
    (void)snprintf(text, sizeof text, "B:%u", (unsigned)color.b);
    oled_text(COLOR_TEXT_X, 50, text);
}


static void draw_circle(int16_t cx, int16_t cy, int16_t r)
{
    /* Algoritmo del punto medio: se calcula un octante y se refleja en los otros siete. */
    int16_t x = r;
    int16_t y = 0;
    int16_t err = (int16_t)(1 - r);

    while (x >= y) {
        oled_pixel((int16_t)(cx + x), (int16_t)(cy + y), true);
        oled_pixel((int16_t)(cx + y), (int16_t)(cy + x), true);
        oled_pixel((int16_t)(cx - y), (int16_t)(cy + x), true);
        oled_pixel((int16_t)(cx - x), (int16_t)(cy + y), true);
        oled_pixel((int16_t)(cx - x), (int16_t)(cy - y), true);
        oled_pixel((int16_t)(cx - y), (int16_t)(cy - x), true);
        oled_pixel((int16_t)(cx + y), (int16_t)(cy - x), true);
        oled_pixel((int16_t)(cx + x), (int16_t)(cy - y), true);
        y++;
        if (err < 0) {
            err = (int16_t)(err + (2 * y) + 1);
        } else {
            x--;
            err = (int16_t)(err + (2 * (y - x)) + 1);
        }
    }
}
