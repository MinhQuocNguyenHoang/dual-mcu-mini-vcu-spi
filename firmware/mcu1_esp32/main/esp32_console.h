#ifndef ESP32_CONSOLE_H
#define ESP32_CONSOLE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Khoi tao cong PC Serial Console (USB-UART0, 115200 bps, tat buffer stdout) */
void esp32_console_init(void);

#ifdef __cplusplus
}
#endif

#endif /* ESP32_CONSOLE_H */
