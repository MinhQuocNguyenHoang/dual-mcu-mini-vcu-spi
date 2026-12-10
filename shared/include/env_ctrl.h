#ifndef ENV_CTRL_H
#define ENV_CTRL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Gioi han nguong canh bao nhiet do va chu ky lay mau AHT20 */
#define ENV_THRESH_MIN_C          (10U)
#define ENV_THRESH_MAX_C          (80U)
#define ENV_THRESH_DEFAULT_C      (30U)
#define ENV_THRESH_STEP_C         (2)

#define ENV_RATE_MIN_MS           (500U)
#define ENV_RATE_MAX_MS           (10000U)
#define ENV_RATE_DEFAULT_MS       (1000U)

typedef enum {
    ENV_LED_MODE_OFF  = 0U,
    ENV_LED_MODE_ON   = 1U,
    ENV_LED_MODE_AUTO = 2U
} env_led_mode_t;

typedef struct {
    int16_t        temp_x10;
    uint16_t       humi_x10;
    uint8_t        thresh_c;
    uint16_t       sample_rate_ms;
    env_led_mode_t led_mode;
    bool           led_on;
    bool           alert;
    bool           sensor_ok;
    uint8_t        rx_ok_cnt;
    uint8_t        rx_err_cnt;
    bool           aht_measuring;
    bool           oled_dirty;
    uint32_t       last_sample_ms;
    uint32_t       aht_trigger_ms;
    uint32_t       last_oled_ms;
} env_ctrl_t;

void    env_ctrl_init(env_ctrl_t *ctx);
void    env_ctrl_tick(env_ctrl_t *ctx, uint32_t now_ms);
bool    env_ctrl_set_thresh(env_ctrl_t *ctx, uint8_t thresh_c);
void    env_ctrl_step_thresh(env_ctrl_t *ctx, int8_t delta_c);
bool    env_ctrl_set_led_mode(env_ctrl_t *ctx, env_led_mode_t mode);
bool    env_ctrl_set_rate(env_ctrl_t *ctx, uint16_t rate_ms);
uint8_t env_ctrl_pack_flags(const env_ctrl_t *ctx);

#ifdef __cplusplus
}
#endif

#endif /* ENV_CTRL_H */
