#ifndef HAL_CONSOLE_H
#define HAL_CONSOLE_H

#ifdef __cplusplus
extern "C" {
#endif

/* In 1 dong log co cau truc ra PC Serial Console (USB-UART0, 115200 bps) */
void hal_console_log(const char *line);

#ifdef __cplusplus
}
#endif

#endif /* HAL_CONSOLE_H */
