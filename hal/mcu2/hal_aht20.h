#ifndef HAL_AHT20_H
#define HAL_AHT20_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Ket qua doc cam bien AHT20 (so nguyen x10, khong dung float) */
typedef struct {
    int16_t  temp_x10; /* Nhiet do don vi 0.1 C (VD: 285 = 28.5 C) */
    uint16_t humi_x10; /* Do am don vi 0.1 %RH (VD: 654 = 65.4 %) */
    bool     valid;    /* true neu doc thanh cong */
} hal_aht20_sample_t;

/* Khoi tao cam bien AHT20 tren bus I2C dung chung (addr 0x38) */
bool hal_aht20_init(void);

/* Gui lenh kich do (0xAC 0x33 0x00) khong chan; cho >= 80 ms roi goi read_result */
bool hal_aht20_trigger(void);

/* Doc 6 byte ket qua sau khi do xong va quy doi sang so nguyen x10 */
bool hal_aht20_read_result(hal_aht20_sample_t *out_sample);

#ifdef __cplusplus
}
#endif

#endif /* HAL_AHT20_H */
