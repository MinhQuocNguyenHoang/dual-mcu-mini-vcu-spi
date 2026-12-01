# Kế hoạch Xác minh & Kiểm thử (Verification & Test Plan — Nhánh phải V-Model)

Version: 1.0 | Status: **Gate 5 Passed** | Date: 2026-12-01
- **Phụ trách chính:** QA / Test Engineer (phối hợp Dev 1 & Dev 2 ở Level 3 HIL)
- **Tài liệu đầu vào:** [`01-requirements-audit.md`](./01-requirements-audit.md), [`02-hld.md`](./02-hld.md), [`03-lld.md`](./03-lld.md), [`04-dev-plan.md`](./04-dev-plan.md)
- **Độ phủ yêu cầu:** **39 / 39** (`29 REQ-FUNC` + `10 REQ-NFR`, **0 khoảng trống độ phủ**)

---

## 1. Chiến lược Kiểm thử 3 Tầng (Verification Strategy)

| Tầng (Level) | Môi trường | Công cụ | Phạm vi kiểm thử |
| :--- | :--- | :--- | :--- |
| **Level 1 — Unit Test** | Host PC (Linux / WSL / MSYS2) | **CppUTest + CppUMock**, CMake/CTest, `gcov`/`lcov`, `cppcheck` | 6 module lõi (`ring_buffer`, `spi_proto`, `ble_cmd_parser`, `master_session`, `slave_handler`, `vcu_ctrl`) cô lập với 8 HAL mocks; giá trị biên, đầu vào lỗi, mọi nhánh FSM, fault injection, Memory Leak Detector (`0 leaks`). |
| **Level 2 — Integration Test** | Host PC (Loopback) | **CppUTest + `fake_spi_bus.cpp`** (nối vòng `master_session` ↔ `slave_handler` ↔ `vcu_ctrl`) | Tương tác liên module, đầy `ring_buffer`/`ble_cmd_queue`, bơm lỗi lật 1 bit CRC, mất `SLAVE_RDY`, framing error/resync, trùng `SEQ` trên `SPD +`, chuỗi BLE Fail-Safe `CMD_ESTOP`, bàn giao ISR→Task giả lập. |
| **Level 3 — System / HIL & Bench** | Mạch thật (ESP32 + STM32 + TB6612FNG + Motor DC + 3 LED) | **Logic Analyzer 8 kênh**, Oscilloscope, Nguồn rời có chỉnh áp (`VMOT` + nguồn 3.3V), ST-Link V2, **Simplicity Connect**, `idf.py monitor` | Dạng sóng SPI Mode 0, `CS >= 50 µs`, độ trễ ISR (`SPI1_IRQ <= 3 µs`), jitter điều khiển, độ trễ E2E `<= 500 ms`, nhiễu Active Brake, PVD/Brownout, Watchdog `IWDG`/`TWDT`, rút nóng dây `MISO`, demo nghiệm thu & soak test `30 phút`. |

### Tiêu chí Đầu vào / Đầu ra theo Tầng (Entry / Exit Criteria)
- **Level 1 Entry:** Đóng băng 15 file `.h` và biên dịch sạch trên Host (`-Wall -Wextra -Werror`). **Exit:** `100%` `TC-U-001`..`038` PASS, `0` memory leaks, line/branch coverage lõi `>= 90%`, `cppcheck` 0 lỗi.
- **Level 2 Entry:** Level 1 đạt `100%`. **Exit:** `100%` `TC-I-001`..`008` PASS, không còn defect mức Critical/Major ở tầng giao thức & phiên.
- **Level 3 Entry:** Level 2 đạt `100%`, firmware MCU1 & MCU2 build sạch trong ngân sách RAM/Flash (`<= 60%`). **Exit:** `100%` `TC-H-001`..`012` PASS, có ảnh chụp Logic Analyzer 5 kênh & log Console nghiệm thu.

---

## 2. Danh mục Kiểm thử Đơn vị trên Host PC (Level 1 — Unit Tests: CppUTest + CppUMock)

