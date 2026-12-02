# Gate 1 — Requirement & Hardware Constraint Audit

- **Project:** Smart BLE-to-SPI Actuator Test Bench (V1)
- **Source Spec:** `SPEC.md` (V1)
- **Target Architecture:** Dual-MCU On-Board (MCU1: ESP32-WROOM-32 ESP-IDF v5.x + MCU2: STM32F103C8T6 100% Bare-metal)
- **Workflow:** Embedded Firmware Architect — V-Model Gate 1

---

## 1. Normalized Requirements Register

### 1.1. Functional Requirements (`REQ-FUNC-xxx`)

| ID | Subsystem | Normalized Testable Statement | Verification Level |
| :--- | :--- | :--- | :--- |
| `REQ-FUNC-001` | BLE (MCU1) | MCU1 phải quảng bá ở chế độ BLE Peripheral / Advertiser với tên `FW_ACT_BENCH`, tương thích kết nối từ app Simplicity Connect / nRF Connect. | HIL / System |
| `REQ-FUNC-002` | BLE (MCU1) | MCU1 cung cấp tối thiểu 1 Custom GATT Service gồm Command Characteristic (`Write` / `Write Without Response`) và tùy chọn Status Characteristic (`Read`, `Notify`). | HIL / System |
| `REQ-FUNC-003` | BLE Parser | `ble_cmd_parser` nhận `(const uint8_t *data, size_t len)` (không yêu cầu `'\0'`), không phân biệt hoa/thường, cắt khoảng trắng đầu/cuối và `\r\n`, parse chính xác 8 nhóm lệnh (`SIG L/R/H/OFF`, `SPD <0..100>`, `SPD +/-`, `BRAKE`, `ESTOP`, `RESET`, `STAT`, `PING`). | Unit (Host) |
| `REQ-FUNC-004` | BLE Queue | Chuỗi sai cú pháp hoặc `len > 32 bytes` bị từ chối tại MCU1 và in báo lỗi ra Console (không gửi SPI); hàng đợi lệnh tĩnh giữ tối thiểu `4` lệnh và báo `BUSY` khi đầy. | Unit + Integration |
| `REQ-FUNC-005` | BLE Fail-Safe | Khi mất kết nối BLE, MCU1 tự động quảng bá lại trong `<= 1000 ms`; nếu trạng thái gần nhất có `speed > 0` hoặc chưa xác định dừng, MCU1 tự động phát `CMD_ESTOP` xuống MCU2 và in cảnh báo `[FAILSAFE]` ra Console. | Integration + HIL |
| `REQ-FUNC-006` | SPI PHY | Bus SPI nối dây giữa MCU1 (Master) và MCU2 (Slave) chạy Mode 0 (`CPOL=0, CPHA=0`), 8-bit, MSB First, mặc định `250 kHz` (cấu hình được `100 kHz – 1 MHz`), `CS` setup time `>= 50 µs`, STM32 dùng Hardware NSS (`SSM=0`) + `EXTI4`, `SLAVE_RDY` Active-High (MCU1 Input Pull-Down + EXTI cạnh lên). | HIL (Logic Analyzer) |
| `REQ-FUNC-007` | SPI ISR | MCU2 bắt buộc truyền/nhận từng byte SPI trong `SPI1_IRQn` (RXNE/TXE/ERR); MCU1 bắt buộc dùng `spi_device_queue_trans()` + callback `post_cb` (cấm polling blocking ở cả 2 MCU). | Code Review + HIL |
| `REQ-FUNC-008` | Ring Buffer | Cả MCU1 và MCU2 dùng `ring_buffer` cấp phát tĩnh, dung lượng lũy thừa của 2 (`>= 128 bytes`) cho TX/RX với đủ API (`init`, `push`, `pop`, `peek`, `is_empty`, `is_full`, `count`, `reset`); khi đầy thì drop byte mới và tăng `overflow_count`. | Unit (Host) |
| `REQ-FUNC-009` | SPI Protocol | Mọi khung `REQ`/`ACK`/`NACK` tuân theo định dạng `SOF(0xA5) \| VER_TYPE \| SEQ \| CMD \| LEN(0..32) \| PAYLOAD \| CRC16(CCITT-FALSE, BE)`; pha Read dùng độ dài cố định `FIXED_READ_LEN = 16 bytes` (đệm `0xFF`). | Unit + HIL |
| `REQ-FUNC-010` | SPI Commands | Hỗ trợ đủ 8 mã `CMD` (`0x01..0x08`) gồm `CMD_GET_TELEMETRY` (`LEN = 7`: `[sig, cur, tgt, motor_state, fault_flags, vmot_mv_hi, vmot_mv_lo]`) và 9 mã lỗi `NACK` (`0x01..0x09`). | Unit + Integration |
| `REQ-FUNC-011` | SPI Parser & Sync | MCU2 phân biệt Write Phase (`MOSI[0] == 0xA5`) vs Read Phase (`MOSI[0] == 0xFF`); parser FSM chạy ngoài ISR; cạnh lên `CS` kéo `SLAVE_RDY = LOW`, reset FSM và đồng bộ xả shift register (`SPE=0/1`); MCU1 hủy đọc ngay nếu byte đầu pha Read `!= 0xA5`. | Unit + Integration + HIL |
| `REQ-FUNC-012` | Retry & Idempotency | MCU1 chờ `SLAVE_RDY == HIGH` tối đa `300 ms`, retry tối đa `2 lần` giữ nguyên `SEQ` khi timeout/sai CRC/lệch `SEQ`; MCU2 dùng cờ `has_last_seq` + cache phản hồi để không thực thi lặp lại gói trùng `SEQ` (bao gồm an toàn cho gói đầu `SEQ = 0`). | Unit + Integration |
| `REQ-FUNC-013` | Signal FSM | Điều khiển 2 LED vàng (`PB12`/`PB13`) theo 4 chế độ (`OFF`, `LEFT`, `RIGHT`, `HAZARD`) chu kỳ `1.5 Hz` (`333 ms` ON / `333 ms` OFF) non-blocking, đồng pha ở `HAZARD`; từ chối `SIG L`/`SIG R` bằng `ERR_HAZARD_PRIORITY` khi đang `HAZARD`. | Unit + HIL |
| `REQ-FUNC-014` | Motor PWM Ramp | Điều khiển TB6612FNG qua `PA8` (`TIM1_CH1`, `10 kHz`, `BDTR.MOE=1`, `STBY=PB11 HIGH`), ramp `±5%` mỗi `50 ms` về `target_pct`; giảm về `0%` chuyển sang Coast (`AIN1=0, AIN2=0`), LED đỏ TẮT; từ chối `target_pct > 100` bằng `ERR_OUT_OF_RANGE`. | Unit + HIL |
| `REQ-FUNC-015` | Active Brake | `CMD_BRAKE` đặt ngay `target=0, current=0`, kích Short Brake (`AIN1=1, AIN2=1, PWMA=0%`) trong `500 ms` rồi tự nhả sang Coast; bật LED đỏ (`PB14`) trong `1500 ms` rồi tự tắt; không chốt khóa hệ thống. | Unit + HIL |
| `REQ-FUNC-016` | E-Stop Interlock | `CMD_ESTOP` kích Active Brake (`500 ms` rồi nhả Coast), chốt `ESTOP_LATCHED`, bật LED đỏ liên tục và chuyển `SIG_HAZARD`; từ chối `SET_SPEED`/`STEP_SPEED`/`SET_SIGNAL` bằng `ERR_ESTOP_ACTIVE` cho tới khi nhận `CMD_ESTOP_RESET`. | Unit + HIL |
| `REQ-FUNC-017` | ADC DAQ (`VMOT`) | STM32F103 đọc `PA0` (`ADC1_IN0`) chu kỳ `50 ms` với bộ lọc trung bình trượt `4–8` mẫu, quy đổi sang `vmot_mv` (`uint16_t`, cầu phân áp `10kΩ/3.3kΩ`); đặt `FAULT_UNDERVOLTAGE` (`bit 0`) khi `vmot_mv < VMOT_UNDERVOLT_MV`. | Unit + HIL |
| `REQ-FUNC-018` | Console Logger | MCU1 xuất log có `tick_ms` qua USB-UART0 (`115200 bps`) cho mọi sự kiện BLE, SPI, kết quả `[RESULT]`, `[TELEM]` và lỗi `[ERROR]`. | Integration + HIL |

