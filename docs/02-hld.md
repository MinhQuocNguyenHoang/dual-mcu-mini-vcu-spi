# High-Level Design (HLD) — BLE-to-SPI Dual-MCU Automotive Mini VCU

Version: 1.1 | Status: **APPROVED** (2026-12-01) | Date: 2026-12-01

---

## 1. Phạm vi & Đầu vào (Scope and Inputs)
- **Requirement Audit (Gate 1 — APPROVED):** [`01-requirements-audit.md`](./01-requirements-audit.md)
- **Requirement Spec gốc:** [`requirement_specification_automotive_mini_vcu.md`](./requirement_specification_automotive_mini_vcu.md)
- **Mã yêu cầu bao phủ:** `REQ-FUNC-001` .. `REQ-FUNC-029`, `REQ-NFR-001` .. `REQ-NFR-010`.
- **Quy mô nhóm:** 3 thành viên (Dev 1: MCU1 ESP32, Dev 2: MCU2 STM32 Bare-metal, QA: Host CppUTest/CppUMock + HIL).

---

## 2. Giả định & Ràng buộc đã Đóng băng (Confirmed Constraints)

| ID | Hạng mục | MCU1 (ESP32-WROOM-32) | MCU2 (STM32F103C8T6) | Trạng thái |
| :--- | :--- | :--- | :--- | :--- |
| `C-01` | MCU / SoC | Xtensa LX6 Dual-Core 240 MHz | ARM Cortex-M3 72 MHz | Confirmed |
| `C-02` | Clock | 240 MHz (ESP-IDF default) | HSE `8 MHz` + PLL x9 = `72 MHz` (fallback HSI `64 MHz`) | Confirmed |
| `C-03` | RAM / Flash | 520 KB SRAM (~320 KB DRAM), 4 MB Flash | 20 KB SRAM, 64 KB Flash | Confirmed |
| `C-04` | Toolchain / OS | ESP-IDF v5.x (FreeRTOS + NimBLE, CMake) | `arm-none-eabi-gcc` + CMake + CMSIS (`stm32f103xb.h`), Bare-metal | Confirmed |
| `C-05` | SPI Bus & Handshake | VSPI (SPI3): `SCK=18, MOSI=23, MISO=19, CS=5 (SW)`, `SLAVE_RDY=27 (Pull-Down EXTI↑)` | SPI1 Slave (`SSM=0`): `SCK=PA5, MOSI=PA7, MISO=PA6, CS=PA4 (Pull-Up EXTI↕)`, `SLAVE_RDY=PB0` | Confirmed |
| `C-06` | Tốc độ & Pha SPI | Mode 0, 8-bit, MSB First, `250 kHz` (cấu hình `100 kHz–1 MHz`), `CS setup >= 50 µs`, Read 2 chặng | `SPI1_IRQHandler <= 3 µs`, flush SPI1 sạch trước khi nạp `0xA5` & kéo `SLAVE_RDY=HIGH` | Confirmed |
| `C-07` | Ngoại vi VCU | USB-UART0 (`115200 bps`), BLE `FW_MINI_VCU` (Open Write, Supervision `2000 ms`, Status Notify) | TB6612FNG (`PA8 PWM 10 kHz`, `PB1/PB10`, `PB11 STBY`), 3 LED Active-HIGH (`PB12/PB13/PB14`) | Confirmed |
| `C-08` | Nguồn & An toàn | USB 5V -> LDO 3.3V riêng, `TWDT 5000 ms` + BOD | Nguồn 3.3V riêng (chỉ chung `GND`), `VMOT` tách riêng (`470 µF // 100 nF`), `IWDG 1000 ms` + `PVD 2.9V` | Confirmed |
| `C-09` | Host QA & Analysis | CMake + GCC/G++ + CppUTest/CppUMock + CTest + `cppcheck` (`-Wall -Wextra`) | Dùng chung bộ Host QA & `shared/` | Confirmed |

---

## 3. Kiến trúc Phân tầng (Layered Architecture)

```mermaid
flowchart TB
  subgraph SHARED["Shared Hardware-Independent Core (C99/C11, Host-buildable)"]
    RB["ARCH-SH-01: ring_buffer"]
    PROTO["ARCH-SH-02: spi_proto (Encoder / FSM Decoder / CRC16)"]
  end

  subgraph MCU1["MCU1: ESP32-WROOM-32 (ESP-IDF FreeRTOS)"]
    direction TB
    M1_APP["Application (HW-Independent)<br/>ARCH-M1-01: ble_cmd_parser<br/>ARCH-M1-02: master_session"]
    M1_SVC["Services<br/>ARCH-M1-03: ble_gatt_svc<br/>ARCH-M1-04: console_log_svc"]
    M1_HAL["HAL Interfaces (.h, Mockable)<br/>ARCH-M1-05: hal_spi_master, hal_gpio_m1, hal_time, hal_console, hal_ble_notify"]
    M1_BSP["BSP / Drivers (ESP-IDF v5.x)<br/>ARCH-M1-06: bsp_esp32_spi, bsp_esp32_gpio, bsp_esp32_ble, bsp_esp32_sys"]
    M1_APP --> M1_SVC
    M1_APP --> M1_HAL
    M1_SVC --> M1_HAL
    M1_HAL --> M1_BSP
  end

  subgraph MCU2["MCU2: STM32F103C8T6 (Bare-metal Register / CMSIS)"]
    direction TB
    M2_APP["Application (HW-Independent)<br/>ARCH-M2-01: vcu_ctrl<br/>ARCH-M2-02: slave_handler"]
    M2_HAL["HAL Interfaces (.h, Mockable)<br/>ARCH-M2-03: hal_spi_slave, hal_motor, hal_led, hal_time, hal_watchdog, hal_fault"]
    M2_BSP["BSP / Drivers (Register / CMSIS)<br/>ARCH-M2-04: bsp_stm32_clock, bsp_stm32_spi1, bsp_stm32_exti,<br/>bsp_stm32_tim1_motor, bsp_stm32_gpio_led, bsp_stm32_safety"]
    M2_APP --> M2_HAL
    M2_HAL --> M2_BSP
  end

  M1_APP --> PROTO
  M1_BSP --> RB
  M2_APP --> PROTO
  M2_APP --> RB
  M2_BSP --> RB

  M1_BSP <== "SPI Mode 0 (SCK, MOSI, MISO, CS) + SLAVE_RDY + GND" ==> M2_BSP
```

### Quy tắc Phụ thuộc (Strict One-Way Dependency Rules)
1. **Phụ thuộc một chiều duy nhất:** `Application -> Services / Shared -> HAL (.h) -> BSP / Drivers`. Cấm tuyệt đối mọi `#include` ngược chiều (BSP không được include `vcu_ctrl.h` hay `master_session.h`; `shared/` không được include `hal/` hay bất kỳ file nào của MCU1/MCU2).
2. **Cách ly phần cứng tuyệt đối:** Toàn bộ 6 module lõi (`ring_buffer`, `spi_proto`, `ble_cmd_parser`, `master_session`, `slave_handler`, `vcu_ctrl`) **không có** `#include` header hãng (`esp_*`, `freertos/*`, `stm32f103xb.h`, `core_cm3.h`) và **không truy cập** trực tiếp thanh ghi.
3. **Biên dịch đa mục tiêu:** `shared/`, `hal/` (headers), `ble_cmd_parser`, `master_session`, `slave_handler`, `vcu_ctrl` phải biên dịch sạch trên cả 3 compiler: Xtensa GCC (ESP32), `arm-none-eabi-gcc` (STM32) và Host GCC/G++ (CppUTest).
4. **Tính tương thích C++:** Mọi file `.h` trong `shared/`, `hal/`, `app/` đều có `#ifdef __cplusplus extern "C" { #endif` và tránh hoàn toàn từ khóa C++.

