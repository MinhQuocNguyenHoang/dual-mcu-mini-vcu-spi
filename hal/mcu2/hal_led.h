#ifndef HAL_LED_H
#define HAL_LED_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bat/tat LED canh bao (PC13 onboard Active-Low va PB1 tuy chon Active-High) */
void hal_led_set(bool on);

#ifdef __cplusplus
}
#endif

#endif /* HAL_LED_H */