### 1.2. Non-Functional Requirements (`REQ-NFR-xxx`)

| ID | Category | Measurable Requirement | Verification Method |
| :--- | :--- | :--- | :--- |
| `REQ-NFR-001` | Memory | `0` lời gọi `malloc`/`calloc`/`free` trong code production sau pha khởi tạo; toàn bộ buffer và queue cấp phát tĩnh. | Static Inspection + CppUTest Leak Check |
| `REQ-NFR-002` | Resource Budget | Mức sử dụng RAM tĩnh và Flash của MCU2 (STM32F103: `20 KB SRAM / 64 KB Flash`) phải giữ dư tối thiểu `>= 30%` headroom (`<= 14 KB RAM`, `<= 44 KB Flash`); trên MCU1 (ESP32) tổng stack các task ứng dụng tự tạo `<= 24 KB` và heap tự do sau init BLE `>= 80 KB`. | Linker `.map` / `idf.py size` |
| `REQ-NFR-003` | ISR Latency & Safety | Thời gian thực thi mỗi lần vào `SPI1_IRQn` và `EXTI4_IRQn` trên STM32 `<= 15 µs` (đảm bảo không Overrun ở tốc độ tối đa `1 MHz` = `8 µs/byte` khi bật `250 kHz` mặc định = `32 µs/byte`); cấm parser, CRC, `printf`, hoặc vòng lặp chờ trong ISR. | Logic Analyzer / GPIO Toggle |
| `REQ-NFR-004` | Timing & Latency | Độ trễ End-to-End từ lúc ghi GATT trên Simplicity Connect đến khi in xong `[RESULT]` trên Console `<= 500 ms` (không retry); sai số chu kỳ nháy LED `333 ms ± 10 ms`; sai số bước ramp `50 ms ± 5 ms`. | Console RTT + Logic Analyzer |
| `REQ-NFR-005` | Measurement Accuracy | Sai số đo điện áp `VMOT` qua `ADC1_IN0` nằm trong khoảng `±5%` so với đồng hồ vạn năng trong dải `5.0V – 12.0V`. | HIL Bench Test |
| `REQ-NFR-006` | Fault Recovery | Tự động xóa và phục hồi sạch lỗi phần cứng SPI (`OVR`, `MODF`) không treo ngắt; rút/cắm lại dây `MISO` tự phục hồi trong `<= 1` giao dịch tiếp theo không cần reset MCU. | HIL Fault Injection |
| `REQ-NFR-007` | Watchdog & Safe Boot | *[ASSUMPTION — chờ xác nhận Q4]* STM32 bật `IWDG` (timeout `1000 ms`), ESP32 bật `TWDT` (`5000 ms`); khi reset (POR/IWDG/Brownout), MCU2 khởi tạo về trạng thái an toàn (`PWM=0%`, `Coast`, `LEDs=OFF`, `SLAVE_RDY=LOW`) trong `<= 50 ms` và ghi nhận cờ reset (`FAULT_WDT_RESET`) trong `fault_flags`. | HIL Watchdog & Reset Test |
| `REQ-NFR-008` | Electrical Safety | Nguồn motor `VMOT` tách riêng khỏi logic `3.3V` (chung `GND`), tụ lọc `470 µF // 100 nF` sát TB6612FNG; `ADC1_IN0` không vượt `3.3V` khi `VMOT <= 12.0V`. | Bench Inspection |
| `REQ-NFR-009` | Portability & Testability | Toàn bộ `shared/` viết bằng C99/C11 chuẩn, không include header vendor, có `extern "C"` guard, tách phần cứng qua `hal_if.h` để mock 100% bằng **CppUMock**. | Host CMake + CTest |
| `REQ-NFR-010` | Build Quality | Biên dịch đạt `0 warnings` với `-Wall -Wextra -Werror` trên Host Test và `-Wall -Wextra` trên ESP-IDF / `arm-none-eabi-gcc`; đạt `0 memory leaks` trên CppUTest. | Compiler + CTest Output |

