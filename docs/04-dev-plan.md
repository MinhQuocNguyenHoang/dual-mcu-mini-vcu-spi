# Implementation Plan — Dual-MCU Mini-VCU (V1.1 — 2 Weeks)

Version: 1.1 | Status: Ready | Date: 2026-12-08
**Team Mode:** 3 thành viên — phân tách rạch ròi (**Dev 1: MCU1 ESP32** | **Dev 2: MCU2 STM32 Bare-metal + OLED** | **QA: 100% CppUTest + CppUMock + HIL**)
**Frozen Contracts:** 13 file `.h` (`6` trong `shared/include/` + `7` trong `hal/{common,mcu1,mcu2}/` đóng băng tại `docs/03-lld.md`)

---

## 1. Implementation Strategy & Tooling Baseline

- **Order:** **Interface-First + Bottom-Up song song (Lộ trình 14 ngày):**
  - **Ngày 1 (M1):** Chốt 13 file `.h` đóng băng từ `docs/03-lld.md` và dựng baseline build xanh cho cả 3 target (`tests/`, `mcu1_esp32`, `mcu2_stm32`).
  - **Ngày 2–5 (M2):** QA dựng `tests/mocks/` (7 mocks) và viết bộ test cho `unit_test_runner` + `integration_test_runner` song song lúc Dev 1 & Dev 2 hoàn thiện `shared/src/` thuần C99 -> đạt **100% Host PC pass** trước khi xuống mạch thật.
  - **Ngày 6–9 (M3):** Dev 1 bring-up NimBLE `MINI_VCU_BLE` + VSPI + Console trên ESP32; Dev 2 bring-up Bare-metal STM32 (`RCC 72 MHz`, `TIM1_CH1` PWM TB6612FNG, `SPI1` Slave `TXEIE/RXNE/ERR`, Soft-I2C OLED SSD1306 Kiểu A).
  - **Ngày 10–12 (M4):** Ghép 6 dây SPI giữa ESP32 và STM32 trên mạch đục lỗ, chạy thông suốt 5 lệnh từ Simplicity Connect -> PC Console + OLED đồng hồ quay mượt, chụp Logic Analyzer 5 kênh.
  - **Ngày 13–14 (M5):** QA chủ trì nghiệm thu toàn bộ HIL Test Plan (`docs/05-test-plan.md`), test rút dây `MISO`, soak test, hoàn thiện báo cáo & diễn tập demo.
- **Compiler & Static Analysis Policy:**
  - Host PC (GCC/G++): `-std=c99 -Wall -Wextra -Werror -Wshadow -Wconversion` (C) và `-std=c++17 -Wall -Wextra` (CppUTest).
  - Target STM32 (`arm-none-eabi-gcc`): `-mcpu=cortex-m3 -mthumb -std=c99 -Os -Wall -Wextra -ffunction-sections -fdata-sections -Wl,--gc-sections`.
  - Target ESP32 (ESP-IDF v5.x): `-Wall -Wextra` trên component `main` và `shared`.
  - Static analysis: `cppcheck --enable=warning,performance,portability --std=c99 --error-exitcode=1 shared/src/ firmware/mcu2_stm32/src/`.
  - Formatter: `clang-format` trước mỗi PR.

---

## 2. Milestones (2-Week Schedule)

