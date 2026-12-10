# Hướng Dẫn & Phạm Vi Công Việc — Dev 1 (MCU1: ESP32-WROOM-32)

**Dự án:** Dual-MCU Smart Environmental Node — BLE-to-SPI Sensor Telemetry & Alert System (V2.0)  
**Vai trò:** Phụ trách toàn bộ phía **MCU1 (ESP32-WROOM-32, ESP-IDF v5.x)** và **lõi giao thức Custom SPI dùng chung cho cả 2 MCU**.

---

## 1. Phạm vi file sở hữu

| Nhóm | Đường dẫn file | Vai trò |
| :--- | :--- | :--- |
| **Shared Core (dùng chung 2 MCU)** | `shared/include/spi_proto.h`, `shared/src/spi_proto.c` | Định nghĩa khung nhị phân SPI V2.0, `CRC-16/CCITT-FALSE`, Encoder, FSM Decoder |
| **Shared Core (MCU1)** | `shared/include/ble_cmd_parser.h`, `shared/src/ble_cmd_parser.c` | Phân tích chuỗi UTF-8 từ BLE thành 7 lệnh nghiệp vụ & 6 lệnh `TEST` |
| **Shared Core (MCU1)** | `shared/include/master_session.h`, `shared/src/master_session.c` | Hàng đợi tĩnh 4 lệnh, FSM 2 pha Write/Read, Retry có chọn lọc, Fault Injection, định dạng log Console |
| **HAL Interfaces** | `hal/common/hal_time.h`, `hal/mcu1/hal_spi_master.h`, `hal/mcu1/hal_console.h`, `hal/mcu1/hal_ble_notify.h` | 4 hợp đồng trừu tượng phần cứng cho MCU1 |
| **ESP32 Firmware** | `firmware/mcu1_esp32/main/app_main.c` | Khởi động hệ thống, `StaticTask`, `StaticQueue`, FreeRTOS Task Notification, TWDT 5s |
| **ESP32 Firmware** | `firmware/mcu1_esp32/main/ble_gatt_svc.h/.c` | NimBLE Peripheral `MINI_ENV_BLE`, Custom GATT Service (Command + Status), spinlock bảo vệ biến chia sẻ |
| **ESP32 Firmware** | `firmware/mcu1_esp32/main/esp32_spi_hal.h/.c` | VSPI Master Mode 0 (`250 kHz`), `CS` thủ công (`GPIO5`, trễ `60 us`), EXTI `SLAVE_RDY` (`GPIO27`), TX/RX Circular Buffer + DMA |
| **ESP32 Firmware** | `firmware/mcu1_esp32/main/esp32_console.h/.c` | PC Serial Console 1 (`USB-UART0`, `115200 bps`, tắt buffer `stdout`) và `hal_time_get_ms()` |

---

## 2. Chi tiết công việc: Làm gì & Làm như thế nào?

### 2.1. Xây dựng lõi Custom Binary SPI Protocol (`spi_proto`)
- **Cấu trúc khung thống nhất:** `[SOF=0xA5] [VER_TYPE] [SEQ] [CMD] [LEN] [PAYLOAD...] [CRC16_HI] [CRC16_LO]`.
- **Kiểm tra lỗi bằng `CRC-16/CCITT-FALSE`:** Đa thức `0x1021`, giá trị khởi tạo `0xFFFF`, kiểm chứng bằng chuỗi chuẩn `"123456789" -> 0x29B1`, tính bằng vòng lặp bitwise để tiết kiệm Flash cho STM32.
- **FSM giải mã từng byte (`spi_parser_feed_byte`):** Bỏ qua byte rác/rảnh (`0x00`, `0xFF`) cho tới khi gặp `0xA5`, chặn sớm `VER != 0x01` hoặc `LEN > 32`, đối chiếu CRC Big-Endian ở 2 byte cuối rồi tự reset về `WAIT_SOF`.
- **Quy ước 7 mã lệnh V2.0:** `0x01 PING`, `0x02 READ_SENSOR`, `0x03 SET_THRESH`, `0x04 STEP_THRESH`, `0x05 SET_LED`, `0x06 SET_RATE`, `0x07 GET_STAT` (mọi `ACK`/`NACK` có payload `<= 9 bytes` để tổng khung `<= 16 bytes`).

### 2.2. Xây dựng bộ phân tích lệnh BLE (`ble_cmd_parser`)
- **Xử lý an toàn buffer nhị phân:** Nhận `(const uint8_t *data, size_t len)` từ NimBLE `os_mbuf` (không giả định có ký tự `'\0'`), chép sang mảng cục bộ tối đa `32 bytes`, cắt khoảng trắng/`\r\n` 2 đầu và chuyển in hoa.
- **7 lệnh nghiệp vụ:**
  - `PING`, `READ`, `STAT`
  - `TH <10..80>`, `TH +`, `TH -` (bước `±2 C`)
  - `LED <AUTO|ON|OFF>`
  - `RATE <500..10000>` (ms, tự làm tròn bội số `100 ms`, đóng gói Big-Endian 2 byte)