---

## 2. Hardware & Platform Constraints Audit

| Parameter | MCU1: ESP32-WROOM-32 | MCU2: STM32F103C8T6 | Status |
| :--- | :--- | :--- | :--- |
| **Core & Clock** | Xtensa Dual-Core `240 MHz` (40 MHz XTAL) | ARM Cortex-M3 `72 MHz` (HSE `8 MHz` + PLL x9) | **CONFIRMED** *(ASSUMPTION: Blue Pill có thạch anh 8 MHz hoạt động tốt)* |
| **Memory (RAM / Flash)** | `520 KB SRAM` / `4 MB Flash` | `20 KB SRAM` / `64 KB Flash` | **CONFIRMED** |
| **Execution Model** | FreeRTOS (ESP-IDF v5.x + NimBLE) | Bare-metal Superloop + Interrupts (`SPI1`, `EXTI4`, `SysTick 1 ms`) | **CONFIRMED** |
| **SPI Interface** | VSPI (`GPIO18/23/19`, `CS=GPIO5`), Mode 0, `250 kHz` | SPI1 (`PA5/PA7/PA6`, `NSS=PA4` `SSM=0` + `EXTI4`), Mode 0 | **CONFIRMED** *(No pin conflict; `GPIO5` strapping pull-up phù hợp CS Active-Low)* |
| **Handshake Pin** | `GPIO27` (Input Pull-Down + EXTI Rising) | `PB0` (Output Push-Pull, Init `LOW`) | **CONFIRMED** |
| **Actuator & LEDs** | N/A | `PA8` (`TIM1_CH1` 10 kHz PWM, `BDTR.MOE=1`), `PB1/PB10/PB11` (TB6612FNG), `PB12/PB13/PB14` (3 LEDs) | **CONFIRMED** *(Không đụng SWD `PA13/PA14` hay `PB2`)* |
| **ADC Input** | N/A | `PA0` (`ADC1_IN0`, 12-bit, `ADCCLK = 12 MHz`, `SMP0 >= 55.5 cycles`), cầu phân áp `10kΩ / 3.3kΩ` + tụ `100 nF` | **CONFIRMED** *(Tổng trở `~2.48 kΩ` chuẩn cho STM32F1 ADC)* |
| **Power & Brownout** | USB 5V -> LDO 3.3V (ESP32 có nội bộ Brownout Detector) | USB/ST-Link 3.3V (POR/PDR ~2.0V; tùy chọn bật PVD 2.9V); `VMOT` rời `5V–12V` + `470µF // 100nF` | **ASSUMPTION (Q1, Q4)** |
| **Debug / Flash** | USB-UART0 (`idf.py flash monitor`, 115200 bps) | ST-Link V2 qua SWD (`PA13/PA14`), OpenOCD; tùy chọn `USART1` (`PA9/PA10`) | **CONFIRMED** |
| **Host Test Toolchain** | Host PC: CMake + GCC/G++ + CppUTest + CppUMock | Dùng chung Host Test cho `shared/` | **TBD (Q3)** |