| MS | Timeline | Goal | Verifiable Exit Criteria |
| :--- | :--- | :--- | :--- |
| **M1** | Ngày 1 | **Baseline, 13 Frozen `.h` & Split Test Harness** | `tests/` build xanh 2 binary (`unit_test_runner`, `integration_test_runner`); `mcu1_esp32` build được app trống; `mcu2_stm32` build được `mcu2_stm32.elf` + nạp SWD ST-Link V2. |
| **M2** | Ngày 2–5 | **Host-Verified Shared Core (100% PC Pass)** | Toàn bộ 6 module `shared/src/` hoàn tất; `ctest` chạy cả `unit_test_runner` và `integration_test_runner` đạt **100% pass, `0 warnings`, `0 memory leaks`**. |
| **M3** | Ngày 6–9 | **Standalone MCU Bring-Up** | **MCU1:** Simplicity Connect kết nối `MINI_VCU_BLE`, in log Console, Logic Analyzer xác nhận SPI Mode 0 & `CS >= 50 µs`.<br>**MCU2:** 72 MHz, `TIM1_CH1` 10 kHz kéo motor DC ramp mượt, OLED SSD1306 Kiểu A hiện Splash 3 MSSV + kim đồng hồ `0..120 km/h` không dùng float. |
| **M4** | Ngày 10–12 | **Wired Dual-MCU SPI + BLE + OLED Integration** | Nối 6 dây trên mạch đục lỗ; chạy đủ 5 lệnh (`PING`, `SPD`, `SPD +/-`, `STOP`, `STAT`); chụp Logic Analyzer 5 kênh khớp `SPEC.md`; vẽ OLED không làm mất byte SPI. |
| **M5** | Ngày 13–14 | **HIL Verification, Fault Injection & Demo** | Vượt qua toàn bộ `TC-H-001..009` trong `docs/05-test-plan.md`, lưu ảnh Logic Analyzer + log Console vào `docs/`, sẵn sàng bảo vệ. |

---

## 3. Work Packages & Dependency Graph

| WP | Module(s) | Depends On | Owner | Est. Effort | Requirements | Contract Header(s) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **WP-01** | Repo Skeleton, 13 Frozen `.h` Contracts & Build Baseline | — | Cả nhóm | 0.5 ngày | `REQ-NFR-009` | 6 `.h` trong `shared/include/` + 7 `.h` trong `hal/` |
| **WP-02** | `tests/` CMake (Split Runners) + 7 CppUMock HAL Stubs | `WP-01` | **QA** | 1 ngày | `REQ-NFR-009` | `hal/common/*`, `hal/mcu1/*`, `hal/mcu2/*` |
| **WP-03** | `MOD-001` (`ring_buffer.c`) + `MOD-007` (`vcu_ctrl.c`) | `WP-01` | **Dev 2** | 1.5 ngày | `REQ-FUNC-008`, `010`, `013`, `014`, `REQ-NFR-005` | `ring_buffer.h`, `vcu_ctrl.h`, `hal_motor.h`, `hal_oled.h` |
| **WP-04** | `MOD-002` (`spi_proto.c`) + `MOD-003` (`ble_cmd_parser.c`) | `WP-01` | **Dev 1** | 1.5 ngày | `REQ-FUNC-003`, `004`, `009`, `010`, `011` | `spi_proto.h`, `ble_cmd_parser.h` |
| **WP-05** | `MOD-005` (`master_session.c`) | `WP-04` | **Dev 1** | 1.5 ngày | `REQ-FUNC-004`, `005`, `011`, `012` | `master_session.h`, `hal_time.h`, `hal_spi_master.h`, `hal_console.h`, `hal_ble_notify.h` |
| **WP-06** | `MOD-006` (`slave_handler.c`) | `WP-03`, `WP-04` *(chỉ cần `.h`)* | **Dev 2** | 1 ngày | `REQ-FUNC-010`, `011`, `012`, `REQ-NFR-006` | `slave_handler.h`, `hal_spi_slave.h` |
| **WP-07** | Host Unit (`TC-U`) & Loopback Fault-Injection (`TC-I`) Suite | `WP-02` *(song song WP-03..06)* | **QA** | 2.5 ngày | `REQ-FUNC-003..014`, `REQ-NFR-001`, `009` | Toàn bộ 13 `.h` |
| **WP-08** | `firmware/mcu1_esp32/` (NimBLE `MINI_VCU_BLE` + VSPI + EXTI + Console) | `WP-05` | **Dev 1** | 3 ngày | `REQ-FUNC-001..007`, `REQ-NFR-001..004`, `007` | `hal_time.h`, `hal/mcu1/*`, `master_session.h` |
| **WP-09** | `firmware/mcu2_stm32/` Bare-metal BSP (RCC, SysTick, TIM1 PWM, SPI1 `TXEIE`, Soft-I2C SSD1306 Kiểu A) | `WP-03`, `WP-06` | **Dev 2** | 4 ngày | `REQ-FUNC-006..008`, `011..014`, `REQ-NFR-001..008` | `hal_time.h`, `hal/mcu2/*`, `slave_handler.h` |
| **WP-10** | Dual-MCU Integration & HIL Verification (Logic Analyzer + Simplicity Connect) | `WP-07`, `WP-08`, `WP-09` | **QA** (chủ trì) + Dev 1 & Dev 2 | 2 ngày | Toàn bộ `REQ-FUNC` & `REQ-NFR` | `docs/05-test-plan.md` |

