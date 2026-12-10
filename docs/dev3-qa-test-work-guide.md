# Hướng Dẫn & Phạm Vi Công Việc — Dev 3 (QA / Test Engineer)

**Dự án:** Dual-MCU Smart Environmental Node — BLE-to-SPI Sensor Telemetry & Alert System (V2.0)  
**Vai trò:** Tập trung hoàn toàn vào **kiểm thử phần mềm lõi (Host C99 Self-Test)**, **kiểm thử tích hợp thực tế trên 2 MCU (HIL Dual-Console + Simplicity Connect + 6 kịch bản Fault Injection)** và **tổng hợp báo cáo/bằng chứng kiểm thử**.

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
Không dùng CppUTest/CppUMock rườm rà; chỉ dùng C99 chuẩn + `<assert.h>` biên dịch với `-Wall -Wextra -Werror` để bắt lỗi logic trước khi nạp lên mạch thật:
1. **`ring_buffer` (code Dev 2):**
   - Từ chối `capacity = 0`, `capacity = 100` (không phải lũy thừa của 2).
   - Kiểm tra `push`/`pop`/`peek` đủ dung lượng, chạy vòng wrap-around nhiều chu kỳ (`head`/`tail` vượt quá `capacity`).
   - Ghi quá đầy phải trả `RB_ERR_FULL`, không ghi đè byte cũ và tăng `overflow_count`.
2. **`spi_proto` (code Dev 1):**
   - Kiểm chứng vector chuẩn `CRC-16/CCITT-FALSE` (`"123456789" -> 0x29B1`).
   - Encode/decode đủ 7 lệnh V2.0, bỏ qua byte nhiễu `0x00`/`0xFF` trước `SOF=0xA5`, bắt lỗi `BAD_VER`, `BAD_LEN`, `BAD_CRC`.
3. **`ble_cmd_parser` (code Dev 1):**
   - Kiểm tra chuỗi không có `'\0'`, chữ hoa/thường, khoảng trắng thừa/`\r\n`, chuỗi `> 32 bytes` (`ERR_TOO_LONG`).
   - Đủ 7 lệnh nghiệp vụ (`PING`, `READ`, `RATE`, `TH`, `TH +/-`, `LED`, `STAT`), kiểm tra biên (`TH 9`, `TH 81`, `TH -5`, `RATE 200`, `RATE 20000`) và 6 lệnh `TEST`.
4. **`slave_handler` & `env_ctrl` (code Dev 2):**
   - Kiểm tra gói đầu tiên `SEQ = 0` (`has_last_seq == false`) được thực thi bình thường.
   - Kiểm tra Idempotency: gửi trùng `CMD_STEP_THRESH (+2)` cùng `SEQ` chỉ tăng ngưỡng 1 lần và trả đúng khung ACK cache.
   - Kiểm tra logic cảnh báo `T >= TH` ở 3 chế độ LED (`AUTO`, `ON`, `OFF`) và phép trừ thời gian `uint32_t` an toàn khi tràn tick.

### 2.2. Xây dựng & nâng cấp công cụ HIL Dual-Console (`tests/hil/hil_test_runner.py`)
- Mở đồng thời 2 cổng serial: `--esp` (USB-UART0 của ESP32, `115200 bps`) và `--stm` (USB-TTL nối `PA9` của STM32, `115200 bps`).
- Gắn dấu thời gian chung trên PC (`HH:MM:SS.mmm [ESP32]` và `HH:MM:SS.mmm [STM32]`) để ghép đối ứng từng giao dịch `TX_REQ ↔ SPI_RX ↔ RESULT`.
- Xuất file log phiên chạy (`--log demo_report.txt`) và viết thêm bộ đếm/tổng hợp nhanh: số gói `ACK`, số gói `NACK`, số lần `RETRY`, kết quả `TEST_BURST` (`OK/FAIL`, `RTT min/avg/max`) để đưa thẳng vào báo cáo đồ án.

### 2.3. Thực hiện bộ kịch bản kiểm thử hệ thống trên mạch thật (15 Test Cases)
Dùng app **Simplicity Connect** trên smartphone gửi lần lượt từng kịch bản và xác nhận đồng thời trên **OLED + LED + Console ESP32 + Console STM32**:

