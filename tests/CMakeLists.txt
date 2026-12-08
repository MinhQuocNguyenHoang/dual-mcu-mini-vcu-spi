cmake_minimum_required(VERSION 3.16)
project(mini_vcu_host_tests C CXX)

enable_testing()

find_package(CppUTest REQUIRED)

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../shared ${CMAKE_CURRENT_BINARY_DIR}/shared_core)

target_compile_options(shared_core PRIVATE -Wall -Wextra -Werror -Wshadow -Wconversion)

# 1. Level 1 — Unit Test Runner (links all 7 HAL mocks)
add_executable(unit_test_runner
    test_main.cpp
    mocks/mock_hal_time.cpp
    mocks/mock_hal_spi_master.cpp
    mocks/mock_hal_console.cpp
    mocks/mock_hal_ble_notify.cpp
    mocks/mock_hal_spi_slave.cpp
    mocks/mock_hal_motor.cpp
    mocks/mock_hal_oled.cpp
    unit/test_ring_buffer.cpp
    unit/test_spi_proto.cpp
    unit/test_ble_cmd_parser.cpp
    unit/test_vcu_ctrl.cpp
    unit/test_master_session.cpp
    unit/test_slave_handler.cpp
)

target_include_directories(unit_test_runner PRIVATE
    mocks
)

target_compile_options(unit_test_runner PRIVATE -std=c++17 -Wall -Wextra)

target_link_libraries(unit_test_runner PRIVATE
    shared_core
    CppUTest::CppUTest
    CppUTest::CppUTestExt
)

add_test(NAME unit_tests COMMAND unit_test_runner -v)

# 2. Level 2 — Integration & Fault-Injection Runner (links fake_spi_wire instead of SPI mocks)
add_executable(integration_test_runner
    test_main.cpp
    mocks/mock_hal_time.cpp
    mocks/mock_hal_console.cpp
    mocks/mock_hal_ble_notify.cpp
    mocks/mock_hal_motor.cpp
    mocks/mock_hal_oled.cpp
    integration/fake_spi_wire.cpp
    integration/test_master_slave_loopback.cpp
)

target_include_directories(integration_test_runner PRIVATE
    mocks
    integration
)

target_compile_options(integration_test_runner PRIVATE -std=c++17 -Wall -Wextra)

target_link_libraries(integration_test_runner PRIVATE
    shared_core
    CppUTest::CppUTest
    CppUTest::CppUTestExt
)

add_test(NAME integration_tests COMMAND integration_test_runner -v)
