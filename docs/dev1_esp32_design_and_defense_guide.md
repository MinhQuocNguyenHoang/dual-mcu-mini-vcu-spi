# Tài liệu Thiết kế Luồng Code & Ôn Vấn Đáp — Dev 1 (MCU1: ESP32-WROOM-32, ESP-IDF v5.x)

**Dự án:** Dual-MCU Mini-VCU — Smart BLE-to-SPI Motor & Car Speedometer (V1.1)
**Phạm vi:** Toàn bộ phần mã nguồn của **Dev 1 (MCU1 — ESP32)**
**Mục tiêu tài liệu:** Giúp Dev 1 nắm chắc 100% kiến trúc phân lớp, luồng chạy thực tế từ BLE → FreeRTOS → SPI Master → PC Console, và tự tin trả lời các câu hỏi vấn đáp lấy điểm **9–10/10**.

---

## 1. Bức tranh tổng thể & Kiến trúc phân lớp (Layered Architecture)

Thay vì nhét toàn bộ code BLE, parse lệnh, đóng gói SPI và gọi hàm ESP-IDF chung vào một file `main.c`, phần mềm của MCU1 được tách thành **3 tầng phụ thuộc một chiều** (từ trên xuống dưới):

```mermaid
flowchart TD
    subgraph APP["Tầng 1: Ứng dụng & Điều phối (ESP-IDF FreeRTOS)"]
        MAIN["app_main.c\n(Khởi tạo hệ thống, StaticTask, StaticQueue, TWDT)"]
        BLE["ble_gatt_svc.c\n(NimBLE MINI_VCU_BLE, GATT Command & Status)"]
    end

    subgraph CORE["Tầng 2: Lõi logic C99 độc lập phần cứng (shared/)"]
        PARSER["ble_cmd_parser.c\n(Parse chuỗi lệnh UTF-8 không cần '\\0')"]
        SESSION["master_session.c\n(Queue 4 lệnh, FSM 2-pha, Timeout 300ms, Retry 2 lần)"]
        PROTO["spi_proto.c\n(CRC-16/CCITT-FALSE, Encode, FSM Decoder)"]
        RB["ring_buffer.c (Dev 2 viết)\n(Circular Buffer tĩnh 128 B)"]
    end

    subgraph HAL["Tầng 3: Giao diện trừu tượng (hal/ — Link-Time Seam)"]
        HAL_H["hal_time.h | hal_spi_master.h\nhal_console.h | hal_ble_notify.h"]
    end

    subgraph BSP["Tầng 4: Driver phần cứng ESP32 (ESP-IDF v5.x)"]
        SPI_HAL["esp32_spi_hal.c\n(VSPI queue_trans + post_cb + get_trans_result + GPIO5 CS + GPIO27 EXTI)"]
        CON["esp32_console.c\n(USB-UART0 115200 bps + esp_timer_get_time)"]
    end

    BLE -- "on_ble_cmd_received() -> StaticQueue" --> MAIN
    MAIN --> SESSION
    SESSION --> PARSER
    SESSION --> PROTO
    SESSION --> HAL_H
    HAL_H -. "Khi build ESP32 (idf.py)" .-> SPI_HAL
    HAL_H -. "Khi build ESP32 (idf.py)" .-> CON
    HAL_H -. "Khi build ESP32 (idf.py)" .-> BLE
    SPI_HAL --> RB
```

### Tại sao lại tách tầng như vậy? (Điểm cộng lớn khi vấn đáp)
1. **Test được trên PC không cần mạch thật:** Toàn bộ `shared/` (`spi_proto.c`, `ble_cmd_parser.c`, `master_session.c`) viết bằng C99 thuần, **không `#include` bất kỳ file nào của ESP-IDF**. Khi QA chạy CppUTest/CppUMock trên PC, linker chỉ việc thay `esp32_spi_hal.c` bằng `mock_hal_spi_master.cpp` (gọi là kỹ thuật **Link-Time Seam**).
2. **Dùng chung giữa 2 MCU:** File `spi_proto.c` do Dev 1 viết chạy được nguyên xi trên cả ESP32 lẫn STM32F103 (Dev 2) mà không phải viết lại giao thức 2 lần.
3. **Không xung đột git nhóm 3 người:** Dev 1 chỉ sửa file của Dev 1; Dev 2 chỉ sửa file của Dev 2; QA chỉ sửa trong `tests/`.

