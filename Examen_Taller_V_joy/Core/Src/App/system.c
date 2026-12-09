
/* Reloj del sistema a 100 MHz desde HSI con PLL, LSE para MCO1/RTC y política de parada ante errores. */
#include "stm32f4xx_hal.h"
#include "system.h"

/* Indica si el LSE arrancó; se consulta desde el módulo MCO1 antes de aceptar LSE como fuente. */
static bool lse_ready = false;

void SystemClock_Config(void)
{
    RCC_OscInitTypeDef RCC_OscInitStruct = {0};
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

    /* A 100 MHz el regulador interno debe estar en escala 1 (máximo rendimiento) antes de subir el reloj. */
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

    /* HSI (16 MHz) alimenta el PLL: 16/M(8) = 2 MHz de entrada al VCO, x N(100) = 200 MHz, /P(2) = 100 MHz. */
    /* El RM0383 recomienda 2 MHz a la entrada del VCO para reducir el jitter del PLL. */
    RCC_OscInitStruct.OscillatorType      = RCC_OSCILLATORTYPE_HSI;
    RCC_OscInitStruct.HSIState            = RCC_HSI_ON;
    RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    RCC_OscInitStruct.PLL.PLLState        = RCC_PLL_ON;
    RCC_OscInitStruct.PLL.PLLSource       = RCC_PLLSOURCE_HSI;
    RCC_OscInitStruct.PLL.PLLM            = 8U;
    RCC_OscInitStruct.PLL.PLLN            = 100U;
    RCC_OscInitStruct.PLL.PLLP            = RCC_PLLP_DIV2;
    RCC_OscInitStruct.PLL.PLLQ            = 4U;   /* No se usa; 200/4 = 50 MHz, valor válido. */
    if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK) {
        Error_Handler();
    }

    /* SYSCLK = PLL (100 MHz); AHB /1 = 100 MHz; APB1 /2 = 50 MHz (máximo permitido); APB2 /1 = 100 MHz. */
    /* Con APB1 dividido, los timers de APB1 (TIM2..TIM5) reciben 2 x 50 = 100 MHz. */
    RCC_ClkInitStruct.ClockType      = RCC_CLOCKTYPE_SYSCLK |
                                       RCC_CLOCKTYPE_HCLK   |
                                       RCC_CLOCKTYPE_PCLK1  |
                                       RCC_CLOCKTYPE_PCLK2;
    RCC_ClkInitStruct.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    RCC_ClkInitStruct.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
    RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

    /* Entre 90 y 100 MHz con VDD de 2.7 a 3.6 V la Flash requiere 3 estados de espera (RM0383, Tabla 5). */
    if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_3) != HAL_OK) {
        Error_Handler();
    }

    /* El LSE se arranca aparte: si el cristal no está presente el sistema debe seguir funcionando sin él. */
    RCC_OscInitStruct = (RCC_OscInitTypeDef){0};
    RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_LSE;
    RCC_OscInitStruct.LSEState       = RCC_LSE_ON;
    RCC_OscInitStruct.PLL.PLLState   = RCC_PLL_NONE;
    lse_ready = (HAL_RCC_OscConfig(&RCC_OscInitStruct) == HAL_OK);
}


bool system_lse_ready(void)
{
    /* Resultado del arranque del LSE hecho en SystemClock_Config. */
    return lse_ready;
}


void Error_Handler(void)
{
    /* Un fallo de hardware no recuperable inhibe interrupciones para evitar continuar en estado inconsistente. */
    __disable_irq();
    while (1) {
        /* El bucle conserva el estado para inspección con depurador. */
    }
}
