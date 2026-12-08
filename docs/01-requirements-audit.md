# Gate 1 — Requirement & Hardware Constraint Audit (V1.1)

- **Project:** Dual-MCU Mini-VCU — Smart BLE-to-SPI Motor & Car Speedometer (V1.1)
- **Source Spec:** `SPEC.md` / `SPEC.pdf` (V1.1 — 2-week timeline)
- **Target Architecture:** Dual-MCU On-Board (MCU1: ESP32-WROOM-32 ESP-IDF v5.x + MCU2: STM32F103C8T6 100% Bare-metal C99)
- **Workflow:** Embedded Firmware Architect — V-Model Gate 1

---

## 1. Normalized Requirements Register

### 1.1. Functional Requirements (`REQ-FUNC-xxx`)

| ID | Subsystem | Normalized Testable Statement | Verification Level |
| :--- | :--- | :--- | :--- |
| `REQ-FUNC-001` | BLE (MCU1) | MCU1 phải quảng bá ở chế độ BLE Peripheral / Advertiser với tên `MINI_VCU_BLE`, tương thích kết nối từ app Simplicity Connect / nRF Connect. | HIL / System |
| `REQ-FUNC-002` | BLE (MCU1) | MCU1 cung cấp 1 Custom GATT Service gồm Command Characteristic (`Write` / `Write Without Response`) và tùy chọn Status Characteristic (`Read`, `Notify`). | HIL / System |
| `REQ-FUNC-003` | BLE Parser | `ble_cmd_parser` nhận `(const uint8_t *data, size_t len)` (không yêu cầu `'\0'`), không phân biệt hoa/thường, cắt khoảng trắng đầu/cuối và `\r\n`, parse chính xác 5 nhóm lệnh (`PING`, `SPD <0..100>`, `SPD +/-`, `STOP`, `STAT`). | Unit (Host) |
| `REQ-FUNC-004` | BLE Queue & Re-adv | Chuỗi sai cú pháp, tham số ngoài biên (`SPD 150`, `SPD -5`), hoặc `len > 32 bytes` bị từ chối tại MCU1 và in báo lỗi ra Console (không gửi SPI); hàng đợi lệnh tĩnh giữ `4` lệnh và in `[WARN] BUSY` khi đầy; tự quảng bá lại trong `<= 1000 ms` sau khi ngắt BLE. | Unit + Integration + HIL |
| `REQ-FUNC-005` | Console Logger | MCU1 xuất log có `tick_ms` qua USB-UART0 (`115200 bps`) cho sự kiện BLE (`ADV_START`, `CONNECTED`, `DISCONNECTED`, `RX_CMD`), sự kiện SPI (`TX_REQ`, `RETRY`, `RX_ACK`, `RX_NACK`, `TIMEOUT`), và các dòng chuẩn `[RESULT]`, `[STAT]`, `[ERROR]`. | Unit + Integration + HIL |
| `REQ-FUNC-006` | SPI PHY | Bus SPI nối dây giữa MCU1 (Master) và MCU2 (Slave) chạy Mode 0 (`CPOL=0, CPHA=0`), 8-bit, MSB First, mặc định `250 kHz` (cấu hình được `100 kHz – 1 MHz`), MCU1 điều khiển `CS` thủ công (`spics_io_num = -1`) giữ setup `>= 50 µs`, STM32 dùng Hardware NSS (`PA4`, `SSM=0`) + `EXTI4` cạnh lên, `SLAVE_RDY` Active-High (`PB0` -> `GPIO27` Pull-Down + EXTI cạnh lên). | HIL (Logic Analyzer) |
| `REQ-FUNC-007` | SPI ISR | MCU2 bắt buộc dùng `SPI1_IRQn` (`RXNE`, `TXE`, `ERR`) từng byte nối Circular Buffer — bật `TXEIE` khi chuẩn bị pha Read để nạp sớm byte thứ 2 (chống TX underrun) và tắt `TXEIE` ngay khi `MOSI[0] == 0xA5` hoặc `CS` lên `HIGH`; MCU1 dùng `spi_device_queue_trans()` + `post_cb` + `spi_device_get_trans_result()` (cấm polling blocking ở cả 2 MCU). | Code Review + HIL |
| `REQ-FUNC-008` | Ring Buffer | Cả MCU1 và MCU2 dùng `ring_buffer` cấp phát tĩnh, dung lượng lũy thừa của 2 (`>= 128 bytes`) cho TX/RX với đủ API (`init`, `push`, `pop`, `peek`, `is_empty`, `is_full`, `count`, `overflow_count`, `reset`); khi đầy thì drop byte mới và tăng `overflow_count`. | Unit (Host) |
| `REQ-FUNC-009` | SPI Protocol | Mọi khung `REQ`/`ACK`/`NACK` tuân theo định dạng `SOF(0xA5) \| VER_TYPE(VER=0x1, TYPE=1..3) \| SEQ \| CMD(0x01..0x05) \| LEN(0..32) \| PAYLOAD \| CRC16(CCITT-FALSE, BE)`; pha Read dùng độ dài cố định `FIXED_READ_LEN = 16 bytes` (mọi `ACK/NACK` V1.1 có `LEN <= 9 bytes`, đệm `0xFF`). | Unit + HIL |
| `REQ-FUNC-010` | SPI Commands | Hỗ trợ đủ 5 mã `CMD` (`0x01 CMD_PING`, `0x02 CMD_SET_SPEED`, `0x03 CMD_STEP_SPEED`, `0x04 CMD_STOP`, `0x05 CMD_GET_STAT` với `LEN=5`: `[cur, tgt, motor_state, rx_ok_cnt, rx_err_cnt]`) và 7 mã lỗi `NACK` (`0x01..0x07`). | Unit + Integration |
| `REQ-FUNC-011` | SPI Parser & Sync | MCU2 phân biệt Write Phase (`MOSI[0] == 0xA5`) vs Read Phase (`MOSI[0] == 0xFF`); parser FSM chạy ngoài ISR; cạnh lên `CS` kéo `SLAVE_RDY = LOW`, tắt `TXEIE`, reset FSM và đồng bộ xả shift register (`SPE=0` → `SPE=1`); MCU1 hủy đọc ngay nếu byte đầu pha Read `!= 0xA5`. | Unit + Integration + HIL |
| `REQ-FUNC-012` | Retry & Idempotency | MCU1 chờ `SLAVE_RDY == HIGH` tối đa `300 ms`, retry tối đa `2 lần` giữ nguyên `SEQ` khi timeout/sai CRC/lệch `SEQ`; MCU2 dùng cờ `has_last_seq` (khởi tạo `false`) + cache phản hồi để không thực thi lặp lại gói trùng `SEQ` (an toàn cho gói đầu `SEQ = 0`). | Unit + Integration |
| `REQ-FUNC-013` | Motor PWM Ramp | STM32 xuất PWM `10 kHz` trên `PA8` (`TIM1_CH1`, `BDTR.MOE=1`) điều khiển TB6612FNG (`STBY=PB11 HIGH`, quay thuận `AIN1=1, AIN2=0`), ramp `±5%` mỗi `50 ms` hướng về `target_pct`; khi `current==0 && target==0` chuyển Coast (`AIN1=0, AIN2=0, PWMA=0`); `CMD_STOP` về Coast ngay lập tức; `target_pct > 100` trả `NACK (ERR_OUT_OF_RANGE)`. | Unit + HIL |
| `REQ-FUNC-014` | OLED Dashboard | STM32 điều khiển OLED 0.96" SSD1306 `128×64` qua Software I2C Open-Drain (`PB6` SCL / `PB7` SDA): màn hình chào `2000 ms` (`MINI-VCU SPI` + đủ 3 MSSV bằng macro), màn hình Kiểu A gồm hàng MSSV (`y=0..11`), cung bán nguyệt `0/60/120`, kim quay mượt theo 21-point LUT + Bresenham (không float), số `0..120 km/h`, `%`, `RUN/STOP`; chỉ cập nhật trong `main()` khi `oled_dirty == true` tối đa mỗi `100 ms` (~10 FPS) sau khi đã kéo `SLAVE_RDY = HIGH` mà không chặn `SPI1_IRQn`. | Unit + HIL |

