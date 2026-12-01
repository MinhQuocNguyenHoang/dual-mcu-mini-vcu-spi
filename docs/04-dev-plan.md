# Kế hoạch Triển khai & Hướng dẫn Phát triển (Implementation Plan & Dev Guidance)

Version: 1.0 | Status: **Gate 4 Passed** | Date: 2026-12-01
- **Chế độ nhóm:** 3 thành viên (**Dev 1** — MCU1 ESP32, **Dev 2** — MCU2 STM32 Bare-metal, **QA** — CppUTest/CppUMock + HIL)
- **Hợp đồng đóng băng đầu vào:** 15 file `.h` trong [`03-lld.md`](./03-lld.md) (Mục 1)
- **Quy tắc cứng:** Tài liệu chỉ lập kế hoạch, phân gói công việc và cảnh báo bẫy kỹ thuật; **không chứa mã triển khai `.c`**.

---

## 1. Chiến lược Triển khai & Chuẩn Công cụ (Strategy & Tooling Baseline)

### 1.1. Thứ tự Triển khai: **Interface-First kết hợp Bottom-Up song song**
1. **Khởi tạo khung hợp đồng (`M0`):** Đẩy toàn bộ 15 file `.h` đóng băng + 3 khung `CMakeLists.txt` (`firmware/mcu1_esp32/`, `firmware/mcu2_stm32/`, `test/`) lên nhánh `main` ngay đầu dự án.
2. **Tách nhánh song song (`M1` → `M2`):** Cả 3 thành viên lập trình song song vào các thư mục sở hữu độc quyền (xem Bảng 4.2 của [`02-hld.md`](./02-hld.md)) mà **không chờ nhau**: QA viết Mock & Unit Test ngay theo `.h` đóng băng trong lúc Dev 1 và Dev 2 viết `.c`.
3. **Tích hợp sớm trên Host PC trước khi nạp mạch (`M2`):** Nối vòng `master_session` ↔ `fake_spi_bus` ↔ `slave_handler` + `vcu_ctrl` trên PC để bắt sạch lỗi giao thức, timeout, retry và idempotency trước khi đụng dây phần cứng.
4. **Bring-up phần cứng từng bo rồi nối bus SPI (`M3` → `M4`):** Test độc lập BLE trên MCU1 và PWM/LED/Active Brake trên MCU2, sau đó mới nối 5 dây SPI + Logic Analyzer.

### 1.2. Chính sách Biên dịch & Phân tích tĩnh (Compiler Warnings & Static Analysis)
- **Cờ biên dịch bắt buộc (`REQ-NFR-010`):**
  - Core C (`shared/`, `app_mcu1/`, `mcu2_stm32/app/`): `-std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wdouble-promotion -Werror` (mục tiêu `0` warning trên cả Xtensa GCC, `arm-none-eabi-gcc` và Host GCC).
  - Host C++ tests (`test/`): `-std=c++17 -Wall -Wextra -Werror` kèm bật mặc định **CppUTest Memory Leak Detector**.
  - STM32 linker & size check: `-ffunction-sections -fdata-sections -Wl,--gc-sections -Wl,-Map=mcu2.map -fstack-usage` (xuất báo cáo `.su` đo stack tĩnh từng hàm).
- **Phân tích tĩnh (Static Analysis):** Chạy **`cppcheck`** (`tools/run_cppcheck.sh`) với `--enable=warning,style,performance,portability --std=c11 --error-exitcode=1` (áp dụng tư duy MISRA-C: cấm chuyển kiểu ngầm mất dữ liệu, cấm nhánh `switch` thiếu `default`, kiểm tra NULL, cấm biến chưa khởi tạo).
- **Quy tắc nhánh Git chống xung đột:** `main` (chỉ merge qua PR khi CI/Host CTest + `cppcheck` xanh); nhánh làm việc tách theo người: `feat/dev1-mcu1-*`, `feat/dev2-mcu2-*`, `feat/qa-tests-*`. **Cấm sửa file ngoài thư mục sở hữu** nếu chưa qua quy trình Change Log (Mục 5).