```mermaid
flowchart LR
  WP01["WP-01: 13 Frozen .h<br/>(All)"]
  WP02["WP-02: Split Runners + 7 Mocks<br/>(QA)"]
  WP03["WP-03: ring_buffer + vcu_ctrl<br/>(Dev 2)"]
  WP04["WP-04: spi_proto + ble_parser<br/>(Dev 1)"]
  WP05["WP-05: master_session<br/>(Dev 1)"]
  WP06["WP-06: slave_handler<br/>(Dev 2)"]
  WP07["WP-07: Unit + Integration Tests<br/>(QA)"]
  WP08["WP-08: MCU1 ESP32 BSP<br/>(Dev 1)"]
  WP09["WP-09: MCU2 STM32 + OLED BSP<br/>(Dev 2)"]
  WP10["WP-10: HIL + Demo<br/>(QA + Dev1 + Dev2)"]

  WP01 --> WP02
  WP01 --> WP03
  WP01 --> WP04
  WP04 --> WP05
  WP03 --> WP06
  WP02 --> WP07
  WP05 --> WP07
  WP06 --> WP07
  WP05 --> WP08
  WP06 --> WP09
  WP07 --> WP10
  WP08 --> WP10
  WP09 --> WP10
```

**Parallel Execution Rule:** Mỗi file thuộc đúng 1 Owner duy nhất. Nếu phát hiện cần sửa bất kỳ chữ ký/struct/enum nào trong 13 file `.h` đóng băng, phải cập nhật `docs/03-lld.md` và thông báo cả 3 người trước khi code.

---

## 4. Per-Module Dev Guidance & Technical Pitfalls

### WP-02 & WP-07 / `tests/` (Split Test Runners & Mocks) — Owner: QA
- **Definition of Done:**
  - [ ] `ctest --test-dir build/tests --output-on-failure` chạy xanh cả `unit_test_runner` và `integration_test_runner`.
  - [ ] `0 memory leaks` (CppUTest), `0 compiler warnings`, line coverage `>= 90%` trên `shared/src/`.
- **Technical Pitfalls:**
  - **Tách riêng 2 binary cho Link-Time Seam:** `unit_test_runner` link với toàn bộ 7 file trong `tests/mocks/`; `integration_test_runner` link với `fake_spi_wire.cpp` (cung cấp `hal_spi_master_*` và `hal_spi_slave_*`) cộng với 5 mock còn lại (`time`, `console`, `ble_notify`, `motor`, `oled`) — **không link** `mock_hal_spi_master.cpp` và `mock_hal_spi_slave.cpp` vào `integration_test_runner` để tránh lỗi `multiple definition`.

### WP-03 / `MOD-001` (`ring_buffer`) & `MOD-007` (`vcu_ctrl`) — Owner: Dev 2
- **Definition of Done:**
  - [ ] Build 0 warnings (`-Wall -Wextra -Werror -Wshadow -Wconversion`) và `cppcheck` sạch.
  - [ ] Pass 100% `test_ring_buffer.cpp` và `test_vcu_ctrl.cpp` (0 memory leaks).