### 1.2. Non-Functional Requirements (`REQ-NFR-xxx`)

| ID | Category | Measurable Requirement | Verification Method |
| :--- | :--- | :--- | :--- |
| `REQ-NFR-001` | Memory | `0` lời gọi `malloc`/`calloc`/`free` trong toàn bộ code production (`shared/` và `firmware/`) sau khởi tạo; mọi buffer, framebuffer OLED và queue cấp phát tĩnh. | Static Inspection + CppUTest Leak Check |
| `REQ-NFR-002` | Resource Budget | MCU2 (STM32F103: `20 KB SRAM / 64 KB Flash`) giữ dư tối thiểu `>= 30%` headroom (`<= 14 KB RAM` đã gồm 1 KB framebuffer OLED, `<= 44 KB Flash`); MCU1 (ESP32) tổng stack task ứng dụng `<= 24 KB` và free DRAM sau init BLE `>= 80 KB`. | Linker `.map` (`arm-none-eabi-size`) / `idf.py size` |
| `REQ-NFR-003` | ISR Latency & Safety | Thời gian thực thi `SPI1_IRQn <= 15 µs`, `EXTI4_IRQn <= 5 µs`, `SysTick_IRQn <= 3 µs` trên STM32; ưu tiên `SPI1_IRQn` cao nhất (`prio 0`) để quá trình bit-bang Software I2C vẽ OLED trong `main()` không bao giờ làm mất byte SPI; cấm parser, CRC, OLED hay `printf` trong ISR. | Logic Analyzer / GPIO Toggle |
| `REQ-NFR-004` | Timing & Jitter | Độ trễ End-to-End từ lúc ghi GATT trên Simplicity Connect đến khi in xong `[RESULT]` trên PC Console `<= 500 ms` (không retry); chu kỳ bước ramp `50 ms ± 5 ms`; tần số PWM `10 kHz ± 2%`; chu kỳ cập nhật OLED khi thay đổi `100 ms ± 15 ms` (~10 FPS). | Console RTT + Logic Analyzer |
| `REQ-NFR-005` | Zero Floating-Point | `0` phép toán `float`/`double` và `0` symbol thư viện soft-float (`__aeabi_f*`/`__aeabi_d*`) trong firmware STM32F103; toàn bộ tính `km/h` và tọa độ kim đồng hồ dùng số nguyên + bảng tra tĩnh 21 điểm. | `.map` / `nm` Inspection + Code Review |
| `REQ-NFR-006` | Fault Recovery | Tự động xử lý và xóa sạch cờ `OVR` (đọc `DR` rồi `SR`) và `MODF` trên STM32 không treo ngắt; rút nóng dây `MISO` rồi cắm lại tự phục hồi trong `<= 1` giao dịch tiếp theo không cần reset 2 MCU. | Integration + HIL Fault Injection |
| `REQ-NFR-007` | Safe Boot & Power-Loss | Khi cấp nguồn / reset (POR/NRST), MCU2 thiết lập trạng thái an toàn (`PWMA=0`, `Coast`, `STBY=LOW` rồi `HIGH` khi sẵn sàng, `SLAVE_RDY=LOW`) trong `<= 50 ms`; MCU1 bật `TWDT (5000 ms)` theo mặc định ESP-IDF; STM32 `IWDG` được chủ động hoãn sang V2 (xem `ADR-005` — tối ưu phạm vi 2 tuần). | Bench Inspection + HIL Power-Cycle Test |
| `REQ-NFR-008` | Electrical Safety | Nguồn motor `VMOT` (`5V–12V`) tách riêng khỏi logic `3.3V` (chung `GND`), tụ lọc `470 µF // 100 nF` sát TB6612FNG; OLED SSD1306 chạy `3.3V` với chân `PB6/PB7` cấu hình Output Open-Drain (dùng điện trở kéo lên sẵn trên module). | Bench Inspection |
| `REQ-NFR-009` | Portability & Build Quality | Toàn bộ `shared/` viết bằng C99 thuần, không include vendor header, bọc `extern "C"`, tách phần cứng qua `7` header `hal/`; tách riêng `unit_test_runner` và `integration_test_runner`; `0 warnings` (`-Wall -Wextra -Werror` trên Host, `-Wall -Wextra` trên target) và `0 memory leaks`. | Host CMake + CTest + Target Build |

