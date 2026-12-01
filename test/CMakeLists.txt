# Single Unified Host PC Test Project — CppUTest + CppUMock + CTest (Owner: QA)
cmake_minimum_required(VERSION 3.20)

# Configure & run:
#   cmake -S test -B build/host
#   cmake --build build/host
#   ctest --test-dir build/host --output-on-failure
project(fw_mini_vcu_host_tests C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

enable_testing()

# ---------------------------------------------------------------------------
# 1. CppUTest + CppUMock Discovery
# ---------------------------------------------------------------------------
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cpputest/CMakeLists.txt")
    add_subdirectory(third_party/cpputest)
else()
    find_package(CppUTest QUIET)
    if(NOT CppUTest_FOUND)
        message(STATUS "CppUTest not yet installed or cloned into test/third_party/cpputest (TODO: WP-05)")
    endif()
endif()

# ---------------------------------------------------------------------------
# 2. Hardware-Independent Production Modules Built Natively for Host PC
# ---------------------------------------------------------------------------
set(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

add_subdirectory(${REPO_ROOT}/shared                                  ${CMAKE_BINARY_DIR}/shared)
add_subdirectory(${REPO_ROOT}/hal                                     ${CMAKE_BINARY_DIR}/hal)
add_subdirectory(${REPO_ROOT}/firmware/mcu1_esp32/components/app_mcu1 ${CMAKE_BINARY_DIR}/app_mcu1)

# MCU2 application core compiled directly for Host (single CMakeLists in mcu2_stm32/)
add_library(mcu2_app_core STATIC
    ${REPO_ROOT}/firmware/mcu2_stm32/app/src/vcu_ctrl.c
    ${REPO_ROOT}/firmware/mcu2_stm32/app/src/slave_handler.c
)
target_include_directories(mcu2_app_core PUBLIC
    ${REPO_ROOT}/firmware/mcu2_stm32/app/include
)
target_link_libraries(mcu2_app_core PUBLIC
    shared_core
    hal_mcu2
)
target_compile_options(mcu2_app_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)

# ---------------------------------------------------------------------------
# 3. HAL CppUMock Libraries (TODO: WP-05 / QA)
# ---------------------------------------------------------------------------
# Uncomment after QA creates test/mocks/mock_hal_*.cpp:
# add_library(hal_mocks_mcu1 STATIC
#     mocks/mock_hal_time.cpp
#     mocks/mock_hal_spi_master.cpp
#     mocks/mock_hal_console.cpp
#     mocks/mock_hal_ble_notify.cpp
# )
# target_link_libraries(hal_mocks_mcu1 PUBLIC hal_mcu1 CppUTest::CppUTestExt)
# target_compile_options(hal_mocks_mcu1 PRIVATE -Wall -Wextra)
#
# add_library(hal_mocks_mcu2 STATIC
#     mocks/mock_hal_time.cpp
#     mocks/mock_hal_spi_slave.cpp
#     mocks/mock_hal_motor.cpp
#     mocks/mock_hal_led.cpp
#     mocks/mock_hal_safety.cpp
# )
# target_link_libraries(hal_mocks_mcu2 PUBLIC hal_mcu2 CppUTest::CppUTestExt)
# target_compile_options(hal_mocks_mcu2 PRIVATE -Wall -Wextra)

# ---------------------------------------------------------------------------
# 4. Fake SPI Bus for Loopback Integration (TODO: WP-11 / QA)
# ---------------------------------------------------------------------------
add_library(fake_spi_bus_iface INTERFACE)
target_include_directories(fake_spi_bus_iface INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/fakes)

# Uncomment after QA creates test/fakes/fake_spi_bus.cpp:
# add_library(fake_spi_bus STATIC fakes/fake_spi_bus.cpp)
# target_link_libraries(fake_spi_bus PUBLIC fake_spi_bus_iface shared_core hal_mcu1 hal_mcu2)
# target_compile_options(fake_spi_bus PRIVATE -Wall -Wextra)

# ---------------------------------------------------------------------------
# 5. Level 1 — Unit Test Executables (TODO: WP-06, WP-11 / QA)
# ---------------------------------------------------------------------------
# Helper macro for registering CppUTest executables:
# function(add_vcu_test TEST_NAME TEST_SRC)
#     add_executable(${TEST_NAME} host/test_main.cpp ${TEST_SRC})
#     target_link_libraries(${TEST_NAME} PRIVATE ${ARGN} CppUTest::CppUTest CppUTest::CppUTestExt)
#     target_compile_options(${TEST_NAME} PRIVATE -Wall -Wextra)
#     add_test(NAME ${TEST_NAME} COMMAND ${TEST_NAME})
# endfunction()
#
# add_vcu_test(test_ring_buffer    host/unit/test_ring_buffer.cpp    shared_core)
# add_vcu_test(test_spi_proto      host/unit/test_spi_proto.cpp      shared_core)
# add_vcu_test(test_ble_cmd_parser host/unit/test_ble_cmd_parser.cpp app_mcu1)
# add_vcu_test(test_master_session host/unit/test_master_session.cpp app_mcu1 hal_mocks_mcu1)
# add_vcu_test(test_vcu_ctrl       host/unit/test_vcu_ctrl.cpp       mcu2_app_core hal_mocks_mcu2)
# add_vcu_test(test_slave_handler  host/unit/test_slave_handler.cpp  mcu2_app_core hal_mocks_mcu2)

# ---------------------------------------------------------------------------
# 6. Level 2 — Loopback Integration Test Executable (TODO: WP-11 / QA)
# ---------------------------------------------------------------------------
# add_vcu_test(test_master_slave_loopback
#     host/integration/test_master_slave_loopback.cpp
#     app_mcu1 mcu2_app_core shared_core fake_spi_bus
#     mocks/mock_hal_time.cpp mocks/mock_hal_console.cpp mocks/mock_hal_ble_notify.cpp
#     mocks/mock_hal_motor.cpp mocks/mock_hal_led.cpp mocks/mock_hal_safety.cpp
# )
