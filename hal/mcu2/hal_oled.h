#ifndef HAL_OLED_H
#define HAL_OLED_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Du lieu hien thi len man hinh OLED SSD1306 128x64 (addr 0x3C, chung I2C PB6/PB7) */
typedef struct {
    int16_t  temp_x10;       /* Nhiet do 0.1 C */
    uint16_t humi_x10;       /* Do am 0.1 %RH */
    uint8_t  thresh_c;       /* Nguong canh bao C */
    uint16_t sample_rate_ms; /* Chu ky lay mau ms */
    uint8_t  led_mode;       /* 0=OFF, 1=ON, 2=AUTO */
    bool     led_on;
    bool     alert;
    bool     sensor_ok;
    uint8_t  rx_ok_cnt;
    uint8_t  rx_err_cnt;
} hal_oled_view_t;

void hal_oled_show_splash(void);
void hal_oled_render_env(const hal_oled_view_t *view);

#ifdef __cplusplus
}
#endif

#endif /* HAL_OLED_H */
