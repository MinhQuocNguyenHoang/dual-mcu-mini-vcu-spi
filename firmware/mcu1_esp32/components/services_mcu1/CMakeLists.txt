# MCU1 Services Layer — NimBLE BLE GATT Peripheral (FW_MINI_VCU)
idf_component_register(
    SRCS
        "src/ble_gatt_svc.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        bt
        app_mcu1
        hal
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra)