---

## 2. Bản đồ toàn bộ file của Dev 1

| File | Vai trò chính | Flowchart chi tiết |
| :--- | :--- | :--- |
| `shared/include/spi_proto.h` & `shared/src/spi_proto.c` | Định nghĩa cấu trúc khung `SOF \| VER_TYPE \| SEQ \| CMD \| LEN \| PAYLOAD \| CRC16`, tính CRC-16/CCITT-FALSE, đóng gói (`encode`) và giải mã từng byte (`FSM-001`). | [01_spi_proto_flowcharts.md](dev1_flowcharts/01_spi_proto_flowcharts.md) |
| `shared/include/ble_cmd_parser.h` & `shared/src/ble_cmd_parser.c` | Phân tích chuỗi lệnh UTF-8 thô `(data, len)` từ app điện thoại thành 5 lệnh (`PING`, `SPD <0..100>`, `SPD +/-`, `STOP`, `STAT`). | [02_ble_cmd_parser_flowcharts.md](dev1_flowcharts/02_ble_cmd_parser_flowcharts.md) |
| `shared/include/master_session.h` & `shared/src/master_session.c` | Hàng đợi tĩnh 4 lệnh, máy trạng thái giao dịch SPI 2-pha (`FSM-002`), timeout `300 ms`, retry tối đa `2 lần` giữ nguyên `SEQ`, định dạng log `[RESULT]`/`[STAT]`/`[ERROR]`/`[WARN] BUSY`. | [03_master_session_flowcharts.md](dev1_flowcharts/03_master_session_flowcharts.md) |
| `hal/common/hal_time.h` & `hal/mcu1/hal_*.h` | 4 file hợp đồng giao tiếp phần cứng (`hal_time`, `hal_spi_master`, `hal_console`, `hal_ble_notify`). | — |
| `firmware/mcu1_esp32/main/esp32_console.h/.c` | Cài đặt `hal_time_get_ms()` (dùng `esp_timer_get_time()`) và `hal_console_log()` (USB-UART0 115200 bps, tắt buffer `stdout`). | [04_esp32_console_flowcharts.md](dev1_flowcharts/04_esp32_console_flowcharts.md) |
| `firmware/mcu1_esp32/main/esp32_spi_hal.h/.c` | Cài đặt VSPI Master Mode 0 (`250 kHz`), `CS` thủ công (`GPIO5`, trễ `60 µs`), `SLAVE_RDY` EXTI (`GPIO27` Pull-Down), 2 `ring_buffer` tĩnh 128 B + 2 mảng `DMA_ATTR`, `spi_device_queue_trans()` + `post_cb` + `spi_device_get_trans_result()`. | [05_esp32_spi_hal_flowcharts.md](dev1_flowcharts/05_esp32_spi_hal_flowcharts.md) |
| `firmware/mcu1_esp32/main/ble_gatt_svc.h/.c` | Cài đặt NimBLE Peripheral tên `MINI_VCU_BLE`, 1 Custom GATT Service (Command Write + Status Read/Notify), tự quảng bá lại khi mất kết nối BLE. | [06_ble_gatt_svc_flowcharts.md](dev1_flowcharts/06_ble_gatt_svc_flowcharts.md) |
| `firmware/mcu1_esp32/main/app_main.c` | Khởi động hệ thống theo đúng thứ tự an toàn, tạo `StaticQueue` & `StaticTask` (`app_master_task`, prio 6, stack 4096 B), chạy vòng lặp event-driven và kick TWDT 5s. | [07_app_main_flowcharts.md](dev1_flowcharts/07_app_main_flowcharts.md) |