| TC ID | Module (`MOD`) | Mô tả kiểm thử | Đầu vào / Thiết lập Mock | Kết quả kỳ vọng | REQ | Loại |
| :--- | :--- | :--- | :--- | :--- | :--- | :---: |
| `TC-U-001` | `MOD-001` (`ring_buffer`) | Khởi tạo hợp lệ & từ chối dung lượng không phải lũy thừa 2 / `< 128` / `NULL` | `cap=128`, `cap=256`, `cap=100`, `cap=64`, `rb=NULL` | `128`/`256` trả `RB_OK`; `100`/`64` trả `RB_ERR_NOT_POW2`; `NULL` trả `RB_ERR_INVALID_ARG` | `REQ-FUNC-014` | Boundary / Invalid |
| `TC-U-002` | `MOD-001` (`ring_buffer`) | Push/Pop/Peek tuần tự và `count`/`is_empty`/`is_full` | Push 10 byte, `peek`, pop 10 byte | `peek` không đổi `count`; dữ liệu FIFO chính xác; cuối cùng `is_empty()==true` | `REQ-FUNC-014` | Functional |
| `TC-U-003` | `MOD-001` (`ring_buffer`) | Wrap-around qua biên cuối mảng | `cap=128`: push 100, pop 90, push 110, pop 120 | Không mất/lệch byte nào khi `head`/`tail` quay vòng qua chỉ số `127 -> 0` | `REQ-FUNC-014` | Boundary |
| `TC-U-004` | `MOD-001` (`ring_buffer`) | Tràn bộ đệm (`full`) & kiểm tra `overflow_count` | Push `127` byte (đầy), push thêm `5` byte | 5 lần sau trả `RB_ERR_FULL`, không ghi đè dữ liệu cũ, `overflow_count == 5`, không tràn RAM | `REQ-FUNC-014`, `REQ-NFR-001` | Fault / Boundary |
| `TC-U-005` | `MOD-001` (`ring_buffer`) | Pop trên buffer rỗng & `rb_reset` | Pop lúc rỗng; push 5 byte -> `rb_reset` -> `count` | Trả `RB_ERR_EMPTY`; sau `reset`: `is_empty()==true`, `count()==0`, giữ nguyên `overflow_count` | `REQ-FUNC-014` | Invalid / Boundary |
| `TC-U-006` | `MOD-002` (`spi_proto`) | Xác minh chuẩn `CRC-16/CCITT-FALSE` | Vector chuẩn ASCII `"123456789"` (`9 B`) & buffer rỗng | Trả đúng `0x29B1` cho `"123456789"`; trả `0xFFFF` cho `len=0` | `REQ-FUNC-015` | Functional |
| `TC-U-007` | `MOD-002` (`spi_proto`) | Encode & Decode vòng tròn đủ 8 mã `CMD` (`0x01..0x08`) và `ACK`/`NACK` | Encode từng khung (gồm `LEN=0`, `LEN=1`, `LEN=2`, `LEN=5`, `LEN=32`), feed từng byte vào decoder | `FRAME_READY`, mọi trường (`ver`, `type`, `seq`, `cmd`, `len`, `payload`) khớp 100%, CRC Big-Endian đúng | `REQ-FUNC-015`, `016` | Functional |
| `TC-U-008` | `MOD-002` (`spi_proto`) | Encode đầu vào sai biên / buffer quá nhỏ / `NULL` | `len=33`, `out_buf_cap=6`, `frame=NULL`, `ver=2` | Trả đúng mã lỗi `ERR_BAD_LEN`, `ERR_BUF_TOO_SMALL`, `ERR_INVALID_ARG`, `ERR_BAD_VER` | `REQ-FUNC-015` | Invalid |
| `TC-U-009` | `MOD-002` (`spi_proto`) | Bỏ qua byte rác `0x00`/`0xFF` trước `SOF (0xA5)` | Feed `[0xFF, 0x00, 0x5A, 0xFF]` rồi feed khung hợp lệ | Bỏ qua rác, giải mã đúng khung tiếp theo trả `FRAME_READY` | `REQ-FUNC-017` | FSM |
| `TC-U-010` | `MOD-002` (`spi_proto`) | Phát hiện lật 1 bit bất kỳ (sai `CRC-16`) | Lật 1 bit tại `SEQ`, `CMD`, `PAYLOAD`, hoặc `CRC_LO` | Trả `PROTO_STATUS_ERR_BAD_CRC` và tự reset decoder về `WAIT_SOF` | `REQ-FUNC-015`, `017` | Fault |
| `TC-U-011` | `MOD-002` (`spi_proto`) | Chặn ngay khi `LEN > 32`, sai `VER`, hoặc Frame Type `EVT (0x4)` / không hợp lệ | Feed `SOF=0xA5` kèm `VER=2`, `TYPE=4`, hoặc `LEN=33` | Trả `ERR_BAD_VER` / `ERR_BAD_TYPE` / `ERR_BAD_LEN` ngay lập tức, reset về `WAIT_SOF` | `REQ-FUNC-017` | Invalid / FSM |
| `TC-U-012` | `MOD-002` (`spi_proto`) | Khung cắt cụt & Reset sạch FSM theo cạnh lên `CS` | Feed nửa khung (dừng giữa `PAYLOAD`) -> gọi `spi_proto_decoder_reset()` -> feed khung mới | Khung mới giải mã thành công `FRAME_READY`, không bị trượt byte | `REQ-FUNC-017` | FSM / Fault |
| `TC-U-013` | `MOD-002` (`spi_proto`) | Mã hóa bù 2 của `int8_t delta` (`+10` / `-10`) trong `CMD_STEP_SPEED` | Encode `delta = -10` (`0xF6`) & `+10` (`0x0A`) | Decode giữ nguyên giá trị có dấu `-10` và `+10` | `REQ-FUNC-016` | Boundary |
| `TC-U-014` | `MOD-006` (`ble_cmd_parser`) | Chuẩn hóa hoa/thường và cắt trắng + `\r\n` | `"  sPd   60 \r\n"`, `"\tsig h\n"`, `"  PiNg  "` | Parse thành công (`BLE_PARSE_OK`) ra đúng `CMD_SET_SPEED(60)`, `CMD_SET_SIGNAL(3)`, `CMD_PING` | `REQ-FUNC-004` | Functional |
| `TC-U-015` | `MOD-006` (`ble_cmd_parser`) | Parse đủ toàn bộ 12 lệnh hợp lệ | `SIG L/R/H/OFF`, `SPD 0`, `SPD 100`, `SPD +`, `SPD -`, `BRAKE`, `ESTOP`, `RESET`, `STAT`, `PING` | Đúng `cmd`, `payload_len`, `payload` (`SPD +` -> `+10`, `SPD -` -> `-10`) | `REQ-FUNC-005` | Functional / Boundary |
| `TC-U-016` | `MOD-006` (`ble_cmd_parser`) | Buffer không kết thúc `\0` | Truyền `uint8_t buf[5] = {'B','R','A','K','E'}` kèm `raw_len=5` | Parse `CMD_BRAKE` thành công, không đọc vượt biên bộ nhớ | `REQ-FUNC-005` | Boundary |
| `TC-U-017` | `MOD-006` (`ble_cmd_parser`) | Từ chối lệnh vượt `32 bytes` hoặc rỗng / `NULL` | Chuỗi 33 byte, chuỗi `""`, `"   \r\n"`, `NULL` | Trả `ERR_TOO_LONG`, `ERR_EMPTY`, `ERR_INVALID_ARG` | `REQ-FUNC-006` | Boundary / Invalid |
| `TC-U-018` | `MOD-006` (`ble_cmd_parser`) | Từ chối sai cú pháp & ngoài biên tốc độ | `"SPD 150"`, `"SPD -10"`, `"SPD 50abc"`, `"SIG X"`, `"STOP"`, `"PING 1"` | Trả `ERR_OUT_OF_RANGE` / `ERR_BAD_SYNTAX` / `ERR_UNKNOWN_CMD` | `REQ-FUNC-006` | Invalid |
| `TC-U-019` | `MOD-009` (`vcu_ctrl`) | Xi nhan `SIG_LEFT` / `SIG_RIGHT` nháy đúng `333 ms` + wraparound `uint32_t` | Mock `hal_led_set`; tick tại `t=0, 332, 333, 666`, và qua biên `0xFFFF_FF00 -> 0x0000_0050` | Đổi trạng thái LED đúng tại `333 ms` và qua biên wraparound 32-bit; LED còn lại giữ OFF | `REQ-FUNC-021` | FSM / Boundary |
| `TC-U-020` | `MOD-009` (`vcu_ctrl`) | `SIG_HAZARD` nháy đồng pha cả 2 LED vàng | Chuyển từ `SIG_LEFT` (đang tắt pha) sang `SIG_HAZARD`, chạy tick `333 ms` | Cả `LEFT` và `RIGHT` cùng bật/tắt đồng pha trên mọi chu kỳ | `REQ-FUNC-021` | FSM |
| `TC-U-021` | `MOD-009` (`vcu_ctrl`) | Quy tắc ưu tiên `SIG_HAZARD` | Đang `SIG_HAZARD` (không ESTOP) -> gọi `set_signal(LEFT)` & `(RIGHT)` -> gọi `(OFF)` | `LEFT`/`RIGHT` trả `ERR_HAZARD_PRIORITY`; `OFF` trả `ERR_NONE` và tắt cả 2 LED | `REQ-FUNC-022` | FSM |
| `TC-U-022` | `MOD-009` (`vcu_ctrl`) | Motor Slew-Rate Ramp tăng/giảm mượt `±5% / 50 ms` | Mock `hal_motor_set_pwm`; `set_speed(20)` rồi tick mỗi `50 ms` (`0->5->10->15->20`); sau đó `set_speed(12)` (`20->15->12`) | Gọi `hal_motor_set_pwm` chính xác từng nấc `5, 10, 15, 20` và kẹp đúng đích `12` (không vọt quá) | `REQ-FUNC-023` | FSM / Boundary |
| `TC-U-023` | `MOD-009` (`vcu_ctrl`) | Giảm tốc bình thường về `0%` chuyển Coast, KHÔNG Active Brake & LED Đỏ TẮT | Đang chạy `10%` -> `set_speed(0)` -> tick `50 ms`, `100 ms` | Tại `0%`: gọi `hal_motor_coast()`, **0** lần gọi `hal_motor_active_brake()`, LED Đỏ giữ OFF | `REQ-FUNC-024` | FSM |
| `TC-U-024` | `MOD-009` (`vcu_ctrl`) | Từ chối `target_pct > 100` & kẹp biên `CMD_STEP_SPEED` | `set_speed(101)`, `step_speed(101)`, đang `95%` gọi `step_speed(+10)`, đang `5%` gọi `step_speed(-10)` | `101` trả `ERR_OUT_OF_RANGE`; `95+10 -> 100` (`ERR_NONE`); `5-10 -> 0` (`ERR_NONE`, không underflow!) | `REQ-FUNC-024`, `016` | Boundary / Invalid |
| `TC-U-025` | `MOD-009` (`vcu_ctrl`) | Active Brake `500 ms` -> Coast, LED Đỏ `1500 ms` -> OFF, và hủy phanh khi nhận `SPD 30` | Mock `hal_motor_*`, `hal_led_set`: (a) `brake()` -> tick `499, 500, 1499, 1500 ms`; (b) `brake()` -> tại `100 ms` gửi `set_speed(30)` | (a) Gọi `active_brake()` ngay + LED Đỏ ON; tại `500 ms` gọi `coast()`; tại `1500 ms` tắt LED Đỏ. (b) Tại `100 ms` hủy phanh & tắt LED Đỏ, bắt đầu ramp lên `30%` | `REQ-FUNC-025` | FSM / Boundary |
| `TC-U-026` | `MOD-009` (`vcu_ctrl`) | `CMD_ESTOP` chốt khóa `ESTOP_LATCHED` & chặn lệnh nguy hiểm | `estop()` -> kiểm tra `telemetry.motor_state==3` ngay lúc `t=100ms` và sau `500ms` (đã nhả Coast) -> thử `set_speed(50)`, `step_speed(10)`, `brake()`, `set_signal(OFF/L/R/H)` | Tất cả bị trả `ERR_ESTOP_ACTIVE`, **0** lần gọi `hal_motor_set_pwm()`, LED Đỏ sáng liên tục kể cả sau `2000 ms`, `HAZARD` nháy `1.5 Hz` | `REQ-FUNC-026`, `027` | FSM / Safety |
| `TC-U-027` | `MOD-009` (`vcu_ctrl`) | `CMD_ESTOP_RESET` khi đang latch và khi chưa latch | (a) Đang `ESTOP_LATCHED` -> `estop_reset()` -> `set_speed(40)`; (b) Đang `SIG_LEFT` (không latch) -> `estop_reset()` | (a) Xóa latch, tắt LED Đỏ, `SIG_OFF`, Coast `0%`, `set_speed(40)` được chấp nhận; (b) Trả `ERR_NONE`, giữ nguyên `SIG_LEFT` | `REQ-FUNC-028` | FSM |
| `TC-U-028` | `MOD-007` (`master_session`) | Từ chối chuỗi BLE sai cú pháp -> không phát SPI, in lỗi Console | Mock `hal_console_write_line`, `hal_spi_m_start_transfer`; submit `"SPD 999"` | Trả `MS_ERR_PARSE_FAILED`, **0** lần gọi `hal_spi_m_*`, Console in thông báo lỗi | `REQ-FUNC-006`, `029` | Invalid |
| `TC-U-029` | `MOD-007` (`master_session`) | Hàng đợi lệnh BLE tĩnh (`8` slot) đầy trả `BUSY` | Submit 8 lệnh hợp lệ liên tiếp -> submit lệnh thứ 9 | 8 lệnh đầu trả `MS_OK`; lệnh thứ 9 trả `MS_ERR_QUEUE_FULL`, Console in `BUSY` | `REQ-FUNC-007`, `029` | Boundary |
| `TC-U-030` | `MOD-007` (`master_session`) | BLE Disconnect Fail-Safe vượt hàng đợi đầy | (a) Đầy `8/8` queue, `vehicle_assumed_moving=true` -> gọi `on_ble_disconnect()`; (b) Khi đã xác nhận `speed==0` -> `on_ble_disconnect()` | (a) Gửi ngay `CMD_ESTOP` ở lượt `IDLE` kế tiếp (ưu tiên trên queue thường) & in `[FAILSAFE]`; (b) Không phát `CMD_ESTOP` thừa | `REQ-FUNC-009`, `029` | Safety / Fault |
| `TC-U-031` | `MOD-007` (`master_session`) | Luồng chuẩn Write -> `CS >= 50 µs` -> `SLAVE_RDY` -> Read 2 chặng -> Console & BLE Notify | Mock `hal_spi_m_*`, `hal_delay_us(50)`, `hal_console`, `hal_ble_notify`; trả `ACK` hợp lệ khớp `SEQ` | Kiểm tra thứ tự gọi: `clear_rdy -> cs_assert -> delay_us(50) -> tx -> cs_deassert -> wait rdy -> cs_assert -> delay_us(50) -> read 5B -> read LEN+2 -> cs_deassert -> console [RESULT] -> ble_notify` | `REQ-FUNC-003`, `011`, `019`, `029` | FSM |
| `TC-U-032` | `MOD-007` (`master_session`) | Hủy đọc ngay khi byte đầu chặng Read 1 khác `0xA5` (`0xFF`/`0x00`) | Mock Chặng 1 trả `[0xFF, 0xFF, 0xFF, 0xFF, 0xFF]` | Nhả `CS=HIGH` ngay (KHÔNG gọi Chặng 2 Read Body), chuyển Retry giữ nguyên `SEQ` | `REQ-FUNC-018` | Fault / FSM |
| `TC-U-033` | `MOD-007` (`master_session`) | Timeout chờ `SLAVE_RDY` (`300 ms`) & Retry tối đa `2` lần (tổng 3 lần) | Mock `take_slave_rdy_flag()` luôn `false`; bước tick qua `300 ms` × 3 lần | Gửi đúng 3 lần với **cùng 1 `SEQ`**, sau lần 3 in `[ERROR] ... TIMEOUT` và quay về `IDLE` | `REQ-FUNC-019`, `029` | Fault / FSM |
| `TC-U-034` | `MOD-007` (`master_session`) | Phản hồi sai `CRC-16` hoặc lệch `SEQ` kích hoạt Retry giữ nguyên `SEQ` | Mock Chặng 2 trả `CRC` sai ở lần 1, `SEQ` lệch ở lần 2, hợp lệ ở lần 3 | Lần 3 thành công trả `ACK`, `stats.retry_count == 2`, `stats.crc_err_count >= 1` | `REQ-FUNC-019` | Fault / FSM |
| `TC-U-035` | `MOD-010` (`slave_handler`) | Xử lý đủ 8 `CMD`, `CMD_UNKNOWN`, `INVALID_LEN` và nạp TX `arm_tx_frame` | Feed từng khung `REQ` vào mock `hal_spi_s_pop_rx_byte` | Trả đúng khung `ACK`/`NACK` (`ERR_UNKNOWN_CMD`, `ERR_INVALID_LEN`), gọi `hal_spi_s_arm_tx_frame` với byte 0 = `0xA5` | `REQ-FUNC-016` | Functional / Invalid |
| `TC-U-036` | `MOD-010` (`slave_handler`) | Tính **Idempotent** trên `CMD_STEP_SPEED` (`SPD +`) khi trùng `SEQ` | Gửi `REQ (SEQ=7, CMD_STEP_SPEED, +10)` 2 lần liên tiếp | `target_pct` chỉ tăng **đúng 1 lần (+10%)**, lần 2 replay nguyên bản tin `ACK` cũ; gửi tiếp `SEQ=0` đầu tiên sau boot vẫn thực thi nhờ `last_seq_valid=false` | `REQ-FUNC-020` | Safety / Boundary |
| `TC-U-037` | `MOD-010` (`slave_handler`) | Khung sai CRC không ghi đè `last_seq`, thu gom cờ lỗi HW (`OVR`/`MODF`/`RX_OVF`) & reset decoder khi `CS` lên | Mock `consume_hw_faults()` trả `SPI_OVR`, `get_rx_overflow_count()` tăng, `take_cs_rising_event()` = `true` | `CMD_GET_TELEMETRY` phản ánh đủ bit `fault_flags`; decoder reset sạch về `WAIT_SOF` sau `CS` rising | `REQ-FUNC-017`, `020`, `REQ-NFR-006` | Fault |
| `TC-U-038` | Toàn bộ 6 `MOD` lõi | Kiểm tra CppUTest Memory Leak Detector, `extern "C"`, `0` header hãng & `0` warning | Build toàn bộ Host test với `-Wall -Wextra -Werror` + `cppcheck` + CppUTest leak plugin | `0` compiler warnings, `0` `cppcheck` errors, **`0 memory leaks`**, không phụ thuộc header ESP/STM32 | `REQ-NFR-001`, `009`, `010` | Quality / NFR |