- **Technical Pitfalls:**
  - **SPSC Memory Ordering:** Trong `rb_push()`, ghi `rb->storage[rb->head & rb->mask] = byte` **trước**, chèn compiler barrier `__asm volatile("" ::: "memory")`, rồi mới tăng `rb->head`. Tương tự trong `rb_pop()`, đọc data trước khi tăng `tail`.
  - **Tick Wraparound:** Mọi kiểm tra chu kỳ `50 ms` (ramp) và `100 ms` (OLED) bắt buộc dùng `(uint32_t)(now_ms - last_ms) >= period_ms`.
  - **OLED Dirty Flag & Zero-Float:** Chỉ gọi `hal_oled_render_speed()` khi `oled_dirty == true` và đủ `100 ms` kể từ lần vẽ trước (tránh tốn CPU vẽ lại khi tốc độ đứng yên). Quy đổi tốc độ dùng số nguyên `(uint16_t)pct * 120U / 100U` — cấm `float`.

### WP-04 & WP-05 / `MOD-002`, `MOD-003`, `MOD-005` — Owner: Dev 1
- **Definition of Done:**
  - [ ] Build 0 warnings + `cppcheck` sạch.
  - [ ] Pass 100% `test_spi_proto.cpp`, `test_ble_cmd_parser.cpp`, `test_master_session.cpp`.
- **Technical Pitfalls:**
  - **BLE Non-Null-Terminated Buffer:** `ble_cmd_parse(data, len, out)` tuyệt đối không gọi `strlen`/`strcmp`/`sscanf` trực tiếp lên `data`; phải copy tối đa `32` byte vào `char tmp[33]` cục bộ rồi tự gán `tmp[len] = '\0'`.
  - **Big-Endian Wire Format:** Tách/ghép `CRC16` từng byte (`(uint8_t)(crc >> 8)`, `(uint8_t)(crc & 0xFFU)`), cấm cast con trỏ `uint16_t *`.
  - **Retry giữ nguyên `active_seq`:** Chỉ tăng `ctx->next_seq` khi lấy lệnh mới từ `IDLE`; khi Retry do timeout `300 ms` hoặc Read lỗi byte 0 `!= 0xA5`/CRC/SEQ phải gửi lại đúng `tx_buf` giữ nguyên `active_seq`.

### WP-06 / `MOD-006` (`slave_handler`) — Owner: Dev 2
- **Definition of Done:**
  - [ ] Pass 100% `test_slave_handler.cpp` và `test_master_slave_loopback.cpp`.
- **Technical Pitfalls:**
  - **First-Packet Bug (`SEQ = 0`):** Khởi tạo `has_last_seq = false`. Chỉ trả cache cũ khi `ctx->has_last_seq && (req.seq == ctx->last_seq)`.
  - **Nạp phản hồi an toàn & Thống kê:** Chỉ gọi `hal_spi_slave_prepare_tx_resp()` khi `hal_spi_slave_is_cs_high() == true`. Nhớ đọc `hal_spi_slave_take_ovr_fault()` để cộng `rx_err_cnt` khi xảy ra Overrun.

### WP-08 / `firmware/mcu1_esp32/` (ESP32 BSP) — Owner: Dev 1
- **Definition of Done:**
  - [ ] `idf.py build` sạch `0 warnings` trên `main/` và `shared/`; đo `idf.py size` xác nhận `> 220 KB` free DRAM.
  - [ ] Simplicity Connect quét thấy `MINI_VCU_BLE`, gửi đủ 5 lệnh in log chuẩn, ngắt BLE tự quảng bá lại `<= 1000 ms`.
- **Technical Pitfalls:**
  - **Thu hồi Transaction SPI bắt buộc:** Mỗi lời gọi `spi_device_queue_trans()` phải đi kèm **`spi_device_get_trans_result()`** (trong `hal_spi_master_poll_done()`) để giải phóng slot hàng đợi của ESP-IDF driver; quên gọi sẽ gây kẹt `ESP_ERR_TIMEOUT` sau vài lệnh!
  - **Manual CS Setup `>= 50 µs`:** Đặt `spics_io_num = -1` trong `spi_device_interface_config_t`; kéo `GPIO5 = LOW` rồi `esp_rom_delay_us(60)` trước khi gọi `spi_device_queue_trans()`.
  - **IRAM ISR & DMA Alignment:** `GPIO27` EXTI và `post_cb` chỉ gọi `xTaskNotifyFromISR` (cấm `ESP_LOGI`/`printf`); khai báo `static DMA_ATTR uint8_t dma_tx_buf[40], dma_rx_buf[16]`.