---

## 3. Luồng chạy End-to-End (Ví dụ cụ thể: gửi lệnh `"SPD 60"` từ điện thoại)

```mermaid
sequenceDiagram
    participant Phone as Simplicity Connect (Smartphone)
    participant NimBLE as ble_gatt_svc.c (nimble_host_task)
    participant Main as app_main.c (StaticQueue -> app_master_task)
    participant MS as master_session.c + spi_proto.c
    participant SPI as esp32_spi_hal.c (VSPI + GPIO5/27)
    participant STM32 as MCU2 STM32F103 (SPI1 Slave)
    participant PC as PC Serial Console (USB-UART0)

    Phone->>NimBLE: BLE GATT Write: "SPD 60" (6 bytes, khong co '\0')
    NimBLE->>PC: [tick][BLE] RX_CMD len=6
    NimBLE->>Main: on_ble_cmd_received() -> xQueueSend(s_ble_queue, 0) + xTaskNotify(EVT_BIT_BLE_CMD)
    Main->>MS: xQueueReceive() -> master_session_enqueue_ble_raw("SPD 60", 6)
    Note over MS: ble_cmd_parse() -> CMD_SET_SPEED, payload=[60]<br/>Day vao cmd_queue[4]

    Main->>MS: master_session_step() [Trang thai: IDLE]
    Note over MS: Pop lenh, SEQ=next_seq++<br/>spi_proto_encode() -> [A5, 11, SEQ, 02, 01, 3C, CRC_H, CRC_L] (8B)
    MS->>PC: [tick][TX_REQ] SEQ=.. CMD=SET_SPEED LEN=1
    MS->>SPI: hal_spi_master_cs_low() [GPIO5=LOW + delay 60 us]
    MS->>SPI: hal_spi_master_start_write(tx_buf, 8)
    Note over SPI: tx_buf -> s_tx_rb -> s_dma_tx_buf -> spi_device_queue_trans()
    SPI->>STM32: MOSI: 8 bytes REQ (Mode 0, 250 kHz)
    Note over MS: Chuyen sang WAIT_TX_DONE

    SPI-->>Main: [ISR post_cb] s_xfer_isr_done=true + xTaskNotifyFromISR(EVT_BIT_SPI_DONE)
    Main->>MS: master_session_step() [WAIT_TX_DONE]
    MS->>SPI: hal_spi_master_poll_done() -> spi_device_get_trans_result() -> true
    MS->>SPI: hal_spi_master_cs_high() [GPIO5=HIGH -> kich EXTI4 STM32]
    Note over MS: Chuyen sang WAIT_SLAVE_RDY (bat dau dem timeout 300 ms)

    STM32-->>SPI: Xu ly xong -> nap ACK -> keo PB0 (SLAVE_RDY) = HIGH
    SPI-->>Main: [ISR GPIO27 EXTI] xTaskNotifyFromISR(EVT_BIT_SLAVE_RDY)
    Main->>MS: master_session_step() [WAIT_SLAVE_RDY]
    MS->>SPI: is_slave_rdy()==true -> reset_rx_buf() -> cs_low(60us) -> start_read(16)
    SPI->>STM32: MOSI: 16x 0xFF (Read Phase)
    STM32->>SPI: MISO: [A5, 12, SEQ, 02, 02, CUR, 3C, CRC_H, CRC_L, FF..FF] (16B)
    Note over MS: Chuyen sang WAIT_RX_DONE

    SPI-->>Main: [ISR post_cb] s_xfer_isr_done=true + xTaskNotifyFromISR(EVT_BIT_SPI_DONE)
    Main->>MS: master_session_step() [WAIT_RX_DONE]
    MS->>SPI: poll_done() -> get_trans_result() -> push 16B vao s_rx_rb
    MS->>SPI: cs_high() [GPIO5=HIGH]
    Note over MS: Pop byte[0]==0xA5 -> spi_parser_feed_byte()<br/>Kiem tra CRC-16 & resp.seq == active_seq
    MS->>PC: [tick][RESULT] SEQ=.. CMD=SET_SPEED STATUS=ACK CUR=0% TGT=60% RTT=6ms
    MS->>NimBLE: hal_ble_notify_status("OK SPD CUR=0% TGT=60%")
    Note over MS: Tro ve IDLE
```