---

## 3. Danh mục Kiểm thử Tích hợp (Level 2 — Host Loopback & Fault Injection)

Môi trường: `test/host/integration/test_master_slave_loopback.cpp` kết nối trực tiếp **`master_session` ↔ `fake_spi_bus` (kèm `ring_buffer` TX/RX thật & mô phỏng `CS`/`SLAVE_RDY` EXTI) ↔ `slave_handler` ↔ `vcu_ctrl`**.

| TC ID | Modules tham gia | Kịch bản tích hợp | Tác nhân bơm lỗi (Stimulus) | Kết quả kỳ vọng | REQ |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `TC-I-001` | `ring_buffer`, `fake_spi_bus`, `slave_handler` | Đầy RX `ring_buffer` trên Slave (Overflow policy) | Bơm `150` byte nhiễu liên tiếp vào `spi_rx_rb` (`128 B`) trước khi gửi khung `CMD_GET_TELEMETRY` hợp lệ sau cạnh lên `CS` | `overflow_count > 0`, không crash/tràn RAM, decoder resync sau `CS` lên, `STAT` báo bật bit `FAULT_BIT_RX_BUF_OVF` | `REQ-FUNC-012`, `014`, `REQ-NFR-006` |
| `TC-I-002` | `ble_cmd_parser`, `master_session`, `slave_handler`, `vcu_ctrl` | Chuỗi 8 lệnh BLE dồn liên tiếp trong hàng đợi (Queue burst) | Đẩy liên tiếp `PING`, `SIG L`, `SPD 20`, `SPD +`, `STAT`, `BRAKE`, `SPD 30`, `STAT` + lệnh thứ 9 | 8 lệnh chạy tuần tự đúng `SEQ` `1..8`, kết quả cuối `target=30%`; lệnh thứ 9 bị từ chối `BUSY` không làm hỏng 8 lệnh trước | `REQ-FUNC-007`, `016`, `025` |
| `TC-I-003` | `master_session`, `spi_proto`, `slave_handler`, `vcu_ctrl` | Giao dịch đầy đủ toàn bộ 8 mã `CMD` & nghiệp vụ E-Stop Interlock | Chạy kịch bản: `PING -> SIG H -> SIG L (NACK) -> SPD 50 -> ESTOP -> SPD 40 (NACK) -> RESET -> STAT` | Mọi `ACK`/`NACK` (`ERR_HAZARD_PRIORITY`, `ERR_ESTOP_ACTIVE`) khớp chính xác 100%, trạng thái cuối `SIG_OFF`, `COAST_STOP`, `0%` | `REQ-FUNC-016`, `022`, `026`–`028` |
| `TC-I-004` | `master_session`, `fake_spi_bus`, `slave_handler` | Bơm lỗi giao thức: Lật 1 bit CRC trên MISO, đứt dây MISO (`0xFF`), mất `SLAVE_RDY` | (a) Lật 1 bit byte payload ở lần đọc 1; (b) Ép byte 0 MISO = `0xFF` ở lần 1; (c) Chặn `SLAVE_RDY` suốt 3 lần | (a),(b) Master hủy/phát hiện lỗi, Retry giữ nguyên `SEQ` và thành công ở lần 2; (c) Timeout đúng `3 × 300 ms`, báo `[ERROR]`, không treo | `REQ-FUNC-018`, `019` |
| `TC-I-005` | `fake_spi_bus`, `spi_proto`, `slave_handler` | Lỗi khung cắt cụt + Framing error + Phục hồi dây nóng | Cắt `CS` lên giữa chừng khi mới truyền 4 byte `REQ` + gắn cờ `SPI_OVR`, sau đó gửi `CMD_PING` mới | Decoder reset sạch tại cạnh lên `CS`, giao dịch `CMD_PING` kế tiếp thành công ngay (`<= 1` giao dịch) | `REQ-FUNC-017`, `REQ-NFR-006` |
| `TC-I-006` | `master_session`, `slave_handler`, `vcu_ctrl` | Chuỗi BLE Disconnect Fail-Safe End-to-End | Cho xe chạy `SPD 60` (`current_pct` lên `60%`), nạp đầy 8 lệnh rác vào queue rồi kích `on_ble_disconnect()` | `master_session` đẩy `CMD_ESTOP` ưu tiên xuống `slave_handler` -> `vcu_ctrl` lập tức Active Brake, chốt `ESTOP_LATCHED`, bật `SIG_HAZARD` | `REQ-FUNC-009`, `026` |
| `TC-I-007` | `master_session`, `fake_spi_bus`, `slave_handler`, `vcu_ctrl` | Chống thực thi trùng (`Idempotency`) khi mất `ACK` trên `SPD +` | Xe ở `SPD 40`; gửi `SPD +` (`SEQ=10`); `fake_spi_bus` cho MCU2 thực thi xong nhưng **làm hỏng CRC trên đường MISO** ở lần Read 1 | Master Retry gửi lại đúng `SEQ=10`; MCU2 phát hiện trùng `(SEQ=10, CMD_STEP_SPEED)`, trả lại `ACK` cache -> tốc độ mục tiêu đúng **`50%` (KHÔNG phải `60%`)** | `REQ-FUNC-020` |
| `TC-I-008` | `fake_spi_bus`, `master_session`, `slave_handler` | Bàn giao giả lập ISR -> RingBuffer -> Main/Task & kiểm tra race `SLAVE_RDY` khi Retry | Giả lập `SLAVE_RDY` còn treo `HIGH` từ phiên chưa đọc trước khi Master bắt đầu Write Retry | Cạnh xuống `CS` kéo `SLAVE_RDY=LOW` ngay (`ADR-002`); Master không bị đọc nhầm khung cũ | `REQ-FUNC-012`, `013` |

