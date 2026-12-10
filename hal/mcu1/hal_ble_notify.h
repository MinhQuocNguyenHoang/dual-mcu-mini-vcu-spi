#ifndef HAL_BLE_NOTIFY_H
#define HAL_BLE_NOTIFY_H

#ifdef __cplusplus
extern "C"
{
#endif

    /* Send short status string back to phone via BLE Status characteristic */
    void hal_ble_notify_status(const char *text);

#ifdef __cplusplus
}
#endif

#endif /* HAL_BLE_NOTIFY_H */