---

## 4. Giải thích chi tiết từng quyết định thiết kế (Để trình bày rõ mạch lạc)

### 4.1. Thứ tự khởi tạo trong `app_main.c`
1. `esp32_console_init()` — bật log trước tiên để nếu bước sau lỗi sẽ in báo ngay.
2. `master_session_init()` — đưa FSM về `IDLE`, xóa sạch hàng đợi.
3. `xQueueCreateStatic()` — tạo hàng đợi IPC BLE trước khi tạo task.
4. `xTaskCreateStatic()` — tạo `app_master_task` (cấp phát tĩnh 4096 B, priority 6).
5. `esp32_spi_hal_init()` — khởi tạo VSPI, GPIO5 CS, GPIO27 EXTI (nhận handle `app_master_task`).
6. `ble_gatt_svc_init()` — khởi tạo BLE **sau cùng** để chắc chắn không có lệnh BLE nào rơi vào lúc SPI hoặc Queue chưa sẵn sàng!

### 4.2. Mô hình FreeRTOS & An toàn đa luồng (Thread-Safety)
- ESP32 có 2 task tương tác nhau:
  - `nimble_host_task` (priority 5, do NimBLE SDK tạo): nhận gói BLE Write → gọi `on_ble_cmd_received()` → đẩy bản sao `ble_raw_msg_t` vào **`StaticQueue_t`** (`timeout = 0`, không bao giờ chặn NimBLE) rồi gọi `xTaskNotify()`.
  - `app_master_task` (priority 6, do Dev 1 tạo): **duy nhất task này** được quyền gọi `master_session_step()` và đụng vào driver SPI.
- **Lợi ích:** Vì chỉ có 1 task duy nhất sở hữu `master_session` và SPI bus, ta **không cần dùng Mutex**, loại bỏ hoàn toàn nguy cơ deadlock và Priority Inversion.
- Vòng lặp `app_master_task` chờ `xTaskNotifyWait(..., 20 ms)`:
  - Nếu có sự kiện (BLE cmd / SPI done / SLAVE_RDY) → thức dậy **tức thì** (độ trễ cỡ vài chục µs).
  - Nếu không có sự kiện (ví dụ mất dây `SLAVE_RDY`) → vẫn tự thức mỗi `20 ms` để kiểm tra timeout `300 ms` và kick Task Watchdog (`esp_task_wdt_reset()`).

### 4.3. Tại sao phải có cả `ring_buffer` lẫn `DMA_ATTR` trong `esp32_spi_hal.c`?
- Yêu cầu đồ án (mức 7–8đ) yêu cầu dùng **Circular Buffer** tự cài đặt ở cả 2 MCU.
- Tuy nhiên, phần cứng DMA SPI của ESP32 (`spi_device_queue_trans`) bắt buộc bộ đệm truyền/nhận phải là **mảng tuyến tính liên tục, căn biên 4-byte trong DRAM (`DMA_ATTR`)**, không thể truyền trực tiếp mảng vòng wrap-around của `ring_buffer`.
- Giải pháp sạch sẽ (`ADR-003`):
  - Pha Write: `tx_buf` → push vào `s_tx_rb` → pop ra `s_dma_tx_buf[40]` → `spi_device_queue_trans()`.
  - Pha Read: `spi_device_queue_trans()` nhận vào `s_dma_rx_buf[16]` → khi `post_cb` báo xong, `poll_done()` thu hồi bằng `spi_device_get_trans_result()` và push 16 byte vào `s_rx_rb` → `master_session` pop từng byte đưa vào FSM Decoder.

