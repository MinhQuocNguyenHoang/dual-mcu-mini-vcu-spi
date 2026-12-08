# Flowcharts (UML Activity / Rhapsody Style) — `app_main.c`

Module nguồn: `firmware/mcu1_esp32/main/app_main.c`

---

## 1. `app_main()` (Trình tự khởi động hệ thống MCU1)
```mermaid
flowchart TD
    S(["Start: app_main()"])
    A1["1. esp32_console_init()\nIn banner Booting Mini-VCU MCU1"]
    A2["2. master_session_init(&s_master_ctx)"]
    D1{"master_session_init OK ?"}
    A3["3. Tao StaticQueue (depth 4)\nxQueueCreateStatic(...)"]
    D2{"s_ble_queue_handle != NULL ?"}
    A4["4. Tao StaticTask app_master_task\n(stack 4096 B, priority 6)"]
    D3{"s_master_task_handle != NULL ?"}
    A5["5. esp32_spi_hal_init(task, EVT_SPI_DONE, EVT_SLAVE_RDY)"]
    D4{"SPI HAL init OK ?"}
    A6["6. ble_gatt_svc_init(on_ble_cmd_received)\n(Khoi tao BLE sau cung de dam bao SPI & Task san sang)"]
    D5{"BLE init OK ?"}
    E_ERR(["In [ERROR] va Return"])
    E_OK(["End app_main() (FreeRTOS tiep tuc chay tasks)"])

    S --> A1 --> A2 --> D1
    D1 -- "No" --> E_ERR
    D1 -- "Yes" --> A3 --> D2
    D2 -- "No" --> E_ERR
    D2 -- "Yes" --> A4 --> D3
    D3 -- "No" --> E_ERR
    D3 -- "Yes" --> A5 --> D4
    D4 -- "No" --> E_ERR
    D4 -- "Yes" --> A6 --> D5
    D5 -- "No" --> E_ERR
    D5 -- "Yes" --> E_OK
```

---

## 2. `on_ble_cmd_received(data, len)` [Chạy trong `nimble_host_task`]
```mermaid
flowchart TD
    S(["Start: on_ble_cmd_received(data, len)"])
    D1{"s_ble_queue_handle == NULL OR\ns_master_task_handle == NULL ?"}
    E(["End"])
    A1["Xoa struct ble_raw_msg_t msg\nCat len <= sizeof(msg.data) (33 B)\nmemcpy(msg.data, data, len)"]
    A2["send_ok = xQueueSend(s_ble_queue_handle, &msg, 0)\n(Khong chan - timeout 0)"]
    D2{"send_ok == pdTRUE ?"}
    A3["xTaskNotify(s_master_task_handle, EVT_BIT_BLE_CMD, eSetBits)"]
    A4["In Console: [tick][WARN] BUSY (BLE IPC queue full)"]

    S --> D1
    D1 -- "Yes" --> E
    D1 -- "No" --> A1 --> A2 --> D2
    D2 -- "Yes" --> A3 --> E
    D2 -- "No" --> A4 --> E
```

---

## 3. `app_master_task_entry(param)` [FreeRTOS Task — Priority 6, Stack 4096 B]
```mermaid
flowchart TD
    S(["Start: app_master_task_entry(param)"])
    A1["esp_task_wdt_add(NULL) (Dang ky TWDT 5s)"]
    A2["In Console thong so khoi dong:\nFreeHeap & StackHighWaterMark"]
    L1["1. xTaskNotifyWait(..., timeout = 20 ms)\n(Cho BLE_CMD / SPI_DONE / SLAVE_RDY hoac dinh ky 20ms)"]
    D1{"Con lenh trong s_ble_queue ?\nxQueueReceive(..., 0) == pdTRUE"}
    A3["2. master_session_enqueue_ble_raw(&s_master_ctx, rx_msg.data, rx_msg.len)"]
    A4["3. prev_state = s_master_ctx.state\nmaster_session_step(&s_master_ctx)"]
    D2{"s_master_ctx.state != prev_state ?\n(Vua chuyen trang thai)"}
    A5["4. esp_task_wdt_reset() (Kick TWDT)"]

    S --> A1 --> A2 --> L1 --> D1
    D1 -- "Yes" --> A3 --> D1
    D1 -- "No" --> A4 --> D2
    D2 -- "Yes (xu ly noi tiep ngay)" --> A4
    D2 -- "No" --> A5 --> L1
```