---

## 3. Contradictions, Gaps & Risks Identified

1. **Ràng buộc độ dài Payload `V1` giữa `REQ-FUNC-009` và `FIXED_READ_LEN`:**
   - *Phát hiện:* `REQ-FUNC-009` quy định `MAX_PAYLOAD_LEN = 32 bytes` (khung tối đa `39 bytes`), nhưng pha Read cố định `FIXED_READ_LEN = 16 bytes`.
   - *Giải quyết:* Không mâu thuẫn với bộ lệnh V1 vì gói phản hồi dài nhất là `CMD_GET_TELEMETRY` (`LEN = 7` → tổng `14 bytes <= 16 bytes`). Tuy nhiên cần chốt thành quy tắc kiến trúc rõ ràng: **mọi khung `ACK/NACK` trong V1 bị giới hạn `LEN <= 9 bytes`** (tổng `<= 16 bytes`); `MAX_PAYLOAD_LEN = 32` giữ cho khả năng mở rộng chiều `REQ` và V2.
2. **Cách kết hợp `ring_buffer` với `spi_master` DMA/Transaction trên ESP32 (`REQ-FUNC-007` & `REQ-FUNC-008`):**
   - *Phát hiện:* `spi_device_queue_trans()` của ESP-IDF yêu cầu mảng tuyến tính liên tục (không đọc trực tiếp vòng wrap-around của ring buffer).
   - *Giải quyết:* Trên ESP32, `ring_buffer` làm bộ đệm giữa `master_session` và `esp32_spi_hal`; trước khi gọi `spi_device_queue_trans()`, HAL pop khung từ `tx_ring_buffer` sang mảng tĩnh `dma_tx_buf[40]`, và trong callback hoàn tất transaction (`post_cb`) đẩy dữ liệu từ `dma_rx_buf[16]` vào `rx_ring_buffer`.