---

## 2. Các Cột mốc Kiểm chứng (Milestones)

| MS | Mục tiêu | Tiêu chí Hoàn tất (Verifiable Exit Criteria) | Gói công việc (WP) |
| :-: | :--- | :--- | :--- |
| **M0** | **Scaffold & Frozen Contracts** | Đủ 15 file `.h` đóng băng + 3 cây CMake build rỗng thành công (`idf.py build`, `cmake --build build/mcu2`, `cmake --build build/host`), `cppcheck` chạy không lỗi cấu hình. | `WP-00` |
| **M1** | **Core Logic & Unit Tests (Host)** | `ring_buffer`, `spi_proto`, `ble_cmd_parser`, `vcu_ctrl` hoàn thành; toàn bộ mock HAL xong; `ctest` pass `100%` Unit Test cho 4 module này với `0 memory leaks` & `0` warning. | `WP-01`..`WP-06` |
| **M2** | **Session/Handler + Loopback Integration + BSP** | `master_session`, `slave_handler` pass `100%` Unit Test & Integration Loopback (có bơm lỗi CRC/mất `SLAVE_RDY`/trùng `SEQ`/BLE Fail-Safe); firmware `bsp_esp32` và `bsp_stm32` build sạch ra `.bin`/`.elf` trong ngân sách RAM/Flash (`<= 60%`). | `WP-07`..`WP-11` |
| **M3** | **Single-Board Bring-Up & SPI Link** | MCU1 phát BLE `FW_MINI_VCU` kết nối được Simplicity Connect; MCU2 chạy PWM 10 kHz, LED 1.5 Hz, Active Brake đúng trên mạch rời; nối 5 dây SPI chụp Logic Analyzer xác nhận Mode 0, `CS >= 50 µs`, `PING`/`STAT` trả `ACK`. | `WP-12` |
| **M4** | **Full HIL Verification & Demo Freeze** | Pass `100%` kịch bản HIL & Demo (`05-test-plan.md`), đo `SPI1_IRQ <= 3 µs`, vượt qua test rút nóng `MISO`, ngắt BLE Fail-Safe, Active Brake ở `100%` tốc độ không reset MCU, soak test `30 phút`. | `WP-13` |

---

## 3. Phân rã Gói Công việc (Work Packages — Nhóm 3 Người)