### 4.4. Tại sao cấu hình `spics_io_num = -1` và gọi `esp_rom_delay_us(60)`?
- Ở SPI Mode 0 (`CPOL=0, CPHA=0`), STM32 Slave phải xuất sẵn bit MSB của byte đầu (`0xA5`) ra dây `MISO` ngay khi `CS` chuyển từ `HIGH` xuống `LOW`, trước xung `SCK` đầu tiên.
- Nếu để ESP-IDF tự điều khiển `CS`, thời gian từ cạnh xuống `CS` tới xung `SCK` đầu rất ngắn (vài µs) và khó đảm bảo `>= 50 µs` theo `SPEC.md`.
- Do đó ta gán `spics_io_num = -1` để driver SPI không tự kéo `CS`, rồi tự điều khiển `GPIO5` bằng tay: kéo `GPIO5 = 0`, trễ `esp_rom_delay_us(60)`, sau đó mới phát xung `SCK`.

### 4.5. Tại sao bắt buộc phải gọi `spi_device_get_trans_result()`?
- Trong ESP-IDF, `spi_device_queue_trans()` đẩy descriptor vào hàng đợi nội bộ của driver (ở đây `queue_size = 1`).
- Ngay cả khi `post_cb` đã chạy xong, driver **chưa giải phóng slot hàng đợi** cho tới khi ta gọi `spi_device_get_trans_result()`. Nếu quên gọi hàm này, ngay ở lần gửi SPI thứ 2 sẽ bị lỗi tràn hàng đợi / treo!

### 4.6. Kỷ luật ISR (`IRAM_ATTR`) trên ESP32
- Hai hàm ngắt `slave_rdy_isr_handler()` (EXTI `GPIO27`) và `spi_post_transfer_cb()` (`post_cb`) đều gắn `IRAM_ATTR` (nằm trong RAM nội để không bị treo nếu Flash đang ghi/đọc).
- Bên trong 2 hàm này **tuyệt đối không** gọi `printf`, không tính CRC, không parse chuỗi — chỉ đặt cờ `volatile` và gọi `xTaskNotifyFromISR()` rồi thoát trong `< 10 µs`.

---

## 5. Bộ 12 Câu Hỏi Vấn Đáp Thường Gặp & Gợi Ý Trả Lời

