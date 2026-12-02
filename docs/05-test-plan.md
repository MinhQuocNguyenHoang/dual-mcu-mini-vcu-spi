# Verification and Test Plan — Smart BLE-to-SPI Actuator Test Bench

Version: 1.0 | Status: Final | Date: 2026-12-02
**Owner:** QA / Test Engineer (100% chuyên trách kiểm thử — CppUTest + CppUMock + HIL)

---

## 1. Verification Strategy

| Level | Environment | Tools | Scope |
| :--- | :--- | :--- | :--- |
| **Level 1 — Unit** | Host PC (WSL2 / MSYS2 / Linux) | **CppUTest + CppUMock**, CMake/CTest, `gcov`/`lcov`, Memory Leak Detector | 100% các module trong `shared/src/` (`ring_buffer`, `spi_proto`, `ble_cmd_parser`, `master_session`, `slave_handler`, `vcu_ctrl`) tách phần cứng qua `tests/mocks/` |
| **Level 2 — Integration** | Host PC | **CppUTest + `fake_spi_wire`** (virtual 5-wire SPI bus + fault injector) | Nối vòng `ble_cmd_parser` -> `master_session` <-> `slave_handler` -> `vcu_ctrl`; kiểm tra queue/ring-buffer full, timeout, retry, race condition, bit-flip CRC, BLE Fail-Safe |
| **Level 3 — HW / HIL** | Mạch thật (ESP32 + STM32 + TB6612FNG + Motor + 3 LEDs + Cầu phân áp) | Logic Analyzer 8 kênh (3.3V), Đồng hồ vạn năng, Nguồn rời `VMOT`, ST-Link V2, Simplicity Connect, `idf.py monitor` | Dạng sóng SPI Mode 0, độ trễ ngắt/RTT, sai số ADC `VMOT`, rút dây nóng, ngắt BLE Fail-Safe, Watchdog/Brownout reset, Soak test |

### Entry / Exit Criteria
- **Level 1 Exit:** `100%` Unit Test Cases pass, `0 memory leaks` (CppUTest), `0 compiler warnings` (`-Wall -Wextra -Werror`), line coverage `>= 90%` trên `shared/src/`.
- **Level 2 Exit:** `100%` Integration & Fault-Injection Test Cases pass trên `fake_spi_wire`.
- **Level 3 Exit:** `100%` HIL Test Cases pass, lưu đầy đủ ảnh chụp Logic Analyzer 5 kênh và log Console vào `docs/` làm bằng chứng bảo vệ đồ án.

---

## 2. Level 1 — Unit Test Cases (Host PC — CppUTest + CppUMock)

