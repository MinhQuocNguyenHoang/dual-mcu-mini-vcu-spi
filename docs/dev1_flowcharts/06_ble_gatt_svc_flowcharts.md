# Flowcharts (UML Activity / Rhapsody Style) — `ble_gatt_svc.c`

Module nguồn: `firmware/mcu1_esp32/main/ble_gatt_svc.c` | Header: `ble_gatt_svc.h`, `hal_ble_notify.h`

---

## 1. `ble_gatt_svc_init(on_cmd_rx_cb)`
```mermaid
flowchart TD
    S(["Start: ble_gatt_svc_init(on_cmd_rx_cb)"])
    A1["Luu s_cmd_rx_cb = on_cmd_rx_cb\ns_conn_handle = NONE, s_notify_enabled = false"]
    A2["err = nvs_flash_init()"]
    D1{"NVS full hoac doi version ?"}
    A3["nvs_flash_erase()\nerr = nvs_flash_init()"]
    D2{"err == ESP_OK ?"}
    EF(["Return false"])
    A4["nimble_port_init()"]
    D3{"nimble_port_init OK ?"}
    A5["Gan ble_hs_cfg.sync_cb = ble_on_sync\nble_hs_cfg.reset_cb = ble_on_reset"]
    A6["ble_svc_gap_init() + ble_svc_gatt_init()\nble_gatts_count_cfg(s_gatt_svcs)\nble_gatts_add_svcs(s_gatt_svcs)\nble_svc_gap_device_name_set('MINI_VCU_BLE')"]
    D4{"Dang ky GATT & Device Name OK ?"}
    A7["nimble_port_freertos_init(ble_host_task)\n(Khoi chay task nen NimBLE)"]
    ET(["Return true"])

    S --> A1 --> A2 --> D1
    D1 -- "Yes" --> A3 --> D2
    D1 -- "No" --> D2
    D2 -- "No" --> EF
    D2 -- "Yes" --> A4 --> D3
    D3 -- "No" --> EF
    D3 -- "Yes" --> A5 --> A6 --> D4
    D4 -- "No" --> EF
    D4 -- "Yes" --> A7 --> ET
```

---

## 2. `ble_host_task(param)`, `ble_on_sync()`, `ble_start_advertising()`
```mermaid
flowchart TD
    subgraph T1["ble_host_task & ble_on_sync"]
        S1(["ble_host_task"]) --> A1["nimble_port_run()"] --> A2["nimble_port_freertos_deinit()"]
        S2(["ble_on_sync"]) --> A3["ble_hs_util_ensure_addr(0)\nble_hs_id_infer_auto(0, &s_own_addr_type)"] --> C1["Goi ble_start_advertising()"]
    end

    subgraph T2["ble_start_advertising()"]
        S3(["Start: ble_start_advertising()"])
        A4["Set adv fields:\nflags = DISC_GEN | BREDR_UNSUP\nname = 'MINI_VCU_BLE' (complete)"]
        A5["ble_gap_adv_set_fields(&fields)"]
        D1{"set_fields == 0 ?"}
        A6["adv_params: CONN_MODE_UND, DISC_MODE_GEN\nrc = ble_gap_adv_start(..., ble_gap_event_cb)"]
        D2{"rc == 0 ?"}
        A7["In Console: [tick][BLE] ADV_START name=MINI_VCU_BLE"]
        E3(["End"])

        S3 --> A4 --> A5 --> D1
        D1 -- "No" --> E3
        D1 -- "Yes" --> A6 --> D2
        D2 -- "Yes" --> A7 --> E3
        D2 -- "No" --> E3
    end
```

---

