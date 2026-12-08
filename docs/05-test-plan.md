# Verification and Test Plan — Dual-MCU Mini-VCU (V1.1)

Version: 1.1 | Status: Final | Date: 2026-12-08
**Owner:** QA / Test Engineer (100% chuyên trách kiểm thử — CppUTest + CppUMock + HIL)

---

## 1. Verification Strategy

| Level | Environment | Binary / Tools | Scope |
| :--- | :--- | :--- | :--- |
| **Level 1 — Unit** | Host PC (WSL2 / MSYS2 / Linux) | `unit_test_runner` (**CppUTest + CppUMock**, CMake/CTest, `gcov`/`lcov`, Memory Leak Detector) | 100% 6 module trong `shared/src/` (`ring_buffer`, `spi_proto`, `ble_cmd_parser`, `vcu_ctrl`, `master_session`, `slave_handler`) tách phần cứng qua 7 file trong `tests/mocks/` |
| **Level 2 — Integration** | Host PC | `integration_test_runner` (**CppUTest + `fake_spi_wire`** — tách binary riêng tránh đụng Link-time seam) | Nối vòng `ble_cmd_parser` -> `master_session` <-> `slave_handler` <-> `vcu_ctrl`; kiểm tra đủ 5 lệnh, ring-buffer overflow, 1-bit CRC flip + Retry + Idempotency, race condition `MOSI[0]`, đứt dây `MISO` |
| **Level 3 — HW / HIL** | Mạch đục lỗ thật (ESP32 + STM32 + TB6612FNG + Motor + OLED SSD1306) | Logic Analyzer 8 kênh (3.3V), Nguồn rời `VMOT`, ST-Link V2, Simplicity Connect, `idf.py monitor` | Dạng sóng SPI Mode 0, độ trễ ngắt/RTT khi đang vẽ OLED, PWM 10 kHz & ramp, hiển thị OLED Kiểu A + MSSV, rút nóng `MISO`, cấp nguồn lại, kiểm toán RAM/Flash/Zero-Float, Soak test |

### Entry / Exit Criteria
- **Level 1 Exit:** `100%` Unit Test Cases (`TC-U-001..017`) pass trong `unit_test_runner`, `0 memory leaks`, `0 compiler warnings` (`-Wall -Wextra -Werror`), line coverage `>= 90%` trên `shared/src/`.
- **Level 2 Exit:** `100%` Integration & Fault-Injection Test Cases (`TC-I-001..005`) pass trong `integration_test_runner` với `0 memory leaks`.
- **Level 3 Exit:** `100%` HIL Test Cases (`TC-H-001..009`) pass trên mạch đục lỗ, lưu ảnh chụp Logic Analyzer 5 kênh và log Console vào `docs/`.

---

## 2. Level 1 — Unit Test Cases (`unit_test_runner`, Host PC)