---

## 4. Cấu trúc Kho mã nguồn & Danh mục Tệp chi tiết (Repository & File-by-File Manifest)

Cấu trúc tách biệt hoàn toàn 3 cây build độc lập (**MCU1 ESP-IDF**, **MCU2 STM32 CMake**, **Host CppUTest CMake**) dùng chung `shared/` và `hal/`, đảm bảo 3 thành viên làm việc song song không xung đột file.

### 4.1. Cây thư mục đầy đủ (5 thư mục mã nguồn + `tools/` + `docs/`)

```text
Project_for_Computer_Interfacing_and_Data_Acquisition/
├── shared/                                  # [1] Shared Core (MCU1, MCU2 & Host)
│   ├── CMakeLists.txt                       # Đăng ký thư viện tĩnh / ESP-IDF component `shared`
│   ├── include/
│   │   ├── ring_buffer.h                    # [FROZEN] API Circular Buffer cấp phát tĩnh (SPSC)
│   │   └── spi_proto.h                      # [FROZEN] Frame layout, CMD, NACK, fault_flags, CRC-16, Decoder FSM
│   └── src/
│       ├── ring_buffer.c                    # Triển khai Circular Buffer (Dev 2)
│       └── spi_proto.c                      # Triển khai Encoder, Decoder FSM, CRC-16 (Dev 1)
│
├── hal/                                     # [2] HAL Interface Contracts (Header-only, Link-Time Seam)
│   ├── CMakeLists.txt                       # Interface library / ESP-IDF header component `hal`
│   ├── common/
│   │   └── hal_time.h                       # [FROZEN] sys_get_tick_ms(), hal_delay_us()
│   ├── mcu1/
│   │   ├── hal_spi_master.h                 # [FROZEN] SPI async transfer, CS, SLAVE_RDY flag/level
│   │   ├── hal_console.h                    # [FROZEN] Xuất dòng log chuẩn ra Console
│   │   └── hal_ble_notify.h                 # [FROZEN] Gửi chuỗi Status Notification qua BLE
│   └── mcu2/
│       ├── hal_spi_slave.h                  # [FROZEN] Pop RX byte, arm TX + SLAVE_RDY, CS rising, HW faults
│       ├── hal_motor.h                      # [FROZEN] TB6612FNG PWM/Coast/Active Brake/Standby
│       ├── hal_led.h                        # [FROZEN] Điều khiển 3 LED (Left, Right, Red Brake)
│       └── hal_safety.h                     # [FROZEN] IWDG kick, đọc reset-cause, PVD fault state
│
├── firmware/
│   ├── mcu1_esp32/                          # [3] Dự án ESP-IDF v5.x độc lập (Owner: Dev 1)
│   │   ├── CMakeLists.txt                   # Root ESP-IDF project; gắn EXTRA_COMPONENT_DIRS tới shared/ & hal/
│   │   ├── sdkconfig.defaults               # Cấu hình NimBLE, TWDT=5s, BOD, Flash 4MB, Core 1 App
│   │   ├── partitions.csv                   # Bảng phân vùng Flash 4MB (factory 1.5MB + reserved OTA)
│   │   ├── main/
│   │   │   ├── CMakeLists.txt               # Đăng ký component `main`
│   │   │   └── app_main.c                   # Khởi tạo BSP, BLE, TWDT, tạo `vcu_master_task` tĩnh (Core 1)
│   │   └── components/
│   │       ├── app_mcu1/                    # [HW-Independent — Biên dịch được trên Host PC]
│   │       │   ├── CMakeLists.txt           # Component `app_mcu1` (REQUIRES shared hal)
│   │       │   ├── include/
│   │       │   │   ├── ble_cmd_parser.h     # [FROZEN] API phân tích & chuẩn hóa chuỗi lệnh BLE
│   │       │   │   └── master_session.h     # [FROZEN] API FSM giao dịch SPI Master, Queue 8+1, Fail-Safe
│   │       │   └── src/
│   │       │       ├── ble_cmd_parser.c     # Triển khai bộ phân tích cú pháp lệnh BLE
│   │       │       └── master_session.c     # Triển khai FSM 2-stage Read, Retry, Timeout, Log formatter
│   │       ├── services_mcu1/
│   │       │   ├── CMakeLists.txt           # Component `services_mcu1` (REQUIRES bt app_mcu1 hal)
│   │       │   ├── include/
│   │       │   │   └── ble_gatt_svc.h       # [FROZEN] Custom 128-bit UUIDs, init/adv/event API
│   │       │   └── src/
│   │       │       └── ble_gatt_svc.c       # NimBLE Peripheral (`FW_MINI_VCU`), GATT Write/Notify, Re-adv
│   │       └── bsp_esp32/
│   │           ├── CMakeLists.txt           # Component `bsp_esp32` (REQUIRES driver esp_timer shared hal)
│   │           ├── include/
│   │           │   └── bsp_esp32_cfg.h      # Định nghĩa chân GPIO (18/23/19/5/27), SCK=250kHz, DMA cfg
│   │           └── src/
│   │               ├── bsp_esp32_spi.c      # Triển khai `hal_spi_master.h` (`spi_device_queue_trans` + `post_cb` + `ring_buffer`)
│   │               ├── bsp_esp32_gpio.c     # Cấu hình `GPIO5 (CS)` & `GPIO27 (SLAVE_RDY EXTI Rising)`
│   │               └── bsp_esp32_sys.c      # Triển khai `hal_time.h`, `hal_console.h`, TWDT, `esp_reset_reason()`
│   │
│   └── mcu2_stm32/                          # [4] Dự án Bare-metal CMake độc lập (Owner: Dev 2)
│       ├── CMakeLists.txt                   # Root STM32 CMake (link `shared`, `app`, `bsp`, `startup`, `.ld`)
│       ├── cmake/
│       │   └── arm-none-eabi.cmake          # Toolchain file Cortex-M3 (`-mcpu=cortex-m3 -mthumb`)
│       ├── linker/
│       │   └── STM32F103C8Tx_FLASH.ld       # Flash 64KB, SRAM 20KB, `_Min_Heap_Size=0`, Stack `2048B`
│       ├── startup/
│       │   └── startup_stm32f103xb.s        # Vector Table tại `0x0800_0000`, `Reset_Handler`, copy `.data`/`.bss`
│       ├── app/                             # [HW-Independent — Biên dịch được trên Host PC]
│       │   ├── CMakeLists.txt               # Thư viện `mcu2_app_core` (tách `main.c` khỏi phần test Host)
│       │   ├── include/
│       │   │   ├── vcu_ctrl.h               # [FROZEN] API Xi nhan 1.5Hz, Ramp, Active Brake, E-Stop Interlock
│       │   │   └── slave_handler.h          # [FROZEN] API điều phối phiên SPI Slave & Idempotency `SEQ`
│       │   └── src/
│       │       ├── vcu_ctrl.c               # Triển khai lõi điều khiển Mini VCU
│       │       ├── slave_handler.c          # Triển khai cầu nối RX/TX `ring_buffer` <-> `spi_proto` <-> `vcu_ctrl`
│       │       └── main.c                   # Trình tự khởi tạo BSP an toàn -> Superloop -> kiểm tra liveness & kick IWDG
│       ├── bsp/                             # [Register-level / CMSIS only — KHÔNG STM32 HAL/LL]
│       │   ├── CMakeLists.txt               # Thư viện `mcu2_bsp` (link CMSIS headers)
│       │   ├── include/
│       │   │   ├── bsp_stm32_pins.h         # Định nghĩa chân PA4..PA8, PB0/PB1/PB10..PB14, hằng số thanh ghi
│       │   │   └── bsp_stm32_init.h         # Hàm `bsp_stm32_init_all()` & cờ liveness `systick_alive`
│       │   └── src/
│       │       ├── bsp_stm32_clock.c        # HSE 8MHz->PLL 72MHz (fallback HSI 64MHz), `SysTick_Handler` 1ms, `hal_time.h`
│       │       ├── bsp_stm32_spi1.c         # SPI1 Slave `SSM=0`, `SPI1_IRQHandler`, xóa `OVR`/`MODF`, flush `APB2RSTR`, `hal_spi_slave.h`
│       │       ├── bsp_stm32_exti.c         # `PA4 (CS)` `EXTI4_IRQHandler` cả 2 cạnh + `PB0 (SLAVE_RDY)`
│       │       ├── bsp_stm32_tim1_motor.c   # `TIM1_CH1 (PA8)` PWM 10kHz (`BDTR.MOE=1`), `PB1/PB10/PB11`, `hal_motor.h`
│       │       ├── bsp_stm32_gpio_led.c     # `PB12/PB13/PB14` Output Push-Pull Active-HIGH, `hal_led.h`
│       │       └── bsp_stm32_safety.c       # `IWDG` 1000ms, `PVD` 2.9V (`PVD_IRQHandler`), `RCC->CSR`, `hal_safety.h`
│       └── third_party/
│           └── cmsis/
│               ├── core_cm3.h               # ARM CMSIS Cortex-M3 Core
│               ├── stm32f1xx.h              # Device selector header
│               ├── stm32f103xb.h            # Định nghĩa thanh ghi ngoại vi STM32F103x8/B
│               └── system_stm32f1xx.h       # Khai báo `SystemCoreClock`
│
├── test/                                    # [5] Cây build Host PC độc lập (Owner: QA)
│   ├── CMakeLists.txt                       # Root Host CMake: cấu hình CppUTest/CppUMock, `-Wall -Wextra`, CTest
│   ├── mocks/
│   │   ├── CMakeLists.txt                   # Thư viện `hal_mocks_mcu1` & `hal_mocks_mcu2`
│   │   ├── mock_hal_time.cpp                # CppUMock cho `hal/common/hal_time.h`
│   │   ├── mock_hal_spi_master.cpp          # CppUMock cho `hal/mcu1/hal_spi_master.h`
│   │   ├── mock_hal_console.cpp             # CppUMock cho `hal/mcu1/hal_console.h`
│   │   ├── mock_hal_ble_notify.cpp          # CppUMock cho `hal/mcu1/hal_ble_notify.h`
│   │   ├── mock_hal_spi_slave.cpp           # CppUMock cho `hal/mcu2/hal_spi_slave.h`
│   │   ├── mock_hal_motor.cpp               # CppUMock cho `hal/mcu2/hal_motor.h`
│   │   ├── mock_hal_led.cpp                 # CppUMock cho `hal/mcu2/hal_led.h`
│   │   └── mock_hal_safety.cpp              # CppUMock cho `hal/mcu2/hal_safety.h`
│   ├── fakes/
│   │   ├── CMakeLists.txt                   # Thư viện `fake_spi_bus` cho Integration Test
│   │   ├── fake_spi_bus.h                   # API cấu hình bơm lỗi (lật bit CRC, đứt MISO, mất SLAVE_RDY)
│   │   └── fake_spi_bus.cpp                 # Nối vòng `hal_spi_master` <-> `hal_spi_slave` + `ring_buffer`
│   ├── host/
│   │   ├── test_main.cpp                    # Entry point `CommandLineTestRunner::RunAllTests` (bật Leak Detector)
│   │   ├── unit/
│   │   │   ├── CMakeLists.txt               # 6 executable test độc lập đăng ký qua `add_test()`
│   │   │   ├── test_ring_buffer.cpp         # Unit test `MOD-001` (`ring_buffer`)
│   │   │   ├── test_spi_proto.cpp           # Unit test `MOD-002` (`spi_proto`)
│   │   │   ├── test_ble_cmd_parser.cpp      # Unit test `MOD-006` (`ble_cmd_parser`)
│   │   │   ├── test_master_session.cpp      # Unit test `MOD-007` (`master_session`)
│   │   │   ├── test_vcu_ctrl.cpp            # Unit test `MOD-009` (`vcu_ctrl`)
│   │   │   └── test_slave_handler.cpp       # Unit test `MOD-010` (`slave_handler`)
│   │   └── integration/
│   │       ├── CMakeLists.txt               # Executable tích hợp Master <-> Fake SPI Bus <-> Slave + VCU
│   │       └── test_master_slave_loopback.cpp # Integration & Fault Injection tests
│   └── third_party/
│       └── cpputest/                        # Submodule CppUTest + CppUMock (hoặc `find_package`)
│
├── tools/
│   ├── run_cppcheck.sh                      # Chạy `cppcheck` trên `shared/`, `app_mcu1/`, `mcu2_stm32/app/`
│   └── openocd_stm32f1.cfg                  # Script nạp & debug SWD qua ST-Link V2
├── build/                                   # Out-of-tree build artifacts (`build/host`, `build/mcu2`) — gitignored
└── docs/
    ├── requirement_specification_automotive_mini_vcu.md
    ├── 01-requirements-audit.md             # Gate 1 (APPROVED)
    ├── 02-hld.md                            # Gate 2 (APPROVED — tài liệu này)
    ├── 03-lld.md                            # Gate 3
    ├── 04-dev-plan.md                       # Gate 4
    └── 05-test-plan.md                      # Gate 5
```