| Mã TC | Kịch bản thao tác | Kết quả mong đợi (PASS) |
| :--- | :--- | :--- |
| **TC-01** | Bật nguồn 2 MCU | OLED hiện màn hình chào đủ MSSV 3 thành viên (`2s`), ESP32 log `ADV_START name=MINI_ENV_BLE`, STM32 log `AHT20=OK, OLED=OK` |
| **TC-02** | Kết nối BLE → ngắt kết nối → kết nối lại | ESP32 log `CONNECTED` → `DISCONNECTED -> Re-advertising` trong `<= 1s` → kết nối lại thành công |
| **TC-03** | Gửi `PING` | Console 1: `STATUS=ACK MAGIC=0x55 RTT<=15ms`; Console 2: `SEQ=0 CMD=PING CRC=OK -> TX_ACK` |
| **TC-04** | Gửi `READ`, sau đó hà hơi/chạm tay vào AHT20 rồi gửi `READ` lại | Nhiệt độ & độ ẩm tăng thật trên cả Console 1, Console 2 và OLED |
| **TC-05** | Gửi `RATE 500` rồi `RATE 3000` | STM32 đổi chu kỳ đọc AHT20 trên log và hiển thị `R:0.5s` / `R:3.0s` trên OLED |
| **TC-06** | Gửi `TH 25` (thấp hơn nhiệt độ phòng) với `LED AUTO` | OLED hiện `ALERT!`, LED `PC13`/`PB1` sáng, Console 2 log `[ALERT]` |
| **TC-07** | Gửi `LED OFF` → `LED ON` → `LED AUTO` | LED tắt/sáng cưỡng bức đúng lệnh, trả về `AUTO` thì theo trạng thái `ALERT` |
| **TC-08** | Gửi `TH 99`, `RATE 100`, `FOO BAR`, chuỗi `> 32B` | ESP32 chặn ngay, log `[ERROR] BLE_PARSE`, **không gửi khung SPI** sang STM32 |
| **TC-09** | Gửi `TEST CRC` | Lần 1 STM32 log `BAD_CRC -> TX_NACK(ERR_CRC)`; ESP32 tự `[RETRY]` giữ nguyên `SEQ`; lần 2 nhận `ACK` |
| **TC-10** | Gửi `TEST IDEMP` | Lần 1 `TH` tăng `+2C`; lần 2 trùng `SEQ`, STM32 log `[IDEMP] REPLAY CACHE`, `TH` giữ nguyên không tăng lần 2 |
| **TC-11** | Gửi `TEST NOISE` | ESP32 gửi `4B` rác trước `0xA5`, STM32 tự resync bắt đúng `SOF` và trả `ACK` |
| **TC-12** | Gửi `TEST VER` | STM32 trả `NACK(ERR_UNSUPPORTED_VER)`; ESP32 báo `[ERROR]` ngay, **không retry** |
| **TC-13** | Gửi `TEST CMD` | STM32 trả `NACK(ERR_UNKNOWN_CMD)`; ESP32 báo `[ERROR]` ngay, **không retry** |
| **TC-14** | Gửi `TEST BURST 20` | ESP32 tổng kết `20/20 OK FAIL=0`, `RTT` ổn định, `rx_ok` trên STM32 tăng đúng `20`, không tràn Circular Buffer |
| **TC-15** | Rút dây `MISO` (hoặc `SLAVE_RDY`) → gửi `PING` → cắm lại dây → gửi `PING` | Khi rút dây: ESP32 Retry 2 lần rồi báo `[ERROR] TIMEOUT/BAD_SOF` sạch sẽ không treo; cắm lại dây: `PING` thành công ngay |

---

## 3. Lưu đồ quy trình kiểm thử (Mermaid Flowcharts)

### 3.1. Quy trình kiểm thử 2 tầng của Dev 3

```mermaid
flowchart TD
    START["Code updated from Dev 1 & Dev 2"] --> L1["Level 1: Compile & Run Host Self-Test\ngcc -Wall -Wextra -Werror tests/host/test_core.c"]
    L1 --> L1CHK{"All C99 assert\ntests PASS?"}
    L1CHK -->|"No"| BUG1["Report logic bug to Dev 1 / Dev 2\n(ring_buffer / spi_proto / parser / slave)"] --> START
    L1CHK -->|"Yes"| FLASH["Flash ESP32 (idf.py) & STM32 (openocd)"]

    FLASH --> HIL["Level 2: Run hil_test_runner.py\n(--esp ttyUSB0 --stm ttyUSB1 --log session.txt)"]
    HIL --> BLE["Execute TC-01..TC-15 via Simplicity Connect\n(7 Business Cmds + 6 TEST Fault-Injection + Wire Unplug)"]
    BLE --> VERIFY{"Dual-Console logs +\nOLED + LED match\n100% expected?"}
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
- [ ] `tests/host/test_core.c` bao phủ đầy đủ 5 module lõi (`ring_buffer`, `spi_proto`, `ble_cmd_parser`, `slave_handler`, `env_ctrl`), biên dịch 0 warning và **PASS 100%**.
- [ ] `tests/hil/hil_test_runner.py` chạy ổn định trên laptop nhóm, hiển thị và lưu log song song ESP32 + STM32 không mất dòng.
- [ ] Hoàn thành chạy nghiệm thu và đánh dấu **PASS 15/15 Test Cases** (`TC-01..TC-15`) trên mạch thật.
- [ ] Nộp kèm **bảng kết quả Test Matrix** + **trích đoạn file log 2 MCU** (đặc biệt là log `TEST CRC`, `TEST IDEMP`, `TEST NOISE`, `TEST BURST 20` và rút/cắm dây `MISO`) đưa vào báo cáo & slide bảo vệ.

### Ví dụ đoạn log ghép 2 MCU từ `hil_test_runner.py` (minh chứng mức 9–10đ)
```text
21:35:10.102 [ESP32] [11200ms][BLE] RX_CMD len=8
21:35:10.103 [ESP32] [11201ms][TX_REQ] SEQ=1 CMD=PING LEN=0 [TEST]
21:35:10.105 [STM32] [11202ms][SPI_ERR] BAD_CRC -> rx_err=1 -> TX_NACK(ERR_CRC)
21:35:10.108 [ESP32] [11206ms][RETRY]  SEQ=1 CMD=PING ATTEMPT=2/3 REASON=ERR_CRC
21:35:10.111 [STM32] [11208ms][SPI_RX] SEQ=1 CMD=PING CRC=OK -> rx_ok=2 -> TX_ACK
21:35:10.114 [ESP32] [11212ms][RESULT] SEQ=1 CMD=PING STATUS=ACK MAGIC=0x55 RTT=11ms
```
