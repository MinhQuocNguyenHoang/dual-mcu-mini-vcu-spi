# MCU1 Hardware-Independent Application Layer (ESP-IDF & Host-compatible)

if(ESP_PLATFORM)
    idf_component_register(
        SRCS
            "src/ble_cmd_parser.c"
            "src/master_session.c"
        INCLUDE_DIRS
            "include"
        REQUIRES
            shared
            hal
    )
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra)
else()
    add_library(app_mcu1 STATIC
        src/ble_cmd_parser.c
        src/master_session.c
    )
    target_include_directories(app_mcu1 PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_link_libraries(app_mcu1 PUBLIC shared_core hal_mcu1)
    target_compile_features(app_mcu1 PUBLIC c_std_11)
    target_compile_options(app_mcu1 PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
endif()