| # | Câu hỏi giảng viên có thể hỏi | Gợi ý trả lời ngắn gọn, trúng trọng tâm |
| :-: | :--- | :--- |
| **1** | *Em dùng giao thức gì giữa ESP32 và STM32? Tại sao không truyền thẳng chuỗi `"SPD 60"` cho nhanh?* | Em dùng **Custom Binary SPI Transaction Protocol** (khung `SOF \| VER_TYPE \| SEQ \| CMD \| LEN \| PAYLOAD \| CRC16`). Dùng khung nhị phân gọn hơn chuỗi text, kiểm soát toàn vẹn dữ liệu bằng **CRC-16/CCITT-FALSE**, có **ACK/NACK**, **Timeout/Retry** và **SEQ** để chống thực thi trùng lệnh khi bị nhiễu đường truyền. |
| **2** | *Tại sao chọn `SOF = 0xA5` mà không chọn `0x00` hay `0xFF`?* | Trên bus SPI, khi đứt dây hoặc đường dây rảnh (pull-down / pull-up), chân MISO/MOSI thường đọc toàn `0x00` hoặc `0xFF`. Chọn `0xA5` (`10100101b` — xen kẽ bit 0 và 1) giúp phân biệt ngay với trạng thái đường dây rảnh/đứt dây. |
| **3** | *Em dùng chuẩn CRC-16 nào? Làm sao chứng minh em tính đúng?* | Em dùng **CRC-16/CCITT-FALSE** (`Poly = 0x1021`, `Init = 0xFFFF`, không đảo bit, `XorOut = 0x0000`), ghi theo thứ tự **Big-Endian** (byte cao trước). Nhóm kiểm chứng bằng vectơ chuẩn quốc tế: chuỗi `"123456789"` phải cho ra đúng **`0x29B1`** (có test case `TC-U-004`). |
| **4** | *Tại sao trong `ble_cmd_parse(data, len)` em không gọi thẳng `strlen(data)` hay `strcmp(data, "PING")`?* | Dữ liệu từ BLE GATT Write gửi xuống là mảng byte thô kèm độ dài `len`, **không đảm bảo có ký tự kết thúc `'\0'`**. Nếu gọi `strlen`/`strcmp` trực tiếp sẽ đọc tràn bộ nhớ (buffer over-read). Vì vậy em kiểm tra `len <= 32`, copy sang mảng cục bộ `local_buf[33]` và tự gán `local_buf[len] = '\0'` trước khi xử lý. |
| **5** | *Tại sao pha Read lại đọc cố định 16 byte (`FIXED_READ_LEN = 16`) dù gói `ACK` chỉ dài 8–12 byte?* | Vì trên ESP-IDF, SPI Master cần biết trước số byte của transaction. Các gói `ACK/NACK` trong V1.1 dài nhất là `CMD_GET_STAT` (`12 byte <= 16 byte`), nên đọc cố định 16 byte giúp giảm từ 2 lần gạt `CS` xuống còn 1 lần (đơn giản, nhanh hơn), các byte dư sau CRC được STM32 đệm `0xFF` và parser tự dừng khi nhận đủ `CRC_LO`. |
| **6** | *Chuyện gì xảy ra nếu lệnh `SPD +` gửi xong, STM32 đã cộng `+10%`, nhưng gói `ACK` bị nhiễu CRC nên ESP32 gửi Retry — liệu motor có bị cộng thành `+20%` không?* | **Không ạ.** Khi Retry, hàm `handle_retry_or_fail()` của em gửi lại đúng `tx_buf` cũ và **giữ nguyên số `active_seq`** (chỉ tăng `next_seq` khi lấy lệnh mới từ `IDLE`). Bên STM32 lưu `has_last_seq` và `last_seq`: khi thấy trùng `SEQ`, STM32 không gọi lại hàm tăng tốc mà trả lại gói `ACK` đã cache. |
| **7** | *Nếu rút dây `MISO` hoặc STM32 bị treo thì ESP32 có bị treo theo không?* | **Không ạ.** Nếu rút dây `SLAVE_RDY` (có điện trở nội Pull-Down nên luôn đọc `LOW`), sau `300 ms` `master_session` sẽ timeout và Retry tối đa 2 lần rồi báo `[ERROR] TIMEOUT` và về `IDLE`. Nếu rút dây `MISO`, byte đầu tiên đọc về sẽ là `0xFF` hoặc `0x00` (`!= 0xA5`), em hủy đọc ngay (`BAD_SOF`) và kích Retry. BLE và PC Console vẫn hoạt động bình thường, cắm dây lại là chạy tiếp không cần reset. |
| **8** | *Tại sao khi kiểm tra timeout em viết `(uint32_t)(now_ms - phase_start_ms) >= 300U` thay vì `now_ms >= phase_start_ms + 300U`?* | Vì biến `uint32_t` đếm mili-giây sẽ bị tràn quay về `0` sau khoảng 49.7 ngày. Nếu viết phép cộng `phase_start_ms + 300`, khi tràn số sẽ sai điều kiện. Phép trừ hai số không dấu `(uint32_t)(now - start)` theo số học modulo $2^{32}$ luôn cho ra đúng khoảng thời gian đã trôi qua ngay cả khi vừa vượt qua mốc `0xFFFFFFFF`. |
| **9** | *Em có dùng `malloc`/`free` trong code của em không? Quản lý RAM trên FreeRTOS như thế nào?* | Trong toàn bộ code `shared/` và `firmware/mcu1_esp32/main/` của em có **0 lệnh `malloc`/`free`**. Em dùng hoàn toàn cấp phát tĩnh: `StaticTask_t` (`xTaskCreateStatic`), `StaticQueue_t` (`xQueueCreateStatic`), `ring_buffer` tĩnh 128 B, và mảng DMA tĩnh `DMA_ATTR`. Nhờ đó bộ nhớ tất định, không bị phân mảnh heap. |
| **10** | *Em làm sao để truyền SPI không bị chặn (non-blocking) theo đúng yêu cầu 7–8đ?* | Em không dùng `spi_device_polling_transmit()`. Em dùng `spi_device_queue_trans()` kết hợp ngắt callback `post_cb` (`IRAM_ATTR`) bắn `xTaskNotifyFromISR()` đánh thức `app_master_task`, sau đó ở task gọi `spi_device_get_trans_result()` để thu hồi kết quả và đẩy vào `ring_buffer`. |
| **11** | *Tại sao trong `esp32_spi_hal.c` lại đặt `GPIO27` là Input Pull-Down mà không để Input Floating?* | Vì `SLAVE_RDY` tích cực mức cao (`Active-High`). Nếu để Floating, khi rút dây nối giữa 2 mạch hoặc khi STM32 đang reset, chân `GPIO27` dễ bắt nhiễu nhảy lên mức `HIGH` giả, làm ESP32 tưởng Slave đã sẵn sàng và đọc rác. Bật Pull-Down đảm bảo khi hở dây chân luôn ở mức `LOW`. |
| **12** | *Trong `app_main.c`, tại sao em chỉ tạo 1 task `app_master_task` (prio 6) mà không tạo nhiều task?* | Vì `nimble_host_task` đã chạy sẵn ở priority 5. Gom toàn bộ `master_session` và driver SPI vào 1 task `app_master_task` duy nhất giao tiếp với BLE qua `StaticQueue_t` giúp tránh phải dùng Mutex bảo vệ bus SPI, không bao giờ xảy ra deadlock hay Priority Inversion, đồng thời tiết kiệm RAM stack. |