---

## 4. Kế hoạch Đo kiểm Phần cứng / HIL (Level 3 — Hardware-in-the-Loop & Bench Plan)

| TC ID | Mục tiêu kiểm thử | Thiết bị & Thiết lập (Setup / Instrument) | Quy trình thực hiện (Procedure) | Tiêu chí Đạt / Không đạt (Pass/Fail Criteria) | REQ |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `TC-H-001` | Quảng bá BLE, Kết nối & GATT Read/Write/Notify | ESP32 + PC (`idf.py monitor`) + Smartphone (Simplicity Connect) | Quét BLE, kết nối `FW_MINI_VCU`, bật Notify trên `Status Char`, ghi `PING` vào `Command Char` | Thấy tên `FW_MINI_VCU`, kết nối không cần PIN, nhận `ACK` trên Console & chuỗi Notify trên điện thoại | `REQ-FUNC-001`, `002`, `003` |
| `TC-H-002` | Dạng sóng vật lý SPI Mode 0, tốc độ SCK, `CS setup >= 50 µs` & Read 2 chặng | Logic Analyzer 8 kênh nối 5 đường (`SCK`, `MOSI`, `MISO`, `CS`, `SLAVE_RDY`) + `GND` | Gửi `SPD 60` và `STAT` ở `SCK=250 kHz` (và kiểm thử mở rộng ở `100 kHz`, `1 MHz`); giải mã SPI Mode 0 trên phần mềm LA | `CPOL=0, CPHA=0`, MSB First; `t_CS_setup >= 50 µs` ở cả pha Write & Read; `SLAVE_RDY` hạ `LOW` ngay tại cạnh xuống `CS`; thấy đúng byte `0xA5` ở byte 0 MISO & 2 chặng Read dưới 1 xung `CS=LOW` | `REQ-FUNC-010`, `011`, `012` |
| `TC-H-003` | Độ trễ ngắt (`SPI1_IRQ`, `EXTI4`) & WCET vòng lặp chính dưới tải tối đa | Oscilloscope 2 kênh + chân GPIO debug toggle vào/ra `SPI1_IRQHandler`, `EXTI4_IRQHandler` và `main_superloop` | Bắn lệnh liên tục tại `SCK = 1 MHz` trong khi motor đang ramp và Hazard đang nháy | **`SPI1_IRQHandler <= 3.0 µs`** (`< 8 µs` chu kỳ byte); **`EXTI4_IRQHandler <= 2.0 µs`**; `main_superloop <= 250 µs`; `0` cờ `OVR` | `REQ-FUNC-013`, `REQ-NFR-004` |
| `TC-H-004` | Độ chính xác tần số PWM & Jitter định thời VCU | Logic Analyzer / Oscilloscope đo `PA8` (`PWMA`), `PB12/13` (LED Vàng), `PB14` (LED Đỏ), `PB1/PB10` (`AIN1/AIN2`) | Đo khi chạy: (1) `SIG H` 10 chu kỳ; (2) `SPD 0 -> 100` ramp; (3) `BRAKE` từ `80%` | PWM `10 kHz ± 1%` (`9.9–10.1 kHz`); xi nhan `333 ms ± 5 ms` đồng pha 2 kênh; bước ramp `50 ms ± 2 ms`; Active Brake (`AIN1=AIN2=1`) `500 ms ± 5 ms` rồi Coast (`0,0`); LED Đỏ `1500 ms ± 10 ms` | `REQ-FUNC-021`, `023`, `025`, `REQ-NFR-005` |
| `TC-H-005` | Độ trễ tổng End-to-End (BLE -> Console) | Simplicity Connect + `idf.py monitor` (có `tick_ms`) + Logic Analyzer | Thực hiện 20 lệnh liên tiếp (`PING`, `SPD 50`, `STAT`, `SIG L`, `BRAKE`), ghi nhận `RTT` SPI và thời gian từ `RX_CMD` đến `[RESULT]` | 20/20 lệnh có tổng độ trễ **`<= 500 ms`** (kỳ vọng `< 30 ms` với `0` retry) | `REQ-NFR-003` |
| `TC-H-006` | Cách ly nguồn `VMOT`, Sụt áp Brownout (`PVD` / `BOD`) & Khởi động an toàn | Nguồn rời `VMOT` (`9V`, tụ `470 µF // 100 nF`) + Nguồn chỉnh áp cho STM32 `3.3V` + Oscilloscope đo rail `3.3V` & `STBY`/`AIN1`/`AIN2` | (a) Cho motor chạy `100%` rồi bấm `BRAKE` lặp `20 lần`; (b) Hạ nguồn logic STM32 xuống `< 2.9V` rồi cấp lại `3.3V` | (a) **`0` lần reset** MCU, không sụt rail `3.3V` quá `150 mV`, `0` lỗi SPI; (b) `PVD` ngắt cầu H (`STBY=LOW`, `Coast`) trong `< 5 µs`; khi cấp lại, MCU2 đạt safe state trong `<= 50 ms` và `STAT` báo `FAULT_BIT_WDT_OR_BOR_RESET` | `REQ-NFR-007`, `008` |
| `TC-H-007` | Watchdog Reset (`IWDG` STM32 & `TWDT` ESP32) và Phục hồi | ST-Link V2 Debugger / build cờ test kích treo superloop hoặc halt CPU | Kích lỗi treo vòng lặp chính trên STM32 (khi motor đang chạy `50%`) và trên ESP32; đo thời gian reset & log sau khởi động | STM32 tự reset sau `~1000 ms`, motor dừng về `Coast 0%`, `STAT` báo bit `WDT_OR_BOR_RESET`; ESP32 tự reset sau `~5000 ms`, Console in `[BOOT] RESET_REASON=TASK_WDT` và tự quảng bá lại `FW_MINI_VCU` | `REQ-NFR-008` |
| `TC-H-008` | Kịch bản Nghiệm thu End-to-End chuẩn (Demo Acceptance) | Toàn hệ thống hoàn chỉnh + Simplicity Connect + PC Console | Chạy đúng chuỗi: `PING` → `SIG L` → `SPD 50` → `SPD +` (`60%`) → `BRAKE` → `SPD 40` → `ESTOP` → `SPD 50` (`NACK: ERR_ESTOP_ACTIVE`) → `RESET` → `STAT` | Đúng 100% hành vi đèn, motor, Console `[tick_ms][RESULT/ERROR]` và phản hồi `STAT` ở từng bước | `REQ-FUNC-021`–`029` |
| `TC-H-009` | BLE Re-advertising (`<= 1000 ms`) & Disconnect Fail-Safe thực tế | Toàn hệ thống + Smartphone + đồng hồ bấm giờ / Console `tick_ms` | Cho motor chạy `SPD 40` → tắt Bluetooth đột ngột trên điện thoại → quan sát motor/đèn/Console → bật lại Bluetooth quét & kết nối lại | Phát hiện disconnect trong `<= 2500 ms`; motor phanh khựng ngay, bật LED Đỏ & `HAZARD`, Console in `[FAILSAFE] BLE disconnected -> Sent CMD_ESTOP`; MCU1 phát quảng bá lại trong `<= 1000 ms` sau disconnect; kết nối lại `RESET` chạy bình thường | `REQ-FUNC-008`, `009`, `029` |
| `TC-H-010` | Rút nóng & Cắm lại dây `MISO` / `SLAVE_RDY` (Fault Recovery) | Toàn hệ thống + Logic Analyzer + Console | (1) Rút dây `MISO`, gửi `PING` → quan sát Retry/Timeout; (2) Cắm lại dây `MISO`, gửi `STAT`; (3) Lặp lại với dây `SLAVE_RDY` | Khi rút dây: Retry đúng 2 lần rồi báo `[ERROR]` sạch, **không treo** MCU1 hay MCU2; sau khi cắm lại: lệnh kế tiếp (`<= 1` giao dịch) trả `ACK` thành công ngay | `REQ-FUNC-012`, `018`, `019`, `REQ-NFR-006` |
| `TC-H-011` | Kiểm tra Ngân sách Bộ nhớ & Stack High-Water Mark | `arm-none-eabi-size`, file `.map`, `.su` (STM32); `idf.py size`, `uxTaskGetStackHighWaterMark()` (ESP32) | Đo sau khi chạy toàn bộ kịch bản tải nặng `TC-H-008`..`010` | STM32: RAM `<= 12 KB` (`<= 60%`), Flash `<= 38 KB` (`<= 60%`), `_Min_Heap_Size == 0`, stack đỉnh `< 1024 B / 2048 B`; ESP32: app static RAM `<= 16 KB`, stack dư `vcu_master_task >= 30%`; `0` warning biên dịch | `REQ-NFR-001`, `002`, `010` |
| `TC-H-012` | Kiểm thử Bền bỉ (Stress / Soak Test — `30 phút`) | Toàn hệ thống + script/lệnh gửi chu kỳ liên tục (`SPD 20/80`, `SPD +/-`, `SIG L/R/H/OFF`, `BRAKE`, `STAT` mỗi `2 giây` suốt `30 phút` = `~900` giao dịch) | Chạy liên tục `30 phút`, theo dõi bộ đếm `stats`, `fault_flags`, nhiệt độ TB6612FNG và stack high-water mark | **0** lần reset ngoài ý muốn (WDT/BOD), **0** treo giao tiếp, tỷ lệ `ACK` `>= 99.5%`, `overflow_count == 0`, stack high-water mark ổn định không trôi, TB6612FNG không quá nhiệt | `REQ-NFR-001`, `003`, `005`, `006`, `007`, `008` |