| WP | Module / Phạm vi | Phụ thuộc | Phụ trách | Nỗ lực (ước lượng) | Yêu cầu (`REQ`) | Hợp đồng `.h` |
| :-: | :--- | :---: | :---: | :---: | :--- | :--- |
| `WP-00` | Dựng cấu trúc 5 thư mục, 15 file `.h` đóng băng, 3 cây CMake, `run_cppcheck.sh` | — | Cả 3 (Dev 1 lead) | 0.5 ngày | `REQ-NFR-009`, `010` | Toàn bộ 15 `.h` |
| `WP-01` | `MOD-001` (`shared/src/ring_buffer.c`) | `WP-00` | **Dev 2** | 0.5 ngày | `REQ-FUNC-014`, `REQ-NFR-001`, `004` | `ring_buffer.h` |
| `WP-02` | `MOD-002` (`shared/src/spi_proto.c`) | `WP-00` | **Dev 1** | 1.0 ngày | `REQ-FUNC-015`–`017`, `REQ-NFR-001` | `spi_proto.h` |
| `WP-03` | `MOD-006` (`ble_cmd_parser.c`) | `WP-00` | **Dev 1** | 0.5 ngày | `REQ-FUNC-004`–`006` | `ble_cmd_parser.h` |
| `WP-04` | `MOD-009` (`vcu_ctrl.c`) | `WP-00` | **Dev 2** | 1.5 ngày | `REQ-FUNC-021`–`028`, `REQ-NFR-005` | `vcu_ctrl.h`, `hal_motor.h`, `hal_led.h` |
| `WP-05` | Toàn bộ 8 file CppUMock (`test/mocks/mock_hal_*.cpp`) + `test_main.cpp` | `WP-00` | **QA** | 1.0 ngày | `REQ-NFR-009` | Toàn bộ 8 `hal/*.h` |
| `WP-06` | Host Unit Tests: `ring_buffer`, `spi_proto`, `ble_cmd_parser`, `vcu_ctrl` | `WP-01`..`05` | **QA** | 1.5 ngày | `REQ-FUNC-004`–`006`, `014`–`017`, `021`–`028` | 4 `.h` lõi |
| `WP-07` | `MOD-007` (`master_session.c`) | `WP-02`, `WP-03` | **Dev 1** | 1.5 ngày | `REQ-FUNC-007`, `009`, `018`, `019`, `029` | `master_session.h`, `hal_spi_master.h` |
| `WP-08` | `MOD-008` + `MOD-011` (`ble_gatt_svc.c`, `bsp_esp32_*.c`, `app_main.c`, `sdkconfig.defaults`, `partitions.csv`) | `WP-01`, `WP-07` | **Dev 1** | 2.0 ngày | `REQ-FUNC-001`–`003`, `008`, `010`–`013`, `REQ-NFR-003`, `008` | `ble_gatt_svc.h`, `hal/mcu1/*.h` |
| `WP-09` | `MOD-010` (`slave_handler.c`) | `WP-02`, `WP-04` | **Dev 2** | 1.0 ngày | `REQ-FUNC-016`, `017`, `020`, `REQ-NFR-006` | `slave_handler.h`, `hal_spi_slave.h` |
| `WP-10` | `MOD-012` (`bsp_stm32_*.c`, `startup`, `linker`, `main.c`) | `WP-01`, `WP-09` | **Dev 2** | 2.5 ngày | `REQ-FUNC-010`–`013`, `REQ-NFR-002`, `004`, `006`–`008` | `hal/mcu2/*.h`, `hal_time.h` |
| `WP-11` | Host Unit Tests (`master_session`, `slave_handler`) + `fake_spi_bus.cpp` & Loopback Integration Tests | `WP-05`, `WP-07`, `WP-09` | **QA** | 2.0 ngày | `REQ-FUNC-007`, `009`, `018`–`020`, `REQ-NFR-001`, `006` | `master_session.h`, `slave_handler.h` |
| `WP-12` | Bring-up từng MCU + Ghép nối SPI 5 dây + Chụp Logic Analyzer | `WP-08`, `WP-10` | **Dev 1 + Dev 2** | 1.0 ngày | `REQ-FUNC-010`–`013`, `REQ-NFR-003`, `004` | — |
| `WP-13` | Thực thi toàn bộ HIL / Bench Test, Fault Injection, Soak Test & Nghiệm thu Demo | `WP-11`, `WP-12` | **QA** (Dev 1/2 hỗ trợ) | 1.5 ngày | Toàn bộ `REQ-FUNC` & `REQ-NFR` | `05-test-plan.md` |

### Đồ thị Phụ thuộc (Acyclic Dependency Graph)

```mermaid
flowchart LR
  WP00["WP-00: Frozen .h + 3 CMake"]
  WP01["WP-01 (Dev2): ring_buffer"]
  WP02["WP-02 (Dev1): spi_proto"]
  WP03["WP-03 (Dev1): ble_cmd_parser"]
  WP04["WP-04 (Dev2): vcu_ctrl"]
  WP05["WP-05 (QA): HAL Mocks"]
  WP06["WP-06 (QA): Unit Tests M1"]
  WP07["WP-07 (Dev1): master_session"]
  WP08["WP-08 (Dev1): BLE + bsp_esp32"]
  WP09["WP-09 (Dev2): slave_handler"]
  WP10["WP-10 (Dev2): bsp_stm32"]
  WP11["WP-11 (QA): Unit M2 + Loopback"]
  WP12["WP-12 (Dev1+2): HW Bring-Up"]
  WP13["WP-13 (QA): HIL & Demo"]

  WP00 --> WP01 & WP02 & WP03 & WP04 & WP05
  WP01 & WP02 & WP03 & WP04 & WP05 --> WP06
  WP02 & WP03 --> WP07
  WP01 & WP07 --> WP08
  WP02 & WP04 --> WP09
  WP01 & WP09 --> WP10
  WP05 & WP07 & WP09 --> WP11
  WP08 & WP10 --> WP12
  WP11 & WP12 --> WP13
```