| TC ID | Module | Description | Input / Mock Setup | Expected Result | REQ | Type |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `TC-U-001` | `MOD-001` (`ring_buffer`) | Init kiểm tra tham số NULL và capacity không phải lũy thừa của 2 | `rb_init(NULL,...)`, `cap=0`, `cap=100`, `cap=128` | Trả `RB_ERR_INVALID_ARG`, `RB_ERR_BAD_CAPACITY`; `cap=128` trả `RB_OK` | `REQ-FUNC-008`, `REQ-NFR-009` | invalid / boundary |
| `TC-U-002` | `MOD-001` (`ring_buffer`) | Push/Pop/Peek chuẩn & Wrap-around qua biên cuối mảng | Push 100 B, pop 80 B, push tiếp 108 B (vượt biên 128), pop hết | Thứ tự FIFO chính xác 100%, `rb_peek` không làm thay đổi `count` | `REQ-FUNC-008` | boundary |
| `TC-U-003` | `MOD-001` (`ring_buffer`) | Tràn bộ đệm (Overflow policy) & Reset | Push 128 B (đầy), push thêm 3 B nữa; sau đó `rb_reset()` | 3 lần cuối trả `RB_ERR_FULL`, 128 B cũ không bị ghi đè, `overflow_count == 3`; `rb_reset` đưa `count == 0` | `REQ-FUNC-008`, `REQ-NFR-001` | fault / boundary |
| `TC-U-004` | `MOD-002` (`spi_proto`) | Kiểm chứng vectơ chuẩn `CRC-16/CCITT-FALSE` | Input `"123456789"` (`9 bytes`), `len=0` | Trả đúng **`0x29B1`** cho `"123456789"`, trả `0xFFFF` cho `len=0` | `REQ-FUNC-009` | boundary |
| `TC-U-005` | `MOD-002` (`spi_proto`) | Encode/Decode vòng tròn cho đủ 5 mã `CMD` (`0x01..0x05`) & 7 mã `NACK` | Đóng gói `REQ`/`ACK`/`NACK` (gồm `CMD_GET_STAT` `LEN=5`) -> nạp từng byte vào parser | `PROTO_PARSE_FRAME_OK`, mọi trường `ver/type/seq/cmd/len/payload` khớp 100%, mọi `ACK/NACK <= 16 B` | `REQ-FUNC-009`, `010` | functional |
| `TC-U-006` | `MOD-002` (`spi_proto`) | Bỏ qua rác `0x00`/`0xFF` trước `SOF`, phát hiện lỗi `VER`, `TYPE`, `LEN > 32`, `CRC` sai | Bơm `[0xFF, 0x00, 0xA5, ...]`, đổi `VER=0x2`, `TYPE=0x4`, `LEN=33`, lật 1 bit payload | Bỏ qua rác trước `0xA5`; trả đúng `ERR_BAD_VER`, `ERR_BAD_LEN`, `ERR_BAD_CRC` và tự reset về `WAIT_SOF` | `REQ-FUNC-011` | fault / FSM |
| `TC-U-007` | `MOD-002` (`spi_proto`) | Khung cắt cụt & Reset FSM khi có cạnh lên `CS` | Nạp nửa khung (4 bytes) -> gọi `spi_parser_reset()` -> nạp khung hợp lệ mới | Khung mới parse ra `PROTO_PARSE_FRAME_OK` sạch không bị trượt byte | `REQ-FUNC-011` | FSM / fault |
| `TC-U-008` | `MOD-003` (`ble_cmd_parser`) | Parse hợp lệ không phân biệt hoa/thường, khoảng trắng, `\r\n`, **không có `'\0'`** | Buffer raw không kết thúc `\0`: `"  spd 60\r\n"`, `"SpD +"`, `"spd -"`, `"stop"`, `"STAT"`, `"ping"` | Trả `BLE_PARSE_OK`, đúng `spi_cmd_t` (`0x01..0x05`) và payload (`60`, `+10`, `-10`) | `REQ-FUNC-003` | functional |
| `TC-U-009` | `MOD-003` (`ble_cmd_parser`) | Từ chối đầu vào BLE sai cú pháp, rỗng, ngoài biên, quá dài (`> 32 B`) | `""`, `"   "`, chuỗi 33 B, `"SPD 150"`, `"SPD -5"`, `"SPD abc"`, `"FOO"`, `NULL` | Trả đúng `EMPTY`, `TOO_LONG`, `OUT_OF_RANGE`, `SYNTAX`, `INVALID_ARG` | `REQ-FUNC-003`, `004` | invalid / boundary |
| `TC-U-010` | `MOD-007` (`vcu_ctrl`) | Motor PWM Slew-Rate Ramp (`±5% / 50 ms`), Coast khi về `0%`, và chặn `> 100` | CppUMock `hal_motor`: `set_speed(20)` tick mỗi `50 ms`; `set_speed(0)` tick về `0%`; `set_speed(101)` | `hal_motor_set_pwm_pct` gọi `5, 10, 15, 20`; giảm về 0 gọi `hal_motor_set_coast()` + `MOTOR_STATE_STOP`; `101` trả `SPI_NACK_OUT_OF_RANGE` | `REQ-FUNC-013` | FSM / boundary |
| `TC-U-011` | `MOD-007` (`vcu_ctrl`) | `SPD +`/`-` kẹp biên `0..100%`, `CMD_STOP` về Coast ngay, và quy đổi `km/h` số nguyên | Từ `95%` `step_speed(+10)`; từ `5%` `step_speed(-10)`; đang `60%` gọi `vcu_ctrl_stop()`; kiểm tra `vcu_ctrl_pct_to_kmh(0/50/60/70/100)` | Kẹp chuẩn `100%` & `0%`; `stop()` đặt ngay `cur=tgt=0` + `hal_motor_set_coast()`; `km/h` trả chính xác `0, 60, 72, 84, 120` | `REQ-FUNC-013`, `014`, `REQ-NFR-005` | boundary / functional |
| `TC-U-012` | `MOD-007` (`vcu_ctrl`) | Điều tiết OLED `hal_oled_render_speed()` mỗi `100 ms` chỉ khi tốc độ thay đổi (`oled_dirty`) | CppUMock `hal_oled`: đặt `SPD 20`, tiến tick `50, 99, 100, 200, 300, 400 ms` (sau `200 ms` tốc độ đã đứng yên ở `20%`) | `hal_oled_render_speed` chỉ được gọi tại mốc `>= 100 ms` khi `oled_dirty == true`; không gọi thừa khi tốc độ không đổi | `REQ-FUNC-014`, `REQ-NFR-004` | timing / FSM |
| `TC-U-013` | `MOD-007` (`vcu_ctrl`) | Tick Wraparound `uint32_t` (`0xFFFFFF00 -> 0x00000100`) & bộ đếm `rx_ok_cnt`/`rx_err_cnt` | Init tại `now_ms = 0xFFFFFF00`, chạy ramp & OLED xuyên qua `0x00000100`; gọi `inc_rx_ok` 256 lần | Không treo timer; bộ đếm `uint8_t` cuộn tự nhiên `255 -> 0` không UB | `REQ-FUNC-010`, `REQ-NFR-004` | boundary |
| `TC-U-014` | `MOD-005` (`master_session`) | Hàng đợi tĩnh `depth 4` + báo `[WARN] BUSY` khi đầy | Enqueue 5 lệnh liên tiếp khi phiên đầu chưa xong | 4 lệnh đầu `MASTER_OK`, lệnh thứ 5 trả `MASTER_ERR_QUEUE_FULL` và log `[WARN] BUSY` qua `hal_console_log` | `REQ-FUNC-004`, `005` | boundary |
| `TC-U-015` | `MOD-005` (`master_session`) | Luồng Write -> `SLAVE_RDY` -> Fixed 16B Read -> Console `[RESULT]`/`[STAT]` | CppUMock `hal_spi_master`/`hal_console`: giả lập `is_slave_rdy()=true`, trả khung `ACK` 12B (`CMD_GET_STAT`) + 4B `0xFF` | Đúng thứ tự `cs_low -> start_write -> poll_done -> cs_high -> cs_low -> start_read(16) -> poll_done -> cs_high` -> in đúng `[STAT]` | `REQ-FUNC-005`, `009`, `011` | FSM |
| `TC-U-016` | `MOD-005` (`master_session`) | Timeout `SLAVE_RDY` `300 ms`, Retry tối đa `2 lần` giữ nguyên `SEQ`, và hủy khi byte đầu Read `!= 0xA5` | Case 1: `is_slave_rdy()=false` quá 300 ms; Case 2: byte đầu Read là `0xFF` | Gửi lại đúng 2 lần (tổng 3 lần) giữ nguyên `SEQ`, sau lần 3 in `[ERROR]` và về `IDLE` | `REQ-FUNC-011`, `012` | fault / FSM |
| `TC-U-017` | `MOD-006` (`slave_handler`) | Gói đầu `SEQ=0` (`has_last_seq==false`), Idempotency `CMD_STEP_SPEED`, NACK lỗi & `rx_err_cnt` (`OVR`) | Gửi `CMD_STEP_SPEED(+10)` `SEQ=0` 2 lần rồi `SEQ=1`; gửi khung sai CRC, `CMD=0x99`, và `take_ovr_fault()=true` | Lần 1 thực thi (`10%`), lần 2 trả cache cũ (`10%`, không thành `20%`), lần 3 tăng `20%`; khung lỗi trả `NACK` đúng mã và tăng `rx_err_cnt` | `REQ-FUNC-010`, `012`, `REQ-NFR-006` | boundary / fault |

