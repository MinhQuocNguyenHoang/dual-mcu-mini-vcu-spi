cmake_minimum_required(VERSION 3.16)
project(act_bench_host_tests C CXX)

enable_testing()

find_package(CppUTest REQUIRED)

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../shared ${CMAKE_CURRENT_BINARY_DIR}/shared_core)

target_compile_options(shared_core PRIVATE -Wall -Wextra -Werror -Wshadow -Wconversion)

add_executable(host_test_runner
    test_main.cpp
    mocks/mock_hal_time.cpp
    mocks/mock_hal_spi_master.cpp
    mocks/mock_hal_console.cpp
    mocks/mock_hal_ble_notify.cpp
    mocks/mock_hal_spi_slave.cpp
    mocks/mock_hal_led.cpp
    mocks/mock_hal_motor.cpp
    mocks/mock_hal_adc.cpp
    mocks/mock_hal_safety.cpp
    unit/test_ring_buffer.cpp
    unit/test_spi_proto.cpp
    unit/test_ble_cmd_parser.cpp
    unit/test_vcu_ctrl.cpp
    unit/test_master_session.cpp
    unit/test_slave_handler.cpp
    integration/fake_spi_wire.cpp
    integration/test_master_slave_loopback.cpp
)

target_include_directories(host_test_runner PRIVATE
    mocks
    integration
)

target_compile_options(host_test_runner PRIVATE -std=c++17 -Wall -Wextra)

target_link_libraries(host_test_runner PRIVATE
    shared_core
    CppUTest::CppUTest
    CppUTest::CppUTestExt
)

add_test(NAME host_unit_and_integration COMMAND host_test_runner -v)
