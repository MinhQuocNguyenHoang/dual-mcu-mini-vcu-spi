#ifndef BLE_GATT_SVC_H
#define BLE_GATT_SVC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Ten quang ba BLE theo SPEC.md V1.1 (quét bằng Simplicity Connect / nRF Connect) */
#define BLE_DEVICE_NAME "MINI_VCU_BLE"

/* Kieu ham callback duoc goi khi dien thoai ghi chuoi lenh vao Command Characteristic */
typedef void (*ble_cmd_rx_cb_t)(const uint8_t *data, size_t len);

/*
 * Khoi tao NVS, NimBLE stack, dang ky Custom GATT Service (Command + Status)
 * va bat dau phat quang ba BLE voi ten MINI_VCU_BLE.
 */
bool ble_gatt_svc_init(ble_cmd_rx_cb_t on_cmd_rx_cb);

#ifdef __cplusplus
}
#endif

#endif /* BLE_GATT_SVC_H */