---

## 3. Level 2 — Integration & Fault-Injection Test Cases (`integration_test_runner`, `fake_spi_wire`)

| TC ID | Modules | Scenario | Stimulus (qua `fake_spi_wire`) | Expected Result | REQ |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `TC-I-001` | `MOD-001..007` | End-to-End đủ 5 lệnh nối vòng Master ↔ Slave | Đẩy tuần tự BLE raw `PING`, `SPD 60`, `SPD +`, `SPD 150` (invalid tại MCU1), `STAT`, `STOP` qua bus ảo | Toàn bộ `ACK` khớp `SPEC.md`; `SPD 150` bị chặn ở MCU1; `STAT` báo đúng `CUR/TGT/STATE/RX_OK/RX_ERR`; `STOP` đưa về `0%` Coast | `REQ-FUNC-003..014` |
| `TC-I-002` | `MOD-001`, `005`, `006` | Ring buffer đầy khi nhận chuỗi rác dồn dập | Bơm 200 byte nhiễu vào `rx_rb` trước khi `slave_handler` rút | Không ghi tràn bộ nhớ, `overflow_count > 0`, sau khi `CS` lên `HIGH` & reset FSM, khung hợp lệ kế tiếp parse `OK` | `REQ-FUNC-008`, `011`, `REQ-NFR-001` |
| `TC-I-003` | `MOD-002`, `005`, `006` | Lật 1 bit CRC trên pha Write & pha Read (Fault Injection) | `fake_spi_wire` lật 1 bit ở lần truyền đầu của lệnh `SPD +`, lần 2 truyền sạch | Master tự Retry giữ nguyên `SEQ`, Slave thực thi đúng **1 lần** (`+10%`, không thành `+20%`), Console in `[RETRY]` rồi `[RESULT] ACK` | `REQ-FUNC-009`, `012` |
| `TC-I-004` | `MOD-005`, `006` | Race Condition: Retry của Master trùng lúc `SLAVE_RDY == HIGH` | Trì hoãn `SLAVE_RDY` tới `305 ms` để Master phát Retry (`MOSI[0] == 0xA5`) đúng lúc Slave đã nạp response | Slave phát hiện `MOSI[0] == 0xA5` (Write Phase), đối chiếu `SEQ == last_seq` trả lại response cache, giao dịch thành công | `REQ-FUNC-011`, `012` |
| `TC-I-005` | `MOD-002`, `005`, `006` | Đứt dây `MISO` (luôn đọc `0xFF`) rồi nối lại | `fake_spi_wire` kẹp `MISO = 0xFF` cho giao dịch #1, sau đó khôi phục cho giao dịch #2 | Giao dịch #1 hủy ngay ở byte đầu `!= 0xA5`, retry 2 lần rồi báo `[ERROR]` và về `IDLE`; giao dịch #2 `ACK` ngay không cần reset | `REQ-FUNC-011`, `012`, `REQ-NFR-006` |

