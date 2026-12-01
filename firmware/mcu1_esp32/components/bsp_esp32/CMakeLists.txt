# MCU1 BSP Layer — ESP-IDF SPI3 Master, GPIO5 CS, GPIO27 SLAVE_RDY, UART0, TWDT
idf_component_register(
    SRCS
        "src/bsp_esp32_spi.c"
        "src/bsp_esp32_gpio.c"
        "src/bsp_esp32_sys.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        driver
        esp_timer
        shared
        hal
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra)
