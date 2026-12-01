# ESP-IDF Main Component — MCU1 Entry Point
idf_component_register(
    SRCS
        "app_main.c"
    INCLUDE_DIRS
        "."
    REQUIRES
        app_mcu1
        services_mcu1
        bsp_esp32
        shared
        hal
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra)
