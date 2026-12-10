#ifndef BLE_GATT_SVC_H
#define BLE_GATT_SVC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BLE_DEVICE_NAME "MINI_ENV_BLE"

/* Callback invoked when phone writes a UTF-8 command to Command characteristic */
typedef void (*ble_cmd_rx_cb_t)(const uint8_t *data, size_t len);

bool ble_gatt_svc_init(ble_cmd_rx_cb_t on_cmd_rx_cb);

#ifdef __cplusplus
}
#endif

#endif /* BLE_GATT_SVC_H */