---

## 4. Hướng dẫn Chi tiết & Cảnh báo Bẫy Kỹ thuật theo Module (Per-Module Guidance)

### Tiêu chí Hoàn tất Chung (Common Definition of Done — Áp dụng cho mọi `WP-01`..`WP-10`)
- [ ] Biên dịch sạch `0` warning với `-Wall -Wextra -Werror` trên target và/hoặc Host.
- [ ] Chạy `tools/run_cppcheck.sh` sạch `0` error/warning (mọi ngoại lệ phải có lý do ghi rõ).
- [ ] Pass `100%` Unit Test liên quan trên Host PC với `0 memory leaks` (CppUTest).
- [ ] Hoàn thành tự kiểm tra bằng Self-Review Checklist bên dưới và có peer review từ thành viên khác trước khi merge vào `main`.
- [ ] Ghi nhận mức tiêu thụ RAM/Flash/Stack thực đo (`.map` + `.su` cho STM32; `idf.py size` + `uxTaskGetStackHighWaterMark` cho ESP32).

### Bẫy Kỹ thuật Trọng yếu (Technical Pitfalls per Module)

| WP / Module | Bẫy kỹ thuật bắt buộc phòng tránh (ISR, Race, Overflow, Alignment, `volatile`, Stack, Init Order) |
| :--- | :--- |
| **`WP-01` (`ring_buffer`)** | • **SPSC Ordering & `volatile`:** Phải ghi dữ liệu vào `storage[head]` **trước**, đặt compiler/memory barrier (`__atomic_thread_fence(__ATOMIC_RELEASE)` hoặc `__DMB()`), rồi mới tăng `head` (và đọc `storage[tail]` trước khi tăng `tail`).<br>• **Wraparound & Full vs Empty:** Giữ trống 1 slot (`usable = capacity - 1`, `next = (head + 1U) & mask`); kiểm tra `capacity >= 128 && (capacity & (capacity - 1U)) == 0U` ngay trong `rb_init`.<br>• **Overflow:** Không được ghi đè `storage[head]` khi `is_full()`; chỉ tăng `overflow_count`. |
| **`WP-02` (`spi_proto`)** | • **Endianness & Alignment:** Tuyệt đối **không** ép kiểu `*(uint16_t *)&buf[i]` (gây lệch endianness và unaligned trap); tách/ghép `CRC16` bằng phép dịch bit tường minh (`MSB` trước).<br>• **CRC Scope:** `CRC-16/CCITT-FALSE` tính từ byte `SOF (0xA5)` đến hết `PAYLOAD` (KHÔNG tính 2 byte CRC). Xác minh trước bằng vector chuẩn `"123456789"` → `0x29B1`.<br>• **Integer sign:** Khi đọc `delta` của `CMD_STEP_SPEED`, ép kiểu có kiểm soát sang `int8_t` từ `uint8_t payload[0]`. |
| **`WP-03` (`ble_cmd_parser`)** | • **Không giả định null-terminated:** Dữ liệu từ BLE GATT Write là mảng byte `(raw_data, raw_len)` có thể **không có `\0`** — tuyệt đối cấm gọi trực tiếp `strlen`/`sscanf` lên `raw_data`!<br>• **Overflow & Parsing:** Chặn `raw_len > 32` trước khi copy sang buffer tạm `33 B`; cẩn thận trường hợp `SPD 100abc` (phải từ chối ký tự thừa sau số) và `SPD -10` (phải từ chối, khác với `SPD -`). |
| **`WP-04` (`vcu_ctrl`)** | • **Tick Wraparound:** Mọi bộ định thời (`333 ms`, `50 ms`, `500 ms`, `1500 ms`) bắt buộc dùng `(uint32_t)(now_ms - start_ms) >= period_ms`.<br>• **Thứ tự ưu tiên trạng thái:** Kiểm tra `estop_latched` trước mọi guard khác; tuyệt đối không để timer tắt LED Đỏ `1500 ms` của `CMD_BRAKE` trước đó tắt nhầm LED Đỏ liên tục khi `CMD_ESTOP` đến ngay sau `CMD_BRAKE` (`brake_led_timer_on = false` khi vào `ESTOP`).<br>• **Clamp `uint8_t` underflow:** Trong ramp giảm (`current_pct - 5`) nếu `current_pct < 5` phải gán `0`, tránh underflow thành `251`! Tương tự với `CMD_STEP_SPEED` dùng `int16_t` trung gian trước khi kẹp `[0..100]`. |
| **`WP-07` (`master_session`)** | • **Race với `SLAVE_RDY`:** Luôn gọi `hal_spi_m_clear_slave_rdy_flag()` **trước** khi kéo `CS=LOW` ở pha Write.<br>• **Giữ `CS=LOW` giữa 2 chặng Read:** Giữa `MS_STATE_READ_HDR` (5B) và `MS_STATE_READ_BODY` (`LEN+2`B), **không** được nhả `CS=HIGH` nếu header hợp lệ; chỉ nhả `CS=HIGH` khi hủy lỗi hoặc đọc xong toàn bộ body.<br>• **Fail-Safe Queue Bypass:** Kiểm tra `failsafe_slot_pending` **trước** `q_count > 0` trong `IDLE`; tránh để `snprintf` định dạng Console tràn buffer stack (luôn dùng `snprintf` với kích thước tĩnh nhỏ). |
| **`WP-08` (`ble_gatt_svc` + `bsp_esp32`)** | • **ISR & IRAM:** Cả `GPIO27` EXTI ISR và `SPI3 post_cb` phải gắn `IRAM_ATTR`, dùng `portENTER_CRITICAL_ISR` và `xTaskNotifyFromISR` kèm `portYIELD_FROM_ISR(hp_woken)`.<br>• **DMA Alignment:** Buffer truyền cho `spi_device_queue_trans()` phải là `WORD_ALIGNED_ATTR` trong DRAM nội (không dùng biến cục bộ trên stack!).<br>• **Init Order:** Khởi tạo GPIO `CS=HIGH` (kéo lên trước khi cấu hình Output), rồi `SPI3`, rồi `GPIO27 EXTI`, rồi `vcu_master_task`, cuối cùng mới bật NimBLE Advertising — tránh nhận lệnh BLE khi SPI chưa sẵn sàng.<br>• **GPIO5 Strapping:** Kiểm tra không gắn pull-down ngoài lên `GPIO5`. |
| **`WP-09` (`slave_handler`)** | • **Bounded Poll:** Mỗi vòng `slave_handler_poll()` chỉ pop tối đa `40 B` để không làm đói `vcu_ctrl_tick()` khi nhiễu đẩy rác liên tục vào `spi_rx_rb`.<br>• **Idempotency & CRC:** Chỉ lưu `last_seq_valid = true`, `last_seq`, `last_cmd` và cache response đối với gói `REQ` **hợp lệ CRC** (không cache gói `ERR_CRC`).<br>• **CS Rising Order:** Phải drain hết byte còn trong `spi_rx_rb` **trước** khi reset decoder theo cờ `cs_rising_evt` (vì `CS` lên sau byte cuối cùng của khung!). |
| **`WP-10` (`bsp_stm32` + `main.c`)** | • **Init Order an toàn (CRITICAL):** Thứ tự bắt buộc trong `main.c`: (1) Clock HSE 72 MHz + đọc `RCC->CSR` + SysTick 1 ms → (2) GPIO an toàn (`STBY=LOW`, `AIN1=0`, `AIN2=0`, 3 LED OFF, `PB0 SLAVE_RDY=LOW`) → (3) `TIM1_CH1` 10 kHz (`CCR1=0`, **bắt buộc bật `TIM1->BDTR |= TIM_BDTR_MOE`**!) → (4) `PVD 2.9V` (Priority 0) → (5) `SPI1` Slave (`SSM=0`, Priority 1) + `EXTI4` cả 2 cạnh (Priority 2) → (6) `vcu_ctrl_init` (kéo `STBY=HIGH`) → (7) bật `IWDG (1000 ms)` sau cùng.<br>• **Xóa cờ `OVR` đúng chuẩn RM0008:** Đọc `SPI1->DR` **trước**, sau đó đọc `SPI1->SR`; nếu không, `SPI1_IRQHandler` sẽ bắn lặp vô hạn treo CPU!<br>• **Flush `SPI1` sạch trước `SLAVE_RDY=HIGH`:** Dùng xung `RCC->APB2RSTR.SPI1RST` khi `CS == HIGH`, nạp `0xA5` vào `DR`, rồi mới bật `SPE=1` và kéo `PB0=HIGH`.<br>• **Stack Depth:** Kiểm tra file `.su` đảm bảo tổng worst-case `main + PVD + SPI1 + EXTI4 < 1024 B` (dưới 50% MSP `2048 B`). |