- **6 lệnh kiểm thử giao thức (`TEST ...`):** `TEST CRC`, `TEST IDEMP`, `TEST NOISE`, `TEST VER`, `TEST CMD`, `TEST BURST [1..50]`.

### 2.3. Điều phối phiên giao dịch SPI Master & Fault Injection (`master_session`)
- **Hàng đợi lệnh tĩnh 4 phần tử:** Đầy hàng đợi thì không drop dữ liệu cũ, trả `MASTER_ERR_QUEUE_FULL` và in `[WARN] BUSY`.
- **FSM 2 pha (Write → Wait `SLAVE_RDY` → Read 16B):**
  - **Retry có chọn lọc (tối đa 2 lần, giữ nguyên `SEQ`):** Chỉ retry khi gặp Timeout (`300 ms`), lỗi `BAD_SOF`/`BAD_FRAME`, hoặc nhận `NACK(ERR_CRC)` / `NACK(ERR_BUSY)`. Không retry các lỗi logic cố định (`ERR_UNSUPPORTED_VER`, `ERR_UNKNOWN_CMD`, `ERR_INVALID_LEN`, `ERR_OUT_OF_RANGE`).
- **Tích hợp 6 kịch bản tiêm lỗi trực tiếp trên ESP32:**
  - `TEST CRC`: lật 1 bit CRC ở lần gửi 0, khôi phục CRC đúng ở lần Retry 1 với cùng `SEQ`.
  - `TEST IDEMP`: gửi `TH +` xong, tự gửi trùng lại đúng khung `SEQ` cũ lần 2 để xác minh STM32 trả ACK cache không cộng dồn.
  - `TEST NOISE`: chèn `4 byte` rác `{0x00, 0xFF, 0x12, 0x34}` trước khung `PING` hợp lệ.
  - `TEST VER` / `TEST CMD`: gửi sai `VER=0x02` / mã lệnh lạ `CMD=0x7F`.
  - `TEST BURST [N]`: bắn liên tiếp `N` khung `PING`, đo `OK/FAIL` và `RTT min/avg/max`.
- **Format số thập phân không dùng `float`:** Quy đổi `temp_x10`, `humi_x10` (số nguyên Big-Endian) thành chuỗi dạng `28.5C`, `65.4%`.

### 2.4. Driver phần cứng ESP32 (`ble_gatt_svc`, `esp32_spi_hal`, `esp32_console`, `app_main`)
- **NimBLE GATT Server:** Quảng bá tên `MINI_ENV_BLE`, 1 Service (`12340001-...`) chứa 2 Characteristic: Command (`Write/Write No Rsp`) và Status (`Read/Notify`); tự quảng bá lại ngay khi ngắt kết nối; bảo vệ biến chia sẻ bằng `portMUX_TYPE` spinlock.
- **VSPI Master Non-blocking:** Dùng `spi_device_queue_trans()` + `post_cb` ISR + `spi_device_get_trans_result()` kết hợp 2 Circular Buffer tĩnh (`128 B` mỗi chiều, dùng `ring_buffer` của Dev 2) và 2 mảng `DMA_ATTR`. Điều khiển tay `CS = GPIO5` giữ trễ `60 us` trước xung `SCK`; nhận ngắt cạnh lên `SLAVE_RDY = GPIO27` (Pull-Down).
- **Kiến trúc Single-Owner Task:** Chỉ `app_master_task` (cấp phát tĩnh, stack `4096 B`, priority `6`, đăng ký TWDT `5s`) được gọi `master_session` và SPI Driver; NimBLE đẩy lệnh qua `StaticQueue` + `xTaskNotify()` để tránh dùng mutex trên SPI.

---

## 3. Lưu đồ thiết kế (Mermaid Flowcharts)

### 3.1. Luồng xử lý từ BLE → FreeRTOS → SPI Master → Console

```mermaid
flowchart TD
    A["Phone writes BLE Command\n(Simplicity Connect)"] --> B["ble_gatt_cmd_access_cb\n(nimble_host_task)"]
    B --> C["on_ble_cmd_received\nxQueueSend StaticQueue + xTaskNotify"]
    C --> D["app_master_task wakes up\n(or 20ms timeout tick)"]
    D --> E["master_session_enqueue_ble_raw\nble_cmd_parse(data, len)"]
    E -->|"Parse Error"| F["Log [ERROR] BLE_PARSE\n+ BLE Notify error"]
    E -->|"Queue Full"| G["Log [WARN] BUSY\n+ BLE Notify BUSY"]
    E -->|"OK"| H["Push to cmd_queue[4]"]
    H --> I["master_session_step()\n2-Phase SPI FSM"]
    I --> J["esp32_spi_hal\nTX/RX RingBuffer + DMA + VSPI"]
    J -->|"ISR post_cb / EXTI SLAVE_RDY"| D
    I -->|"ACK / NACK / Error"| K["hal_console_log (USB-UART0)\n+ hal_ble_notify_status"]
```

