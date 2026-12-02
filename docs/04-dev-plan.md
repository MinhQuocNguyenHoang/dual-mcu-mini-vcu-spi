# Implementation Plan — Smart BLE-to-SPI Actuator Test Bench

Version: 1.0 | Status: Ready | Date: 2026-12-02
**Team Mode:** 3 thành viên — phân tách rạch ròi (**Dev 1: MCU1 ESP32** | **Dev 2: MCU2 STM32 Bare-metal** | **QA: 100% CppUTest + CppUMock + HIL**)
**Frozen Contracts:** 6 file `.h` trong `shared/include/` + 9 file `.h` trong `hal/{common,mcu1,mcu2}/` (đóng băng tại `docs/03-lld.md`)

---

## 1. Implementation Strategy & Tooling Baseline

- **Order:** **Interface-First + Bottom-Up song song** — Đóng băng 9 file `.h` ở Milestone 1 để 3 thành viên chạy song song ngay từ ngày đầu:
  - **QA** dựng `tests/` + CppUMock stubs ngay dựa trên 9 file `.h` đóng băng (không phải chờ Dev code xong).
  - **Dev 1** & **Dev 2** hoàn thiện tầng `shared/src/` thuần C trước (đẩy lên để QA chạy Unit Test 100% pass trên PC), sau đó mới xuống tầng `firmware/` phần cứng thật.
- **Compiler & Static Analysis Policy:**
  - Host PC (GCC/G++): `-std=c99 -Wall -Wextra -Werror -Wshadow -Wconversion` (C) và `-std=c++17 -Wall -Wextra` (CppUTest).
  - Target STM32 (`arm-none-eabi-gcc`): `-mcpu=cortex-m3 -mthumb -std=c99 -Os -Wall -Wextra -ffunction-sections -fdata-sections -Wl,--gc-sections`.
  - Target ESP32 (ESP-IDF v5.x): `-Wall -Wextra` trên component `main` và `shared`.
  - Static analysis: `cppcheck --enable=warning,performance,portability --std=c99 --error-exitcode=1 shared/src/ firmware/mcu2_stm32/src/`.
  - Formatter: `clang-format` (style LLVM/Google 4-space) chạy trước mỗi commit.

---

## 2. Milestones

| MS | Goal | Verifiable Exit Criteria |
| :--- | :--- | :--- |
| **M1** | **Baseline, Frozen Headers & Test Harness** | 3 repo build đều chạy xanh: `tests/` chạy được 1 dummy test CppUTest trên PC; `mcu1_esp32` build được app trống trên ESP-IDF; `mcu2_stm32` build được `.elf` blink LED bằng `arm-none-eabi-gcc` + nạp qua ST-Link V2. |
| **M2** | **Host-Verified Shared Core (100% PC Pass)** | Toàn bộ 6 module trong `shared/src/` hoàn tất; `ctest` chạy đủ Unit Test + Loopback Fault-Injection Integration Test (QA) đạt **100% pass, `0 warnings`, `0 memory leaks`**. |
| **M3** | **Standalone MCU Bring-Up** | **MCU1:** Simplicity Connect kết nối `FW_ACT_BENCH`, gửi lệnh text in ra Console; giả lập SPI TX trên Logic Analyzer đúng Mode 0 & `CS >= 50 µs`.<br>**MCU2:** Bare-metal chạy đủ 72 MHz, LED 1.5 Hz, PWM 10 kHz TB6612FNG, Active Brake, ADC1 đo `VMOT` đúng `±5%` đồng hồ vạn năng, `IWDG` hoạt động. |
| **M4** | **Wired Dual-MCU SPI + BLE Integration** | Nối 6 dây (`SCK, MOSI, MISO, CS, SLAVE_RDY, GND`) giữa ESP32 và STM32; chạy thông suốt 8 lệnh `CMD` từ Simplicity Connect -> PC Console; chụp dạng sóng Logic Analyzer 5 kênh khớp `SPEC.md`. |
| **M5** | **HIL Verification, Fault Injection & Demo** | Vượt qua toàn bộ Test Plan Gate 5 (`docs/05-test-plan.md`): BLE Disconnect Fail-Safe, rút/cắm dây `MISO`, sụt áp `VMOT`, Watchdog reset, soak test ổn định; chốt báo cáo và demo. |

---

## 3. Work Packages & Dependency Graph