### 4.2. Bảng Phân quyền Sở hữu File (File Ownership Matrix — Nhóm 3 Người)

| Thư mục | Tổng số file mã/build | Chủ sở hữu chính | Quy tắc sửa đổi sau khi đóng băng Gate 3 |
| :--- | :---: | :--- | :--- |
| `shared/` | 5 (`1 CMake`, `2 .h`, `2 .c`) | `ring_buffer.c`: Dev 2 · `spi_proto.c`: Dev 1 | 2 file `.h` **đóng băng**; sửa `.h` cần đồng thuận cả 3 thành viên (Change Log). |
| `hal/` | 9 (`1 CMake`, `8 .h`) | Kiến trúc chung (Frozen Contract) | **Chỉ đọc** sau Gate 3; bất kỳ thay đổi chữ ký nào phải cập nhật `03-lld.md` trước. |
| `firmware/mcu1_esp32/` | 19 (`5 CMake`, `2 cfg`, `4 .h`, `8 .c`) | **Dev 1** | Dev 1 toàn quyền chỉnh `.c` và nội bộ `bsp_esp32/`; giữ nguyên 3 `.h` đóng băng. |
| `firmware/mcu2_stm32/` | 22 (`3 CMake`, `1 .cmake`, `1 .ld`, `1 .s`, `4 .h` + CMSIS, `9 .c`) | **Dev 2** | Dev 2 toàn quyền chỉnh `.c`/`.s`/`.ld` và `bsp/`; giữ nguyên 2 `.h` đóng băng. |
| `test/` | 23 (`5 CMake`, `1 .h`, `17 .cpp`) | **QA Engineer** | QA toàn quyền viết mock, fake bus và test; chỉ `#include` các `.h` đóng băng. |

