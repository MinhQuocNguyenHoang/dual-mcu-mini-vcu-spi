# HAL Interface Contracts (Header-Only Link-Time Seams — Frozen at Gate 3)

if(ESP_PLATFORM)
    idf_component_register(
        INCLUDE_DIRS
            "common"
            "mcu1"
    )
else()
    add_library(hal_common INTERFACE)
    target_include_directories(hal_common INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/common
    )

    add_library(hal_mcu1 INTERFACE)
    target_include_directories(hal_mcu1 INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/mcu1
    )
    target_link_libraries(hal_mcu1 INTERFACE hal_common)

    add_library(hal_mcu2 INTERFACE)
    target_include_directories(hal_mcu2 INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/mcu2
    )
    target_link_libraries(hal_mcu2 INTERFACE hal_common)
endif()
