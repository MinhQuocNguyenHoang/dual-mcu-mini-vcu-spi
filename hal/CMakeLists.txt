cmake_minimum_required(VERSION 3.16)

add_library(hal_interfaces INTERFACE)

target_include_directories(hal_interfaces INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/common
    ${CMAKE_CURRENT_SOURCE_DIR}/mcu1
    ${CMAKE_CURRENT_SOURCE_DIR}/mcu2
)
