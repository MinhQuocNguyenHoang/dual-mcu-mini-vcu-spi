#ifndef BSP_OLED_LED_H
#define BSP_OLED_LED_H

#include "hal_led.h"
#include "hal_oled.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OLED_SSD1306_I2C_ADDR (0x3CU)

void bsp_oled_led_init(void);

#ifdef __cplusplus
}
#endif

#endif /* BSP_OLED_LED_H */