| TC ID | Module | Description | Input / Mock Setup | Expected Result | REQ | Type |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `TC-U-001` | `MOD-001` (`ring_buffer`) | Init kiểm tra tham số NULL và capacity không phải lũy thừa của 2 | `rb_init(NULL,...)`, `cap=0`, `cap=100`, `cap=128` | Trả `RB_ERR_INVALID_ARG`, `RB_ERR_BAD_CAPACITY`; `cap=128` trả `RB_OK` | `REQ-FUNC-008`, `REQ-NFR-009` | invalid / boundary |
| `TC-U-002` | `MOD-001` (`ring_buffer`) | Push/Pop/Peek chuẩn & Wrap-around qua biên cuối mảng | Push 100 B, pop 80 B, push tiếp 108 B (vượt biên 128), pop hết | Thứ tự FIFO chính xác 100%, `rb_peek` không làm thay đổi `count` | `REQ-FUNC-008` | boundary |
| `TC-U-003` | `MOD-001` (`ring_buffer`) | Tràn bộ đệm (Overflow policy) & Reset | Push 128 B (đầy), push thêm 3 B nữa | 3 lần cuối trả `RB_ERR_FULL`, 128 B cũ không bị ghi đè, `overflow_count == 3`; `rb_reset` đưa `count == 0` | `REQ-FUNC-008`, `REQ-NFR-001` | fault / boundary |
| `TC-U-004` | `MOD-002` (`spi_proto`) | Kiểm chứng vectơ chuẩn `CRC-16/CCITT-FALSE` | Input `"123456789"` (`9 bytes`), `len=0` | Trả đúng **`0x29B1`** cho `"123456789"`, trả `0xFFFF` cho `len=0` | `REQ-FUNC-009` | boundary |
| `TC-U-005` | `MOD-002` (`spi_proto`) | Encode/Decode vòng tròn cho đủ 8 mã `CMD` (`0x01..0x08`) & `NACK` | Đóng gói `REQ`/`ACK`/`NACK` (gồm `CMD_GET_TELEMETRY` `LEN=7` Big-Endian) -> nạp từng byte vào parser | `PROTO_PARSE_FRAME_OK`, mọi trường `ver/type/seq/cmd/len/payload` khớp 100%, tổng khung `<= 16 B` với ACK/NACK | `REQ-FUNC-009`, `010` | functional |
| `TC-U-006` | `MOD-002` (`spi_proto`) | Bỏ qua rác `0x00`/`0xFF` trước `SOF`, phát hiện lỗi `VER`, `LEN > 32`, `CRC` sai | Bơm `[0xFF, 0x00, 0xA5, ...]`, đổi `VER=0x2`, `LEN=33`, lật 1 bit payload | Bỏ qua rác trước `0xA5`; trả đúng `ERR_BAD_VER`, `ERR_BAD_LEN`, `ERR_BAD_CRC` và tự reset về `WAIT_SOF` | `REQ-FUNC-011` | fault / FSM |
| `TC-U-007` | `MOD-002` (`spi_proto`) | Khung cắt cụt & Reset FSM khi có cạnh lên `CS` | Nạp nửa khung (4 bytes) -> gọi `spi_parser_reset()` -> nạp khung hợp lệ mới | Khung mới parse ra `PROTO_PARSE_FRAME_OK` sạch không bị trượt byte | `REQ-FUNC-011` | FSM / fault |
| `TC-U-008` | `MOD-003` (`ble_cmd_parser`) | Parse hợp lệ không phân biệt hoa/thường, khoảng trắng, `\r\n`, **không có `'\0'`** | Buffer raw không kết thúc `\0`: `"  spd 60\r\n"`, `"SIG h"`, `"SpD +"`, `"spd -"`, `"brake"`, `"ESTOP"`, `"reset"`, `"stat"`, `"ping"` | Trả `BLE_PARSE_OK`, đúng `spi_cmd_t` và payload (`60`, `SIG_MODE_HAZARD`, `+10`, `-10`) | `REQ-FUNC-003` | functional |
| `TC-U-009` | `MOD-003` (`ble_cmd_parser`) | Từ chối đầu vào BLE sai cú pháp, rỗng, ngoài biên, quá dài (`> 32 B`) | `""`, `"   "`, chuỗi 33 B, `"SPD 101"`, `"SPD -5"`, `"SPD abc"`, `"SIG X"`, `NULL` | Trả đúng `EMPTY`, `TOO_LONG`, `OUT_OF_RANGE`, `SYNTAX`, `INVALID_ARG` | `REQ-FUNC-003`, `004` | invalid / boundary |
| `TC-U-010` | `MOD-007` (`vcu_ctrl`) | Xi nhan 1.5 Hz (`333 ms`), đồng pha `HAZARD`, và ưu tiên `HAZARD` | CppUMock `led_left_set`/`led_right_set`; tiến tick `0 -> 332 -> 333 -> 666`; đang `HAZARD` gửi `SIG L`, `SIG R`, `SIG OFF` | Đổi trạng thái đúng mốc `333 ms`; `HAZARD` bật/tắt đồng pha; `SIG L`/`R` trả `SPI_NACK_HAZARD_PRIORITY`; `SIG OFF` tắt cả 2 LED | `REQ-FUNC-013` | FSM / timing |
| `TC-U-011` | `MOD-007` (`vcu_ctrl`) | Motor PWM Slew-Rate Ramp (`±5% / 50 ms`) & Coast khi về `0%` | `set_speed(20)` rồi tick mỗi `50 ms`; tiếp `set_speed(0)` tick về `0%`; test `set_speed(101)` | `motor_set_pwm_pct` gọi lần lượt `5, 10, 15, 20`; giảm về 0 gọi `motor_set_coast()` (KHÔNG gọi `active_brake`, LED đỏ TẮT); `101` trả `SPI_NACK_OUT_OF_RANGE` | `REQ-FUNC-014` | FSM / boundary |
| `TC-U-012` | `MOD-007` (`vcu_ctrl`) | `SPD +` / `SPD -` kẹp biên `0..100%` | Từ `95%` gọi `step_speed(+10)`; từ `5%` gọi `step_speed(-10)` | `target_pct` kẹp chuẩn ở `100%` và `0%`, không tràn `uint8_t` | `REQ-FUNC-014` | boundary |
| `TC-U-013` | `MOD-007` (`vcu_ctrl`) | Active Brake (`500 ms` cầu H, `1500 ms` LED đỏ) & chạy lại ngay sau phanh | Đang chạy `60%` -> gọi `vcu_ctrl_brake(t0)`; tiến tick `+499`, `+500`, `+1499`, `+1500`; sau đó gọi `set_speed(30)` | Tại `t0`: `active_brake()` + LED đỏ ON; tại `+500`: `coast()`, LED vẫn ON; tại `+1500`: LED OFF; `set_speed(30)` trả `0` (chấp nhận ngay) | `REQ-FUNC-015` | FSM / timing |
| `TC-U-014` | `MOD-007` (`vcu_ctrl`) | E-Stop Latch Interlock & `CMD_ESTOP_RESET` | Gọi `vcu_ctrl_estop(t0)` -> tick `+500` và `+2000` -> thử `set_speed(50)`, `step_speed(+10)`, `set_signal(OFF/L/R)` -> gọi `estop_reset()` | Cầu H nhả Coast ở `+500` nhưng LED đỏ **vẫn sáng** ở `+2000` + `HAZARD` nháy; mọi lệnh chạy/tắt đèn trả `SPI_NACK_ESTOP_ACTIVE`; `estop_reset` xóa latch, tắt LED đỏ & Hazard | `REQ-FUNC-016` | FSM / fault |
| `TC-U-015` | `MOD-007` (`vcu_ctrl`) | ADC `VMOT` lọc trung bình 8 mẫu, Undervoltage Debounce (3 chu kỳ) & Hysteresis (`4500/4700 mV`) | Mock `adc_read_vmot_raw()` trả giá trị tương đương `7400 mV`, hạ xuống `4200 mV` 3 lần liên tiếp, nâng lên `4600 mV` rồi `4800 mV` | `vmot_mv` khớp công thức `±1%`; bật `VCU_FAULT_UNDERVOLTAGE` ở chu kỳ thứ 3 `<4500`; giữ cờ ở `4600 mV`; xóa cờ ở `4800 mV` | `REQ-FUNC-017`, `REQ-NFR-005` | boundary / fault |
| `TC-U-016` | `MOD-007` (`vcu_ctrl`) | Tick Wraparound (`uint32_t` vượt `0xFFFFFFFF -> 0x00000000`) & `FAULT_WDT_RESET` | Init với `now_ms = 0xFFFFFF00`, `was_wdt_reset() == true`; chạy LED & Ramp xuyên qua `0x00000100` | Không treo timer; `fault_flags` chứa `VCU_FAULT_WDT_RESET` (`bit 3`) | `REQ-NFR-004`, `007` | boundary |
| `TC-U-017` | `MOD-005` (`master_session`) | Hàng đợi tĩnh `depth 4` + báo `BUSY` khi đầy | Enqueue 5 lệnh liên tiếp khi chưa hoàn tất phiên đầu | 4 lệnh đầu `MASTER_OK`, lệnh thứ 5 trả `MASTER_ERR_QUEUE_FULL` và log `BUSY` ra Console | `REQ-FUNC-004`, `018` | boundary |
| `TC-U-018` | `MOD-005` (`master_session`) | Luồng Write -> `SLAVE_RDY` -> Fixed 16B Read -> Console `[RESULT]`/`[TELEM]` | CppUMock `hal_spi_master`/`hal_console`: giả lập `hal_spi_master_is_slave_rdy()=true` và trả khung `ACK` 14B + 2B `0xFF` | Đúng trình tự `cs_low` -> `start_write` -> `cs_high` -> `cs_low` -> `start_read(16)` -> `cs_high` -> in đúng định dạng Console | `REQ-FUNC-009`, `011`, `018` | FSM |
| `TC-U-019` | `MOD-005` (`master_session`) | Timeout `SLAVE_RDY` `300 ms`, Retry tối đa 2 lần giữ nguyên `SEQ`, và hủy khi byte đầu Read `!= 0xA5` | Mock `is_slave_rdy_high()=false` quá 300 ms; riêng case 2 trả `0xFF` ở byte đầu Read | Gửi lại đúng 2 lần (tổng 3 lần) cùng `SEQ`, sau lần 3 báo `[ERROR] TIMEOUT` và trở về `IDLE` | `REQ-FUNC-011`, `012` | fault / FSM |
| `TC-U-020` | `MOD-006` (`slave_handler`) | Gói đầu tiên `SEQ = 0` (`has_last_seq == false`) & Idempotency cho `CMD_STEP_SPEED` | Gửi `CMD_STEP_SPEED(+10)` với `SEQ=0` lần 1 -> gửi lặp lại y hệt `SEQ=0` lần 2 -> gửi `SEQ=1` lần 3 | Lần 1 thực thi (`target=10%`); lần 2 **không gọi `vcu_ctrl_step_speed`**, trả lại khung cache cũ (`target=10%`); lần 3 tăng lên `20%` | `REQ-FUNC-012` | boundary / fault |
| `TC-U-021` | `MOD-006` (`slave_handler`) | Khung lỗi `CRC` / `VER` / `LEN` trả đúng `NACK` và báo `FAULT_SPI_OVR` | Bơm khung sai CRC, khung `CMD=0x99`, và bật `take_spi_ovr_fault()=true` | Trả đúng `NACK(SPI_NACK_CRC)` / `NACK(SPI_NACK_UNKNOWN_CMD)`, cập nhật `VCU_FAULT_SPI_OVR` | `REQ-FUNC-010`, `REQ-NFR-006` | fault |