### Self-Review Checklist (Bắt buộc trước mọi PR)
- [ ] Không có lời gọi blocking, `printf`, parser hay tính CRC trong bất kỳ ISR nào.
- [ ] Mọi dữ liệu dùng chung ISR ↔ Task/Superloop đều bảo vệ đúng theo Mục 3 của `03-lld.md`.
- [ ] Mọi mã lỗi trả về đều được kiểm tra tường minh (không ép `(void)` bỏ qua lỗi an toàn).
- [ ] `0` lời gọi `malloc`/`calloc`/`realloc`/`free` sau init; không cấp phát VLA (Variable-Length Array) trên stack.
- [ ] Mọi phép chờ đều có timeout rõ ràng dùng phép trừ không dấu `uint32_t`.
- [ ] Không có `#include` ngược tầng hoặc header hãng MCU trong `shared/`, `app_mcu1/`, `mcu2_stm32/app/`.

---

## 5. Vòng Phản hồi Thiết kế (Design Feedback Loop & Change Control)

> **Quy tắc bắt buộc khi phát hiện sai lệch phần cứng thực tế:**
> 1. **DỪNG viết code** ở module bị ảnh hưởng ngay lập tức.
> 2. Ghi nhận vấn đề vào bảng **Change Log** dưới đây.
> 3. Cập nhật [`03-lld.md`](./03-lld.md) (và [`02-hld.md`](./02-hld.md) / ADR nếu đổi kiến trúc) **trước tiên**.
> 4. Xác nhận đồng thuận hợp đồng `.h` mới với cả 3 thành viên (Dev 1, Dev 2, QA) và cập nhật mock tương ứng.
> 5. Chỉ sau khi `.h` mới được phê duyệt mới tiếp tục viết `.c`.

