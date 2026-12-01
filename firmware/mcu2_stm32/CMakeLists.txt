# Single Unified Bare-Metal CMake Project — MCU2 (STM32F103C8T6 Cortex-M3, Register/CMSIS only)
cmake_minimum_required(VERSION 3.20)

# Configure with:
#   cmake -S firmware/mcu2_stm32 -B build/mcu2 -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake
project(fw_mini_vcu_mcu2 C ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# 1. Shared Core & HAL Interface Contracts
# ---------------------------------------------------------------------------
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../shared ${CMAKE_BINARY_DIR}/shared)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../hal    ${CMAKE_BINARY_DIR}/hal)

# ---------------------------------------------------------------------------
# 2. MCU2 Hardware-Independent Application Core (vcu_ctrl, slave_handler)
# ---------------------------------------------------------------------------
add_library(mcu2_app_core STATIC
    app/src/vcu_ctrl.c
    app/src/slave_handler.c
)
target_include_directories(mcu2_app_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/app/include
)
target_link_libraries(mcu2_app_core PUBLIC
    shared_core
    hal_mcu2
)
target_compile_options(mcu2_app_core PRIVATE
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion
    -ffunction-sections -fdata-sections -fstack-usage
)

# ---------------------------------------------------------------------------
# 3. MCU2 Bare-Metal BSP (Register-level / CMSIS only — NO STM32 HAL/LL)
# ---------------------------------------------------------------------------
add_library(mcu2_bsp STATIC
    bsp/src/bsp_stm32_clock.c
    bsp/src/bsp_stm32_spi1.c
    bsp/src/bsp_stm32_exti.c
    bsp/src/bsp_stm32_tim1_motor.c
    bsp/src/bsp_stm32_gpio_led.c
    bsp/src/bsp_stm32_safety.c
)
target_include_directories(mcu2_bsp PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/bsp/include
    ${CMAKE_CURRENT_SOURCE_DIR}/cmsis
)
target_compile_definitions(mcu2_bsp PUBLIC STM32F103xB)
target_link_libraries(mcu2_bsp PUBLIC
    shared_core
    hal_mcu2
)
target_compile_options(mcu2_bsp PRIVATE
    -Wall -Wextra -ffunction-sections -fdata-sections -fstack-usage
)

# ---------------------------------------------------------------------------
# 4. MCU2 Firmware Executable (main.c + startup/*.s + linker/*.ld)
# ---------------------------------------------------------------------------
# TODO (WP-10 / Dev 2): Place CMSIS headers in cmsis/, startup_stm32f103xb.s in startup/,
#                       and STM32F103C8Tx_FLASH.ld in linker/.
set(MCU2_STARTUP_FILE  "${CMAKE_CURRENT_SOURCE_DIR}/startup/startup_stm32f103xb.s")
set(MCU2_LINKER_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/linker/STM32F103C8Tx_FLASH.ld")

set(MCU2_TARGET_SOURCES main.c)
if(EXISTS "${MCU2_STARTUP_FILE}")
    list(APPEND MCU2_TARGET_SOURCES "${MCU2_STARTUP_FILE}")
endif()

add_executable(${PROJECT_NAME}.elf ${MCU2_TARGET_SOURCES})

target_link_libraries(${PROJECT_NAME}.elf PRIVATE
    mcu2_app_core
    mcu2_bsp
    shared_core
    hal_mcu2
)

target_compile_options(${PROJECT_NAME}.elf PRIVATE
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion
    -ffunction-sections -fdata-sections -fstack-usage
)

if(EXISTS "${MCU2_LINKER_SCRIPT}")
    target_link_options(${PROJECT_NAME}.elf PRIVATE
        -T${MCU2_LINKER_SCRIPT}
        -Wl,--gc-sections
        -Wl,-Map=${CMAKE_BINARY_DIR}/${PROJECT_NAME}.map
        --specs=nosys.specs
        --specs=nano.specs
    )
endif()