---

## 5. Mô hình Thực thi (Execution Model)

### 5.1. MCU1 — ESP32-WROOM-32 (FreeRTOS — Single-Owner Event-Driven Task)
**Lý do chọn:** ESP-IDF chạy NimBLE bắt buộc trên FreeRTOS (Core 0). Để tránh hoàn toàn mutex/priority inversion trên bus SPI và giữ `master_session` hoàn toàn tuần tự, mọi nghiệp vụ ứng dụng (parse, queue consumer, SPI Master FSM, Console log) gom vào **1 task ứng dụng duy nhất (`vcu_master_task`, pinned Core 1)** cấp phát tĩnh (`xTaskCreateStatic`).

| Task / Context | Core | Priority | Stack (bytes) | Trigger / Period | Deadline | Cơ chế IPC |
| :--- | :---: | :---: | :---: | :--- | :--- | :--- |
| `btController` / `nimble_host` *(ESP-IDF)* | 0 | 20–23 *(IDF default)* | 4096 *(IDF)* | BLE Radio / GATT events | BLE conn interval (`15–30 ms`) | GATT/GAP callback đẩy vào `ble_cmd_queue` (8 slot) hoặc đặt `failsafe_pending` + `xTaskNotify(vcu_master_task)` (KHÔNG block trong callback) |
| `vcu_master_task` *(App — Static)* | 1 | `5` | `4096` | Event-driven (`xTaskNotifyWait` max timeout `10 ms` để kiểm tra timeout 300 ms & kick TWDT) | End-to-End `<= 500 ms` | Nhận bit notify `EVT_BLE_CMD`, `EVT_FAILSAFE`, `EVT_SLAVE_RDY`, `EVT_SPI_DONE`; là chủ sở hữu duy nhất của SPI3 & `master_session` |
| `IDLE0` / `IDLE1` *(ESP-IDF)* | 0 / 1 | `0` | 1536 *(IDF)* | Khi không có task ready | N/A | ESP-IDF system idle |

> **Đảm bảo không xảy ra Priority Inversion / Unbounded Blocking:** Không có mutex chia sẻ giữa `nimble_host` và `vcu_master_task` (chỉ dùng critical section ngắn `portENTER_CRITICAL` < 2 µs cho `ble_cmd_queue` & cờ `failsafe_pending`). `vcu_master_task` không bao giờ chờ `portMAX_DELAY` (tối đa `10 ms` mỗi vòng lặp).

### 5.2. MCU2 — STM32F103C8T6 (Bare-metal Event-Driven Superloop + NVIC Interrupts)
**Lý do chọn:** STM32F103C8T6 chỉ có `20 KB` SRAM và tác vụ điều khiển cứng xác định (SPI Slave + 4 bộ định thời non-blocking). Bare-metal Superloop + Interrupt loại bỏ hoàn toàn chi phí chuyển ngữ cảnh RTOS, tiết kiệm RAM, đảm bảo `SPI1_IRQHandler <= 3 µs` ở `SCK = 1 MHz` và thỏa mãn tuyệt đối ràng buộc không dùng STM32 HAL/RTOS.

| Context | Priority | Stack (bytes) | Trigger / Period | Deadline | Cơ chế Hand-off (IPC) |
| :--- | :---: | :---: | :--- | :--- | :--- |
| `main_superloop` | Thread Mode (thấp nhất) | MSP `2048` *(dùng chung với ISR)* | Vòng lặp liên tục (`< 200 µs/vòng`) | Tick `vcu_ctrl` `<= 1 ms`; phản hồi SPI `<< 300 ms` (mục tiêu `< 5 ms`) | Đọc SPSC `spi_rx_rb` (tối đa 40 B/vòng để tránh starvation), kiểm tra cờ `cs_rising_evt`, gọi `vcu_ctrl_tick(sys_get_tick_ms())`, ghi `spi_tx_rb`, gọi `hal_spi_slave_arm_tx()`, kick `IWDG` |

---

## 6. Bảng Ưu tiên Ngắt (Interrupt Priority Table)

### 6.1. MCU1 — ESP32-WROOM-32 (Xtensa LX6 — ESP-IDF FreeRTOS)
*Lưu ý FreeRTOS trên ESP-IDF:* Các mức ngắt C-callable an toàn với API `...FromISR()` là **Level 1..3** (`configMAX_SYSCALL_INTERRUPT_PRIORITY = 3`). Cả 2 ngắt ứng dụng đều gán **Level 1** (`ESP_INTR_FLAG_LEVEL1 | ESP_INTR_FLAG_IRAM`), tuyệt đối hợp lệ với FreeRTOS.

| IRQ | Mức ưu tiên | Công việc tối đa trong ISR | Hand-off sang Task | Độ trễ tối đa |
| :--- | :---: | :--- | :--- | :---: |
| `GPIO27` EXTI (`SLAVE_RDY` Rising Edge) | Level `1` (`IRAM`) | Đặt `slave_rdy_flag = true` | `xTaskNotifyFromISR(vcu_master_task, EVT_SLAVE_RDY)` | `<= 2 µs` |
| `SPI3 (VSPI)` Transfer Done (`post_cb`) | Level `1` (`IRAM`) | Đẩy RX bytes hoàn tất vào `spi_rx_rb` / đặt cờ hoàn tất chặng | `xTaskNotifyFromISR(vcu_master_task, EVT_SPI_DONE)` | `<= 5 µs` |

### 6.2. MCU2 — STM32F103C8T6 (Cortex-M3 NVIC — Group 4: 16 mức preemption `0..15`, số nhỏ = ưu tiên cao)