---

## 4. Level 3 — Hardware / HIL Bench Test Plan (Mạch đục lỗ thật)

| TC ID | Objective | Setup / Instrument | Procedure | Pass/Fail Criteria | REQ |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `TC-H-001` | Xác minh vật lý SPI Mode 0, `CS` setup, `TXEIE` (không underrun) & khung nhị phân | Logic Analyzer 8 kênh nối 5 dây (`SCK, MOSI, MISO, CS, SLAVE_RDY`) + `GND` | Gửi `PING` và `STAT` từ Simplicity Connect, giải mã SPI Mode 0 | `CPOL=0, CPHA=0`, `SCK = 250 kHz ± 5%`, `CS low -> SCK >= 50 µs`, Read phase đúng `16 bytes` (`0xA5...0xFF`), byte 1 MISO không bị lặp/rác underrun, CRC khớp | `REQ-FUNC-006`, `007`, `009`, `011` |
| `TC-H-002` | Đo Interrupt Latency khi OLED đang vẽ & End-to-End RTT | Logic Analyzer + toggle GPIO debug đầu/cuối `SPI1_IRQn`, `EXTI4_IRQn`, `SysTick`; Console RTT | Gửi liên tiếp `SPD 20`, `SPD 80`, `STAT` trong lúc OLED đang refresh kim đồng hồ (~10 FPS) | `SPI1_IRQn <= 15 µs`, `EXTI4_IRQn <= 5 µs`, `SysTick <= 3 µs`; **0** byte SPI bị mất / `rx_err_cnt == 0`; Console RTT `<= 500 ms` | `REQ-FUNC-014`, `REQ-NFR-003`, `004` |
| `TC-H-003` | Kiểm chứng PWM 10 kHz, Ramp `±5% / 50 ms` & OLED SSD1306 Kiểu A | Logic Analyzer (`PA8`, `PB1`, `PB10`) + quan sát trực tiếp Motor & OLED | Bật nguồn -> xem Splash `2000 ms` -> gửi `SPD 60` -> `SPD +` -> `STOP` | Splash hiện rõ `MINI-VCU SPI` + đủ 3 MSSV; `PA8` PWM `10 kHz ± 2%`; ramp mượt mỗi `50 ms ± 5 ms`; kim đồng hồ OLED quay mượt đến `72 km/h` rồi `84 km/h`; `STOP` đưa `AIN1=AIN2=0`, `0 km/h`, `STOP` | `REQ-FUNC-013`, `014`, `REQ-NFR-004` |
| `TC-H-004` | BLE Advertising (`MINI_VCU_BLE`) & Auto Re-advertising | Smartphone (Simplicity Connect) + PC `idf.py monitor` | Kết nối `MINI_VCU_BLE`, gửi `PING`, ngắt kết nối trên app, quét và kết nối lại | Console in `ADV_START`, `CONNECTED`, `DISCONNECTED`; MCU1 quảng bá lại trong `<= 1000 ms` và kết nối lại bình thường không cần reset | `REQ-FUNC-001`, `002`, `004`, `005` |
| `TC-H-005` | Rút nóng dây `MISO` / `SLAVE_RDY` & phục hồi `OVR` | Mạch đục lỗ thật đang nối 6 dây | Rút dây `MISO`, gửi `PING` (quan sát Retry/Timeout), cắm lại dây `MISO`, gửi `PING` và `STAT` | Lần rút dây retry 2 lần rồi báo `[ERROR] TIMEOUT` sạch (không treo BLE/MCU); cắm lại dây lệnh kế tiếp `ACK` ngay trong `<= 1` giao dịch | `REQ-FUNC-012`, `REQ-NFR-006` |
| `TC-H-006` | Power-Cycle / Reset nóng STM32 (Safe Boot & `SEQ=0` Recovery) | Cắt/cấp lại nguồn 3.3V hoặc bấm NRST trên Blue Pill khi motor đang chạy `SPD 50` và ESP32 vẫn giữ BLE | Reset STM32 -> chờ Splash `2000 ms` -> gửi `STAT` và `SPD 40` | Motor & `SLAVE_RDY` vào safe state (`Coast/LOW`) trong `<= 50 ms` khi boot; không treo mạch; sau Splash, lệnh tiếp theo `ACK` sạch | `REQ-NFR-007`, `008` |
| `TC-H-007` | Kiểm toán RAM/Flash, Stack High-Water Mark & Zero Floating-Point | `arm-none-eabi-size`, `arm-none-eabi-nm build/stm32/mcu2_stm32.elf`, `idf.py size`, `uxTaskGetStackHighWaterMark` | Kiểm tra build artifacts & chạy tải 5 phút rồi in chỉ số heap/stack | STM32: Flash `<= 44 KB`, RAM `<= 14 KB`, **`0` symbol `__aeabi_f*`/`__aeabi_d*`**; ESP32: free DRAM `>= 80 KB`, stack `app_master_task` dư `>= 1024 B` | `REQ-NFR-001`, `002`, `005`, `009` |
| `TC-H-008` | Stress / Soak Test 30 phút (có tải Motor + OLED quay liên tục) | Gửi chu kỳ lệnh `SPD 30` / `SPD 80` / `STAT` / `STOP` liên tục trong `30 phút` | Chạy liên tục trên mạch đục lỗ với nguồn `VMOT` tách riêng + tụ `470 µF // 100 nF` | `0` treo MCU, `0` reset ngoài ý muốn, `0` lỗi không hồi phục, free heap ESP32 ổn định không suy giảm | `REQ-NFR-001`, `004`, `006`, `008` |
| `TC-H-009` | Full End-to-End Demo Acceptance (`SPEC.pdf` Section 9.3) | Toàn bộ mạch đục lỗ + Simplicity Connect + PC Console | Bật nguồn thấy Splash 3 MSSV -> `PING` -> `SPD 60` (`72 km/h`) -> `SPD +` (`70% / 84 km/h`) -> `SPD 150` (báo lỗi Console) -> `STAT` -> `STOP` (`0 km/h`) -> rút/cắm dây `MISO` | 100% bước diễn ra đúng kỳ vọng, Console rõ ràng, kim OLED mượt, không phải bấm reset 2 MCU | All `REQ-FUNC` |

