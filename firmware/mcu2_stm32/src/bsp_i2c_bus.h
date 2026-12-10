#ifndef BSP_I2C_BUS_H
#define BSP_I2C_BUS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Shared Software I2C Open-Drain on PB6 (SCL) & PB7 (SDA) for AHT20 (0x38) + OLED (0x3C) */
void bsp_i2c_init(void);
bool bsp_i2c_write(uint8_t addr7, const uint8_t *data, size_t len);
bool bsp_i2c_read(uint8_t addr7, uint8_t *out_data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* BSP_I2C_BUS_H */