### WP-09 / `firmware/mcu2_stm32/` (STM32F103 Bare-metal + OLED BSP) — Owner: Dev 2
- **Definition of Done:**
  - [ ] `arm-none-eabi-gcc` build `mcu2_stm32.elf` đạt `0 warnings`, Flash `<= 24 KB`, RAM `<= 5 KB`, kiểm tra `arm-none-eabi-nm` xác nhận **`0` symbol soft-float (`__aeabi_f*`/`__aeabi_d*`)**.
  - [ ] 100% Bare-metal (chỉ CMSIS `stm32f103xb.h` + `core_cm3.h`, không STM32 HAL/LL).
- **Technical Pitfalls (Cực quan trọng trên STM32F103):**
  - **Flash Wait States trước khi tăng 72 MHz:** Đặt `FLASH->ACR |= FLASH_ACR_LATENCY_2 | FLASH_ACR_PRFTBE` **trước** khi chọn PLL 72 MHz làm `SYSCLK`.
  - **TIM1 Advanced Timer Output (`PA8`):** Bắt buộc bật **`TIM1->BDTR |= TIM_BDTR_MOE`** thì `PA8` mới ra xung PWM 10 kHz.
  - **SPI1 `TXEIE` chống TX Underrun & Chống kẹt ngắt:** Khi chuẩn bị pha Read (`CS == HIGH`), xả `SPE=0/1`, ghi `byte[0] = 0xA5` vào `SPI1->DR`, đẩy `byte[1..15]` vào `tx_rb`, bật `SPI1->CR2 |= SPI_CR2_TXEIE`, rồi kéo `PB0 (SLAVE_RDY) = HIGH`. Trong `SPI1_IRQn`, nếu nhận `MOSI[0] == 0xA5` (Write Phase) hoặc trong `EXTI4_IRQn` (CS cạnh lên), **bắt buộc tắt `SPI1->CR2 &= ~SPI_CR2_TXEIE` ngay lập tức**, nếu không ngắt `TXE` sẽ bắn liên tục làm treo CPU!
  - **SPI1 `OVR` Clearing Sequence:** Phải đọc `SPI1->DR` trước rồi mới đọc `SPI1->SR` để xóa cờ `OVR`.
  - **Software I2C Open-Drain & Không chặn ngắt SPI:** Cấu hình `PB6/PB7` chế độ Output Open-Drain (`MODE=11` hoặc `10`, `CNF=01`), **tuyệt đối không gọi `__disable_irq()`** trong hàm bit-bang I2C để `SPI1_IRQn` (prio 0) luôn preempt an toàn khi đang vẽ OLED. Mọi vòng chờ ACK I2C phải có giới hạn số bước (không `while` vô hạn khi rút màn hình OLED).
  - **Thứ tự trong `main()`:** Gọi `slave_handler_process()` **trước** `vcu_ctrl_tick()` để chắc chắn `ACK` được nạp và kéo `SLAVE_RDY = HIGH` trước khi vẽ khung hình OLED mới.

### Self-Review Checklist (Bắt buộc trước mỗi PR)
- [ ] Không có blocking call (`delay`, `while` chờ cờ HW, vẽ OLED, `printf`) trong ISR.
- [ ] Mọi dữ liệu chia sẻ tuân thủ bảng Section 5 của `docs/03-lld.md`.
- [ ] Không có `malloc`/`calloc`/`free` sau init; không có `float`/`double` trên STM32.
- [ ] Mọi bộ đếm thời gian dùng phép trừ không dấu `(uint32_t)(now - start) >= period`.
- [ ] `ctest` pass 100% cả 2 test runner (`0 warnings`, `0 leaks`).

---

## 5. Design Feedback Loop (Hardware Deviation Protocol)

Nếu quá trình hàn mạch đục lỗ / bring-up phát hiện khác biệt phần cứng (ví dụ: OLED dùng địa chỉ `0x3D` thay vì `0x3C`, cần chỉnh tốc độ bit-bang I2C hoặc tốc độ SPI):
1. Dừng code bản vá tạm thời.
2. Ghi vào bảng **Design Change Log** bên dưới.
3. Cập nhật `SPEC.md` và `docs/03-lld.md` (nếu đổi hợp đồng `.h` hoặc pinout).
4. Thông báo cả 3 thành viên đồng bộ Mock/Test rồi mới sửa firmware.