---

## 2. Hardware & Platform Constraints Audit

| Parameter | MCU1: ESP32-WROOM-32 | MCU2: STM32F103C8T6 | Status |
| :--- | :--- | :--- | :--- |
| **Core & Clock** | Xtensa Dual-Core `240 MHz` (40 MHz XTAL) | ARM Cortex-M3 `72 MHz` (HSE `8 MHz` + PLL x9) | **CONFIRMED** *(ASSUMPTION: Blue Pill có thạch anh 8 MHz hoạt động tốt)* |
| **Memory (RAM / Flash)** | `520 KB SRAM` / `4 MB Flash` | `20 KB SRAM` / `64 KB Flash` | **CONFIRMED** |
| **Execution Model** | FreeRTOS (ESP-IDF v5.x + NimBLE) | 100% Bare-metal C99 Superloop + Interrupts (`SPI1`, `EXTI4`, `SysTick 1 ms`) | **CONFIRMED** |
| **SPI Interface** | VSPI (`GPIO18/23/19`, manual `CS=GPIO5`), Mode 0, `250 kHz` | SPI1 (`PA5/PA7/PA6`, `NSS=PA4` `SSM=0` + `EXTI4`), Mode 0 | **CONFIRMED** *(Không xung đột chân)* |
| **Handshake Pin** | `GPIO27` (Input Pull-Down + EXTI Rising) | `PB0` (Output Push-Pull, Init `LOW`) | **CONFIRMED** |
| **Motor Driver** | N/A | TB6612FNG: `PA8` (`TIM1_CH1` 10 kHz, `BDTR.MOE=1`), `PB1` (`AIN1`), `PB10` (`AIN2`), `PB11` (`STBY`) | **CONFIRMED** |
| **OLED Display** | N/A | SSD1306 0.96" `128×64` I2C: `PB6` (`SCL`), `PB7` (`SDA`), Software I2C Open-Drain, 3.3V | **CONFIRMED** *(ASSUMPTION: địa chỉ I2C 7-bit mặc định `0x3C`, cấu hình bằng macro `OLED_I2C_ADDR_7BIT`)* |
| **Power & Brownout** | USB 5V -> LDO 3.3V (ESP32 Brownout Detector nội bộ) | USB/ST-Link 3.3V (POR/PDR ~2.0V); `VMOT` rời `5V–12V` + `470 µF // 100 nF`, chung `GND` | **CONFIRMED** |
| **Debug / Flash** | USB-UART0 (`idf.py flash monitor`, 115200 bps) | ST-Link V2 qua SWD (`PA13/PA14`), OpenOCD | **CONFIRMED** |
| **Host Test Toolchain** | Host PC: CMake + GCC/G++ + Ninja + CppUTest + CppUMock | Dùng chung Host Test (`unit_test_runner` + `integration_test_runner`) | **CONFIRMED** |

