# Gate 1 — Kiểm toán Yêu cầu & Ràng buộc Phần cứng (Requirements & Hardware Constraint Audit)

- **Dự án:** BLE-to-SPI Dual-MCU Automotive Mini VCU (`FW_MINI_VCU`)
- **Tài liệu nguồn:** [`requirement_specification_automotive_mini_vcu.md`](./requirement_specification_automotive_mini_vcu.md)
- **Quy mô nhóm:** 3 thành viên (Dev 1 — MCU1 ESP32, Dev 2 — MCU2 STM32 Bare-metal, QA/Test — CppUTest + CppUMock & HIL)
- **Trạng thái Gate 1:** **APPROVED** (2026-12-01 — Đã xác nhận toàn bộ 29 `REQ-FUNC`, 10 `REQ-NFR` và 8 quyết định mặc định Q1–Q8)

---

## 1. Bảng Yêu cầu Chuẩn hóa (Normalized Requirements)

Mỗi mã yêu cầu (`REQ-FUNC-xxx`, `REQ-NFR-xxx`) dưới đây được chuẩn hóa thành **một phát biểu đơn, độc lập và kiểm thử được**, giữ liên kết ngược về mục gốc của Requirement Specification.

### 1.1. Yêu cầu Chức năng (`REQ-FUNC-xxx`)