---

## 3. Level 2 — Integration & Fault-Injection Test Cases (Host PC — `fake_spi_wire`)

| TC ID | Modules | Scenario | Stimulus (qua `fake_spi_wire`) | Expected Result | REQ |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `TC-I-001` | `MOD-001..007` | End-to-End 8 lệnh nối vòng Master ↔ Slave | Đẩy tuần tự chuỗi BLE `PING`, `SIG L`, `SPD 50`, `SPD +`, `BRAKE`, `ESTOP`, `SPD 40`, `RESET`, `STAT` qua bus ảo | Toàn bộ `ACK`/`NACK` khớp `SPEC.md`; `SPD 40` khi E-Stop bị từ chối `ERR_ESTOP_ACTIVE`; `STAT` in đúng `VMOT` | `REQ-FUNC-003..018` |
| `TC-I-002` | `MOD-001`, `005`, `006` | Ring buffer đầy khi nhận chuỗi rác dồn dập | Bơm 200 byte nhiễu vào `rx_rb` trước khi `slave_handler` kịp đọc | Không ghi tràn bộ nhớ, `overflow_count > 0`, sau khi `CS` lên `HIGH` & reset FSM, khung hợp lệ kế tiếp parse `OK` | `REQ-FUNC-008`, `011`, `REQ-NFR-001` |
| `TC-I-003` | `MOD-002`, `005`, `006` | Lật 1 bit CRC trên pha Write & pha Read (Fault Injection) | `fake_spi_wire` lật 1 bit ở lần truyền đầu tiên của lệnh `SPD +`, lần 2 truyền sạch | Master tự Retry giữ nguyên `SEQ`, Slave thực thi đúng **1 lần** (`+10%`, không thành `+20%`), Console in `[RETRY]` rồi `[RESULT] ACK` | `REQ-FUNC-009`, `012` |
| `TC-I-004` | `MOD-005`, `006` | Race Condition: Retry của Master trùng lúc `SLAVE_RDY == HIGH` | Trì hoãn `SLAVE_RDY` tới `305 ms` để Master phát Retry (`MOSI[0] == 0xA5`) đúng lúc Slave đã nạp response | Slave phát hiện `MOSI[0] == 0xA5` (Write Phase), đối chiếu `SEQ == last_seq` trả lại response cache, giao dịch thành công | `REQ-FUNC-011`, `012` |
| `TC-I-005` | `MOD-005`, `006`, `007` | BLE Disconnect Fail-Safe khi Motor đang chạy & Queue đầy | Cho motor chạy `SPD 60`, điền đầy 4 lệnh vào queue rồi gọi `master_session_on_ble_disconnected()` | Console in `[FAILSAFE]`, lệnh `CMD_ESTOP` được ưu tiên gửi xuống Slave -> motor Active Brake + `ESTOP_LATCHED` + `SIG_HAZARD` | `REQ-FUNC-005`, `016` |
| `TC-I-006` | `MOD-002`, `005`, `006` | Đứt dây `MISO` (luôn đọc `0xFF`) rồi nối lại | `fake_spi_wire` kẹp `MISO = 0xFF` cho giao dịch #1, sau đó khôi phục cho giao dịch #2 | Giao dịch #1 retry 2 lần rồi báo `[ERROR]` và về `IDLE`; giao dịch #2 thành công ngay không cần reset | `REQ-FUNC-011`, `012`, `REQ-NFR-006` |