| Ngày | Vấn đề / Sai lệch phần cứng | Tài liệu / Hợp đồng `.h` ảnh hưởng | Quyết định xử lý | Người phê duyệt |
| :--- | :--- | :--- | :--- | :--- |
| *(Chưa phát sinh)* | — | — | — | — |

---

## 6. Quản lý Rủi ro Triển khai (Implementation Risks)

| Rủi ro | Xác suất | Tác động | Biện pháp Giảm thiểu (Mitigation) |
| :--- | :---: | :---: | :--- |
| **Lệch byte đầu `0xA5` trên STM32 SPI1 Slave** do dữ liệu sót trong shift register từ pha Write | Cao | Cao | Áp dụng bắt buộc `ADR-002`: reset mềm `SPI1` bằng `APB2RSTR` khi `CS==HIGH` trước khi nạp `0xA5` và kéo `SLAVE_RDY=HIGH`; kiểm chứng sớm ở `M3` bằng Logic Analyzer 5 kênh. |
| **Nhiễu điện từ / sụt áp khi Active Brake motor DC** làm reset STM32 hoặc sinh lỗi `OVR` giả trên SPI | Trung bình | Cao | Tách hoàn toàn nguồn `VMOT` khỏi `3.3V`, gắn tụ `470 µF // 100 nF` sát TB6612FNG, nối sao dây `GND`, giữ dây SPI ngắn (`< 15 cm`), hạ `SCK` về `100 kHz` nếu nhiễu cao, bật `PVD` + `OVR` recovery. |
| **Độ trễ `SPI1_IRQHandler` vượt `8 µs`** khi tăng `SCK` lên `1 MHz` | Thấp | Trung bình | Giữ `SCK` mặc định `250 kHz` (`32 µs/byte`), tối ưu `-O2`, đặt `SPI1_IRQn` Priority `1` cao hơn `EXTI4 (2)` và `SysTick (3)`, đo thực tế bằng toggle GPIO + Logic Analyzer/Oscilloscope ở `M4`. |
| **Xung đột hợp đồng `.h` giữa 3 thành viên** khi tích hợp muộn | Trung bình | Cao | Đóng băng 15 file `.h` từ `WP-00`; chạy `test_master_slave_loopback` trên Host PC ngay tại `M2` trước khi ghép phần cứng. |
| **Blue Pill dùng chip clone (CS32/CKS32) khác hành vi ngoại vi** | Trung bình | Trung bình | Kiểm tra Device IDCODE qua ST-Link V2 (`OpenOCD`) ngay đầu `M3`; test độc lập `TIM1` PWM, `SPI1` Slave và `IWDG` trước khi tích hợp. |