### Checklist Bắt buộc của Tầng HIL
- [ ] Đã đo Jitter điều khiển và WCET dưới tải tối đa (`TC-H-003`, `TC-H-004`).
- [ ] Đã ghi nhận Stack High-Water Mark trên cả STM32 (`.su` + watermark pattern `0xDEADBEEF`) và ESP32 (`uxTaskGetStackHighWaterMark`) (`TC-H-011`).
- [ ] Đã kiểm thử sụt áp/ngắt nguồn & Watchdog reset (`TC-H-006`, `TC-H-007`) *(lưu ý: không ghi NVM ở v1 nên không có bài test power-cycle giữa NVM write)*.
- [ ] Đã kiểm thử rút nóng dây bus SPI & ngắt BLE đột ngột (`TC-H-009`, `TC-H-010`).

---

## 5. Ma trận Truy vết Hoàn chỉnh (`REQ -> MOD -> TC`)

| REQ ID | MOD ID | Test Cases (`TC-xxx`) | Trạng thái độ phủ |
| :--- | :--- | :--- | :---: |
| `REQ-FUNC-001` | `MOD-008`, `MOD-011` | `TC-H-001` | Covered |
| `REQ-FUNC-002` | `MOD-008`, `MOD-011` | `TC-H-001` | Covered |
| `REQ-FUNC-003` | `MOD-004`, `MOD-008`, `MOD-011` | `TC-U-031`, `TC-H-001` | Covered |
| `REQ-FUNC-004` | `MOD-006` | `TC-U-014` | Covered |
| `REQ-FUNC-005` | `MOD-006` | `TC-U-015`, `TC-U-016` | Covered |
| `REQ-FUNC-006` | `MOD-006`, `MOD-007` | `TC-U-017`, `TC-U-018`, `TC-U-028` | Covered |
| `REQ-FUNC-007` | `MOD-007` | `TC-U-029`, `TC-I-002` | Covered |
| `REQ-FUNC-008` | `MOD-008`, `MOD-011` | `TC-H-009` | Covered |
| `REQ-FUNC-009` | `MOD-007`, `MOD-008` | `TC-U-030`, `TC-I-006`, `TC-H-009` | Covered |
| `REQ-FUNC-010` | `MOD-004`, `005`, `011`, `012` | `TC-H-002` | Covered |
| `REQ-FUNC-011` | `MOD-003`, `004`, `007`, `011` | `TC-U-031`, `TC-H-002` | Covered |
| `REQ-FUNC-012` | `MOD-004`, `005`, `011`, `012` | `TC-I-001`, `TC-I-008`, `TC-H-002`, `TC-H-010` | Covered |
| `REQ-FUNC-013` | `MOD-004`, `005`, `011`, `012` | `TC-I-008`, `TC-H-003` | Covered |
| `REQ-FUNC-014` | `MOD-001` | `TC-U-001`–`005`, `TC-I-001` | Covered |
| `REQ-FUNC-015` | `MOD-002` | `TC-U-006`–`010` | Covered |
| `REQ-FUNC-016` | `MOD-002`, `MOD-010` | `TC-U-007`, `TC-U-013`, `TC-U-024`, `TC-U-035`, `TC-I-002`, `TC-I-003` | Covered |
| `REQ-FUNC-017` | `MOD-002`, `MOD-010` | `TC-U-009`–`012`, `TC-U-037`, `TC-I-005` | Covered |
| `REQ-FUNC-018` | `MOD-007` | `TC-U-032`, `TC-I-004`, `TC-H-010` | Covered |
| `REQ-FUNC-019` | `MOD-007` | `TC-U-031`, `TC-U-033`, `TC-U-034`, `TC-I-004`, `TC-H-010` | Covered |
| `REQ-FUNC-020` | `MOD-010` | `TC-U-036`, `TC-U-037`, `TC-I-007` | Covered |
| `REQ-FUNC-021` | `MOD-009`, `MOD-005`, `MOD-012` | `TC-U-019`, `TC-U-020`, `TC-H-004`, `TC-H-008` | Covered |
| `REQ-FUNC-022` | `MOD-009` | `TC-U-021`, `TC-I-003`, `TC-H-008` | Covered |
| `REQ-FUNC-023` | `MOD-009`, `MOD-005`, `MOD-012` | `TC-U-022`, `TC-H-004`, `TC-H-008` | Covered |
| `REQ-FUNC-024` | `MOD-009` | `TC-U-023`, `TC-U-024`, `TC-H-008` | Covered |
| `REQ-FUNC-025` | `MOD-009`, `MOD-005`, `MOD-012` | `TC-U-025`, `TC-I-002`, `TC-H-004`, `TC-H-008` | Covered |
| `REQ-FUNC-026` | `MOD-009`, `MOD-005`, `MOD-012` | `TC-U-026`, `TC-I-003`, `TC-I-006`, `TC-H-008` | Covered |
| `REQ-FUNC-027` | `MOD-009` | `TC-U-026`, `TC-I-003`, `TC-H-008` | Covered |
| `REQ-FUNC-028` | `MOD-009` | `TC-U-027`, `TC-I-003`, `TC-H-008` | Covered |
| `REQ-FUNC-029` | `MOD-004`, `MOD-007`, `MOD-011` | `TC-U-028`–`031`, `TC-U-033`, `TC-H-008`, `TC-H-009` | Covered |
| `REQ-NFR-001` | `MOD-001`–`012` | `TC-U-004`, `TC-U-038`, `TC-H-011`, `TC-H-012` | Covered |
| `REQ-NFR-002` | `MOD-001`–`012` | `TC-H-011` | Covered |
| `REQ-NFR-003` | `MOD-007`, `MOD-011`, `MOD-012` | `TC-H-005`, `TC-H-012` | Covered |
| `REQ-NFR-004` | `MOD-001`, `MOD-011`, `MOD-012` | `TC-H-003` | Covered |
| `REQ-NFR-005` | `MOD-009`, `MOD-012` | `TC-H-004`, `TC-H-012` | Covered |
| `REQ-NFR-006` | `MOD-007`, `MOD-010`, `MOD-012` | `TC-U-037`, `TC-I-001`, `TC-I-005`, `TC-H-010`, `TC-H-012` | Covered |
| `REQ-NFR-007` | `MOD-012` (Phần cứng nguồn) | `TC-H-006`, `TC-H-012` | Covered |
| `REQ-NFR-008` | `MOD-005`, `MOD-011`, `MOD-012` | `TC-H-006`, `TC-H-007`, `TC-H-012` | Covered |
| `REQ-NFR-009` | `MOD-001`–`010` | `TC-U-038` | Covered |
| `REQ-NFR-010` | `MOD-001`–`012` | `TC-U-038`, `TC-H-011` | Covered |