## 3. `ble_gap_event_cb(event, arg)`
```mermaid
flowchart TD
    S(["Start: ble_gap_event_cb(event, arg)"])
    SW{"switch (event->type)"}

    D_CONN{"CONNECT:\nstatus == 0 ?"}
    A_CONN["s_conn_handle = event->connect.conn_handle\ns_notify_enabled = false\nIn Console: [tick][BLE] CONNECTED"]
    A_CFAIL["ble_start_advertising()"]

    A_DISC["DISCONNECT:\ns_conn_handle = NONE\ns_notify_enabled = false\nIn Console: [tick][BLE] DISCONNECTED -> Re-advertising\nble_start_advertising() (<= 1000 ms)"]

    A_ADVC["ADV_COMPLETE:\nble_start_advertising()"]

    D_SUB{"SUBSCRIBE:\nattr_handle == s_stat_val_handle ?"}
    A_SUB["s_notify_enabled = (cur_notify != 0)"]

    E(["Return 0"])

    S --> SW
    SW -- "CONNECT" --> D_CONN
    D_CONN -- "Yes" --> A_CONN --> E
    D_CONN -- "No" --> A_CFAIL --> E
    SW -- "DISCONNECT" --> A_DISC --> E
    SW -- "ADV_COMPLETE" --> A_ADVC --> E
    SW -- "SUBSCRIBE" --> D_SUB
    D_SUB -- "Yes" --> A_SUB --> E
    D_SUB -- "No" --> E
    SW -- "default" --> E
```

---

## 4. `ble_gatt_cmd_access_cb(...)` & `ble_gatt_stat_access_cb(...)`
```mermaid
flowchart TD
    subgraph CMD_CB["ble_gatt_cmd_access_cb (Command Characteristic Write)"]
        S1(["Start"])
        D1{"ctxt->op == WRITE_CHR ?"}
        E1_ERR(["Return BLE_ATT_ERR_UNLIKELY"])
        A1["rx_len = OS_MBUF_PKTLEN(ctxt->om)\ncopy_len = min(rx_len, 33)"]
        A2["os_mbuf_copydata(ctxt->om, 0, copy_len, rx_buf)"]
        A3["In Console: [tick][BLE] RX_CMD len=rx_len"]
        D2{"s_cmd_rx_cb != NULL ?"}
        A4["Goi s_cmd_rx_cb(rx_buf, copy_len)\n(Day vao StaticQueue cua app_main)"]
        E1_OK(["Return 0"])

        S1 --> D1
        D1 -- "No" --> E1_ERR
        D1 -- "Yes" --> A1 --> A2 --> A3 --> D2
        D2 -- "Yes" --> A4 --> E1_OK
        D2 -- "No" --> E1_OK
    end

    subgraph STAT_CB["ble_gatt_stat_access_cb (Status Characteristic Read)"]
        S2(["Start"])
        D3{"ctxt->op == READ_CHR ?"}
        A5["os_mbuf_append(ctxt->om, s_last_status_text, len)"]
        E2_OK(["Return 0 hoac INSUFFICIENT_RES"])
        E2_ERR(["Return BLE_ATT_ERR_UNLIKELY"])

        S2 --> D3
        D3 -- "Yes" --> A5 --> E2_OK
        D3 -- "No" --> E2_ERR
    end
```

---

## 5. `hal_ble_notify_status(text)`
```mermaid
flowchart TD
    S(["Start: hal_ble_notify_status(text)"])
    D1{"text == NULL ?"}
    E(["End"])
    A1["Luu ban sao vao s_last_status_text[64]"]
    D2{"s_conn_handle != NONE AND\ns_notify_enabled == true ?"}
    A2["om = ble_hs_mbuf_from_flat(s_last_status_text, len)"]
    D3{"om != NULL ?"}
    A3["ble_gatts_notify_custom(s_conn_handle, s_stat_val_handle, om)"]

    S --> D1
    D1 -- "Yes" --> E
    D1 -- "No" --> A1 --> D2
    D2 -- "No" --> E
    D2 -- "Yes" --> A2 --> D3
    D3 -- "Yes" --> A3 --> E
    D3 -- "No" --> E
```
