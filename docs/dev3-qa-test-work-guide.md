# Hướng Dẫn & Phạm Vi Công Việc — Dev 3 (QA / Test Engineer)

**Dự án:** Dual-MCU Smart Shared Laundry Manager — 3 Máy Giặt KTX/Chung Cư (V3.0)  
**Vai trò:** Tập trung hoàn toàn vào **kiểm thử phần mềm lõi (Host C99 Self-Test)**, **kiểm thử tích hợp thực tế trên 2 MCU (HIL Dual-Console + Simplicity Connect + 3 nút nhấn + 6 kịch bản Fault Injection)** và **tổng hợp báo cáo/bằng chứng kiểm thử**.

---

## 1. Phạm vi file sở hữu

| Nhóm | Đường dẫn file | Vai trò |
| :--- | :--- | :--- |
| **Host Self-Test (C99 thuần)** | `tests/host/test_core.c` | Bộ kiểm thử đơn vị C99 thuần dùng `assert` (0 thư viện ngoài, chạy trên PC bằng 1 lệnh `gcc`) |
| **HIL Dual-Console Monitor** | `tests/hil/hil_test_runner.py`, `tests/hil/requirements.txt` | Script Python đọc song song log ESP32 + STM32, lưu file bằng chứng, thống kê PASS/FAIL |
| **Tài liệu kiểm thử** | Báo cáo Test Matrix & file log demo (`*.txt`) | Đối chiếu kết quả 2 cửa sổ log theo từng yêu cầu của giảng viên |

---

## 2. Chi tiết công việc: Làm gì & Làm như thế nào?

### 2.1. Mở rộng bộ Host Self-Test C99 (`tests/host/test_core.c`)
Chạy trực tiếp trên PC bằng `gcc -std=c99 -Wall -Wextra -Werror` (không dùng CppUTest) để xác minh logic trước khi nạp lên mạch thật:
1. **`ring_buffer` (code Dev 2):**
   - Từ chối `capacity = 0` hoặc không phải lũy thừa của 2.
   - Kiểm tra `push`/`pop`/`peek`, chạy vòng wrap-around qua nhiều chu kỳ, tràn bộ đệm trả `RB_ERR_FULL` và tăng `overflow_count`.
2. **`spi_proto` (code Dev 1):**
   - Kiểm chứng vector chuẩn `CRC-16/CCITT-FALSE` (`"123456789" -> 0x29B1`).
   - Encode/decode đủ 7 mã lệnh máy giặt, bỏ qua rác `0x00`/`0xFF` trước `SOF=0xA5`, bắt lỗi `BAD_VER`, `BAD_LEN`, `BAD_CRC`.
3. **`ble_cmd_parser` (code Dev 1):**
   - Kiểm tra chuỗi không có `'\0'`, hoa/thường, khoảng trắng thừa/`\r\n`, chuỗi `> 32B` (`ERR_TOO_LONG`).
   - Đủ 7 lệnh (`PING`, `STAT`, `BOOK`, `CANCEL`, `START`, `EXT`, `RESET`), kiểm tra biên (`BOOK 0`, `BOOK 4`, `START 1 2`, `START 1 250`) và 6 lệnh `TEST`.
4. **`master_session` (code Dev 1):**
   - `NACK(ERR_CRC)` tự Retry đúng `SEQ`; `NACK(ERR_BUSY)` (máy bận) **không Retry**.
   - Kiểm chứng `TEST CRC`, `TEST IDEMP`, `TEST NOISE`, `TEST VER`, `TEST CMD`, `TEST BURST`.
5. **`slave_handler` & `laundry_ctrl` (code Dev 2):**
   - Gói đầu `SEQ = 0` (`has_last_seq == false`) được xử lý bình thường.
   - Idempotency: gửi trùng `BOOK 1` cùng `SEQ` phải trả lại `ACK` cache (không trả `NACK(ERR_BUSY)`).
   - Chuyển trạng thái độc lập cho cả 3 máy (`IDLE -> BOOKED -> WASHING -> DONE -> IDLE`), tự hủy `BOOKED` sau `30s`, chống dội nút nhấn `30 ms`.

### 2.2. Xây dựng & vận hành HIL Dual-Console (`tests/hil/hil_test_runner.py`)
- Mở đồng thời 2 cổng serial `--esp` (ESP32, `115200 bps`) và `--stm` (USB-TTL nối `PA9` của STM32, `115200 bps`).
- Gắn dấu thời gian PC chung (`HH:MM:SS.mmm [ESP32]` và `HH:MM:SS.mmm [STM32]`) và lưu file log (`--log demo_log.txt`) làm minh chứng báo cáo.