---

## 3. Scope Delta (V1 -> V1.1) & Technical Risks Identified

### 3.1. Rút gọn phạm vi cho tiến độ 2 tuần (So với V1)
- **Loại bỏ:** 3 LED tín hiệu & Turn Signal FSM (`hal_led.h`), Active Brake / E-Stop Latch / BLE Disconnect Fail-Safe, đo ADC `VMOT` (`hal_adc.h`), STM32 `IWDG` (`hal_safety.h`, `bsp_iwdg.c`), rút gọn từ `8 CMD / 9 NACK / 9 HAL headers` xuống **`5 CMD / 7 NACK / 7 HAL headers`**.
- **Bổ sung / Nâng cấp:**
  - **OLED SSD1306 128×64 (Kiểu A)** qua Software I2C Open-Drain (`PB6/PB7`) hiển thị Splash Screen 3 MSSV + đồng hồ tốc độ bán nguyệt có kim quay 21 điểm + `0..120 km/h`.
  - Bật **`TXEIE`** có kiểm soát ở pha Read trên STM32 chống TX underrun và thu hồi transaction bằng **`spi_device_get_trans_result()`** trên ESP32.
  - Tách riêng **`unit_test_runner`** và **`integration_test_runner`** để triệt tiêu đụng độ Link-time seam giữa `tests/mocks/` và `fake_spi_wire`.

