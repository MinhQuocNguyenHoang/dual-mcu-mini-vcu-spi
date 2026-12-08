#include "esp32_console.h"

#include <stdio.h>

#include "esp_timer.h"
#include "hal_console.h"
#include "hal_time.h"

/*
 * Khoi tao Console tren USB-UART0.
 * ESP-IDF mac dinh da cau hinh UART0 o 115200 bps lam stdout/stdin.
 * Tat bo dem cua stdout giup tung dong log hien ra PC ngay lap tuc.
 */
void esp32_console_init(void)
{
    (void)setvbuf(stdout, NULL, _IONBF, 0);
}

/*
 * Cai dat ham HAL thoi gian chung (hal/common/hal_time.h).
 * esp_timer_get_time() tra ve microsecond tu luc khoi dong -> chia 1000 ra ms.
 */
uint32_t hal_time_get_ms(void)
{
    int64_t time_us = esp_timer_get_time();
    if (time_us < 0) {
        return 0U;
    }
    return (uint32_t)((uint64_t)time_us / 1000ULL);
}

/*
 * Cai dat ham HAL in log Console (hal/mcu1/hal_console.h).
 * LUU Y: Chi duoc goi tu ngu canh Task (app_master_task), CAM goi trong ISR!
 */
void hal_console_log(const char *line)
{
    if (line == NULL) {
        return;
    }

    printf("%s\n", line);
}
