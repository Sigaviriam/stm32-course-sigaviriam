# Set the minimum version of CMake that can be used
cmake_minimum_required(VERSION 3.20)

# Path to the STM32Cube firmware package (adjust the version if it changes)
set(CMSIS_ROOT "/home/simon/Escritorio/STM32Cube/Repository/stm32cube_fw_f4_v1283/STM32Cube_FW_F4_V1.28.0")

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)
set(CMAKE_C_COMPILER_FORCED TRUE)
set(CMAKE_CXX_COMPILER_FORCED TRUE)

# Set target definition variables required by the toolchain file
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/target.cmake)

# Set the toolchain file for cross-compilation
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/gcc-arm-none-eabi.cmake)

# Project definition
project(Examen_Taller_V)

# Enable CMake support for ASM and C/CPP languages
enable_language(C ASM)

set(PROJECT_NAME Examen_Taller_V)

# Create an executable object type
add_executable(${PROJECT_NAME})

# Include additional CMake files for flags, components, and files
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/flags.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/components.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/files.cmake)

target_sources(${PROJECT_NAME} PRIVATE
    # Project files (main.c, startup, syscall.c and sysmem.c are already
    # listed by the extension in cmake/files.cmake — do not repeat them)
    ${CMAKE_SOURCE_DIR}/Core/Src/stm32f4xx_it.c
    ${CMAKE_SOURCE_DIR}/Core/Src/system_stm32f4xx.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/system.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/heartbeat.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/app.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/mco.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/cmd_parser.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/commands.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/uart_cli.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/i2c_bus.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/ds1307.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/adc_stats.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/adc_acq.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/ws2812_encode.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/ws2812.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/font5x7.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/oled.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/joystick_math.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/joystick.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/color_wheel.c
    ${CMAKE_SOURCE_DIR}/Core/Src/App/ui.c

    # HAL drivers — one line per file copied in Step 4
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal.c
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_rcc.c
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_gpio.c
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_tim.c
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_tim_ex.c
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_dma.c
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_cortex.c
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_flash.c
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_pwr.c
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_uart.c
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_i2c.c
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_i2c_ex.c
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_adc.c
    ${CMAKE_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_adc_ex.c
)

target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMSIS_ROOT}/Drivers/CMSIS/Core/Include
    ${CMSIS_ROOT}/Drivers/CMSIS/Device/ST/STM32F4xx/Include
    ${CMAKE_SOURCE_DIR}/Core/Inc                             # stm32f4xx_hal_conf.h
    ${CMSIS_ROOT}/Drivers/STM32F4xx_HAL_Driver/Inc           # HAL headers
    Core/Inc
    Core/Src/App
)

# Compiler options
target_compile_options(${PROJECT_NAME} PRIVATE
  # User defined compiler options
)

target_compile_definitions(${PROJECT_NAME} PRIVATE
  STM32F411xE
)

# Linker options
target_link_options(${PROJECT_NAME} PRIVATE
  # User defined linker options
)

# Add additional linker search directories
target_link_directories(${PROJECT_NAME} PRIVATE
  # Add additional linker search directories here
)

# Add additional linker libraries
target_link_libraries(${PROJECT_NAME} PRIVATE
  # Add additional linker libraries here
)