| IRQ | NVIC Priority | Công việc tối đa trong ISR | Hand-off sang Superloop | Độ trễ tối đa |
| :--- | :---: | :--- | :--- | :---: |
| `PVD_IRQn` (`2.9V` Brownout) | **`0`** *(Cao nhất — Safety)* | Ép ngay `AIN1=0, AIN2=0, TIM1->CCR1=0, STBY=LOW`; xóa cờ `EXTI16` | Đặt `volatile bool g_pvd_fault = true` | `<= 1.5 µs` |
| `SPI1_IRQn` (`RXNE`, `TXE`, `ERR`) | **`1`** | Đọc `SR`/`DR` -> push `spi_rx_rb`; nếu `TXE` pop `spi_tx_rb` (rỗng ghi `0xFF`) -> `DR`; nếu `OVR`/`MODF` xóa cờ theo trình tự RM0008 & set cờ lỗi | Lock-free SPSC `spi_rx_rb` / `spi_tx_rb` + `volatile uint8_t g_spi_err_flags` | `<= 3 µs` *(an toàn cho `SCK = 1 MHz`, `8 µs/byte`)* |
| `EXTI4_IRQn` (`PA4 CS` Rising & Falling) | **`2`** | Đọc `GPIOA->IDR & (1<<4)`: nếu `0` (Falling) hạ `PB0 (SLAVE_RDY)=LOW` ngay; nếu `1` (Rising) tắt `TXEIE`, đặt `cs_rising_evt=true`; xóa `EXTI->PR` | `volatile bool g_cs_rising_evt` | `<= 2 µs` |
| `SysTick_IRQn` (`1 ms`) | **`3`** *(Thấp hơn SPI1/EXTI4)* | `g_sys_tick_ms++`, đặt `g_systick_alive = true` | `volatile uint32_t g_sys_tick_ms` *(32-bit atomic read trên Cortex-M3)* | `<= 0.5 µs` |
| `USART1_IRQn` *(Chỉ bật ở Debug build)* | **`4`** *(Thấp nhất)* | Đẩy byte debug TX | Debug TX ring buffer | `<= 3 µs` |

> **Cơ chế chống lệch byte SPI Slave trên STM32 (`RM0008`):** Khi `slave_handler` hoàn tất khung `ACK`/`NACK` (lúc này `CS == HIGH`, `MISO` ở trạng thái Hi-Z do `SSM=0`), `hal_spi_slave_arm_tx()` thực hiện: tắt `SPI1 (SPE=0)` → xung reset `RCC->APB2RSTR.SPI1RST` (xóa sạch mọi byte dư từ pha Write trong shift register) → cấu hình lại `CR1`/`CR2` (Mode 0, Slave, `SSM=0`) → nạp byte đầu `0xA5` vào `SPI1->DR` → bật `SPE=1` và `RXNEIE | TXEIE | ERRIE` → kéo `PB0 (SLAVE_RDY) = HIGH`.

---

## 7. Bản đồ Bộ nhớ & Ngân sách Tài nguyên (Memory Map & Budget)

### 7.1. MCU2 — STM32F103C8T6 (64 KB Flash, 20 KB SRAM)

**Flash Map (`0x0800_0000` – `0x0800_FFFF`, 64 KB — Không dùng Bootloader/OTA ở v1):**

| Vùng (Region) | Địa chỉ bắt đầu | Kích thước | Nội dung |
| :--- | :--- | :--- | :--- |
| `.isr_vector` | `0x0800_0000` | `320 B` *(căn lề 512 B)* | Cortex-M3 Vector Table (khớp chuẩn VTOR mặc định) |
| `.text` + `.rodata` + `.data_init` | `0x0800_0140` | `~18 KB` *(dự toán tối đa `32 KB`)* | Shared core (`ring_buffer`, `spi_proto`) + `vcu_ctrl` + `slave_handler` + Bare-metal BSP |
| Free / Headroom | `0x0800_8000` | `31 KB` | Dự phòng (`>= 48%` trống; thực tế dự kiến `~70%` trống) |
| `NVM_RESERVED` | `0x0800_FC00` | `1 KB` *(1 Flash page)* | Dự phòng NVM cho cấu hình/nhật ký lỗi ở phiên bản sau (chưa ghi ở v1) |

**RAM Budget (`0x2000_0000` – `0x2000_4FFF`, 20,480 B):**

| Hạng mục | Kích thước (Bytes) | Ghi chú |
| :--- | :---: | :--- |
| `spi_rx_rb` & `spi_tx_rb` (`128 B` × 2 + header struct) | `288` | Cấp phát tĩnh, kích thước lũy thừa của 2 |
| `spi_proto` decoder + bộ đệm khung RX/TX (`48 B` × 2) + Idempotency cache (`48 B`) | `200` | Khung tối đa `39 B`, căn lề 4 byte |
| `slave_handler` + `vcu_ctrl` state & fault/telemetry counters | `160` | Cấp phát tĩnh trong `.bss` |
| BSP runtime state (tick, EXTI/SPI flags, optional debug buffer `128 B`) | `200` | Cấp phát tĩnh |
| Main Stack (MSP — bao gồm Superloop + lồng 3 mức ISR `PVD > SPI1 > EXTI4`) | `2,048` | Ước lượng worst-case `~900 B` → biên an toàn `> 2.2x` |
| Heap (`_Min_Heap_Size`) | **`0`** | **Cấm cấp phát động (`malloc`/`free` = 0)** |
| **Tổng RAM sử dụng / dự trữ** | **`2,896 B` (`14.1%`)** | **Headroom: `85.9%`** (vượt xa yêu cầu `>= 40%` của `REQ-NFR-002`) |

### 7.2. MCU1 — ESP32-WROOM-32 (4 MB Flash, ~320 KB Usable DRAM)

**Flash Partition Map (`partitions.csv`, 4 MB — Single Factory, không OTA ở v1):**

| Phân vùng | Offset | Kích thước | Nội dung |
| :--- | :--- | :--- | :--- |
| `bootloader` | `0x0000_1000` | `28 KB` | ESP-IDF 2nd-stage Bootloader |
| `partition_table` | `0x0000_8000` | `4 KB` | Bảng phân vùng |
| `nvs` | `0x0000_9000` | `24 KB` | Lưu cấu hình nội bộ BLE/PHY của ESP-IDF |
| `phy_init` | `0x0000_F000` | `4 KB` | Dữ liệu hiệu chuẩn RF |
| `factory` | `0x0001_0000` | `1,536 KB` (1.5 MB) | Firmware ứng dụng MCU1 + ESP-IDF + NimBLE (ước tính `~850 KB`, headroom `~44%`) |
| `reserved_ota` | `0x0019_0000` | `~2,496 KB` | Dự phòng mở rộng OTA (`ota_0`/`ota_1`) sau này |

**RAM Budget (Usable DRAM ~320 KB):**

| Hạng mục | Kích thước (Bytes) | Ghi chú |
| :--- | :---: | :--- |
| ESP-IDF Kernel + FreeRTOS + NimBLE Stack *(Vendor SDK)* | `~125,000` | Cấp phát lúc khởi tạo bởi ESP-IDF (`ADR-005`) |
| `vcu_master_task` Stack (`xTaskCreateStatic`) + TCB | `4,352` | `4096 B` stack + `~256 B` StaticTask_t |
| BLE Command Queue (`8` × `36 B`) + Fail-Safe Slot (`36 B`) | `324` | Cấp phát tĩnh |
| SPI Master `ring_buffer` TX/RX (`128 B` × 2) + DMA bounce buffers (`64 B` × 2) | `416` | Bounce buffer căn lề 4-byte trong DRAM (DMA-capable) |
| `master_session` + `spi_proto` + Console/Notify formatting buffers | `512` | Cấp phát tĩnh |
| **Tổng RAM tầng ứng dụng MCU1** | **`5,604 B` (`~5.5 KB`)** | Đạt `<= 16 KB` (`REQ-NFR-002`) |
| **Tổng RAM toàn hệ thống MCU1** | **`~130.6 KB` (`~40.8%`)** | **Headroom: `~59.2%`** |

