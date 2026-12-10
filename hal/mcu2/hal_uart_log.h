#ifndef HAL_UART_LOG_H
#define HAL_UART_LOG_H

#ifdef __cplusplus
extern "C" {
#endif

/* In 1 dong log tu STM32 ra USART1 TX (PA9, 115200 bps) de doi chieu song song voi ESP32 */
void hal_uart_log(const char *line);

#ifdef __cplusplus
}
#endif

#endif /* HAL_UART_LOG_H */