### 2.3. Kịch bản kiểm thử thực tế trên mạch thật (16 Test Cases)
Dùng **Simplicity Connect** kết hợp bấm **3 nút nhấn vật lý** trên mạch STM32, xác nhận đồng thời trên **3 LED RGB + Console ESP32 + Console STM32** (+ OLED nếu gắn):

| Mã TC | Kịch bản thao tác | Kết quả mong đợi (PASS) |
| :--- | :--- | :--- |
| **TC-01** | Bật nguồn 2 MCU | 3 LED RGB đều màu **Xanh lá** (`IDLE`), ESP32 log `ADV_START name=LAUNDRY_BLE`, STM32 log `3 Washers Ready` |
| **TC-02** | Kết nối BLE → ngắt kết nối → kết nối lại | ESP32 log `CONNECTED` → `DISCONNECTED -> Re-advertising` trong `<= 1s` → kết nối lại OK |
| **TC-03** | Gửi `PING` và `STAT` | `PING` trả `ACK 0x55`; `STAT` trả `M1=IDLE(0s) M2=IDLE(0s) M3=IDLE(0s)` |
| **TC-04** | Gửi `BOOK 1` rồi gửi tiếp `BOOK 1` lần nữa | Lần 1: `M1=BOOKED(30s)`, LED 1 chuyển **Vàng**. Lần 2 (`SEQ` mới): STM32 trả `NACK(ERR_BUSY)`, ESP32 **không retry** |
| **TC-05** | Gửi `BOOK 2`, chờ hết `30s` không bấm nút | Sau `30s`, STM32 log `[TIMEOUT] M2 BOOK EXPIRED`, LED 2 tự về **Xanh lá** (`IDLE`), gửi `STAT` thấy `M2=IDLE(0s)` |
| **TC-06** | Gửi `BOOK 3` → gửi `CANCEL 3` | LED 3 chuyển Vàng rồi về ngay **Xanh lá** (`IDLE`) |
| **TC-07** | Máy 1 đang `BOOKED`: nhấn **Button 1** trên mạch | STM32 chống dội 30ms, log `[BTN] M1 START WASHING (15s)`, LED 1 chuyển **Xanh dương** |
| **TC-08** | Máy 1 đang `WASHING`: gửi `EXT 1` | Thời gian còn lại của M1 tăng thêm `+10s` trên Console 1, Console 2 (và OLED) |
| **TC-09** | Đợi M1 đếm ngược về `0s` → nhấn **Button 1** | Hết giờ: LED 1 chuyển **Tím nháy** (`DONE`), `STAT` báo `M1=DONE(0s)`; nhấn Button 1: về **Xanh lá** (`IDLE`) |
| **TC-10** | Gửi `START 2 10` và `START 3 20` song song | Máy 2 & Máy 3 cùng chạy Xanh dương độc lập, Máy 2 xong trước sau 10s, Máy 3 vẫn đang giặt 10s còn lại |
| **TC-11** | Gửi lệnh sai (`BOOK 0`, `BOOK 4`, `START 1 2`, `FOO`) | ESP32 chặn ngay, in `[ERROR] BLE_PARSE`, **không gửi SPI** sang STM32 |
| **TC-12** | Gửi `TEST CRC` | Lần 1 STM32 báo `BAD_CRC -> TX_NACK(ERR_CRC)`; ESP32 tự `[RETRY]` giữ `SEQ`; lần 2 `ACK` |
| **TC-13** | Đảm bảo M3 đang `IDLE`, gửi `TEST IDEMP 3` | Lần 1 `M3 -> BOOKED(30s)`; lần 2 trùng `SEQ`, STM32 log `[IDEMP] REPLAY CACHE` và vẫn trả `ACK` (không báo `ERR_BUSY`) |
| **TC-14** | Gửi `TEST NOISE`, `TEST VER`, `TEST CMD` | `NOISE` resync nhận `ACK`; `VER` nhận `NACK(ERR_UNSUPPORTED_VER)` không retry; `CMD` nhận `NACK(ERR_UNKNOWN_CMD)` không retry |
| **TC-15** | Gửi `TEST BURST 20` | ESP32 in `20/20 OK FAIL=0`, `RTT` ổn định, `rx_ok` STM32 tăng đúng 20, không tràn Circular Buffer |
| **TC-16** | Rút dây `MISO` → gửi `PING` → cắm lại → gửi `PING` | Khi rút: Retry 2 lần rồi báo `[ERROR] TIMEOUT/BAD_SOF` không treo; cắm lại: `PING` thành công ngay |