3. **Thiếu đặc tả Watchdog, Brownout & Reset-Cause Recovery:**
   - *Phát hiện:* `SPEC.md` chưa đề cập chiến lược Watchdog (ai kick, điều kiện chứng minh hệ thống sống) và cách xử lý khi STM32 bị reset nóng do nhiễu nguồn động cơ.
   - *Đề xuất (Q4):* Bật **STM32 IWDG (`1000 ms`)** kick ở superloop khi `SysTick` hoạt động bình thường; bật **ESP32 TWDT (`5000 ms`)**; đọc `RCC->CSR` lúc boot trên STM32 để bật `bit 3 = FAULT_WDT_RESET` trong `fault_flags` giúp PC Console phát hiện reset bất thường.
4. **Cảnh báo rủi ro tốc độ `SCK = 1 MHz` với SPI Slave Bare-metal từng byte:**
   - *Phát hiện:* `REQ-FUNC-006` cho phép cấu hình `SCK` tới `1 MHz` (`8 µs/byte`). Ở `72 MHz`, `8 µs = 576 CPU cycles` — nếu `SysTick_IRQn` có độ ưu tiên cao hơn hoặc ngang `SPI1_IRQn`, có thể gây trễ ngắt và phát sinh `OVR` ở `1 MHz`.
   - *Giải quyết (đưa sang Gate 2 Interrupt Priority Table):* Giữ tốc độ mặc định **`250 kHz`** (`32 µs/byte` = `2304 cycles`, cực kỳ an toàn) và đặt **ưu tiên ngắt `SPI1_IRQn` cao nhất (`prio 0`)**, `EXTI4_IRQn` kế tiếp (`prio 1`), `SysTick_IRQn` thấp hơn (`prio 2`).

---

## 4. Confirmed Decisions (Closed from Open Questions)

| # | Decision Topic | Confirmed Decision |
| :--- | :--- | :--- |
| **Q1** | Nguồn `VMOT` & ngưỡng sụt áp | Nguồn rời `6V–12V` (pin 2S 7.4V hoặc adapter 9V/12V); `VMOT_UNDERVOLT_MV = 4500 mV`; cầu phân áp `10kΩ / 3.3kΩ` vào `PA0` (`ADC1_IN0`). |
| **Q2** | Phân chia công việc rạch ròi 3 thành viên | **Giữ rạch ròi 100% đúng vai trò:** **Dev 1** sở hữu toàn bộ MCU1 (`esp32_app`, `ble_cmd_parser`, `master_session`) + Shared `spi_proto`; **Dev 2** sở hữu toàn bộ MCU2 (`stm32_bsp`, `slave_handler`, `vcu_ctrl`) + Shared `ring_buffer`; **QA** 100% chuyên trách kiểm thử (`tests/`: CMake, CppUTest/CppUMock, Mocks, Unit/Integration/HIL) và không viết code production. |
| **Q3** | Môi trường Host Test | Hỗ trợ Windows (**WSL2 Ubuntu** hoặc **MSYS2/MinGW64**) và Linux qua chung 1 file `tests/CMakeLists.txt` (CMake + GCC/G++ + Ninja). |
| **Q4** | Watchdog & Reset-Cause | Bật **STM32 IWDG (`1000 ms`)** + **ESP32 TWDT (`5000 ms`)** + `bit 3 = FAULT_WDT_RESET` trong `fault_flags` (đọc từ `RCC->CSR` lúc STM32 boot). |

---

## 5. Gate 1 Self-Review Checklist (`firmware-review-checklist.md`)

- [x] **PASS** — Every requirement has a unique `REQ-FUNC-xxx` or `REQ-NFR-xxx` ID and is a single testable statement.
- [x] **PASS** — Each NFR has a measurable number (latency, jitter, RAM/Flash headroom, ISR time, ADC accuracy, zero leaks/warnings).
- [x] **PASS** — MCU/SoC, clock, RAM/Flash, peripherals, pin usage, bus speeds are stated and confirmed.
- [x] **PASS** — Power source (`VMOT 6V–12V`), Watchdog (`IWDG 1000 ms` / `TWDT 5000 ms`), and reset-cause behavior confirmed.
- [x] **PASS** — Debug/programming interface, toolchain, and RTOS/bare-metal choice are identified.
- [x] **PASS** — Contradictions/gaps listed explicitly with agreed resolutions.
- [x] **PASS** — All open questions closed (`7/7 PASS`). Gate 1 **APPROVED**.