---

## 7. Kết quả Tự kiểm tra Gate 4 (`firmware-review-checklist.md`)

| Mục kiểm tra Gate 4 | Kết quả | Ghi chú |
| :--- | :---: | :--- |
| Các Work Packages độc lập dựa trên `.h` đóng băng; đồ thị phụ thuộc không có chu trình | **PASS** | `WP-00`..`WP-13` là DAG thuần, 3 thành viên chạy song song ngay sau `WP-00`. |
| Thứ tự triển khai bottom-up / interface-first kèm cột mốc kiểm thử được | **PASS** | Interface-First + Bottom-Up qua 5 mốc `M0`–`M4`, mỗi mốc có Exit Criteria định lượng. |
| Mọi module có Definition of Done (build sạch, static analysis, unit test, review) | **PASS** | Mục 4 nêu đủ 5 tiêu chí DoD kèm đo RAM/Flash/Stack. |
| Danh sách pitfalls phủ đủ ISR, race, overflow, alignment, `volatile`, stack depth, init order | **PASS** | Mục 4 bóc tách pitfalls riêng cho từng `WP-01`..`WP-10`. |
| Phân chia làm việc song song tránh xung đột file dùng chung | **PASS** | Sở hữu thư mục độc quyền theo 3 vai trò + nhánh Git riêng. |
| Có vòng phản hồi thiết kế: hardware deviation -> update LLD -> re-confirm -> code | **PASS** | Mục 5 kèm bảng Change Log. |
| Có chính sách compiler warnings và công cụ static analysis | **PASS** | Mục 1.2: `-Wall -Wextra -Wpedantic -Wconversion -Werror`, `cppcheck`, `-fstack-usage`. |
| Không có mã implementation `.c` xuất hiện trong kế hoạch | **PASS** | 0 dòng code triển khai `.c`. |