---

## 3. Lưu đồ quy trình kiểm thử (Mermaid Flowcharts)

### 3.1. Quy trình kiểm thử 2 tầng của Dev 3

```mermaid
flowchart TD
    START["Code updated from Dev 1 & Dev 2"] --> L1["Level 1: Compile & Run Host Self-Test\ngcc -Wall -Wextra -Werror tests/host/test_core.c"]
    L1 --> L1CHK{"All C99 assert\ntests PASS?"}
    L1CHK -->|"No"| BUG1["Report logic bug to Dev 1 / Dev 2\n(ring_buffer / spi_proto / parser / laundry_ctrl)"] --> START
    L1CHK -->|"Yes"| FLASH["Flash ESP32 (idf.py) & STM32 (openocd)"]

    FLASH --> HIL["Level 2: Run hil_test_runner.py\n(--esp ttyUSB0 --stm ttyUSB1 --log session.txt)"]
    HIL --> BLE["Execute TC-01..TC-16 via Simplicity Connect\n+ 3 Physical Buttons + 6 TEST Fault-Injection"]
    BLE --> VERIFY{"Dual-Console logs +\n3x RGB LEDs match\n100% expected?"}
    VERIFY -->|"No"| BUG2["Attach timestamped dual log\nReport integration bug to Dev 1 / Dev 2"] --> START
    VERIFY -->|"Yes"| REPORT["Export Test Matrix + Dual-Console Log Evidence\nReady for Demo & Defense"]
```

### 3.2. Kiến trúc thu thập log song song của `hil_test_runner.py`

```mermaid
flowchart LR
    ESP["ESP32 USB-UART0\n(115200 bps)"] --> T1["Reader Thread 1\nTag: [ESP32]"]
    STM["STM32 PA9 -> USB-TTL\n(115200 bps)"] --> T2["Reader Thread 2\nTag: [STM32]"]

    T1 --> LOCK["Thread Lock +\nPC Timestamp (ms)"]
    T2 --> LOCK

    LOCK --> TERM["Live Combined Terminal\n(Demo screen for grading)"]
    LOCK --> FILE["Saved Session Log\n(demo_log.txt for report)"]
```

---

## 4. Kết quả đạt được & Tiêu chí nghiệm thu (Deliverables)

### Tiêu chí hoàn thành của Dev 3
- [ ] `tests/host/test_core.c` bao phủ đầy đủ 6 module lõi (`ring_buffer`, `spi_proto`, `ble_cmd_parser`, `master_session`, `slave_handler`, `laundry_ctrl`), biên dịch 0 warning và **PASS 100%**.
- [ ] `tests/hil/hil_test_runner.py` chạy ổn định, hiển thị và ghi log song song 2 MCU không mất dòng.
- [ ] Hoàn thành nghiệm thu **16/16 Test Cases** (`TC-01..TC-16`) trên mạch thật.
- [ ] Nộp kèm **bảng kết quả Test Matrix** + **trích đoạn file log 2 MCU** (đặc biệt là log `BOOK`, `ERR_BUSY`, `TEST CRC`, `TEST IDEMP`, `TEST BURST 20` và rút/cắm dây `MISO`) cho báo cáo & slide bảo vệ.

### Ví dụ đoạn log ghép 2 MCU từ `hil_test_runner.py` (minh chứng Idempotency khi đặt máy)
```text
21:40:14.500 [ESP32] [14500ms][TX_REQ] SEQ=3 CMD=BOOK LEN=1 [TEST]
21:40:14.502 [STM32] [14502ms][SPI_RX] SEQ=3 CMD=BOOK M3 -> BOOKED (30s) -> TX_ACK
21:40:14.505 [ESP32] [14505ms][TEST_IDEMP] pass 1/2 SEQ=3 M3=BOOKED(30s) -> resending duplicate SEQ
21:40:14.508 [STM32] [14508ms][IDEMP]  DUP SEQ=3 -> REPLAY CACHED ACK (M3=BOOKED 30s)
21:40:14.511 [ESP32] [14511ms][TEST_IDEMP] pass 2/2 SEQ=3 M3=BOOKED(30s) (cached ACK verified) RTT=6ms
```