**Chính sách Cấp phát Động:** Cấm hoàn toàn `malloc`/`calloc`/`realloc`/`free` sau pha khởi tạo trong toàn bộ mã nguồn dự án (`shared/`, `app/`, `services/`, `bsp/`). Ngoại lệ duy nhất thuộc nội bộ SDK ESP-IDF/NimBLE được ghi nhận trong **ADR-005**.

---

## 8. Chiến lược Xử lý Lỗi, Trạng thái An toàn & Watchdog

### 8.1. Mô hình Lỗi & Watchdog
- **Error Model:** Mọi hàm trong `shared/`, `hal/`, `app/` trả về `enum` lỗi tường minh (`0 = OK`, mã lỗi cụ thể cho từng nguyên nhân); không nuốt lỗi im lặng; lỗi phần cứng ghi vào `fault_flags` (MCU2) hoặc in `[ERROR]` kèm `tick_ms` (MCU1).
- **Watchdog MCU2 (STM32 `IWDG`, timeout `1000 ms`):**
  - **Kicker:** Cuối mỗi chu kỳ `main_superloop`.
  - **Điều kiện chứng minh còn sống (Liveness):** `(g_systick_alive == true) && (vcu_tick_executed == true) && (g_pvd_fault == false)` → chỉ khi đủ 3 điều kiện mới nạp `IWDG->KR = 0xAAAA` và xóa `g_systick_alive = false`. Nếu ngắt bị khóa treo hoặc superloop kẹt, `IWDG` reset STM32 sau `<= 1000 ms` về trạng thái an toàn (`Coast`, `PWM=0%`, LEDs OFF).
  - **Reset-Cause Handling:** Ngay khi khởi động, `bsp_stm32_clock` đọc `RCC->CSR`. Nếu có cờ `IWDGRSTF` (Watchdog) hoặc `WWDGRSTF` hoặc `LPWRRSTF`, bật bit `FAULT_WDT_OR_BOR_RESET` trong `fault_flags` để MCU1 đọc thấy qua `STAT`, sau đó xóa cờ bằng `RCC->CSR |= RCC_CSR_RMVF`.
- **Watchdog MCU1 (ESP32 `TWDT`, timeout `5000 ms`):**
  - **Kicker:** `vcu_master_task` (đăng ký `esp_task_wdt_add()`), gọi `esp_task_wdt_reset()` mỗi vòng lặp (thời gian block tối đa `10 ms`).
  - **Reset-Cause Handling:** Đọc `esp_reset_reason()` trong `app_main()`, in `[BOOT] RESET_REASON=<...>` ra Console; nếu do `ESP_RST_TASK_WDT` hoặc `ESP_RST_BROWNOUT`, in cảnh báo `[WARN]` và gửi ngay `CMD_PING`/`CMD_GET_TELEMETRY` kiểm tra trạng thái MCU2.

### 8.2. Ma trận Chế độ Lỗi & Trạng thái An toàn (Failure Modes Matrix)

| Chế độ lỗi (Failure Mode) | Cơ chế phát hiện | Timeout / Ngưỡng | Trạng thái An toàn (Safe State) | Cơ chế Phục hồi (Recovery) |
| :--- | :--- | :--- | :--- | :--- |
| **Mất sóng / ngắt BLE** | NimBLE GAP Disconnect event | Supervision Timeout `2000 ms` | Nếu `speed > 0` hoặc chưa chắc chắn dừng: đẩy ngay `CMD_ESTOP` vào **Fail-Safe Slot** -> MCU2 Active Brake `500 ms` -> Coast, `ESTOP_LATCHED`, LED Đỏ sáng liên tục, `HAZARD` 1.5 Hz | MCU1 tự phát quảng bá lại trong `<= 1000 ms`; người dùng kết nối lại và gửi `RESET` |
| **Đứt dây / Nhiễu SPI (`MISO`/`MOSI`/`SCK`/`SLAVE_RDY`)** | `SOF != 0xA5` ở chặng Read 1; sai `CRC-16`; lệch `SEQ`; timeout `SLAVE_RDY`; cờ `OVR`/`MODF` trên STM32 | `300 ms` chờ `SLAVE_RDY`; tối đa `2` Retry (giữ nguyên `SEQ`) | MCU1 kết thúc giao dịch, in `[ERROR]`, không treo task; MCU2 xóa cờ `OVR`/`MODF`, reset parser khi `CS` lên, duy trì trạng thái VCU hiện hành không bị lệnh rác làm hỏng | Cắm lại dây: giao dịch hợp lệ kế tiếp tự đồng bộ & thành công ngay (`<= 1` giao dịch) |
| **Tràn Circular Buffer / Đầy BLE Queue** | `ring_buffer` đầy (`is_full()`) hoặc `ble_cmd_queue` đầy (`8/8`) | Tức thời (`0 ms`) | `ring_buffer`: drop byte mới, không tràn RAM, `overflow_count++`, bật bit `RX_BUF_OVF`/`TX_BUF_OVF` trong `fault_flags`. BLE Queue: từ chối lệnh thường in `BUSY`, **Fail-Safe Slot luôn trống cho `CMD_ESTOP`** | Tự hồi phục sau cạnh lên `CS` (reset decoder) hoặc khi task rút lệnh khỏi queue |
| **Sụt áp / Mất nguồn (`VMOT` hoặc `3.3V`)** | STM32 `PVD_IRQn (2.9V)` (Priority `0`) / ESP32 Hardware BOD | Tức thời (`< 2 µs`) | STM32 `PVD` lập tức ngắt cầu H (`AIN1=0, AIN2=0, PWM=0%, STBY=LOW`); khi cấp nguồn lại MCU2 khởi tạo ở trạng thái an toàn `COAST_STOP` + `SIG_OFF` + `SLAVE_RDY=LOW` trong `<= 50 ms` | Tự khởi động sạch, báo cờ `WDT_OR_BOR_RESET` trong `CMD_GET_TELEMETRY` |
| **Quá nhiệt Cầu H khi Phanh gấp** | Timer Active Brake non-blocking trong `vcu_ctrl` | `500 ms` | Tự chuyển cầu H từ Short Brake (`AIN1=1, AIN2=1`) sang Coast (`AIN1=0, AIN2=0`) sau đúng `500 ms` (áp dụng cho cả `BRAKE` và `ESTOP`) | Tự động, không cần can thiệp người dùng |
| **Treo firmware / Infinite loop** | `IWDG` (STM32 `1000 ms`) / `TWDT` (ESP32 `5000 ms`) | `1000 ms` / `5000 ms` | Watchdog ép reset phần cứng đưa ngoại vi về trạng thái an toàn mặc định | Tự khởi động lại + gắn cờ reset-cause |

---

## 9. Các Quyết định Kiến trúc (Architecture Decision Records — ADRs)