| Date | Issue | Affected Docs / Contracts | Decision | Approved By |
| :--- | :--- | :--- | :--- | :--- |
| 2026-12-02 | Baseline V1 frozen | `SPEC.md`, `docs/01..05` | Approved Actuator Test Bench V1 | Team Lead |
| 2026-12-08 | Rút gọn phạm vi cho tiến độ **2 tuần** (`SPEC.pdf` V1.1) | Toàn bộ `SPEC.md`, `docs/01..05`, `hal/`, `firmware/mcu2_stm32/`, `tests/` | Chuyển sang **Dual-MCU Mini-VCU (V1.1)**: bỏ LED/ADC/E-Stop/IWDG, thêm OLED SSD1306 Kiểu A (Soft-I2C `PB6/PB7`), rút gọn `5 CMD / 7 NACK / 7 HAL headers`, bổ sung `TXEIE` + `spi_device_get_trans_result()`, tách `unit_test_runner` & `integration_test_runner` | Team Lead |

---

## 6. Project Risks & Mitigation (2-Week Timeline)

| Risk | Likelihood | Impact | Mitigation |
| :--- | :--- | :--- | :--- |
| Dev 2 vừa làm SPI1 Slave vừa làm Soft-I2C OLED SSD1306 trong 4 ngày | Medium | High | Tách rõ bước bring-up M3: Ngày 6–7 xong `RCC + TIM1 PWM + SPI1 Slave` (ưu tiên số 1 để kịp ghép ESP32); Ngày 8–9 ghép Soft-I2C + vẽ cung/kim OLED bằng LUT 21 điểm tính sẵn. |
| Ngắt `TXEIE` không được tắt đúng lúc gây treo CPU STM32 | Medium | High | Kiểm tra kỹ 3 điểm tắt `TXEIE`: (1) lúc init, (2) khi `MOSI[0] == 0xA5` trong `SPI1_IRQn`, (3) trong `EXTI4_IRQn` cạnh lên `CS`. Verify ngay bằng Logic Analyzer ở M3. |
| Nhiễu motor DC làm sụt áp hoặc gây `OVR` trên mạch đục lỗ | Medium | High | Tách riêng nguồn `VMOT` (`5V–12V`) + tụ `470 µF // 100 nF` hàn sát chân TB6612FNG, đi dây GND hình sao, xóa `OVR` đúng chuỗi `DR -> SR` và kiểm chứng rút dây ở M4. |
| Thạch anh HSE 8 MHz trên Blue Pill clone không chạy | Low | Medium | Thêm timeout chờ `HSERDY` trong `bsp_rcc_systick.c` (fallback HSI 64 MHz nếu cần). |

---

## 7. Gate 4 Self-Review Checklist (`firmware-review-checklist.md`)

- [x] **PASS** — Work Packages (`WP-01..WP-10`) are independent given 13 frozen `.h`; Mermaid dependency graph is acyclic.
- [x] **PASS** — Implementation order is interface-first + bottom-up with 5 verifiable milestones fitting the 2-week schedule.
- [x] **PASS** — Each WP/module has clear Definition of Done (0 warnings, static analysis, unit tests, resource & zero-float checks).
- [x] **PASS** — Pitfalls cover SPSC barriers, `TXEIE` underrun/lockup, `spi_device_get_trans_result()`, Soft-I2C preemption by `SPI1_IRQn`, `TIM1.MOE`, `OVR`, zero-float LUT, and split test runners.
- [x] **PASS** — Strict single-owner parallel workflow prevents shared-file conflicts among Dev 1, Dev 2, and QA.
- [x] **PASS** — Design feedback loop and Change Log (recording V1 -> V1.1) are explicit.
- [x] **PASS** — Compiler flags and static analysis (`cppcheck`) are defined.
- [x] **PASS** — Zero implementation code appears in the plan.