### 3.2. Gaps & Technical Risks Resolved
1. **Rủi ro Software I2C vẽ OLED làm chậm hoặc mất byte `SPI1_IRQn`:**
   - *Phân tích:* Quét toàn màn hình SSD1306 `1024 bytes` qua Software I2C (~100–200 kHz) tốn khoảng `50–90 ms` trong `main()`. Nếu vòng bit-bang tắt ngắt toàn cục (`__disable_irq()`), chắc chắn sẽ mất byte SPI và gây `OVR`.
   - *Giải quyết (đưa sang Gate 2/3):* **Tuyệt đối không tắt ngắt trong Software I2C**. `SPI1_IRQn` (prio 0) và `EXTI4_IRQn` (prio 1) được quyền preempt giữa các nhịp bit-bang I2C một cách an toàn (I2C là bus đồng bộ do Master tạo clock, kéo dài xung SCL vài µs khi bị SPI preempt hoàn toàn hợp lệ theo chuẩn I2C!). Ngoài ra chỉ gọi vẽ OLED **sau khi** `slave_handler` đã nạp `ACK` và kéo `SLAVE_RDY = HIGH`, giới hạn tối đa `~10 FPS` (`100 ms`) khi `oled_dirty == true`.
2. **Rủi ro TX Underrun ở byte thứ 2 của pha Read trên STM32F103:**
   - *Phân tích:* Khi `CS` xuống `LOW`, byte 0 (`0xA5`) dịch ra từ shift register ngay lập tức; nếu chỉ nạp byte 1 sau khi có `RXNE` của byte 0 thì có thể trễ cạnh clock đầu của byte 1 ở tốc độ cao (`500 kHz–1 MHz`).
   - *Giải quyết:* Nạp sẵn byte 0 (`0xA5`) vào `SPI1->DR` và bật **`TXEIE`** lúc chuẩn bị pha Read -> ngay khi byte 0 chuyển sang shift register, `TXE` kích hoạt nạp ngay byte 1 vào TX buffer; nếu byte đầu nhận được `MOSI[0] == 0xA5` (Write Phase) hoặc `CS` lên `HIGH`, tắt `TXEIE` ngay lập tức.
3. **Mặc định cấu hình không chặn tiến độ (Assumptions):**
   - Địa chỉ I2C OLED SSD1306: mặc định 7-bit `0x3C` (macro `OLED_I2C_ADDR_7BIT`, đổi thành `0x3D` nếu module hàn jump ngược).
   - MSSV 3 thành viên: khai báo tập trung bằng 3 macro `OLED_TEAM_MSSV_1`, `OLED_TEAM_MSSV_2`, `OLED_TEAM_MSSV_3` trong `bsp_motor_oled.h` để nhóm điền trực tiếp khi code.

---

## 4. Gate 1 Self-Review Checklist (`firmware-review-checklist.md`)

- [x] **PASS** — Every requirement has a unique `REQ-FUNC-001..014` or `REQ-NFR-001..009` ID and is a single testable statement.
- [x] **PASS** — Each NFR has measurable numbers (latency, jitter, RAM/Flash headroom, ISR time, zero float, zero warnings/leaks).
- [x] **PASS** — MCU/SoC, clock, RAM/Flash, peripherals, pins, bus speeds are explicitly stated (`SPEC.pdf` V1.1 finalized); minor defaults (`0x3C`, 8 MHz XTAL) marked ASSUMPTION.
- [x] **PASS** — Power source, brownout/POR safe boot, and Watchdog scope decision (`TWDT` on ESP32, STM32 `IWDG` deferred to V2) are documented.
- [x] **PASS** — Debug/programming interface, toolchains, and execution models (FreeRTOS vs Bare-metal C99) are identified.
- [x] **PASS** — Contradictions and timing risks (Soft-I2C vs SPI1 ISR, TX underrun, test runner link-time seam) are explicitly listed and resolved.
- [x] **PASS** — Zero blocking open questions remain; auto-advance to Gate 2.
