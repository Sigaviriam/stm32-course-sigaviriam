/* Punto de entrada: establece servicios comunes y luego ejecuta la aplicación. */
#include "stm32f4xx_hal.h"
#include "system.h"
#include "heartbeat.h"
#include "app.h"

int main(void)
{
    /* Inicializa HAL y SysTick, usados por retardos, marcas de tiempo y controladores HAL. */
    HAL_Init();

    /* Selecciona HSI y configura los relojes del núcleo y de los buses periféricos. */
    SystemClock_Config();

    /* El LED de estado conmuta cada 250 ms hasta que una aplicación cambie el intervalo. */
    heartbeat_init(250U);

    /* Da a la aplicación la oportunidad de inicializar sus periféricos y estado local. */
    app_init();

    /* El firmware se mantiene activo y delega continuamente el trabajo en la aplicación. */
    while (1) {
        /* Atiende eventos pendientes sin abandonar el ciclo principal. */
        app_loop();
    }
}
