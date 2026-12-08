#ifndef ESP32_SPI_HAL_H
#define ESP32_SPI_HAL_H

#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef __cplusplus
extern "C" {
#endif

/* So do chan SPI Master (VSPI) va chan bat tay SLAVE_RDY theo SPEC.md V1.1 */
#define ESP32_SPI_PIN_SCK       (18)
#define ESP32_SPI_PIN_MOSI      (23)
#define ESP32_SPI_PIN_MISO      (19)
#define ESP32_SPI_PIN_CS        (5)
#define ESP32_PIN_SLAVE_RDY     (27)

/* Toc do SCK mac dinh 250 kHz (cho phep cau hinh trong 100 kHz .. 1 MHz) */
#define ESP32_SPI_CLOCK_HZ      (250000)

/* Thoi gian tre chuan bi tu canh xuong CS toi xung SCK dau tien (>= 50 us) */
#define ESP32_SPI_CS_SETUP_US   (60U)

/* Dung luong TX/RX Circular Buffer (luy thua cua 2, toi thieu 128 bytes) */
#define ESP32_SPI_RB_CAPACITY   (128U)

/*
 * Khoi tao VSPI Master (Mode 0, 250 kHz), chan CS dieu khien tay (GPIO5),
 * chan SLAVE_RDY Input Pull-Down + ngat ngoai canh len (GPIO27),
 * va 2 Circular Buffer tinh TX/RX.
 */
bool esp32_spi_hal_init(TaskHandle_t master_task,
                        uint32_t evt_spi_done_bit,
                        uint32_t evt_slave_rdy_bit);

#ifdef __cplusplus
}
#endif

#endif /* ESP32_SPI_HAL_H */
