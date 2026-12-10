#ifndef HAL_TIME_H
#define HAL_TIME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Returns monotonic system uptime in milliseconds */
uint32_t hal_time_get_ms(void);

#ifdef __cplusplus
}
#endif

#endif /* HAL_TIME_H */