---

## 5. Final Traceability Matrix (`REQ -> MOD -> TC`)

| REQ ID | MOD ID(s) | Test Case ID(s) | Status |
| :--- | :--- | :--- | :--- |
| `REQ-FUNC-001` | `esp32_app` | `TC-H-004`, `TC-H-009` | Covered |
| `REQ-FUNC-002` | `esp32_app` | `TC-H-004`, `TC-H-009` | Covered |
| `REQ-FUNC-003` | `MOD-003` | `TC-U-008`, `TC-U-009`, `TC-I-001`, `TC-H-009` | Covered |
| `REQ-FUNC-004` | `MOD-003`, `MOD-005`, `esp32_app` | `TC-U-009`, `TC-U-014`, `TC-I-001`, `TC-H-004`, `TC-H-009` | Covered |
| `REQ-FUNC-005` | `MOD-005`, `esp32_app` | `TC-U-014`, `TC-U-015`, `TC-I-001`, `TC-H-004`, `TC-H-009` | Covered |
| `REQ-FUNC-006` | `MOD-004`, `esp32_app`, `stm32_bsp` | `TC-H-001`, `TC-H-002` | Covered |
| `REQ-FUNC-007` | `MOD-004`, `esp32_app`, `stm32_bsp` | `TC-H-001`, `TC-H-002` | Covered |
| `REQ-FUNC-008` | `MOD-001` | `TC-U-001`, `TC-U-002`, `TC-U-003`, `TC-I-002` | Covered |
| `REQ-FUNC-009` | `MOD-002` | `TC-U-004`, `TC-U-005`, `TC-U-015`, `TC-I-003`, `TC-H-001` | Covered |
| `REQ-FUNC-010` | `MOD-002`, `MOD-006`, `MOD-007` | `TC-U-005`, `TC-U-013`, `TC-U-017`, `TC-I-001`, `TC-H-009` | Covered |
| `REQ-FUNC-011` | `MOD-002`, `MOD-005`, `MOD-006` | `TC-U-006`, `TC-U-007`, `TC-U-015`, `TC-U-016`, `TC-I-002`, `TC-I-004`, `TC-I-005`, `TC-H-001` | Covered |
| `REQ-FUNC-012` | `MOD-005`, `MOD-006` | `TC-U-016`, `TC-U-017`, `TC-I-003`, `TC-I-004`, `TC-I-005`, `TC-H-005` | Covered |
| `REQ-FUNC-013` | `MOD-007`, `stm32_bsp` | `TC-U-010`, `TC-U-011`, `TC-I-001`, `TC-H-003`, `TC-H-009` | Covered |
| `REQ-FUNC-014` | `MOD-007`, `stm32_bsp` | `TC-U-011`, `TC-U-012`, `TC-H-002`, `TC-H-003`, `TC-H-009` | Covered |
| `REQ-NFR-001` | All | `TC-U-003`, `TC-I-002`, `TC-H-007`, `TC-H-008` | Covered |
| `REQ-NFR-002` | `esp32_app`, `stm32_bsp` | `TC-H-007` | Covered |
| `REQ-NFR-003` | `stm32_bsp`, `esp32_app` | `TC-H-002` | Covered |
| `REQ-NFR-004` | `MOD-007`, `esp32_app`, `stm32_bsp` | `TC-U-012`, `TC-U-013`, `TC-H-002`, `TC-H-003`, `TC-H-008` | Covered |
| `REQ-NFR-005` | `MOD-007`, `stm32_bsp` | `TC-U-011`, `TC-H-007` | Covered |
| `REQ-NFR-006` | `MOD-006`, `stm32_bsp`, `esp32_app` | `TC-U-017`, `TC-I-005`, `TC-H-005`, `TC-H-008` | Covered |
| `REQ-NFR-007` | `stm32_bsp`, `esp32_app` | `TC-H-006` | Covered |
| `REQ-NFR-008` | Hardware / `stm32_bsp` | `TC-H-006`, `TC-H-008` | Covered |
| `REQ-NFR-009` | `MOD-001..007`, `tests/` | `TC-U-001..017`, `TC-I-001..005`, `TC-H-007` | Covered |

