cmake_minimum_required(VERSION 3.16)

add_library(shared_core STATIC
    src/ring_buffer.c
    src/spi_proto.c
    src/ble_cmd_parser.c
    src/master_session.c
    src/slave_handler.c
    src/laundry_ctrl.c
)

target_include_directories(shared_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../hal/common
    ${CMAKE_CURRENT_SOURCE_DIR}/../hal/mcu1
    ${CMAKE_CURRENT_SOURCE_DIR}/../hal/mcu2
)

target_compile_options(shared_core PRIVATE
    -std=c99
    -Wall
    -Wextra
)
