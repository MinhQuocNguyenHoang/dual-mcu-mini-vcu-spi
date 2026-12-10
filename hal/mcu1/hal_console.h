#ifndef HAL_CONSOLE_H
#define HAL_CONSOLE_H

#ifdef __cplusplus
extern "C"
{
#endif

    /* Print one formatted log line to PC serial console (USB-UART0, 115200 bps) */
    void hal_console_log(const char *line);

#ifdef __cplusplus
}
#endif

#endif /* HAL_CONSOLE_H */