### 3.2. Máy trạng thái SPI Master (`master_session_step`) & Retry có chọn lọc

```mermaid
flowchart TD
    IDLE["MASTER_ST_IDLE"] -->|"q_count > 0"| START["Pop cmd, assign SEQ++\nbuild_tx_frame() (apply TEST if any)\nCS=LOW (60us) + start_write()"]
    START -->|"HAL_SPI_OK"| WTX["MASTER_ST_WAIT_TX_DONE"]
    START -->|"SPI Start Fail"| RETRY["handle_retry_or_fail()"]

    WTX -->|"poll_done == true"| WTX_OK["CS=HIGH\nphase_start = now"] --> WRDY["MASTER_ST_WAIT_SLAVE_RDY"]
    WTX -->|"elapsed >= 50ms"| WTX_TO["CS=HIGH\nTX_TIMEOUT"] --> RETRY

    WRDY -->|"SLAVE_RDY == HIGH"| SRD["reset_rx_buf()\nCS=LOW (60us) + start_read(16B)"] --> WRX["MASTER_ST_WAIT_RX_DONE"]
    WRDY -->|"elapsed >= 300ms"| WRDY_TO["TIMEOUT"] --> RETRY

    WRX -->|"elapsed >= 50ms"| WRX_TO["CS=HIGH\nRX_TIMEOUT"] --> RETRY
    WRX -->|"poll_done == true"| CHK["CS=HIGH\nCheck RX[0]==0xA5 + CRC16 + SEQ"]
    CHK -->|"Bad SOF / CRC / SEQ"| RETRY
    CHK -->|"Valid NACK (CRC or BUSY)"| RETRY
    CHK -->|"Valid NACK (VER/CMD/LEN/RANGE)"| LOGERR["Log [ERROR] NACK\n(No retry)"] --> IDLE
    CHK -->|"Valid ACK"| DONE["Log [RESULT]/[STAT] + BLE Notify\n(Next pass if TEST_IDEMP / TEST_BURST)"] --> IDLE

    RETRY -->|"retry_count < 2"| RESEND["Restore CRC if TEST_CRC\nKeep same SEQ\nCS=LOW + start_write()"] --> WTX
    RETRY -->|"retry_count == 2"| FAIL["Log [ERROR] + BLE Notify"] --> IDLE
```

---

## 4. Kết quả đạt được & Tiêu chí nghiệm thu (Deliverables)

### Tiêu chí hoàn thành của Dev 1
- [x] Hoàn thiện toàn bộ code C99 và ESP-IDF của MCU1 theo SPEC V2.0 (0 warning với `-Wall -Wextra -Werror -Wshadow -Wconversion`).
- [x] Điện thoại quét thấy thiết bị `MINI_ENV_BLE`, kết nối, gửi được đủ 7 lệnh nghiệp vụ + 6 lệnh `TEST`, và tự quảng bá lại ngay khi ngắt kết nối.
- [x] In log rõ ràng, có `tick_ms`, `SEQ`, `RTT`, trạng thái `AHT=OK/ERR` ra PC Console 1 (`115200 bps`).
- [ ] Build và nạp hoàn chỉnh `idf.py build flash monitor` ngay khi nhận file `ring_buffer.h/.c` từ Dev 2.

### Ví dụ kết quả đầu ra mong đợi trên Console 1 (ESP32)
```text
[0ms][SYS] Booting Dual-MCU Smart Env Node (MCU1 - ESP32)...
[140ms][BLE] ADV_START name=MINI_ENV_BLE
[5210ms][BLE] CONNECTED handle=0
[8100ms][BLE] RX_CMD len=4
[8101ms][TX_REQ] SEQ=0 CMD=READ LEN=0
[8107ms][RESULT] SEQ=0 CMD=READ STATUS=ACK T=28.4C H=64.2% ALERT=0 RTT=6ms
[11200ms][BLE] RX_CMD len=8
[11201ms][TX_REQ] SEQ=1 CMD=PING LEN=0 [TEST]
[11206ms][RETRY]  SEQ=1 CMD=PING ATTEMPT=2/3 REASON=ERR_CRC
[11212ms][RESULT] SEQ=1 CMD=PING STATUS=ACK MAGIC=0x55 RTT=11ms
[15000ms][TEST_BURST] 20/20 OK FAIL=0 | RTT min=5ms avg=6ms max=8ms
```