---

## 6. Checklist Build & Nạp Firmware ESP32 (Dành cho Dev 1)

1. **Chờ Dev 2 merge `ring_buffer.h` và `ring_buffer.c`** (theo đúng contract đã đóng băng trong `docs/03-lld.md`, vì `esp32_spi_hal.c` và `firmware/mcu1_esp32/main/CMakeLists.txt` dùng chung `ring_buffer` của Dev 2).
2. Mở **ESP-IDF v5.x PowerShell / Terminal** tại thư mục gốc dự án và chạy:
   ```bash
   idf.py -C firmware/mcu1_esp32 set-target esp32
   idf.py -C firmware/mcu1_esp32 build
   idf.py -C firmware/mcu1_esp32 -p COMx flash monitor
   ```
   *(Thay `COMx` bằng cổng COM thực tế của ESP32 trên Windows, hoặc `/dev/ttyUSB0` trên Linux).*
3. **Kiểm tra nhanh độc lập (M3 — chưa cần nối STM32):**
   - Mở `idf.py monitor` (115200 bps) thấy `[SYS] Mini-VCU MCU1 started` và `[BLE] ADV_START name=MINI_VCU_BLE`.
   - Mở app **Simplicity Connect** trên điện thoại → quét thấy `MINI_VCU_BLE` → kết nối → ghi `"PING"` vào Command Characteristic (`12340002-...`).
   - Quan sát Console in `[BLE] RX_CMD`, `[TX_REQ]`, sau `300 ms` tự `[RETRY]` 2 lần giữ nguyên `SEQ=0` rồi báo `[ERROR] ... TIMEOUT` (vì chưa nối STM32).
   - Ngắt kết nối BLE trên điện thoại → quan sát `[BLE] DISCONNECTED -> Re-advertising` và `[BLE] ADV_START` ngay lập tức (`<= 1000 ms`).
   - Cắm Logic Analyzer vào `GPIO18 (SCK)`, `GPIO23 (MOSI)`, `GPIO5 (CS)` xác nhận SPI Mode 0, `250 kHz`, `CS setup >= 50 µs` và đúng 7 byte khung `PING` (`A5 11 00 01 00 <CRC_H> <CRC_L>`).