- **Khoảng trống độ phủ (Coverage Gaps):** **`0` (0 / 39 yêu cầu bị thiếu TC).**

---

## 6. Sổ theo dõi Lỗi & Tiêu chí Nghiệm thu Phát hành (Defect Log & Release Exit Criteria)

| Defect ID | TC liên quan | Mức độ (Critical/Major/Minor) | Mô tả lỗi | Trạng thái |
| :--- | :--- | :--- | :--- | :--- |
| *(Chưa phát sinh — cập nhật khi chạy M1–M4)* | — | — | — | — |

### Tiêu chí Phát hành / Bảo vệ Đồ án (Release Exit Criteria)
1. **100%** các Test Case bắt buộc PASS (`38/38` Unit, `8/8` Integration, `12/12` HIL).
2. Độ phủ nhánh/dòng mã nguồn lõi đạt `>= 90%`, **`0` memory leaks** trên CppUTest.
3. **`0`** defect mức `Critical` hoặc `Major` còn mở; **`0`** compiler warnings (`-Wall -Wextra`) & `cppcheck` sạch.
4. Đủ bằng chứng phần cứng: ảnh chụp Logic Analyzer 5 kênh (`SCK/MOSI/MISO/CS/SLAVE_RDY`), báo cáo RAM/Flash/Stack, và video/log Console chạy trọn vẹn `TC-H-008`, `TC-H-009`, `TC-H-010`.

