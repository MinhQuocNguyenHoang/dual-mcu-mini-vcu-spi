idf_component_register(
    SRCS
        "app_main.c"
        "ble_gatt_svc.c"
        "esp32_spi_hal.c"
        "esp32_console.c"
        "../../../shared/src/ring_buffer.c"
        "../../../shared/src/spi_proto.c"
        "../../../shared/src/ble_cmd_parser.c"
        "../../../shared/src/master_session.c"
    INCLUDE_DIRS
        "."
        "../../../shared/include"
        "../../../hal/common"
        "../../../hal/mcu1"
    REQUIRES
        bt
        nvs_flash
        driver
        esp_timer
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra)
