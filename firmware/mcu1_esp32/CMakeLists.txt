# Root ESP-IDF v5.x Project — MCU1 (ESP32-WROOM-32 BLE Advertiser + SPI Master)
cmake_minimum_required(VERSION 3.16)

# Register shared/ and hal/ as ESP-IDF components (relative to this project)
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/../../shared"
    "${CMAKE_CURRENT_LIST_DIR}/../../hal"
)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(fw_mini_vcu_mcu1)
