#ifndef HAL_LAUNDRY_IO_H
#define HAL_LAUNDRY_IO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HAL_LAUNDRY_MACHINE_COUNT (3U)

/* Set RGB LED output for machine index 0..2 (true = color channel ON) */
void hal_laundry_set_rgb(uint8_t machine_idx, bool r, bool g, bool b);

/* Read physical button level for machine index 0..2 (true = pressed / active low) */
bool hal_laundry_read_button(uint8_t machine_idx);

/* Optional heartbeat LED on Blue Pill PC13 */
void hal_laundry_set_heartbeat(bool on);

#ifdef __cplusplus
}
#endif

#endif /* HAL_LAUNDRY_IO_H */
