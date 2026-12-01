# Shared Hardware-Independent Core (MCU1 ESP-IDF, MCU2 STM32, Host CppUTest)

if(ESP_PLATFORM)
    idf_component_register(
        SRCS
            "src/ring_buffer.c"
            "src/spi_proto.c"
        INCLUDE_DIRS
            "include"
    )
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra)
else()
    add_library(shared_core STATIC
        src/ring_buffer.c
        src/spi_proto.c
    )
    target_include_directories(shared_core PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_compile_features(shared_core PUBLIC c_std_11)
    target_compile_options(shared_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
endif()
