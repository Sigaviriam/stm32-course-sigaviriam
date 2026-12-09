/* Esfera cromática: posición del joystick -> tono (ángulo) y saturación (radio) -> RGB con valor máximo. */
#include "color_wheel.h"

#define PI_F  3.14159265f

static float atan2_deg(float y, float x);


void color_wheel_from_xy(int16_t x, int16_t y, color_wheel_t *out)
{
    float radius = (float)color_wheel_isqrt((uint32_t)(((int32_t)x * x) + ((int32_t)y * y)));
    float sat = radius / (float)COLOR_WHEEL_RADIUS;
    float hue_deg;
    float sector;
    float frac;
    float low;
    float fall;
    float rise;
    float rf;
    float gf;
    float bf;
    uint8_t index;

    /* Una esquina del cuadrado del joystick queda fuera del círculo: allí el color ya es puro. */
    if (sat > 1.0f) {
        sat = 1.0f;
    }

    /* atan2_deg devuelve -180 a +180 grados; se pasa a 0 a 360. En el centro (0, 0) el tono no importa: el color es blanco. */
    hue_deg = (radius > 0.0f) ? atan2_deg((float)y, (float)x) : 0.0f;
    if (hue_deg < 0.0f) {
        hue_deg += 360.0f;
    }
    if (hue_deg >= 360.0f) {
        hue_deg -= 360.0f;
    }

    /* HSV con V = 1: seis sectores de 60 grados; en cada uno una componente vale 1, otra (1 - S) y la tercera sube o baja. */
    sector = hue_deg / 60.0f;
    index = (uint8_t)sector;
    frac = sector - (float)index;
    low = 1.0f - sat;
    fall = 1.0f - (sat * frac);
    rise = 1.0f - (sat * (1.0f - frac));

    switch (index) {
    case 0U:  rf = 1.0f; gf = rise; bf = low;  break;   /* Rojo -> amarillo. */
    case 1U:  rf = fall; gf = 1.0f; bf = low;  break;   /* Amarillo -> verde. */
    case 2U:  rf = low;  gf = 1.0f; bf = rise; break;   /* Verde -> cian. */
    case 3U:  rf = low;  gf = fall; bf = 1.0f; break;   /* Cian -> azul. */
    case 4U:  rf = rise; gf = low;  bf = 1.0f; break;   /* Azul -> magenta. */
    default:  rf = 1.0f; gf = low;  bf = fall; break;   /* Magenta -> rojo. */
    }

    out->hue        = (uint16_t)(hue_deg + 0.5f) % 360U;
    out->saturation = (uint8_t)((sat * 100.0f) + 0.5f);
    out->r          = (uint8_t)((rf * 255.0f) + 0.5f);
    out->g          = (uint8_t)((gf * 255.0f) + 0.5f);
    out->b          = (uint8_t)((bf * 255.0f) + 0.5f);
}


uint32_t color_wheel_isqrt(uint32_t value)
{
    uint32_t root = 0U;
    uint32_t bit = 1UL << 30;

    /* Método bit a bit: sin libm (la libm del toolchain no enlaza con hard float) y exacto para enteros. */
    while (bit > value) {
        bit >>= 2;
    }
    while (bit != 0U) {
        if (value >= (root + bit)) {
            value -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return root;
}


static float atan2_deg(float y, float x)
{
    float ax = (x < 0.0f) ? -x : x;
    float ay = (y < 0.0f) ? -y : y;
    float z;
    float angle;

    if ((ax == 0.0f) && (ay == 0.0f)) {
        return 0.0f;
    }

    /* atan(z) ~= (pi/4) z + 0.273 z (1 - z) para 0 <= z <= 1 (error menor de 0.25 grados); el resto sale por simetría. */
    if (ay <= ax) {
        z = ay / ax;
        angle = ((PI_F / 4.0f) * z) + (0.273f * z * (1.0f - z));
    } else {
        z = ax / ay;
        angle = (PI_F / 2.0f) - (((PI_F / 4.0f) * z) + (0.273f * z * (1.0f - z)));
    }
    if (x < 0.0f) {
        angle = PI_F - angle;
    }
    if (y < 0.0f) {
        angle = -angle;
    }
    return angle * (180.0f / PI_F);
}
