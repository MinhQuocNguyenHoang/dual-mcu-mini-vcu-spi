# Danh mục Flowchart từng hàm — Dev 1 (MCU1 ESP32)

Thư mục này chứa toàn bộ biểu đồ luồng (Activity Diagram / Flowchart kiểu IBM Rhapsody, vẽ bằng Mermaid) cho **từng hàm** trong tất cả các module thuộc quyền sở hữu của **Dev 1**:

| STT | File Flowchart | Module nguồn | Các hàm đã vẽ |
| :-: | :--- | :--- | :--- |
| 1 | [01_spi_proto_flowcharts.md](01_spi_proto_flowcharts.md) | `shared/src/spi_proto.c` | `crc16_update_byte`, `spi_proto_crc16`, `spi_proto_encode`, `spi_parser_init`, `spi_parser_reset`, `spi_parser_feed_byte`, `spi_cmd_str`, `spi_nack_err_str` |
| 2 | [02_ble_cmd_parser_flowcharts.md](02_ble_cmd_parser_flowcharts.md) | `shared/src/ble_cmd_parser.c` | `is_whitespace_char`, `to_upper_ascii`, `parse_spd_argument`, `ble_cmd_parse`, `ble_parse_status_str` |
| 3 | [03_master_session_flowcharts.md](03_master_session_flowcharts.md) | `shared/src/master_session.c` | `master_session_init`, `master_session_enqueue_ble_raw`, `start_write_transaction`, `start_next_request`, `handle_retry_or_fail`, `handle_valid_response`, `master_session_step` |
| 4 | [04_esp32_console_flowcharts.md](04_esp32_console_flowcharts.md) | `firmware/mcu1_esp32/main/esp32_console.c` | `esp32_console_init`, `hal_time_get_ms`, `hal_console_log` |
| 5 | [05_esp32_spi_hal_flowcharts.md](05_esp32_spi_hal_flowcharts.md) | `firmware/mcu1_esp32/main/esp32_spi_hal.c` | `esp32_spi_hal_init`, `slave_rdy_isr_handler`, `spi_post_transfer_cb`, `hal_spi_master_cs_low`, `cs_high`, `is_slave_rdy`, `start_write`, `start_read`, `poll_done`, `pop_rx_byte`, `reset_rx_buf` |
| 6 | [06_ble_gatt_svc_flowcharts.md](06_ble_gatt_svc_flowcharts.md) | `firmware/mcu1_esp32/main/ble_gatt_svc.c` | `ble_gatt_svc_init`, `ble_host_task`, `ble_on_sync`, `ble_start_advertising`, `ble_gap_event_cb`, `ble_gatt_cmd_access_cb`, `ble_gatt_stat_access_cb`, `hal_ble_notify_status` |
| 7 | [07_app_main_flowcharts.md](07_app_main_flowcharts.md) | `firmware/mcu1_esp32/main/app_main.c` | `app_main`, `on_ble_cmd_received`, `app_master_task_entry` |

> **Tài liệu tổng hợp kiến trúc & ôn vấn đáp:** Xem thêm [../dev1_esp32_design_and_defense_guide.md](../dev1_esp32_design_and_defense_guide.md).