| WP | Module(s) | Depends On | Owner | Est. Effort | Requirements | Contract Header(s) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **WP-01** | Repo Skeleton, Frozen `.h` Contracts & Build Baseline | — | Cả nhóm (chốt chung) | 0.5 ngày | `REQ-NFR-009`, `010` | 6 `.h` trong `shared/include/` + 9 `.h` trong `hal/` |
| **WP-02** | `tests/` CMake + CppUTest/CppUMock Harness + HAL Mocks | `WP-01` | **QA** | 1.5 ngày | `REQ-NFR-009`, `010` | `hal/common/*`, `hal/mcu1/*`, `hal/mcu2/*` |
| **WP-03** | `MOD-001` (`ring_buffer.c`) + `MOD-007` (`vcu_ctrl.c`) | `WP-01` | **Dev 2** | 2 ngày | `REQ-FUNC-008`, `013..017` | `ring_buffer.h`, `vcu_ctrl.h`, `hal_led.h`, `hal_motor.h`, `hal_adc.h`, `hal_safety.h` |
| **WP-04** | `MOD-002` (`spi_proto.c`) + `MOD-003` (`ble_cmd_parser.c`) | `WP-01` | **Dev 1** | 2 ngày | `REQ-FUNC-003`, `004`, `009`, `010`, `011` | `spi_proto.h`, `ble_cmd_parser.h` |
| **WP-05** | `MOD-005` (`master_session.c`) | `WP-04` | **Dev 1** | 2 ngày | `REQ-FUNC-004`, `005`, `011`, `012`, `018` | `master_session.h`, `hal_time.h`, `hal_spi_master.h`, `hal_console.h`, `hal_ble_notify.h` |
| **WP-06** | `MOD-006` (`slave_handler.c`) | `WP-03`, `WP-04` *(chỉ cần `.h` đóng băng)* | **Dev 2** | 1.5 ngày | `REQ-FUNC-010`, `011`, `012` | `slave_handler.h`, `hal_spi_slave.h` |
| **WP-07** | Host Unit & Loopback Fault-Injection Test Suite | `WP-02` *(viết test song song với WP-03..06)* | **QA** | 3 ngày | `REQ-FUNC-003..018`, `REQ-NFR-001`, `009`, `010` | Toàn bộ `shared/include/*.h` & `hal/**/*.h` |
| **WP-08** | `firmware/mcu1_esp32/` (NimBLE + VSPI + EXTI + Console + TWDT) | `WP-05` | **Dev 1** | 3 ngày | `REQ-FUNC-001..007`, `018`, `REQ-NFR-002..007` | `hal/common/hal_time.h`, `hal/mcu1/*`, `master_session.h` |
| **WP-09** | `firmware/mcu2_stm32/` Bare-metal BSP (RCC, SysTick, TIM1, ADC1, SPI1 Slave, EXTI4, IWDG) | `WP-03`, `WP-06` | **Dev 2** | 4 ngày | `REQ-FUNC-006..008`, `011..017`, `REQ-NFR-002..008` | `hal/common/hal_time.h`, `hal/mcu2/*`, `slave_handler.h` |
| **WP-10** | Dual-MCU Integration & HIL Verification (Logic Analyzer + Simplicity Connect) | `WP-07`, `WP-08`, `WP-09` | **QA** (chủ trì) + Dev 1 & Dev 2 (hỗ trợ debug) | 2 ngày | Toàn bộ `REQ-FUNC` & `REQ-NFR` | `docs/05-test-plan.md` |