### ADR-001: Cơ chế Đọc Phản hồi SPI 2 Chặng trên ESP-IDF (`spi_device_queue_trans`)
- **Bối cảnh:** Khung phản hồi từ MCU2 dài biến thiên (`7..39 B`), đồng thời `REQ-FUNC-018` yêu cầu MCU1 hủy đọc ngay nếu byte đầu khác `0xA5`. ESP-IDF `spi_master` chạy theo transaction interrupt/DMA (`post_cb`), không có ISR thanh ghi từng byte.
- **Phương án đã cân nhắc:**
  1. Đọc 1 transaction cố định `39 B` cho mọi lệnh → đơn giản nhưng không thể hủy sớm khi byte đầu sai `0xA5`, lãng phí `~1.2 ms` bus SPI mỗi lỗi dây.
  2. Viết driver thanh ghi SPI bare-metal trên ESP32 → rủi ro xung đột tài nguyên & độ phức tạp cao trên ESP-IDF v5.x.
  3. **Chọn:** Giữ `CS=LOW` bằng SW `GPIO5`, dùng `spi_device_queue_trans()` bất đồng bộ (`post_cb` ISR + `ring_buffer`) chia pha Read làm **2 chặng ngắn**: Chặng 1 đọc `5 B` Header (`SOF..LEN`) → kiểm tra ngay `SOF == 0xA5 && LEN <= 32` (sai thì nhả `CS=HIGH` hủy & Retry ngay) → Chặng 2 đọc tiếp `LEN + 2 B` (`PAYLOAD + CRC16`) rồi mới nhả `CS=HIGH`.
- **Hệ quả / Đánh đổi:** Tăng nhẹ độ phức tạp FSM trong `master_session` (thêm 1 bước trạng thái Read Header / Read Body), đổi lại tuân thủ hoàn toàn ESP-IDF v5.x, không busy-wait, đáp ứng hủy đọc sớm và tối ưu thời gian bus SPI.

### ADR-002: Hardware NSS (`SSM=0`) + Dual-Edge `EXTI4` + Flush SPI1 trên STM32 Slave
- **Bối cảnh:** Khi MCU1 Retry trong lúc `SLAVE_RDY` còn `HIGH` từ phiên trước, nếu STM32 chỉ hạ `SLAVE_RDY` ở cạnh lên `CS` sẽ xảy ra race condition (`G2`). Ngoài ra, shift register của SPI1 có thể còn giữ byte cũ từ pha Write nếu không làm sạch trước khi nạp `0xA5`.
- **Phương án đã cân nhắc:**
  1. Software NSS (`SSM=1`) + `EXTI4` chỉ bắt cạnh lên `CS` → `MISO` không tự Hi-Z tức thời theo phần cứng và dính race condition khi Retry.
  2. **Chọn:** Hardware NSS (`SSM=0`) trên `PA4` kết hợp `EXTI4` **cả 2 cạnh** (cạnh xuống `CS` hạ `SLAVE_RDY=LOW` ngay, cạnh lên `CS` tắt `TXEIE` & báo reset FSM) + reset mềm `SPI1` (`APB2RSTR`) trước khi nạp byte đầu `0xA5` vào `SPI1->DR` khi `CS == HIGH`.
- **Hệ quả / Đánh đổi:** Thêm ~1 µs thao tác reset `SPI1` trước pha phản hồi (nằm ngoài ISR, khi bus rảnh), đổi lại loại bỏ triệt để lỗi trượt byte và race condition khi Retry.

### ADR-003: Cơ chế Trừu tượng hóa HAL bằng Link-Time Seam cho CppUMock
- **Bối cảnh:** Mọi module lõi phải unit-test độc lập trên Host PC bằng **CppUTest + CppUMock** (`REQ-NFR-009`), đồng thời chạy tối ưu trên STM32F103C8T6 (`20 KB` RAM).
- **Phương án đã cân nhắc:**
  1. Struct function-pointer (`vtable` dependency injection) → linh hoạt đa instance nhưng tốn RAM cho bảng con trỏ và tăng code gọi gián tiếp.
  2. **Chọn:** **Link-time seam** cho toàn bộ `hal/*.h` (khai báo hàm C thuần `hal_motor_set_pwm(...)`, `hal_spi_master_tx(...)`, ...). Bản build MCU liên kết với `bsp_*.c`; bản build Host Unit Test liên kết với `test/mocks/mock_hal_*.cpp` (CppUMock); bản build Host Integration Test liên kết với `test/fakes/fake_spi_bus.cpp`. Riêng `ring_buffer` dùng struct instance truyền con trỏ (`ring_buffer_t *rb`) vì mỗi MCU có ít nhất 2 instance (TX và RX).
- **Hệ quả / Đánh đổi:** `0 B` chi phí RAM vtable, cú pháp mock cực gọn với CppUMock, đóng băng `.h` rõ ràng cho nhóm 3 người. (Chỉ hỗ trợ 1 thực thể phần cứng cho mỗi ngoại vi — hoàn toàn khớp với bài toán 1 motor, 1 SPI bus mỗi MCU.)

### ADR-004: Kiến trúc Single-Owner Task trên MCU1 (Core 1) & Bare-metal Superloop trên MCU2
- **Bối cảnh:** Tránh deadlock, race condition và priority inversion khi xử lý đồng thời BLE, SPI Master và Console trên ESP32, cũng như đảm bảo ISR `<= 3 µs` trên STM32.
- **Quyết định:** Cô lập toàn bộ tầng ứng dụng MCU1 vào duy nhất `vcu_master_task` (Core 1, giao tiếp với NimBLE Core 0 qua queue tĩnh + cờ Fail-Safe + Task Notification); MCU2 dùng Bare-metal Superloop + 4 mức ưu tiên NVIC (`PVD=0 > SPI1=1 > EXTI4=2 > SysTick=3`).
- **Hệ quả / Đánh đổi:** Không cần mutex trên đường đi dữ liệu SPI/VCU; dễ phân tích thời gian thực WCET; tách biệt hoàn toàn tải BLE (Core 0) khỏi SPI/Console (Core 1).

### ADR-005: Chính sách Cấp phát Tĩnh Tuyệt đối & Biên giới Vendor SDK
- **Bối cảnh:** `REQ-NFR-001` cấm `malloc`/`free` sau init trong toàn bộ firmware production, nhưng ESP-IDF NimBLE dùng heap nội bộ khi khởi tạo BLE.
- **Quyết định:** Trên STM32 đặt `_Min_Heap_Size = 0` trong linker script và cấm liên kết `malloc`/`free`. Trên ESP32 dùng `xTaskCreateStatic` và mảng tĩnh cho `100%` mã nguồn nhóm viết (`shared/`, `app_mcu1/`, `services_mcu1/`, `bsp_esp32/`); chỉ cho phép cấp phát nội bộ của vendor stack ESP-IDF/NimBLE trong pha khởi tạo và quản lý mbuf nội bộ của NimBLE.
- **Hệ quả / Đánh đổi:** Tài nguyên RAM hoàn toàn xác định; bộ test Host CppUTest bật Memory Leak Detector kiểm chứng `0` allocation/leak trên toàn bộ mã lõi.

### ADR-006: Ba Cây Build CMake Tách biệt Dùng chung `shared/` và `hal/`
- **Bối cảnh:** Nhóm 3 người dùng 3 toolchain khác nhau (ESP-IDF Xtensa, `arm-none-eabi-gcc`, Host GCC/G++).
- **Quyết định:** Mỗi target giữ 1 `CMakeLists.txt` gốc riêng (`firmware/mcu1_esp32/`, `firmware/mcu2_stm32/`, `test/`), cùng trỏ nguồn tương đối tới `shared/` và `hal/`.
- **Hệ quả / Đánh đổi:** QA chạy `ctest` trên PC không cần cài ESP-IDF hay ARM GCC; Dev 2 build STM32 không bị kéo phụ thuộc ESP-IDF; không bao giờ nhầm cờ biên dịch giữa target và host.