| ID | Nguồn Spec | Phân hệ | Phát biểu yêu cầu (Single Testable Statement) |
| :--- | :--- | :--- | :--- |
| `REQ-FUNC-001` | 4.1 / 001 | MCU1 (BLE) | MCU1 hoạt động ở chế độ BLE Peripheral / Advertiser với tên thiết bị chính xác là `FW_MINI_VCU`, cho phép BLE Central (Simplicity Connect) quét và kết nối. |
| `REQ-FUNC-002` | 4.1 / 002 | MCU1 (BLE) | MCU1 cung cấp 1 Custom GATT Service chứa `Command Characteristic` hỗ trợ `Write` và `Write Without Response` nhận chuỗi lệnh UTF-8. |
| `REQ-FUNC-003` | 4.1 / 002 | MCU1 (BLE) | MCU1 cung cấp `Status Characteristic` hỗ trợ `Read` và `Notify` để gửi trạng thái thực thi ngắn gọn về điện thoại *(tùy chọn — xác nhận ở Câu hỏi #5)*. |
| `REQ-FUNC-004` | 4.1 / 003 | MCU1 (Parser) | `ble_cmd_parser` chuẩn hóa chuỗi lệnh không phân biệt hoa/thường và tự cắt bỏ khoảng trắng đầu/cuối cùng ký tự `\r`, `\n`. |
| `REQ-FUNC-005` | 4.1 / 003 | MCU1 (Parser) | `ble_cmd_parser` phân tích đúng tập lệnh (`SIG L`, `SIG R`, `SIG H`, `SIG OFF`, `SPD <0..100>`, `SPD +`, `SPD -`, `BRAKE`, `ESTOP`, `RESET`, `STAT`, `PING`) sang đúng mã `CMD` và payload tương ứng. |
| `REQ-FUNC-006` | 4.1 / 004 | MCU1 (Parser) | Khi chuỗi BLE sai cú pháp, ngoài biên (`SPD > 100`, `SPD < 0`), hoặc dài quá `MAX_BLE_CMD_LEN = 32 bytes`, MCU1 không phát gói SPI và in thông báo lỗi cú pháp rõ ràng ra Console. |
| `REQ-FUNC-007` | 4.1 / 004 | MCU1 (Queue) | MCU1 duy trì hàng đợi lệnh tĩnh dung lượng tối thiểu `4` lệnh; khi hàng đợi đầy, lệnh thường mới bị từ chối và in cảnh báo `BUSY` ra Console. |
| `REQ-FUNC-008` | 4.1 / 005 | MCU1 (BLE) | Khi điện thoại ngắt kết nối BLE, MCU1 tự động phát quảng bá lại trong vòng `<= 1000 ms` mà không cần reset. |
| `REQ-FUNC-009` | 4.1 / 005 | MCU1 (Safety) | Khi mất kết nối BLE và trạng thái xe gần nhất có `speed > 0` hoặc chưa xác nhận đã dừng, MCU1 tự động phát lệnh `CMD_ESTOP` xuống MCU2 (không bị chặn bởi hàng đợi thường đầy) và in `[FAILSAFE] BLE disconnected -> Sent CMD_ESTOP` ra Console. |
| `REQ-FUNC-010` | 4.2 / 006 | MCU1 & MCU2 (SPI) | Bus SPI 5 dây (`SCK`, `MOSI`, `MISO`, `CS`, `SLAVE_RDY`) + `GND` chung cấu hình SPI Mode 0 (`CPOL=0, CPHA=0`), 8-bit, MSB First, Full-Duplex, `SCK` mặc định `250 kHz` (cấu hình biên dịch `100 kHz – 1 MHz`). |
| `REQ-FUNC-011` | 4.2 / 006 | MCU1 (SPI) | MCU1 điều khiển `CS` Active-Low cho từng pha Write/Read và đảm bảo khoảng trễ thiết lập `CS` (setup time) tối thiểu `>= 50 µs` trước xung `SCK` đầu tiên. |
| `REQ-FUNC-012` | 4.2 / 006 | MCU1 & MCU2 (GPIO) | `SLAVE_RDY` được MCU2 cấu hình Output Push-Pull (khởi tạo `LOW`, kéo `HIGH` khi sẵn sàng phản hồi, hạ `LOW` khi hoàn tất/bắt đầu pha mới) và MCU1 cấu hình Input Pull-Down kèm ngắt EXTI cạnh lên. |
| `REQ-FUNC-013` | 4.2 / 007 | MCU1 & MCU2 (Driver) | Cả MCU1 và MCU2 truyền/nhận SPI bằng cơ chế ngắt (Interrupt-driven); cấm vòng lặp `while` busy-polling chờ từng byte SPI trong luồng chính. |
| `REQ-FUNC-014` | 4.2 / 008 | Shared (`ring_buffer`) | Cả MCU1 và MCU2 dùng `ring_buffer` cấp phát tĩnh dung lượng lũy thừa của 2 (`>= 128 bytes`) cho TX và RX với đủ API (`init`, `push`, `pop`, `peek`, `is_empty`, `is_full`, `count`, `reset`); khi đầy thì drop byte mới, không ghi tràn và tăng `overflow_count`. |
| `REQ-FUNC-015` | 4.3 / 009 | Shared (`spi_proto`) | Mọi khung SPI (`REQ`, `ACK`, `NACK`, `EVT`) tuân thủ đúng bố cục nhị phân: `SOF (0xA5, 1B) \| VER_TYPE (VER=0x1 [7:4], TYPE [3:0], 1B) \| SEQ (1B) \| CMD (1B) \| LEN (0..32, 1B) \| PAYLOAD (LEN B) \| CRC16 (2B Big-Endian, CRC-16/CCITT-FALSE Poly 0x1021 Init 0xFFFF trên SOF..PAYLOAD)`. |
| `REQ-FUNC-016` | 4.3 / 010 | Shared (`spi_proto`) | Giao thức hỗ trợ đầy đủ 8 mã `CMD` (`0x01`–`0x08`) với đúng payload `REQ`/`ACK`, 4 giá trị `motor_state` (`0..3`) và 9 mã lỗi `NACK` (`0x01`–`0x09`). |
| `REQ-FUNC-017` | 4.3 / 011 | Shared (`spi_proto`) | FSM giải mã đọc byte từ RX Circular Buffer ở ngoài ISR (`SOF -> Header -> Payload -> CRC16`), từ chối ngay khi `LEN > 32`, và bắt buộc reset sạch về trạng thái chờ `SOF` khi kết thúc phiên `CS` (cạnh lên `CS`). |
| `REQ-FUNC-018` | 4.3 / 011 | MCU1 (Session) | Trong pha Read Response, nếu byte đầu MCU1 nhận được khác `0xA5` (như `0xFF` hoặc `0x00`), MCU1 hủy đọc ngay và chuyển sang cơ chế Retry. |
| `REQ-FUNC-019` | 4.3 / 012 | MCU1 (Session) | Sau pha Write, MCU1 chờ `SLAVE_RDY == HIGH` tối đa `300 ms`; nếu timeout, sai `SOF`/`CRC-16`, hoặc lệch `SEQ`, MCU1 gửi lại gói `REQ` giữ nguyên `SEQ` tối đa `2` lần (tổng `3` lần thử) trước khi báo lỗi giao dịch ra Console. |
| `REQ-FUNC-020` | 4.3 / 012 | MCU2 (Handler) | MCU2 lưu `last_seq` và bản tin phản hồi gần nhất của gói `REQ` hợp lệ; khi nhận lại gói `REQ` hợp lệ trùng `SEQ`, MCU2 không thực thi lại tác vụ mà trả nguyên phản hồi đã lưu (đảm bảo idempotency, đặc biệt cho `CMD_STEP_SPEED`). |
| `REQ-FUNC-021` | 4.4 / 013 | MCU2 (`vcu_ctrl`) | Turn Signal FSM quản lý 4 trạng thái (`SIG_OFF` mặc định sau reset, `SIG_LEFT`, `SIG_RIGHT`, `SIG_HAZARD`) nháy non-blocking chu kỳ `1.5 Hz` (`333 ms` ON / `333 ms` OFF) theo `sys_get_tick_ms()`, đồng pha 2 LED vàng khi ở `SIG_HAZARD`. |
| `REQ-FUNC-022` | 4.4 / 013 | MCU2 (`vcu_ctrl`) | Khi đang ở `SIG_HAZARD`, lệnh `SIG L` hoặc `SIG R` bị từ chối với `NACK (ERR_HAZARD_PRIORITY)`; chỉ rời `SIG_HAZARD` khi nhận `SIG OFF` (và không bị khóa `ESTOP_LATCHED`). |
| `REQ-FUNC-023` | 4.4 / 014 | MCU2 (`vcu_ctrl`) | MCU2 điều khiển tốc độ động cơ DC `0..100%` qua PWM `10 kHz` (`TIM1_CH1`/`PA8`) cho TB6612FNG và cập nhật `current_pct` tiến tới `target_pct` từng nấc `±5%` mỗi `50 ms` (slew-rate limiting). |
| `REQ-FUNC-024` | 4.4 / 014 | MCU2 (`vcu_ctrl`) | Khi giảm tốc bình thường về `0%`, cầu H chuyển về Coast (`AIN1=0, AIN2=0`) và LED Đỏ giữ TẮT; lệnh `CMD_SET_SPEED` có `target_pct > 100` bị từ chối trên MCU2 bằng `NACK (ERR_OUT_OF_RANGE)`. |
| `REQ-FUNC-025` | 4.4 / 015 | MCU2 (`vcu_ctrl`) | Khi nhận `CMD_BRAKE`, MCU2 lập tức đặt `target_pct = 0`, `current_pct = 0`, ngắt ramp, kích Active Brake (`AIN1=1, AIN2=1`) trong `500 ms` rồi tự chuyển về Coast (`AIN1=0, AIN2=0`), đồng thời bật LED Đỏ `1500 ms` rồi tự tắt; không khóa hệ thống sau đó. |
| `REQ-FUNC-026` | 4.4 / 016 | MCU2 (`vcu_ctrl`) | Khi nhận `CMD_ESTOP`, MCU2 lập tức kích Active Brake (`500 ms` rồi tự nhả Coast), chốt trạng thái `ESTOP_LATCHED`, bật LED Đỏ sáng liên tục và chuyển xi nhan sang `SIG_HAZARD`. |
| `REQ-FUNC-027` | 4.4 / 016 | MCU2 (`vcu_ctrl`) | Trong trạng thái `ESTOP_LATCHED`, mọi lệnh `CMD_SET_SPEED`, `CMD_STEP_SPEED`, và lệnh đổi/tắt xi nhan bị từ chối với `NACK (ERR_ESTOP_ACTIVE)` và không gọi điều khiển PWM. |
| `REQ-FUNC-028` | 4.4 / 016 | MCU2 (`vcu_ctrl`) | Chỉ lệnh `CMD_ESTOP_RESET` mới giải phóng `ESTOP_LATCHED`: xóa cờ latch, tắt LED Đỏ, chuyển xi nhan về `SIG_OFF` và giữ động cơ ở `0%` (Coast). |
| `REQ-FUNC-029` | 4.4 / 017 | MCU1 (Console) | MCU1 xuất log có dấu thời gian `tick_ms` qua USB-UART0 (`115200 bps`) cho đầy đủ sự kiện BLE (`ADV_START`, `CONNECTED`, `DISCONNECTED`, `RX_CMD`, `FAILSAFE`), sự kiện SPI (`TX_REQ`, `SLAVE_RDY`, `RETRY`, `RX_ACK`, `RX_NACK`, `TIMEOUT`) và dòng tổng kết `[<ms>ms][RESULT/ERROR]`. |

### 1.2. Yêu cầu Phi chức năng (`REQ-NFR-xxx`)

Mọi yêu cầu phi chức năng đều gắn chỉ số định lượng đo được; các mục bổ sung chuẩn công nghiệp nhúng chưa có số liệu trong spec được đánh dấu `[ASSUMPTION]` để người dùng xác nhận.

| ID | Nguồn Spec | Hạng mục | Chỉ tiêu định lượng (Measurable Target) |
| :--- | :--- | :--- | :--- |
| `REQ-NFR-001` | 5 / NFR-001 | Bộ nhớ (Static Alloc) | `0` lời gọi `malloc`/`calloc`/`realloc`/`free` sau pha khởi tạo trong toàn bộ firmware production; `0` memory leaks khi chạy CppUTest Memory Leak Detector. |
| `REQ-NFR-002` | `[ASSUMPTION]` | Bộ nhớ (RAM/Flash Budget) | Firmware MCU2 (STM32F103C8T6) tiêu thụ `<= 60%` SRAM (`<= 12 KB / 20 KB`) và `<= 60%` Flash (`<= 38 KB / 64 KB`), giữ tối thiểu `40%` headroom; tầng ứng dụng MCU1 (ngoài ESP-IDF/NimBLE) tiêu thụ `<= 16 KB` SRAM tĩnh. |
| `REQ-NFR-003` | 5 / NFR-005 | Độ trễ (End-to-End) | Thời gian từ lúc nhận BLE GATT Write đến khi in xong `[RESULT]` trên Console `<= 500 ms` trong điều kiện bình thường (`0` retry). |
| `REQ-NFR-004` | 5 / NFR-002 + `[ASSUMPTION]` | Thời gian thực & ISR | `0` hàm blocking/parser/CRC/`printf` trong bất kỳ ISR nào; thời gian thực thi `SPI1_IRQHandler` trên STM32 `<= 3 µs` (đảm bảo an toàn dưới chu kỳ `8 µs/byte` tại `SCK max = 1 MHz`) và `EXTI` ISR `<= 2 µs`. |
| `REQ-NFR-005` | 4.4 + `[ASSUMPTION]` | Độ lệch nhịp (Jitter) | Sai lệch thời gian điều khiển trên MCU2: xi nhan `333 ms ± 5 ms`, bước ramp `50 ms ± 2 ms`, Active Brake `500 ms ± 5 ms`, đèn phanh `1500 ms ± 10 ms`, tần số PWM `10 kHz ± 1%`. |
| `REQ-NFR-006` | 5 / NFR-003 + `[ASSUMPTION]` | Độ tin cậy (SPI Fault) | Xử lý xóa cờ `OVR`/`MODF` trên phần cứng SPI ngay trong `1` lần phát sinh lỗi (không treo ngắt); tự phục hồi giao dịch thành công ngay ở `<= 1` giao dịch kế tiếp sau khi cắm lại dây bị rút nóng. |
| `REQ-NFR-007` | 5 / NFR-004 | An toàn điện (Motor Power) | Nguồn `VMOT` (`5V–12V`) tách biệt hoàn toàn nguồn logic `3.3V` (chỉ chung `GND`), có tụ `470 µF // 100 nF` sát chân `VMOT`; `0` lần reset MCU do sụt áp/nhiễu khi Active Brake từ `100%` tốc độ. |
| `REQ-NFR-008` | `[ASSUMPTION]` | An toàn (Boot & Watchdog) | MCU2 đạt trạng thái an toàn (`Coast`, `PWM=0%`, LEDs OFF, `SLAVE_RDY=LOW`) trong `<= 50 ms` sau reset; Watchdog (`IWDG` STM32 `1000 ms`, `TWDT` ESP32 `5000 ms`) tự reset về trạng thái an toàn nếu luồng chính treo. |
| `REQ-NFR-009` | 5 / NFR-006 | Khả chuyển & Kiểm thử | `100%` 6 module lõi viết bằng C99/C11 chuẩn, `0` header hãng MCU, `100%` header có guard `extern "C"`, `0` từ khóa C++ làm định danh; toàn bộ unit/integration test chạy độc lập trên Host PC với CppUTest + CppUMock. |
| `REQ-NFR-010` | 5 / NFR-007 | Chất lượng mã nguồn | `0` warning khi biên dịch với `-Wall -Wextra` trên cả cross-compiler (ESP-IDF, `arm-none-eabi-gcc`) và Host compiler (`gcc`/`g++`). |

---

## 2. Phân tích Mâu thuẫn, Mơ hồ & Khoảng trống (Contradictions, Ambiguities & Gaps)

| # | Phân loại | Tham chiếu | Mô tả vấn đề kỹ thuật | Rủi ro nếu không chốt sớm |
| :--- | :--- | :--- | :--- | :--- |
| **G1** | **Mâu thuẫn kiến trúc** | `REQ-FUNC-007/008` vs Mục 6 (ESP-IDF) | Spec yêu cầu cả MCU1 và MCU2 dùng ngắt SPI từng byte + Circular Buffer, đồng thời MCU1 dùng **ESP-IDF SPI Master Driver**. Trên ESP-IDF, `spi_master` vận hành theo transaction (interrupt/DMA + `post_cb` ISR), không dùng ISR thanh ghi từng byte như STM32 bare-metal. Ngoài ra, `REQ-FUNC-011` yêu cầu MCU1 **hủy đọc ngay** nếu byte đầu pha Read khác `0xA5`, nhưng độ dài khung phản hồi biến thiên (`7..39 bytes`) — không thể thực hiện bằng 1 transaction độ dài cố định duy nhất. | Dev 1 phải viết lại driver SPI hoặc không đạt yêu cầu hủy đọc sớm tại byte 1. |
| **G2** | **Race condition phần cứng** | Mục 2 & `REQ-FUNC-006/012` | Spec nêu MCU2 chỉ hạ `SLAVE_RDY = LOW` ở **cạnh lên `CS`**. Nếu phiên trước bị timeout (MCU1 chưa kịp đọc) và MCU1 thực hiện Retry (pha Write), `SLAVE_RDY` vẫn đang ở mức `HIGH` trong suốt pha Write → nếu MCU1 kiểm tra mức `SLAVE_RDY` sớm sau khi nhả `CS` sẽ đọc nhầm cờ cũ của phiên trước. | Gây lệch đồng bộ toàn bộ phiên Retry, đọc nhầm khung cũ. |
| **G3** | **Mơ hồ trạng thái VCU** | `REQ-FUNC-010/015/016` | Chưa quy định rõ 4 trường hợp biên: (a) `motor_state` trong `500 ms` đầu của `ESTOP` báo `ESTOP_LATCHED (3)` hay `ACTIVE_BRAKING (2)`; (b) `CMD_BRAKE` và `SIG H` khi đang `ESTOP_LATCHED` trả `ACK` hay `NACK`; (c) gửi `SPD <n>` trong lúc `500 ms` Active Brake (của `CMD_BRAKE`) chưa hết có hủy phanh ngay không; (d) gửi `RESET` khi không ở `ESTOP_LATCHED` trả gì. | Dev 2 và QA viết kỳ vọng FSM khác nhau; `CMD_BRAKE` trong `ESTOP` có thể vô tình tắt LED Đỏ E-Stop sau `1500 ms`. |
| **G4** | **Khoảng trống giao thức** | `REQ-FUNC-009/010` | (a) Byte `fault_flags` trong `CMD_GET_TELEMETRY` chưa có bảng định nghĩa 8 bit; (b) Frame Type `0x4 = EVT` được liệt kê trong bảng khung nhưng không có yêu cầu sử dụng; (c) Chưa chốt biên hợp lệ của `delta` trong `CMD_STEP_SPEED` và phản hồi khi chạm biên `0%`/`100%`. | Không thể đóng băng `spi_proto.h` ở Gate 3; Dev 1/Dev 2 hiểu sai bit `fault_flags`. |
| **G5** | **Khoảng trống BLE** | `REQ-FUNC-002/004/005` | Chưa chốt: (a) Custom Service/Characteristic UUID; (b) `Status Characteristic` có bắt buộc ở v1 và định dạng payload thế nào; (c) BLE Pairing/Security & Supervision Timeout; (d) Ưu tiên của lệnh Fail-Safe `CMD_ESTOP` nếu hàng đợi lệnh BLE (`>= 4`) đang đầy đúng lúc mất sóng. | Fail-Safe `CMD_ESTOP` có nguy cơ bị drop thành `BUSY` khi hàng đợi đầy. |
| **G6** | **Edge case Idempotency** | `REQ-FUNC-012` | Nếu MCU2 chỉ so sánh `rx.seq == last_seq` mà không có cờ hợp lệ ban đầu (`last_seq_valid`) hoặc không kiểm tra `cmd`, gói đầu tiên (`SEQ=0`) hoặc trường hợp MCU1 reboot về `SEQ=0/1` khi MCU2 đang chạy có thể bị nhận nhầm là gói trùng lặp. | Lệnh đầu tiên hoặc lệnh sau khi MCU1 reset không được thực thi. |
| **G7** | **Khoảng trống Phần cứng / Nguồn / Boot** | Mục 6 & Checklist Gate 1 | Thiếu đặc tả: (a) Nguồn clock `HSE 8 MHz` của STM32 Blue Pill và hành vi khi HSE lỗi; (b) Cực tính 3 LED (`Active-HIGH` hay `Active-LOW`); (c) Sơ đồ cấp nguồn logic 3.3V cho 2 bo (tránh chập 2 bộ LDO); (d) Chiến lược Watchdog (`IWDG`/`TWDT`), Brownout (`PVD`/BOD) và đọc nguyên nhân reset (`reset-cause`). | Rủi ro hỏng LDO khi nối nhầm nguồn 3.3V, treo mạch không tự hồi phục khi nhiễu motor. |
| **G8** | **Khoảng trống Toolchain & QA** | Mục 3, 6, 7 | Đã chốt ESP-IDF v5.x cho MCU1, nhưng chưa chốt build system/toolchain cho MCU2 bare-metal (`arm-none-eabi-gcc` + CMake/Makefile, CMSIS header, tool nạp) và môi trường Host build CppUTest + công cụ phân tích tĩnh (`cppcheck`). | Không thống nhất cấu trúc thư mục và lệnh build/test ở Gate 2 và Gate 4. |
| **G9** | **Lưu ý kỹ thuật (Defense-in-Depth)** | `REQ-FUNC-004` vs `014` | Cả MCU1 (`ble_cmd_parser`) và MCU2 (`vcu_ctrl`) đều kiểm tra biên tốc độ `0..100%`. Đây **không phải mâu thuẫn** mà là phòng thủ đa tầng tốt (MCU1 chặn lệnh BLE sai, MCU2 chặn khung SPI hỏng/bơm lỗi trả `ERR_OUT_OF_RANGE`). Ghi nhận rõ để QA kiểm thử cả 2 tầng. | Tránh hiểu nhầm khi viết test case cho `ERR_OUT_OF_RANGE`. |

---

## 3. Bảng Giả định & Ràng buộc Phần cứng (Assumptions & Constraints)

| Hạng mục | MCU1 — ESP32-WROOM-32 | MCU2 — STM32F103C8T6 (Blue Pill) | Trạng thái |
| :--- | :--- | :--- | :--- |
| **Chip / Tài nguyên** | Dual-core Xtensa LX6 240 MHz, 520 KB SRAM, 4 MB Flash | ARM Cortex-M3 72 MHz, 20 KB SRAM, 64 KB Flash | **CONFIRMED** |
| **Clock hệ thống** | 240 MHz (cấu hình chuẩn ESP-IDF) | `HSE 8 MHz + PLL x9 = 72 MHz` (APB2=72 MHz, APB1=36 MHz; fallback `HSI 64 MHz` nếu HSE lỗi) | **ASSUMPTION** (Q7) |
| **Mô hình thực thi** | FreeRTOS (ESP-IDF v5.x, NimBLE stack) | Bare-metal Superloop + NVIC Interrupts (`SPI1`, `EXTI4`, `SysTick 1 ms`) | **CONFIRMED** |
| **SDK / Thư viện** | ESP-IDF v5.x (NimBLE + `spi_master`) | Register-level / CMSIS Core + `stm32f103xb.h` (KHÔNG STM32 HAL/LL/Arduino) | **CONFIRMED** |
| **Bus SPI & Chân** | VSPI (SPI3): `SCK=18, MOSI=23, MISO=19, CS=5 (SW GPIO)` *(lưu ý GPIO5 là strapping pin pull-up sẵn, không lắp pull-down ngoài)* | SPI1 Slave: `SCK=PA5, MOSI=PA7, MISO=PA6, CS=PA4 (Input Pull-Up + EXTI4, Hardware NSS SSM=0)` | **CONFIRMED** / **ASSUMPTION** (Q2) |
| **Tốc độ SPI** | Mode 0, 8-bit, MSB First, mặc định `250 kHz` (cấu hình `100 kHz – 1 MHz`), `CS setup >= 50 µs` | Đáp ứng `SPI1_IRQHandler <= 3 µs` để nhận kịp ở tối đa `1 MHz` (`8 µs/byte`) | **CONFIRMED** / **ASSUMPTION** |
| **Chân `SLAVE_RDY`** | `GPIO27` (Input Pull-Down + EXTI Rising Edge) | `PB0` (Output Push-Pull, Init `LOW`) | **CONFIRMED** |
| **Cầu H TB6612FNG** | N/A | `PWMA=PA8` (`TIM1_CH1`, 10 kHz, nhớ `BDTR.MOE=1`), `AIN1=PB1`, `AIN2=PB10`, `STBY=PB11` (giữ `LOW` khi đang init, kéo `HIGH` sau khi sẵn sàng) | **CONFIRMED** |
| **3 LED hiển thị** | N/A | `PB12` (Vàng Trái), `PB13` (Vàng Phải), `PB14` (Đỏ Brake/E-Stop), trở 220–330Ω, **Active-HIGH** | **ASSUMPTION** (Q7) |
| **Nguồn & Cách ly** | USB 5V -> LDO 3.3V onboard (KHÔNG nối 3.3V sang STM32) | ST-Link / USB riêng -> 3.3V onboard; `VMOT` (5V–12V) tách riêng + tụ `470 µF // 100 nF`, chỉ nối chung `GND` | **ASSUMPTION** (Q7) |
| **Watchdog & Brownout** | ESP-IDF TWDT (`5000 ms`) + Brownout Detector mặc định | `IWDG` (`1000 ms`) + `PVD` (`2.9V` -> ép safe state) + đọc `RCC->CSR` reset-cause | **ASSUMPTION** (Q7) |
| **Debug / Nạp / Log** | USB-UART0 (`GPIO1/3`, 115200 bps, `idf.py flash monitor`) | SWD (`PA13/PA14`) qua ST-Link V2; `USART1` (`PA9/PA10`) tùy chọn tắt mặc định trong release | **CONFIRMED** / **ASSUMPTION** (Q8) |
| **Toolchain & QA** | ESP-IDF v5.x (`idf.py` / CMake) | `arm-none-eabi-gcc` + CMake + OpenOCD; Host QA: CMake + GCC/G++ + CppUTest/CppUMock + `cppcheck` | **ASSUMPTION** (Q8) |

---

## 4. Câu hỏi Kỹ thuật Cần Xác nhận (Đóng giả định Gate 1)

Mỗi câu hỏi dưới đây có sẵn **đề xuất mặc định** để bạn có thể trả lời `"ok"` toàn bộ hoặc chỉ chỉnh các mục cần đổi:

1. **Driver SPI MCU1 & pha Read Response biến thiên độ dài (`G1`):**
   Trên ESP32 (ESP-IDF), đồng ý dùng `spi_device_queue_trans()` bất đồng bộ (interrupt-driven, `post_cb` trong ISR) kết hợp `ring_buffer` tầng giao dịch; trong pha Read (giữ `CS=LOW` bằng SW `GPIO5`), thực hiện **2 bước truyền liên tiếp**: Bước 1 đọc `5 bytes` Header (`SOF..LEN`) để kiểm tra ngay `SOF == 0xA5` & `LEN <= 32` (hủy & Retry ngay nếu lỗi), Bước 2 đọc nốt `LEN + 2` bytes (`PAYLOAD + CRC16`) rồi mới nhả `CS=HIGH`?
   - *Đề xuất mặc định:* **Đồng ý (2-stage Read dưới 1 phiên `CS=LOW`).**

2. **Đồng bộ cạnh `CS` & `SLAVE_RDY` chống race condition khi Retry (`G2`):**
   Trên STM32, đồng ý cấu hình `PA4 (CS)` dùng **Hardware NSS (`SSM=0`)** để tự tri-state `MISO` khi `CS=HIGH`, đồng thời bật `EXTI4` **cả 2 cạnh**: cạnh xuống `CS` kéo `SLAVE_RDY = LOW` ngay lập tức, cạnh lên `CS` reset sạch FSM parser? Phía MCU1 xóa cờ `slave_rdy_flag` trước khi bắt đầu pha Write.
   - *Đề xuất mặc định:* **Đồng ý.**

3. **Các trường hợp biên của `vcu_ctrl` FSM (`G3`):**
   Đồng ý 4 quy tắc biên sau?
   - (a) Trong `500 ms` đầu sau `CMD_ESTOP`, `CMD_GET_TELEMETRY` báo `motor_state = 3 (ESTOP_LATCHED)` (ưu tiên cao hơn `ACTIVE_BRAKING`).
   - (b) Khi đang `ESTOP_LATCHED`: chỉ cho phép `CMD_PING`, `CMD_GET_TELEMETRY`, `CMD_ESTOP` (idempotent `ACK`), và `CMD_ESTOP_RESET`; từ chối `CMD_BRAKE`, `CMD_SET_SPEED`, `CMD_STEP_SPEED` và mọi `CMD_SET_SIGNAL` (`OFF`/`L`/`R`/`H`) bằng `NACK (ERR_ESTOP_ACTIVE)`.
   - (c) Lệnh `SPD <1..100>` gửi giữa khoảng `500 ms` Active Brake (của `CMD_BRAKE`) sẽ **hủy ngay** Active Brake & tắt LED Đỏ để bắt đầu ramp từ `0%`.
   - (d) `CMD_ESTOP_RESET` khi hệ thống không bị latch trả `ACK [0, active_sig_mode]` (no-op an toàn, không tắt xi nhan đang bật).
   - *Đề xuất mặc định:* **Đồng ý cả 4 quy tắc (a–d).**

4. **Định nghĩa `fault_flags`, khung `EVT (0x4)` và biên `CMD_STEP_SPEED` (`G4`):**
   - `fault_flags` (1 byte): `bit0=SPI_OVR`, `bit1=SPI_MODF`, `bit2=RX_BUF_OVF`, `bit3=TX_BUF_OVF`, `bit4=CRC_ERR`, `bit5=WDT_OR_BOR_RESET`, `bit6=ESTOP_LATCHED`, `bit7=RESERVED`.
   - Frame Type `0x4 = EVT`: đánh dấu `RESERVED` cho v1 (chưa phát sinh bất đồng bộ từ Slave).
   - `CMD_STEP_SPEED`: chấp nhận `delta` trong `[-100..+100]`, cộng vào `target_pct`, kẹp `[0..100]` và trả `ACK` kể cả khi đã chạm biên `0%`/`100%`.
   - *Đề xuất mặc định:* **Đồng ý.**

5. **Phạm vi BLE GATT, `Status Characteristic` và Fail-Safe Queue (`G5`):**
   - Bật `Status Characteristic` (`Read + Notify`, chuỗi ASCII ngắn `<= 32 bytes`), dùng cặp Custom 128-bit UUID cố định, không yêu cầu pairing/bonding (Open Write), BLE Supervision Timeout `2000 ms`.
   - Hàng đợi lệnh BLE cấp phát tĩnh **`8` slot** + **`1` slot ưu tiên cao riêng cho Fail-Safe `CMD_ESTOP`** (đảm bảo không bao giờ bị từ chối `BUSY` khi mất kết nối BLE).
   - *Đề xuất mặc định:* **Đồng ý.**

6. **Idempotency `SEQ` khi khởi động / reset độc lập (`G6`):**
   MCU2 giữ cờ `bool last_seq_valid` (init `false`) và chỉ trả lại bản tin cache khi `last_seq_valid && (rx.seq == last_seq) && (rx.cmd == last_cmd)`; MCU1 khởi tạo `SEQ = 1` (sau đó tăng vòng `0..255`).
   - *Đề xuất mặc định:* **Đồng ý.**

7. **Clock, cực tính LED, nguồn logic & Watchdog/Brownout (`G7`):**
   - STM32 dùng `HSE 8 MHz -> PLL 72 MHz` (fallback `HSI 64 MHz` nếu HSE lỗi); 3 LED `PB12..PB14` nối **Active-HIGH**; `STBY (PB11)` chỉ kéo `HIGH` sau khi init xong TIM1 & GPIO.
   - Cấp nguồn logic riêng cho 2 bo (không nối chung dây `3.3V`, chỉ chung `GND` với nhau và với `VMOT`).
   - Bật `IWDG` (`1000 ms`) + `PVD` (`2.9V`) + lưu `RCC->CSR` reset-cause trên STM32; bật `TWDT` (`5000 ms`) + Brownout Detector mặc định trên ESP32.
   - *Đề xuất mặc định:* **Đồng ý.**

8. **Toolchain STM32 Bare-metal & Host QA (`G8`):**
   - MCU1: ESP-IDF v5.x (`idf.py` / CMake).
   - MCU2: `arm-none-eabi-gcc` + **CMake** (CMSIS `stm32f103xb.h`, nạp qua OpenOCD / ST-Link V2).
   - QA Host: **CMake + GCC/G++ + CppUTest/CppUMock + CTest**; static analysis dùng **`cppcheck`**.
   - *Đề xuất mặc định:* **Đồng ý (nếu bạn muốn dùng Makefile thay vì CMake cho STM32/Host, hãy báo rõ).**

---

## 5. Kết quả Tự kiểm tra Gate 1 (`firmware-review-checklist.md`)

| Mục kiểm tra Gate 1 | Kết quả | Ghi chú |
| :--- | :---: | :--- |
| Mọi yêu cầu có ID duy nhất (`REQ-FUNC-xxx`/`REQ-NFR-xxx`) và là 1 phát biểu kiểm thử được | **PASS** | Đã chuẩn hóa 29 `REQ-FUNC` và 10 `REQ-NFR` ánh xạ 1-1 về spec gốc. |
| Mọi NFR có chỉ số định lượng đo được | **PASS** | Đã gắn số đo cụ thể; 4 NFR bổ sung đánh dấu `[ASSUMPTION]`. |
| MCU, clock, RAM/Flash, ngoại vi, chân, tốc độ bus đã nêu hoặc đánh dấu ASSUMPTION/TBD | **PASS** | Đầy đủ trong Mục 3; clock HSE, cực tính LED, SSM=0 đánh dấu `ASSUMPTION`. |
| Nguồn cấp, brownout, reset và hành vi boot đã nêu hoặc đặt câu hỏi | **PASS** | Đã phát hiện thiếu sót trong spec và đặt Câu hỏi #7. |
| Debug/nạp, toolchain và lựa chọn RTOS/bare-metal đã xác định | **PASS** | ESP-IDF FreeRTOS / STM32 Bare-metal đã rõ; chốt toolchain STM32/QA ở Câu hỏi #8. |
| Mâu thuẫn giữa các yêu cầu được liệt kê rõ | **PASS** | Đã chỉ rõ `G1` (ESP-IDF SPI vs 1-byte abort), `G2` (`SLAVE_RDY` race), `G3` (`ESTOP`/`BRAKE` overlap). |
| Câu hỏi ngắn gọn, đánh số, mỗi câu có đề xuất mặc định | **PASS** | 8 câu hỏi đánh số 1–8 kèm đề xuất mặc định rõ ràng. |