---

## 7. Kết quả Tự kiểm tra Gate 5 (`firmware-review-checklist.md`)

| Mục kiểm tra Gate 5 | Kết quả | Ghi chú |
| :--- | :---: | :--- |
| Mọi `REQ-xxx` ánh xạ tới ít nhất 1 `TC-xxx`; báo cáo rõ khoảng trống | **PASS** | 39/39 `REQ` được phủ kín (`0` coverage gap). |
| Unit tests chạy trên Host với HAL mocks; phủ biên, input lỗi, FSM, fault injection | **PASS** | `TC-U-001`..`038` dùng CppUTest + CppUMock + Memory Leak Detector. |
| Integration tests phủ đầy queue/ring-buffer, protocol timeout, framing error, ISR-to-task handoff | **PASS** | `TC-I-001`..`008` dùng `fake_spi_bus.cpp` nối vòng Master ↔ Slave. |
| HIL/bench tests nêu rõ thiết bị, thiết lập, tác nhân, phép đo và ngưỡng Pass/Fail | **PASS** | `TC-H-001`..`012` có đủ thiết bị & chỉ số định lượng. |
| Có kiểm thử mất nguồn, brownout, watchdog reset và phục hồi | **PASS** | `TC-H-006` (`PVD 2.9V`, Active Brake `VMOT`) & `TC-H-007` (`IWDG`, `TWDT`). |
| Có kiểm thử thời gian: độ trễ ngắt, jitter, WCET dưới tải | **PASS** | `TC-H-003` (`SPI1_IRQ <= 3 µs`), `TC-H-004` (jitter), `TC-H-005` (E2E `<= 500 ms`). |
| Có thời lượng stress/soak test và tiêu chí kết thúc | **PASS** | `TC-H-012`: soak test `30 phút` (`~900` giao dịch) kèm tiêu chí định lượng. |
| Ma trận truy vết cuối cùng `REQ -> MOD -> TC` hoàn chỉnh | **PASS** | Mục 5 phủ đủ 39/39 yêu cầu. |