---

## 10. Phân bổ Yêu cầu sang Kiến trúc (Requirement Allocation)

| REQ ID | Phần tử Kiến trúc (`ARCH-xxx`) |
| :--- | :--- |
| `REQ-FUNC-001`, `002`, `003`, `008` | `ARCH-M1-03` (`ble_gatt_svc`), `ARCH-M1-05` (`hal_ble_notify`), `ARCH-M1-06` (`bsp_esp32`) |
| `REQ-FUNC-004`, `005`, `006` | `ARCH-M1-01` (`ble_cmd_parser`), `ARCH-M1-04` (`console_log_svc`) |
| `REQ-FUNC-007`, `009`, `018`, `019` | `ARCH-M1-02` (`master_session`), `ARCH-M1-03` (`ble_gatt_svc`), `ARCH-M1-05` (`hal_spi_master`) |
| `REQ-FUNC-010`, `011`, `012`, `013` | `ARCH-M1-05`, `ARCH-M1-06` (`bsp_esp32_spi/gpio`), `ARCH-M2-03` (`hal_spi_slave`), `ARCH-M2-04` (`bsp_stm32_spi1/exti`) |
| `REQ-FUNC-014` | `ARCH-SH-01` (`ring_buffer`) |
| `REQ-FUNC-015`, `016`, `017` | `ARCH-SH-02` (`spi_proto`) |
| `REQ-FUNC-020` | `ARCH-M2-02` (`slave_handler`), `ARCH-SH-02` (`spi_proto`) |
| `REQ-FUNC-021`, `022`, `023`, `024`, `025`, `026`, `027`, `028` | `ARCH-M2-01` (`vcu_ctrl`), `ARCH-M2-03` (`hal_motor`, `hal_led`, `hal_time`), `ARCH-M2-04` (`bsp_stm32_tim1_motor`, `bsp_stm32_gpio_led`, `bsp_stm32_clock`) |
| `REQ-FUNC-029` | `ARCH-M1-02` (`master_session`), `ARCH-M1-04` (`console_log_svc`), `ARCH-M1-05` (`hal_console`), `ARCH-M1-06` (`bsp_esp32_sys`) |
| `REQ-NFR-001`, `002` | Toàn bộ `ARCH-SH-*`, `ARCH-M1-*`, `ARCH-M2-*`, `ADR-005` |
| `REQ-NFR-003`, `004`, `005` | `ARCH-M1-02`, `ARCH-M1-06`, `ARCH-M2-01`, `ARCH-M2-04`, `ADR-001`, `ADR-004` |
| `REQ-NFR-006` | `ARCH-M1-02`, `ARCH-M2-02`, `ARCH-M2-04` (`bsp_stm32_spi1`), `ADR-002` |
| `REQ-NFR-007`, `008` | `ARCH-M1-06` (`bsp_esp32_sys`), `ARCH-M2-04` (`bsp_stm32_safety`, `bsp_stm32_clock`) |
| `REQ-NFR-009`, `010` | `ARCH-SH-*`, `ARCH-M1-01/02/05`, `ARCH-M2-01/02/03`, `ADR-003`, `ADR-006` |

---

## 11. Vấn đề Mở & Kết quả Tự kiểm tra Gate 2

### Vấn đề mở (chuyển xuống Gate 3 để chốt chi tiết)
- Chốt chính xác cặp 128-bit UUID cho BLE Custom Service, `Command Characteristic`, `Status Characteristic` trong `ble_gatt_svc.h`.
- Định nghĩa chữ ký đầy đủ (`.h` contract), bảng chuyển trạng thái FSM (`master_session`, `spi_proto`, `vcu_ctrl`, `slave_handler`), kích thước/packing wire format và sơ đồ luồng dữ liệu chi tiết.

### Kết quả Tự kiểm tra Gate 2 (`firmware-review-checklist.md`)

| Mục kiểm tra Gate 2 | Kết quả | Ghi chú |
| :--- | :---: | :--- |
| Các tầng kiến trúc rõ ràng; phụ thuộc 1 chiều; không include ngược | **PASS** | Mục 3: `App -> Services/Shared -> HAL (.h) -> BSP`. |
| Mã độc lập phần cứng có 0 truy cập thanh ghi / header hãng | **PASS** | 6 module lõi tách khỏi `bsp_esp32/` và `bsp_stm32/`. |
| Cấu trúc thư mục tách target build khỏi host unit-test và mocks | **PASS** | Mục 4 + `ADR-006`: 3 cây CMake tách biệt (`mcu1_esp32`, `mcu2_stm32`, `test/`). |
| Mô hình thực thi được chọn & giải trình; bảng task có priority, stack, trigger, IPC | **PASS** | Mục 5: FreeRTOS Single-Owner Task (MCU1) + Bare-metal Superloop (MCU2). |
| Bảng ưu tiên ngắt đầy đủ; nhất quán với giới hạn RTOS-safe API | **PASS** | Mục 6: ESP32 Level 1 `<= configMAX_SYSCALL_INTERRUPT_PRIORITY (3)`; STM32 `PVD(0) > SPI1(1) > EXTI4(2) > SysTick(3)`. |
| Ngân sách RAM & Flash kèm biên dự phòng (`>= 20–30%`); có ước lượng stack | **PASS** | Mục 7: STM32 RAM headroom `85.9%`, Flash `>= 48%`; ESP32 DRAM headroom `~59.2%`. |
| Không cấp phát động sau init, hoặc có ADR giải trình | **PASS** | Mục 7 + `ADR-005` (`_Min_Heap_Size = 0` trên STM32; tĩnh 100% ở app MCU1; cô lập biên giới NimBLE). |
| Bản đồ Flash/Memory bao phủ bootloader, app, NVM, OTA slot, căn lề vector table | **PASS** | Mục 7.1 (VTOR `0x0800_0000`, NVM 1 KB, ghi rõ không bootloader/OTA v1) & Mục 7.2 (ESP-IDF partitions + vùng dự phòng OTA). |
| Watchdog: ai kick, điều kiện chứng minh sống, xử lý reset-cause | **PASS** | Mục 8.1: STM32 `IWDG 1000 ms` + `RCC->CSR`; ESP32 `TWDT 5000 ms` + `esp_reset_reason()`. |
| Trạng thái an toàn cho mất nguồn, mất tín hiệu, tràn buffer, lỗi ngoại vi | **PASS** | Mục 8.2: Ma trận đầy đủ 6 chế độ lỗi kèm phát hiện, timeout, safe state và phục hồi. |
| Mọi đánh đổi quan trọng đều có ADR | **PASS** | Mục 9: `ADR-001` đến `ADR-006`. |
| Không có điểm nghẽn priority inversion hoặc blocking không giới hạn | **PASS** | `ADR-004` + Mục 5: không dùng mutex trên đường SPI/VCU; wait tối đa `10 ms` trên MCU1 và non-blocking trên MCU2. |
