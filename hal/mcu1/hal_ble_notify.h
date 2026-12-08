#ifndef HAL_BLE_NOTIFY_H
#define HAL_BLE_NOTIFY_H

#ifdef __cplusplus
extern "C" {
#endif

/* Gui chuoi trang thai ngan gon ve dien thoai qua BLE Status Characteristic (tuy chon) */
void hal_ble_notify_status(const char *text);

#ifdef __cplusplus
}
#endif

#endif /* HAL_BLE_NOTIFY_H */