---

## 4. Level 3 — Hardware / HIL Bench Test Plan (Real Boards)

| TC ID | Objective | Setup / Instrument | Procedure | Pass/Fail Criteria | REQ |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `TC-H-001` | Xác minh vật lý SPI Mode 0, `CS` setup & khung nhị phân | Logic Analyzer 8 kênh nối 5 dây (`SCK, MOSI, MISO, CS, SLAVE_RDY`) + `GND` | Gửi `PING` và `STAT` từ Simplicity Connect, giải mã SPI Mode 0 trên Logic Analyzer | `CPOL=0, CPHA=0`, `SCK = 250 kHz ± 5%`, `CS low -> SCK edge >= 50 µs`, Read phase đúng `16 bytes` (`0xA5...0xFF`), CRC khớp | `REQ-FUNC-006`, `009`, `011` |
| `TC-H-002` | Đo Interrupt Latency & End-to-End RTT | Logic Analyzer + toggle 1 chân debug GPIO ở đầu/cuối `SPI1_IRQn`, `EXTI4_IRQn`, `SysTick`; Console RTT | Đo độ rộng xung ISR trong lúc truyền `STAT` ở `250 kHz` (và thử `500 kHz`); đo thời gian từ gửi BLE tới `[RESULT]` | `SPI1_IRQn <= 15 µs`, `EXTI4_IRQn <= 5 µs`, `SysTick <= 3 µs`; Console RTT `<= 500 ms` (không retry) | `REQ-NFR-003`, `004` |
| `TC-H-003` | Đo timing LED 1.5 Hz, PWM 10 kHz, Ramp & Active Brake | Logic Analyzer nối `PB12, PB13, PB14, PA8, PB1, PB10` | Chạy `SIG H`, `SPD 50`, `BRAKE`, `ESTOP`, `RESET` | LED nháy `333 ms ± 10 ms` đồng pha; `PA8` PWM `10 kHz ± 2%`; ramp từng bước `50 ms ± 5 ms`; `AIN1=AIN2=1` giữ `500 ms ± 20 ms` rồi về `0/0`; LED đỏ tắt sau `1500 ms ± 30 ms` ở `BRAKE` và giữ sáng liên tục ở `ESTOP` | `REQ-FUNC-013..016`, `REQ-NFR-004` |
| `TC-H-004` | Kiểm chuẩn ADC `VMOT` & Undervoltage Fault | Nguồn DC chỉnh được (`4.0V – 12.0V`) + Đồng hồ vạn năng đo trực tiếp chân `VMOT` | Cấp lần lượt `12.0V`, `9.0V`, `6.0V`, `4.2V`, `4.8V`; gửi `STAT` ở mỗi mức | Sai số `vmot_mv` so với đồng hồ `<= ±5%`; tại `4.2V` (sau `> 150 ms`) bật `FAULT_UNDERVOLTAGE` (`bit 0`); tại `4.8V` tự xóa cờ; điện áp trên `PA0 <= 3.1V` tại `12.0V` | `REQ-FUNC-017`, `REQ-NFR-005`, `008` |
| `TC-H-005` | BLE Advertising, Re-advertising & Disconnect Fail-Safe | Smartphone chạy **Simplicity Connect** + PC `idf.py monitor` | Kết nối `FW_ACT_BENCH`, chạy `SPD 40`, tắt Bluetooth trên điện thoại, bật lại quét và kết nối lại | Motor tự phanh gấp + bật Hazard + Console in `[FAILSAFE]` trong `< 1 s` sau khi mất BLE; MCU1 quảng bá lại trong `<= 1000 ms` không cần reset | `REQ-FUNC-001`, `002`, `005`, `018` |
| `TC-H-006` | Rút nóng dây `MISO` / `SLAVE_RDY` & phục hồi `OVR` | Mạch thật đang nối 6 dây | Khi hệ thống đang chạy, rút dây `MISO`, gửi `PING` (quan sát Retry/Timeout), cắm lại dây `MISO`, gửi `PING` và `STAT` | Lần rút dây báo `[ERROR] TIMEOUT` sạch (không treo BLE/MCU); cắm lại dây lệnh kế tiếp `ACK` ngay trong `<= 1` giao dịch | `REQ-FUNC-012`, `REQ-NFR-006` |
| `TC-H-007` | Watchdog Reset (`IWDG`) & Brownout / Power-Cycle Recovery | ST-Link / lệnh kích treo test hoặc ngắt/cấp lại nguồn 3.3V cho STM32 | Cắt/cấp lại nguồn STM32 (hoặc kích IWDG timeout `1000 ms`) trong lúc ESP32 vẫn giữ kết nối BLE; sau đó gửi `STAT` | Motor & LEDs vào safe state (`Coast/OFF`) trong `<= 50 ms` khi boot; `STAT` báo `FAULT_WDT_RESET` (`bit 3`) sau IWDG reset; giao dịch hoạt động bình thường | `REQ-NFR-007` |
| `TC-H-008` | Kiểm toán bộ nhớ & Stack High-Water Mark | File `.map` STM32 (`arm-none-eabi-size`), `idf.py size`, log `uxTaskGetStackHighWaterMark` & `esp_get_free_heap_size` | Chạy tải nặng 5 phút rồi in chỉ số RAM/Stack | STM32: Flash `<= 44 KB` (`>= 30%` free), RAM `<= 14 KB` (`>= 30%` free); ESP32: free DRAM `>= 80 KB`, stack `app_master_task` dư `>= 1024 B` | `REQ-NFR-001`, `002`, `010` |
| `TC-H-009` | Stress / Soak Test 30 phút | Script/kịch bản gửi liên tục lệnh (hoặc BLE test runner) mỗi `500 ms` trong `30 phút` (~3600 giao dịch) kèm chuyển `SPD`/`BRAKE`/`STAT` | Chạy liên tục 30 phút có tải motor thực tế + quan sát nguồn `VMOT` | `0` treo MCU, `0` reset ngoài ý muốn, `0` lỗi không hồi phục, free heap ESP32 ổn định không suy giảm theo thời gian | `REQ-NFR-001`, `004`, `006`, `008` |
| `TC-H-010` | Full End-to-End Demo Acceptance | Toàn bộ hệ thống + Simplicity Connect + Console PC | Chạy kịch bản demo hoàn chỉnh từ `SPEC.md` Section 9.3 (`PING -> SIG L -> SPD 50 -> SPD + -> BRAKE -> SPD 40 -> ESTOP -> SPD 50 [NACK] -> RESET -> STAT -> BLE Fail-Safe -> MISO pull/plug`) | 100% bước diễn ra đúng kỳ vọng, Console rõ ràng, không phải bấm nút reset trên 2 board | All `REQ-FUNC` |

