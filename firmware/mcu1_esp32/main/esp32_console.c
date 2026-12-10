#include "esp32_console.h"

#include <stdio.h>

#include "esp_timer.h"
#include "hal_console.h"
#include "hal_time.h"

void esp32_console_init(void)
{
    /* Turn off stdout buffering so logs appear immediately on UART0 monitor */
    setvbuf(stdout, NULL, _IONBF, 0);
}

uint32_t hal_time_get_ms(void)
{
    int64_t us = esp_timer_get_time();
    if (us < 0) {
        return 0U;
    }
    return (uint32_t)((uint64_t)us / 1000ULL);
}

/* Task-context only; do not call from ISR */
void hal_console_log(const char *line)
{
    if (line != NULL) {
        printf("%s\n", line);
    }
}
