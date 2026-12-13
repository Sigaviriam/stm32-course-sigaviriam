# Radiómetro UV / IR térmico — Nucleo-F411RE

Proyecto para Instrumentación Electrónica, Instrumentación Virtual y Electrónica Digital.
Sensor UV (ML8511 acondicionado con MCP6002), sensor IR térmico (MLX90614), clasificador
UV de 4 niveles en hardware (LM339 + 74HC14/08/32 con histéresis) y dos servos.

## Proyectos de prueba (cada uno se compila y carga por separado)

| Carpeta | Qué hace |
|---|---|
| `prueba_sensores` | Lee UV (PA0) e IR (MLX90614 en I2C1) y los imprime por serial |
| `prueba_servos` | Mueve los 3 servos (PA8, PA9, PA10) con comandos por serial |
| `prueba_clasificador` | Diagnóstico del clasificador: genera V_UV de prueba (PWM en PB7 + RC), barrido automático, mide la histéresis |
| `prueba_nivel_uv` | **Firmware más completo**: nivel UV por Y1/Y0 (EXTI), autoprueba contra el ADC, IR con radiación neta y detector de nubes, obturador y aguja (servos) |

Serial: USART2 por el ST-LINK (puerto COM en Windows, /dev/ttyACM0 en Linux), 115200 8N1.
Los comandos de cada firmware están documentados al inicio de su `Core/Src/main.c`.

## Pines usados (prueba_nivel_uv)

| Pin | Uso |
|---|---|
| PA0 (A0) | Nodo ADC de la etapa UV (después del filtro RC 14,7 kΩ + 1 µF) |
| PC12 | Y1 del clasificador (LM339 pin 1) |
| PC11 | Y0 del clasificador (74HC32 pin 3) |
| PB8 / PB9 (D15 / D14) | I2C1 SCL / SDA del MLX90614 |
| PA8 (D7) | Servo obturador |
| PA9 (D8) | Servo aguja indicadora |
| PA2 / PA3 | USART2 (VCP del ST-LINK) |
| PA5 / PH1 | LD2 y LED externo (parpadean cada 250 ms) |

## Compilar

Los proyectos usan CMake + Ninja y el paquete STM32Cube F4 (CMSIS). La ruta del paquete
viene por defecto para el equipo Linux; en otro equipo se indica al configurar:

```
cmake --preset Debug -DCMSIS_ROOT=C:/ruta/a/STM32Cube_FW_F4_V1.28.0
cmake --build build/Debug
```

o con la variable de entorno `CMSIS_ROOT`. Las carpetas `build/` no se guardan en git.

Para retomar el trabajo con Claude Code (estado, pendientes, reglas de seguridad): ver [CONTEXTO_PROYECTO.md](CONTEXTO_PROYECTO.md).