### HIL Verification Checklist
- [ ] Đo độ trễ ngắt (`SPI1_IRQn`, `EXTI4_IRQn`, `SysTick`) và End-to-End RTT dưới tải thực.
- [ ] Ghi nhận Stack High-Water Mark (ESP32) và `.map` RAM/Flash (STM32).
- [ ] Kiểm thử cắt nguồn / reset nóng STM32 và Watchdog `IWDG` reset.
- [ ] Kiểm thử rút nóng dây `MISO`/`SLAVE_RDY` và tắt Bluetooth đột ngột khi motor đang chạy.

---

## 5. Final Traceability Matrix (`REQ -> MOD -> TC`)

| REQ ID | MOD ID(s) | Test Case ID(s) | Status |
| :--- | :--- | :--- | :--- |
| `REQ-FUNC-001` | `esp32_app` | `TC-H-005`, `TC-H-010` | Covered |
| `REQ-FUNC-002` | `esp32_app` | `TC-H-005`, `TC-H-010` | Covered |
| `REQ-FUNC-003` | `MOD-003` | `TC-U-008`, `TC-U-009`, `TC-I-001` | Covered |
| `REQ-FUNC-004` | `MOD-003`, `MOD-005` | `TC-U-009`, `TC-U-017`, `TC-I-001` | Covered |
| `REQ-FUNC-005` | `MOD-005`, `esp32_app` | `TC-I-005`, `TC-H-005`, `TC-H-010` | Covered |
| `REQ-FUNC-006` | `MOD-004`, `esp32_app`, `stm32_bsp` | `TC-H-001`, `TC-H-002` | Covered |
| `REQ-FUNC-007` | `MOD-004`, `esp32_app`, `stm32_bsp` | `TC-H-001`, `TC-H-002` | Covered |
| `REQ-FUNC-008` | `MOD-001` | `TC-U-001`, `TC-U-002`, `TC-U-003`, `TC-I-002` | Covered |
| `REQ-FUNC-009` | `MOD-002` | `TC-U-004`, `TC-U-005`, `TC-I-003`, `TC-H-001` | Covered |
| `REQ-FUNC-010` | `MOD-002`, `MOD-006` | `TC-U-005`, `TC-U-021`, `TC-I-001` | Covered |
| `REQ-FUNC-011` | `MOD-002`, `MOD-005`, `MOD-006` | `TC-U-006`, `TC-U-007`, `TC-U-018`, `TC-U-019`, `TC-I-004`, `TC-I-006`, `TC-H-001` | Covered |
| `REQ-FUNC-012` | `MOD-005`, `MOD-006` | `TC-U-019`, `TC-U-020`, `TC-I-003`, `TC-I-004`, `TC-I-006`, `TC-H-006` | Covered |
| `REQ-FUNC-013` | `MOD-007` | `TC-U-010`, `TC-I-001`, `TC-H-003`, `TC-H-010` | Covered |
| `REQ-FUNC-014` | `MOD-007` | `TC-U-011`, `TC-U-012`, `TC-I-001`, `TC-H-003`, `TC-H-010` | Covered |
| `REQ-FUNC-015` | `MOD-007` | `TC-U-013`, `TC-I-001`, `TC-H-003`, `TC-H-010` | Covered |
| `REQ-FUNC-016` | `MOD-007` | `TC-U-014`, `TC-I-001`, `TC-I-005`, `TC-H-003`, `TC-H-010` | Covered |
| `REQ-FUNC-017` | `MOD-007`, `stm32_bsp` | `TC-U-015`, `TC-I-001`, `TC-H-004`, `TC-H-010` | Covered |
| `REQ-FUNC-018` | `MOD-005`, `esp32_app` | `TC-U-017`, `TC-U-018`, `TC-H-005`, `TC-H-010` | Covered |
| `REQ-NFR-001` | All | `TC-U-003`, `TC-I-002`, `TC-H-008`, `TC-H-009` | Covered |
| `REQ-NFR-002` | `esp32_app`, `stm32_bsp` | `TC-H-008` | Covered |
| `REQ-NFR-003` | `stm32_bsp`, `esp32_app` | `TC-H-002` | Covered |
| `REQ-NFR-004` | `MOD-007`, `esp32_app`, `stm32_bsp` | `TC-U-016`, `TC-H-002`, `TC-H-003`, `TC-H-009` | Covered |
| `REQ-NFR-005` | `MOD-007`, `stm32_bsp` | `TC-U-015`, `TC-H-004` | Covered |
| `REQ-NFR-006` | `MOD-006`, `stm32_bsp`, `esp32_app` | `TC-U-021`, `TC-I-006`, `TC-H-006`, `TC-H-009` | Covered |
| `REQ-NFR-007` | `MOD-007`, `stm32_bsp`, `esp32_app` | `TC-U-016`, `TC-H-007` | Covered |
| `REQ-NFR-008` | Hardware / `stm32_bsp` | `TC-H-004`, `TC-H-009` | Covered |
| `REQ-NFR-009` | `MOD-001..007`, `tests/` | `TC-U-001..021`, `TC-I-001..006` | Covered |
| `REQ-NFR-010` | All | `TC-U-001..021` (0 warnings, 0 leaks), `TC-H-008` | Covered |