- **Coverage Gaps:** **0 gaps** (`23/23` requirements — `14 REQ-FUNC` + `9 REQ-NFR` — đều được ánh xạ đầy đủ).

---

## 6. Defect Log Template & Release Criteria

| Defect ID | TC ID | Severity (`Critical`/`Major`/`Minor`) | Description | Owner | Status |
| :--- | :--- | :--- | :--- | :--- | :--- |
| *(Chưa có — QA điền trong quá trình chạy M2–M5)* | — | — | — | — | — |

**Release / Demo-Ready Criteria:**
- `100%` Unit Tests (`TC-U-001..017`) & Integration Tests (`TC-I-001..005`) pass với `0 memory leaks` và `>= 90%` line coverage trên `shared/src/`.
- `100%` HIL Tests (`TC-H-001..009`) pass với ảnh chụp Logic Analyzer 5 kênh và log Console lưu trong `docs/`.
- `0` open `Critical` hoặc `Major` defects.

---

## 7. Gate 5 Self-Review Checklist (`firmware-review-checklist.md`)

- [x] **PASS** — Every `REQ-xxx` (`REQ-FUNC-001..014`, `REQ-NFR-001..009`) maps to at least one `TC-xxx`; `0` coverage gaps.
- [x] **PASS** — Unit tests (`unit_test_runner`) run on host with 7 CppUMock HAL stubs covering boundaries, invalid input, FSM transitions, OLED dirty throttle, tick wraparound, and fault injection.
- [x] **PASS** — Integration tests (`integration_test_runner`) run in a separate binary with `fake_spi_wire` covering ring-buffer full, timeout, framing/CRC errors, Retry-vs-`SLAVE_RDY` race condition, and `MISO` wire loss.
- [x] **PASS** — HIL tests specify exact instruments, setup, stimulus, measurements, and pass/fail thresholds.
- [x] **PASS** — Power-cycle safe boot (`TC-H-006`) and hot wire disconnect recovery (`TC-H-005`) included.
- [x] **PASS** — Timing tests measure ISR latency (`SPI1/EXTI4/SysTick`) during live OLED rendering, PWM/ramp jitter, and End-to-End RTT.
- [x] **PASS** — 30-minute stress/soak test (`TC-H-008`) with explicit exit criteria included.
- [x] **PASS** — Final traceability matrix `REQ -> MOD -> TC` is 100% complete (`23/23`).