```mermaid
flowchart LR
  WP01["WP-01: Frozen .h<br/>(All)"]
  WP02["WP-02: CppUTest + Mocks<br/>(QA)"]
  WP03["WP-03: ring_buffer + vcu_ctrl<br/>(Dev 2)"]
  WP04["WP-04: spi_proto + ble_parser<br/>(Dev 1)"]
  WP05["WP-05: master_session<br/>(Dev 1)"]
  WP06["WP-06: slave_handler<br/>(Dev 2)"]
  WP07["WP-07: Unit + Integration Tests<br/>(QA)"]
  WP08["WP-08: MCU1 ESP32 BSP<br/>(Dev 1)"]
  WP09["WP-09: MCU2 STM32 Bare-metal<br/>(Dev 2)"]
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

**Parallel Execution Rule:** Không ai sửa file thuộc quyền sở hữu của người khác. Nếu cần thay đổi bất kỳ chữ ký hàm/struct/enum nào trong `shared/include/*.h`, phải dừng lại mở **Contract Change Request** và cập nhật `docs/03-lld.md` trước.

---

## 4. Per-Module Dev Guidance & Technical Pitfalls

### WP-03 / `MOD-001` (`ring_buffer`) & `MOD-007` (`vcu_ctrl`) — Owner: Dev 2
- **Definition of Done:**
  - [ ] Build 0 warnings (`-Wall -Wextra -Werror`) và `cppcheck` sạch.
  - [ ] Pass 100% `test_ring_buffer.cpp` và `test_vcu_ctrl.cpp` (0 memory leaks).
  - [ ] Đo kích thước RAM tĩnh khớp bảng ngân sách trong `docs/02-hld.md`.
- **Technical Pitfalls:**
  - **SPSC Memory Ordering:** Trong `rb_push()`, bắt buộc ghi `rb->storage[rb->head & rb->mask] = byte` **trước**, chèn compiler barrier `__asm volatile("" ::: "memory")`, rồi mới tăng `rb->head = rb->head + 1`. Tương tự trong `rb_pop()`, đọc data trước khi tăng `tail`.
  - **Tick Wraparound:** Trong `vcu_ctrl_tick(ctx, now_ms)`, mọi kiểm tra chu kỳ `333 ms`, `50 ms`, `500 ms`, `1500 ms` bắt buộc viết `(uint32_t)(now_ms - last_ms) >= period_ms`.
  - **Active Brake vs E-Stop LED:** Sau `500 ms`, cả `ACTIVE_BRAKING` lẫn `ESTOP_LATCHED` đều nhả cầu H về `motor_set_coast()`, nhưng **`ESTOP_LATCHED` tuyệt đối KHÔNG được tắt LED đỏ sau `1500 ms`** — LED đỏ chỉ tắt khi có `CMD_ESTOP_RESET`.
  - **ADC Integer Overflow:** Công thức quy đổi `vmot_mv` từ `raw_avg (0..4095)` dùng `uint32_t` trung gian: `(uint32_t)raw_avg * 3300U * 133U / (4095U * 33U)` để tránh tràn `uint16_t` và không dùng `float` (tiết kiệm Flash trên Cortex-M3 không có FPU!).

### WP-04 & WP-05 / `MOD-002` (`spi_proto`), `MOD-003` (`ble_cmd_parser`), `MOD-005` (`master_session`) — Owner: Dev 1
- **Definition of Done:**
  - [ ] Build 0 warnings + `cppcheck` sạch.
  - [ ] Pass 100% `test_spi_proto.cpp`, `test_ble_cmd_parser.cpp`, `test_master_session.cpp`.
- **Technical Pitfalls:**
  - **BLE Non-Null-Terminated Buffer:** `ble_cmd_parse(const uint8_t *data, size_t len, ...)` tuyệt đối **không** gọi `strlen`, `strcmp`, `sscanf` trực tiếp lên `data`! Phải copy tối đa `32` byte vào buffer cục bộ `char tmp[33]` và tự gán `tmp[len] = '\0'`.
  - **Big-Endian Wire Format:** `CRC16` và `vmot_mv` phải tách/ghép từng byte (`(uint8_t)(val >> 8)`, `(uint8_t)(val & 0xFFU)`), cấm cast `uint16_t *` vào mảng `uint8_t`.
  - **Retry phải giữ nguyên `active_seq`:** Chỉ tăng `ctx->next_seq` khi bắt đầu một lệnh mới từ `IDLE`, tuyệt đối không tăng khi Retry.
  - **BLE Disconnect Fail-Safe khi Queue đầy:** Khi mất BLE mà `last_known_running == true`, lệnh `CMD_ESTOP` phải được ưu tiên chèn (hoặc ghi đè lệnh cũ không phải ESTOP) để chắc chắn không bị rớt vì `QUEUE_FULL`.

### WP-06 / `MOD-006` (`slave_handler`) — Owner: Dev 2
- **Definition of Done:**
  - [ ] Pass 100% `test_slave_handler.cpp` và `test_master_slave_loopback.cpp`.
- **Technical Pitfalls:**
  - **First-Packet Bug (`SEQ = 0`):** Luôn khởi tạo `has_last_seq = false`. Chỉ trả cache cũ khi `ctx->has_last_seq && (req.seq == ctx->last_seq)`.
  - **Nạp phản hồi an toàn:** Chỉ gọi `hal->prepare_tx_response()` khi `hal->is_cs_high() == true` để tránh đụng độ thanh ghi `SPI1->DR` lúc Master vẫn đang giữ `CS = LOW`.

### WP-08 / `firmware/mcu1_esp32/` (ESP32 BSP) — Owner: Dev 1
- **Definition of Done:**
  - [ ] `idf.py build` sạch 0 warnings trên `main/` và `shared/`; đo `idf.py size` xác nhận `> 220 KB` free DRAM.
  - [ ] Simplicity Connect quét thấy `FW_ACT_BENCH`, gửi lệnh nhận log Console, ngắt BLE tự quảng bá lại `<= 1000 ms`.
- **Technical Pitfalls:**
  - **IRAM ISR Safety:** Callback `GPIO27` EXTI và `VSPI post_cb` phải có `IRAM_ATTR` (nếu bật IRAM flag) và chỉ gọi hàm `FromISR` (`xTaskNotifyFromISR`), **cấm `ESP_LOGI` / `printf` trong ISR**.
  - **CS Setup Time `>= 50 µs`:** Dùng `esp_rom_delay_us(60)` sau khi kéo `GPIO5 = LOW` trước khi gọi `spi_device_queue_trans()`, và cấu hình `spics_io_num = -1` trong `spi_device_interface_config_t` để chủ động điều khiển `GPIO5` bằng tay (tránh ESP-IDF tự nhả CS không đúng trễ).
  - **DMA Buffer Alignment:** `dma_tx_buf[40]` và `dma_rx_buf[16]` bắt buộc khai báo `static DMA_ATTR uint8_t ...` (căn biên 4-byte trong DRAM).

### WP-09 / `firmware/mcu2_stm32/` (STM32F103 Bare-metal BSP) — Owner: Dev 2
- **Definition of Done:**
  - [ ] Biên dịch sạch bằng `arm-none-eabi-gcc` (`0 warnings`), Flash `<= 18 KB`, RAM `<= 4 KB` (kiểm tra file `.map`).
  - [ ] Không include bất kỳ file STM32 HAL/LL nào (chỉ CMSIS `stm32f103xb.h` + `core_cm3.h`).
- **Technical Pitfalls (Cực quan trọng trên STM32F103):**
  - **Flash Wait States trước khi tăng 72 MHz:** Bắt buộc đặt `FLASH->ACR |= FLASH_ACR_LATENCY_2 | FLASH_ACR_PRFTBE` **trước** khi chuyển `SYSCLK` sang PLL 72 MHz, nếu không MCU sẽ HardFault ngay lập tức!
  - **TIM1 Advanced Timer Output (`PA8`):** Bắt buộc set **`TIM1->BDTR |= TIM_BDTR_MOE`** thì chân `PA8` mới xuất xung PWM.
  - **ADC1 Clock Limit & Calibration:** `ADCCLK` trên STM32F103 tối đa `14 MHz` → đặt `RCC->CFGR` chia `/6` từ 72 MHz = `12 MHz`; thực hiện chuỗi `ADON` → `RSTCAL` → `CAL` khi khởi tạo; chọn `SMP0 = 0b101` (`55.5 cycles`).
  - **SPI1 Slave `OVR` Clearing Sequence:** Trên STM32F103, cờ `OVR` **chỉ xóa được** bằng cách đọc `SPI1->DR` rồi đọc `SPI1->SR` đúng thứ tự; quên xóa `OVR` sẽ làm treo `SPI1_IRQn` vĩnh viễn!
  - **SPI1 Shift Register Flush:** Khi `CS == HIGH`, tắt `SPI1->CR1 &= ~SPI_CR1_SPE`, đọc bỏ `DR`/`SR` nếu còn rác, bật lại `SPI1->CR1 |= SPI_CR1_SPE`, nạp trước byte đầu `0xA5` vào `SPI1->DR`, rồi mới kéo `PB0 (SLAVE_RDY) = HIGH`.
  - **Watchdog khi Debug ST-Link:** Đặt `DBGMCU->CR |= DBGMCU_CR_DBG_IWDG_STOP` trước khi kích hoạt `IWDG` để khi dừng breakpoint bằng ST-Link không bị IWDG reset MCU.

### Self-Review Checklist (Bắt buộc trước mỗi PR)
- [ ] Không có blocking call (`delay`, `while` chờ cờ HW, `printf`) trong ISR.
- [ ] Mọi dữ liệu dùng chung được bảo vệ đúng bảng Section 5 của `docs/03-lld.md`.
- [ ] Mọi mã lỗi trả về đều được kiểm tra, không nuốt lỗi âm thầm.
- [ ] Không có `malloc`/`calloc`/`free` sau init.
- [ ] Mọi trạng thái chờ trong FSM đều có timeout (dùng trừ không dấu `now - start >= timeout`).

---

## 5. Design Feedback Loop (Hardware Deviation Protocol)

Nếu quá trình bring-up phần cứng thật phát hiện khác biệt so với thiết kế (ví dụ: sai lệch timing SPI, nhiễu `VMOT` cần đổi bộ lọc, cần thay chân GPIO):
1. **DỪNG code bản vá tạm thời** trên nhánh production.
2. Ghi nhận vấn đề vào bảng **Design Change Log** bên dưới.
3. Cập nhật `docs/03-lld.md` (và `docs/02-hld.md` / `SPEC.md` nếu ảnh hưởng ADR hoặc hợp đồng `.h`).
4. Thông báo cả 3 thành viên (Dev 1, Dev 2, QA) xác nhận lại hợp đồng mới.
5. Cập nhật Mock/Test trước rồi mới sửa code firmware.

| Date | Issue | Affected Docs / Contracts | Decision | Approved By |
| :--- | :--- | :--- | :--- | :--- |
| 2026-12-02 | Baseline V1 frozen | `SPEC.md`, `docs/01..03` | Approved Gói A + 3-role split | Team Lead |
| 2026-12-02 | Tách HAL theo ngoại vi (`hal/common`, `hal/mcu1`, `hal/mcu2`) dùng Link-time seam | `SPEC.md`, `docs/02..05`, `hal/`, `tests/mocks/` | Chuyển từ 3 struct `hal_*_if.h` sang 9 header C theo ngoại vi trực quan hơn | Team Lead |

---

## 6. Project Risks & Mitigation

| Risk | Likelihood | Impact | Mitigation |
| :--- | :--- | :--- | :--- |
| Dev 2 mất nhiều thời gian bring-up bare-metal STM32 (`SPI1` Slave + `TIM1` + `ADC1`) | Medium | High | Tách nhỏ mốc kiểm tra: M1 blink LED 72 MHz → M2 hoàn tất `vcu_ctrl` trên PC trước → M3 test từng ngoại vi rời bằng Logic Analyzer trước khi ghép ESP32. |
| Nhiễu dòng ngược khi Active Brake làm treo/reset STM32 hoặc gây `OVR` SPI | Medium | High | Tách riêng nguồn `VMOT` + tụ `470µF // 100nF` sát TB6612FNG, đi dây GND hình sao, bật `IWDG` + `FAULT_WDT_RESET` + phục hồi `OVR`. |
| Thạch anh HSE 8 MHz trên board Blue Pill clone bị lỗi / không dao động | Low | Medium | Thêm timeout lúc chờ `HSERDY` trong `bsp_rcc_systick.c`; nếu quá hạn thì cảnh báo qua LED đỏ nháy nhanh (hoặc fallback HSI 64 MHz). |
| Lệch môi trường cài đặt CppUTest giữa máy của QA và Dev | Low | Low | Dùng `FetchContent` trong `tests/CMakeLists.txt` (hoặc hướng dẫn 1 lệnh `apt install libcpputest-dev` trên WSL2) để ai cũng build `ctest` trong 1 lệnh. |

---

## 7. Gate 4 Self-Review Checklist (`firmware-review-checklist.md`)

- [x] **PASS** — Work Packages (`WP-01..WP-10`) are independent given frozen `.h`; Mermaid dependency graph is acyclic.
- [x] **PASS** — Implementation order is interface-first + bottom-up with verifiable exit criteria at Milestones M1–M5.
- [x] **PASS** — Each WP/module specifies Definition of Done (0 warnings, static analysis, unit tests, review, resource measurement).
- [x] **PASS** — Technical pitfalls cover ISR, race conditions, integer/tick overflow, alignment/endianness, `volatile`/barriers, `TIM1.MOE`, `SPI1 OVR`, `DBG_IWDG_STOP`, stack/DMA alignment.
- [x] **PASS** — Strict single-owner parallel workflow prevents shared-file conflicts among Dev 1, Dev 2, and QA.
- [x] **PASS** — Design feedback loop explicitly defined with Change Log table.
- [x] **PASS** — Compiler warning flags (`-Wall -Wextra -Werror`) and static analysis (`cppcheck`) specified.
- [x] **PASS** — Zero implementation code (`.c`/`.cpp` bodies) appears in the plan.