- **Coverage Gaps:** **0 gaps** (`28/28` requirements — `18 REQ-FUNC` + `10 REQ-NFR` — đều được ánh xạ đầy đủ tới ít nhất 1 Test Case).

---

## 6. Defect Log Template & Release Criteria

| Defect ID | TC ID | Severity (`Critical`/`Major`/`Minor`) | Description | Owner | Status |
| :--- | :--- | :--- | :--- | :--- | :--- |
| *(Chưa có — QA điền trong quá trình chạy M2–M5)* | — | — | — | — | — |

**Release / Demo-Ready Criteria:**
- `100%` Unit Tests (`TC-U-001..021`) & Integration Tests (`TC-I-001..006`) pass với `0 memory leaks` và `>= 90%` line coverage trên `shared/src/`.
- `100%` HIL Tests (`TC-H-001..010`) pass với ảnh chụp dạng sóng Logic Analyzer 5 kênh và log Console lưu trong `docs/`.
- `0` open `Critical` hoặc `Major` defects.

---

## 7. Gate 5 Self-Review Checklist (`firmware-review-checklist.md`)

- [x] **PASS** — Every `REQ-xxx` (`REQ-FUNC-001..018`, `REQ-NFR-001..010`) maps to at least one `TC-xxx`; `0` coverage gaps reported.
- [x] **PASS** — Unit tests (`TC-U-001..021`) run on host with CppUMock HAL mocks covering boundaries, invalid input, FSM transitions, tick wraparound, and fault injection.
- [x] **PASS** — Integration tests (`TC-I-001..006`) cover ring-buffer full, protocol timeout, framing/CRC errors, retry-vs-SLAVE_RDY race condition, and BLE Fail-Safe.
- [x] **PASS** — HIL/bench tests (`TC-H-001..010`) specify exact instruments, setup, stimulus, measurements, and pass/fail thresholds.
- [x] **PASS** — Power-loss, brownout, watchdog (`IWDG`) reset, and hot wire disconnect recovery tests included.
- [x] **PASS** — Timing tests measure interrupt latency (`SPI1/EXTI4/SysTick`), LED/ramp jitter, and End-to-End RTT under load.
- [x] **PASS** — 30-minute stress/soak test (`TC-H-009`) with explicit exit criteria included.
- [x] **PASS** — Final traceability matrix `REQ -> MOD -> TC` is 100% complete (`28/28`).
