# High-Level Design (HLD) — Dual-MCU Mini-VCU (V1.1)

Version: 1.1 | Status: Approved Baseline | Date: 2026-12-08

---

## 1. Scope and Inputs
- **Requirement Spec:** `SPEC.md` / `SPEC.pdf` (V1.1 — 2-week timeline)
- **Gate 1 Audit:** `docs/01-requirements-audit.md` (V1.1 — 7/7 PASS)
- **Requirement IDs covered:** `REQ-FUNC-001`..`REQ-FUNC-014`, `REQ-NFR-001`..`REQ-NFR-009`
- **Role Ownership Rule:** Phân tách rạch ròi 3 vai trò: **Dev 1** (MCU1 ESP32 + `spi_proto`), **Dev 2** (MCU2 STM32 Bare-metal + `ring_buffer` + `vcu_ctrl` + OLED Kiểu A), **QA** (100% kiểm thử CppUTest/CppUMock + HIL, không viết code production).

---

## 2. Assumptions and Constraints

| ID | Item | Value | Status |
| :--- | :--- | :--- | :--- |
| `C-01` | MCU1 / MCU2 | ESP32-WROOM-32 (`240 MHz`, `520 KB SRAM`, `4 MB Flash`) / STM32F103C8T6 (`72 MHz`, `20 KB SRAM`, `64 KB Flash`) | Confirmed |
| `C-02` | Clock | ESP32: 40 MHz XTAL -> 240 MHz; STM32F103: HSE 8 MHz -> PLL x9 = 72 MHz (`APB2=72 MHz`, `APB1=36 MHz`) | Confirmed |
| `C-03` | Execution Model | MCU1: FreeRTOS (ESP-IDF v5.x + NimBLE); MCU2: 100% Bare-metal C99 Superloop + Interrupts (CMSIS/Register only) | Confirmed |
| `C-04` | Wired Bus | On-board SPI Mode 0 (`CPOL=0, CPHA=0`), 8-bit, MSB First, `250 kHz` mặc định (`100 kHz–1 MHz`), manual `CS` setup `>= 50 µs`, `SLAVE_RDY` EXTI Active-High | Confirmed |
| `C-05` | Power & Actuators | Logic `3.3V` chung `GND`; nguồn motor `VMOT` tách riêng `5V–12V` + tụ `470 µF // 100 nF` sát TB6612FNG; OLED 0.96" SSD1306 `3.3V` qua Soft-I2C Open-Drain (`PB6/PB7`, addr `0x3C`) | Confirmed |
| `C-06` | Safe Boot & Watchdog | STM32: safe boot `< 50 ms` (`Coast`, `PWMA=0`, `SLAVE_RDY=LOW`), `IWDG` hoãn sang V2 (`ADR-005`); ESP32: `TWDT` mặc định `5000 ms` | Confirmed |
| `C-07` | Toolchain & Test | ESP-IDF v5.x, `arm-none-eabi-gcc` + CMake + OpenOCD/ST-Link V2; Host Test: CMake + GCC/G++ + Ninja + CppUTest/CppUMock (`unit_test_runner` + `integration_test_runner`) | Confirmed |

---

## 3. Layered Architecture

Hai MCU dùng chung tầng lõi độc lập phần cứng (`shared/`) và chỉ giao tiếp xuống phần cứng qua **7 header trừu tượng** trong `hal/` (Link-time seam), cho phép biên dịch và kiểm thử 100% logic cốt lõi trên Host PC bằng CppUTest + CppUMock.

```mermaid
flowchart TD
  subgraph HOST_SHARED["Hardware-Independent Core (shared/ — Host Testable C99)"]
    direction TB
    subgraph M1_LOGIC["MCU1 Core Logic (Dev 1)"]
      BLE_PARSER["ble_cmd_parser<br/>(ARCH-M1-01)"]
      MASTER_SESS["master_session<br/>(ARCH-M1-02)"]
      BLE_PARSER --> MASTER_SESS
    end
    subgraph M2_LOGIC["MCU2 Core Logic (Dev 2)"]
      SLAVE_HND["slave_handler<br/>(ARCH-M2-01)"]
      VCU_CTRL["vcu_ctrl<br/>(ARCH-M2-02)"]
      SLAVE_HND --> VCU_CTRL
    end
    subgraph COMMON_SVC["Common Services"]
      SPI_PROTO["spi_proto<br/>(ARCH-COM-01, Dev 1)"]
      RING_BUF["ring_buffer<br/>(ARCH-COM-02, Dev 2)"]
      SPI_PROTO --> RING_BUF
    end
    MASTER_SESS --> SPI_PROTO
    MASTER_SESS --> RING_BUF
    SLAVE_HND --> SPI_PROTO
    SLAVE_HND --> RING_BUF
  end

  HAL_IF["HAL Abstract Interfaces (7 .h — Link-Time Seam)<br/>hal/common/hal_time.h<br/>hal/mcu1/: hal_spi_master.h, hal_console.h, hal_ble_notify.h<br/>hal/mcu2/: hal_spi_slave.h, hal_motor.h, hal_oled.h<br/>(ARCH-HAL-01)"]

  MASTER_SESS --> HAL_IF
  SLAVE_HND --> HAL_IF
  VCU_CTRL --> HAL_IF

  subgraph TARGET_BSP["Target BSP & Peripheral Drivers (Hardware-Dependent)"]
    direction LR
    ESP_BSP["MCU1 ESP32 BSP (Dev 1)<br/>NimBLE GATT (MINI_VCU_BLE)<br/>VSPI queue_trans + get_trans_result + GPIO27 EXTI<br/>USB-UART0 Console + TWDT<br/>(ARCH-BSP-M1)"]
    STM_BSP["MCU2 STM32F103 Bare-metal BSP (Dev 2)<br/>RCC 72MHz + SysTick 1ms<br/>SPI1 Slave ISR (SSM=0, RXNE+TXE+ERR) + EXTI4 CS + PB0 RDY<br/>TIM1_CH1 PWM + TB6612 + Soft-I2C SSD1306 Kiểu A<br/>(ARCH-BSP-M2)"]
  end

  MOCK_HAL["CppUMock HAL Stubs & fake_spi_wire (QA)<br/>tests/mocks/ (unit_test_runner)<br/>tests/integration/ (integration_test_runner)<br/>(ARCH-TST-01)"]

  HAL_IF -.->|"Target Build (MCU1)"| ESP_BSP
  HAL_IF -.->|"Target Build (MCU2)"| STM_BSP
  HAL_IF -.->|"Host Test Build (PC)"| MOCK_HAL
```

### Quy tắc phụ thuộc một chiều (One-Way Dependency Rules)
1. **Không include ngược lên trên:** `shared/` tuyệt đối không include bất kỳ file nào trong `firmware/`. Mọi tương tác phần cứng đi qua `7` header trong `hal/{common,mcu1,mcu2}/`.
2. **Sạch vendor header ở `shared/`:** `shared/` chỉ được `#include` thư viện chuẩn C99 (`<stdint.h>`, `<stdbool.h>`, `<stddef.h>`, `<string.h>`). Cấm include `esp_*.h`, `freertos/*.h`, `stm32f103xb.h` trong `shared/`.
3. **Host-first compilation:** Toàn bộ `shared/src/*.c` phải biên dịch sạch bằng Host GCC với `-std=c99 -Wall -Wextra -Werror -Wshadow -Wconversion`.

---

## 4. Repository and Folder Structure

Cấu trúc thư mục tách biệt tuyệt đối quyền sở hữu của **Dev 1**, **Dev 2**, và **QA** (khớp 100% `SPEC.pdf` V1.1):

```text
.
├── SPEC.md                                 # Đặc tả nguồn sự thật duy nhất (V1.1)
├── README.md                               # Tổng quan dự án, phân quyền và lệnh build
├── docs/                                   # Tài liệu V-Model Gate 1..5 + SPEC.pdf + ảnh Logic Analyzer
│   ├── 01-requirements-audit.md
│   ├── 02-hld.md
│   ├── 03-lld.md                           # (Gate 3) 13 Frozen .h Contracts & 4 FSM Tables
│   ├── 04-dev-plan.md                      # (Gate 4) Kế hoạch 2 tuần & Work Packages
│   └── 05-test-plan.md                     # (Gate 5) Test Cases & Traceability Matrix
├── shared/                                 # Thư viện C99 thuần dùng chung cho MCU1, MCU2 và Host Tests
│   ├── CMakeLists.txt
│   ├── include/                            # 6 Frozen logic contracts
│   │   ├── ring_buffer.h                   # [Owner: Dev 2]
│   │   ├── spi_proto.h                     # [Owner: Dev 1]
│   │   ├── ble_cmd_parser.h                # [Owner: Dev 1]
│   │   ├── master_session.h                # [Owner: Dev 1]
│   │   ├── slave_handler.h                 # [Owner: Dev 2]
│   │   └── vcu_ctrl.h                      # [Owner: Dev 2]
│   └── src/
│       ├── ring_buffer.c                   # [Owner: Dev 2]
│       ├── spi_proto.c                     # [Owner: Dev 1]
│       ├── ble_cmd_parser.c                # [Owner: Dev 1]
│       ├── master_session.c                # [Owner: Dev 1]
│       ├── slave_handler.c                 # [Owner: Dev 2]
│       └── vcu_ctrl.c                      # [Owner: Dev 2]
├── hal/                                    # 7 HAL Interface Headers (Link-time seam)
│   ├── CMakeLists.txt
│   ├── common/
│   │   └── hal_time.h                      # [Owner: Dev 1 / Shared]
│   ├── mcu1/                               # [Owner: Dev 1]
│   │   ├── hal_spi_master.h
│   │   ├── hal_console.h
│   │   └── hal_ble_notify.h
│   └── mcu2/                               # [Owner: Dev 2]
│       ├── hal_spi_slave.h
│       ├── hal_motor.h
│       └── hal_oled.h
├── firmware/
│   ├── mcu1_esp32/                         # [Owner: Dev 1] ESP-IDF v5.x (NimBLE + VSPI + EXTI + Console)
│   │   ├── CMakeLists.txt
│   │   ├── sdkconfig.defaults
│   │   └── main/
│   │       ├── CMakeLists.txt
│   │       ├── app_main.c                  # Init, Static FreeRTOS task, TWDT
│   │       ├── ble_gatt_svc.c/.h           # NimBLE Advertiser MINI_VCU_BLE + GATT + Auto Re-adv
│   │       ├── esp32_spi_hal.c/.h          # hal_spi_master + hal_time impl (VSPI + GPIO27 EXTI)
│   │       └── esp32_console.c/.h          # hal_console impl (USB-UART0 115200 bps)
│   └── mcu2_stm32/                         # [Owner: Dev 2] Bare-metal STM32F103C8T6 (CMSIS + Register)
│       ├── CMakeLists.txt
│       ├── cmake/arm-none-eabi.cmake
│       ├── third_party/cmsis/              # CMSIS headers only (KHÔNG có STM32 HAL/LL)
│       ├── linker/stm32f103c8t6.ld         # 64 KB Flash / 20 KB SRAM
│       ├── startup/startup_stm32f103xb.s   # Vector table (512 B aligned) + Reset_Handler
│       └── src/
│           ├── main.c                      # Bare-metal init + Splash 2000ms + non-blocking superloop
│           ├── bsp_rcc_systick.c/.h        # HSE 8 MHz -> 72 MHz, SysTick 1 ms (hal_time impl)
│           ├── bsp_spi_slave.c/.h          # SPI1 Slave ISR (SSM=0, RXNE+TXE+ERR) + EXTI4 CS + PB0 RDY
│           └── bsp_motor_oled.c/.h         # TIM1_CH1 10 kHz PWM + TB6612FNG + Soft-I2C SSD1306 Kiểu A
└── tests/                                  # [Owner: QA] Host PC Test Suite (CppUTest + CppUMock)
    ├── CMakeLists.txt                      # Build 2 binary riêng: unit_test_runner & integration_test_runner
    ├── test_main.cpp
    ├── mocks/                              # 7 CppUMock implementations cho hal/**/*.h
    │   ├── mock_hal_time.cpp
    │   ├── mock_hal_spi_master.cpp
    │   ├── mock_hal_console.cpp
    │   ├── mock_hal_ble_notify.cpp
    │   ├── mock_hal_spi_slave.cpp
    │   ├── mock_hal_motor.cpp
    │   └── mock_hal_oled.cpp
    ├── unit/                               # Unit tests cho 6 module trong shared/
    │   ├── test_ring_buffer.cpp
    │   ├── test_spi_proto.cpp
    │   ├── test_ble_cmd_parser.cpp
    │   ├── test_vcu_ctrl.cpp
    │   ├── test_master_session.cpp
    │   └── test_slave_handler.cpp
    └── integration/                        # fake_spi_wire + loopback fault-injection tests
        ├── fake_spi_wire.cpp/.h
        └── test_master_slave_loopback.cpp
```

---

## 5. Execution Model

### 5.1. MCU1 — ESP32-WROOM-32 (FreeRTOS — Event-Driven)
**Rationale:** NimBLE BLE stack và `spi_master` trên ESP-IDF v5.x chạy sẵn trên FreeRTOS. Tách duy nhất 1 task ứng dụng (`app_master_task`) sở hữu độc quyền `master_session`, SPI bus và hàng đợi lệnh giúp loại bỏ hoàn toàn mutex và priority inversion.

| Task / Context | Priority (ESP-IDF) | Stack (bytes) | Trigger / Period | Deadline | IPC / Synchronization |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `nimble_host_task` (SDK) | `5` (default) | `4096` | BLE HCI events | BLE conn interval (`15–50 ms`) | Ghi vào Static BLE Cmd Queue (`xQueueSend`, non-blocking, depth 4) + Notify `app_master_task` |
| `app_master_task` (App) | `6` | `4096` | Event-driven (`ulTaskNotifyTake` timeout `20 ms` để kiểm tra timeout FSM & kick TWDT) | End-to-End `<= 500 ms` | Nhận event bitmask: `EVT_BLE_CMD`, `EVT_SPI_DONE`, `EVT_SLAVE_RDY` |
| `IDLE0 / IDLE1` (SDK) | `0` | `1536` | Idle | — | Idle hook / SDK watchdog |

### 5.2. MCU2 — STM32F103C8T6 (100% Bare-metal Superloop + Interrupts)
**Rationale:** RAM `20 KB` và yêu cầu **100% Bare-metal C99**. Superloop kết hợp 3 nguồn ngắt gọn nhẹ cho hành vi hoàn toàn tất định, đảm bảo `SPI1_IRQn` luôn có thể preempt quá trình vẽ OLED qua Software I2C trong `main()` mà không mất bất kỳ byte SPI nào.

| Execution Context | Trigger / Period | Max Budget | Data Handoff / Shared Owner |
| :--- | :--- | :--- | :--- |
| `SPI1_IRQn` | `RXNE` / `TXE` / `ERR` (`250 kHz` = `32 µs/byte`) | `<= 10 µs` | SPSC `rx_ring_buffer` (ISR=Producer) & `tx_ring_buffer` (ISR=Consumer); `MOSI[0] == 0xA5` -> tắt `TXEIE` + Write Phase; `MOSI[0] == 0xFF` -> Read Phase; `TXE` nạp byte tiếp theo chống underrun |
| `EXTI4_IRQn` (`PA4` CS Rising) | Cạnh lên `CS` (kết thúc phiên SPI) | `<= 5 µs` | Kéo `PB0 (SLAVE_RDY = LOW)`, tắt `TXEIE`, đặt `volatile g_cs_rising_evt = true` |
| `SysTick_IRQn` | Chu kỳ `1 ms` | `<= 3 µs` | Tăng `volatile uint32_t g_tick_ms` (atomic 32-bit trên Cortex-M3) |
| **Main Superloop (`while(1)`)** | Liên tục (ưu tiên SPI trước, OLED tối đa `100 ms/lần`) | Non-blocking cho SPI (`SPI1_IRQn` luôn được bật!) | 1) Xử lý `g_cs_rising_evt` (reset parser + flush `SPE=0/1` khi `CS==HIGH`); 2) Rút byte `rx_rb` -> `slave_handler_process()` (nạp `ACK/NACK` + bật `TXEIE` + kéo `SLAVE_RDY=HIGH`); 3) Gọi `vcu_ctrl_tick(now_ms)` (ramp `±5% / 50 ms`, quyết định `oled_dirty` mỗi `100 ms` **chỉ sau khi** không có response chờ nạp). |

---

## 6. Interrupt Priority Table

### 6.1. MCU2 — STM32F103C8T6 (NVIC Priority Group 4: 4-bit Preemption, `0` = Highest)

| IRQ | Priority | Handler Work (Max) | Hand-off Mechanism | Max Latency |
| :--- | :--- | :--- | :--- | :--- |
| `SPI1_IRQn` | `0` (Highest) | Kiểm tra/xóa `OVR` (`DR`->`SR`) & `MODF`; xử lý `RXNE` (phát hiện `MOSI[0]`, tắt `TXEIE` nếu Write Phase, push `rx_rb`); xử lý `TXE` (nếu Read Phase thì pop `tx_rb` hoặc ghi `0xFF` vào `SPI1->DR`). | Lock-free SPSC `ring_buffer` + `volatile` phase flags | `<= 10 µs` |
| `EXTI4_IRQn` (`PA4` CS Rising) | `1` | Xóa `EXTI->PR`; kéo `PB0 (SLAVE_RDY) = LOW`; tắt `SPI1->CR2 &= ~SPI_CR2_TXEIE`; đặt `g_cs_rising_evt = true`. | `volatile bool` flag | `<= 5 µs` |
| `SysTick_IRQn` | `2` | `g_tick_ms++`. | `volatile uint32_t` (atomic 32-bit trên Cortex-M3) | `<= 3 µs` |

### 6.2. MCU1 — ESP32-WROOM-32 (ESP-IDF Interrupt Allocation)

| IRQ / Callback | Priority / Type | Handler Work (Max) | Hand-off Mechanism (RTOS-Safe) | Max Latency |
| :--- | :--- | :--- | :--- | :--- |
| `GPIO27` EXTI (`SLAVE_RDY` Rising) | Level 1 (`ESP_INTR_FLAG_IRAM`) | Gọi `xTaskNotifyFromISR(app_master_task, EVT_SLAVE_RDY, eSetBits, &hpw)`. | FreeRTOS Task Notification (`FromISR`) | `<= 5 µs` |
| `VSPI` (`SPI3`) `post_cb` | Level 1 (ESP-IDF SPI ISR) | Gọi `xTaskNotifyFromISR(app_master_task, EVT_SPI_DONE, eSetBits, &hpw)` (task chính gọi `spi_device_get_trans_result()` và đẩy `dma_rx_buf` vào `rx_rb`). | FreeRTOS Task Notification (`FromISR`) | `<= 10 µs` |

---

## 7. Memory Map and Resource Budget

### 7.1. MCU2 — STM32F103C8T6 (`64 KB Flash` / `20 KB SRAM`)

**Flash Map (`0x08000000` – `0x0800FFFF`):**
| Region | Start | Size | Content |
| :--- | :--- | :--- | :--- |
| Vector Table | `0x08000000` | `0x00000130` (304 B, căn biên 512 B) | Initial MSP + Reset/Fault/Peripheral IRQ vectors |
| Application `.text` + `.rodata` | `0x08000130` | `~15 KB` (ước lượng tối đa `20 KB`) | `stm32_bsp` (gồm font ASCII 5×7 ~480 B, LUT 21 điểm kim đồng hồ 42 B, Soft-I2C + SSD1306), `ring_buffer`, `spi_proto`, `slave_handler`, `vcu_ctrl` |
| Reserved / Free Flash Headroom | `~0x08005000` | `~44 KB` (**68.7% headroom** ≥ 30%) | Dự phòng V2 (không dùng Bootloader/OTA trên STM32 trong V1.1) |

**RAM Budget (`0x20000000` – `0x20004FFF`, tổng `20,480 bytes`):**
| Item | Bytes | Notes |
| :--- | :--- | :--- |
| `g_oled_fb[1024]` (SSD1306 128×64 monochrome framebuffer) | `1,024` | Cấp phát tĩnh trong `bsp_motor_oled.c` (8 pages × 128 cols) |
| `rx_ring_buffer` + `tx_ring_buffer` | `288` | 2 × 128 B data + control structs |
| `spi_proto` parser + TX/RX working buffers | `192` | `spi_frame_t` + encoded buffers (`<= 40 B` mỗi buffer) |
| `slave_handler` (idempotency cache + state + stats) | `128` | Cache response gần nhất (`16 B`) + `has_last_seq`, `last_seq`, `rx_ok_cnt`, `rx_err_cnt` |
| `vcu_ctrl` (motor ramp + OLED dirty/throttle state) | `64` | State struct (không dùng float) |
| `stm32_bsp` flags, Soft-I2C & SysTick state | `128` | `volatile` ISR flags, tick |
| Main Stack (MSP, ở đỉnh RAM `0x20005000`) | `2,048` | Dư dả cho call tree ~6 tầng (kể cả Bresenham/OLED) + lồng tối đa 3 mức ngắt |
| **Tổng RAM ước tính** | **`3,872 B (~3.8 KB)`** | **Còn dư `16.6 KB` (81.1% headroom — vượt xa yêu cầu `>= 30%`)** |

- **Dynamic allocation after init:** **Cấm tuyệt đối (`0 bytes` heap, không link `malloc`).**

### 7.2. MCU1 — ESP32-WROOM-32 (`4 MB Flash` / `520 KB SRAM`)

**Flash Partition Map (`4 MB`):**
| Region | Start | Size | Content |
| :--- | :--- | :--- | :--- |
| Second-stage Bootloader | `0x00001000` | `28 KB` | ESP-IDF standard bootloader |
| Partition Table | `0x00008000` | `4 KB` | Partition descriptors |
| `nvs` | `0x00009000` | `24 KB` | NimBLE / PHY calibration storage |
| `phy_init` | `0x0000F000` | `4 KB` | RF PHY init data |
| `factory` (App) | `0x00010000` | `1,536 KB` | MCU1 Firmware (ước lượng `~530 KB` → **65% headroom**) |
| Reserved (Future OTA V2) | `0x00190000` | `2,496 KB` | Dự phòng `ota_0`/`ota_1` cho V2 |

**RAM Budget (App Layer trên nền ESP-IDF + NimBLE):**
| Item | Bytes | Notes |
| :--- | :--- | :--- |
| ESP-IDF FreeRTOS + NimBLE Stack (SDK) | `~90 KB` | `sdkconfig.defaults` tắt Classic BT (BLE only) |
| `app_master_task` stack (`StaticTask_t`) | `4,096` | Đủ cho `snprintf` Console log và `master_session` |
| Static BLE Cmd Queue (4 × 36 B) | `256` | `xQueueCreateStatic` |
| `tx_ring_buffer` + `rx_ring_buffer` + DMA staging (`40 B` + `16 B`, 4-byte aligned) | `384` | `DMA_ATTR` static buffers |
| `master_session` + `ble_cmd_parser` + Console line buffer (`160 B`) | `512` | Hoàn toàn cấp phát tĩnh |
| **Free DRAM sau khi khởi tạo BLE** | **`> 220 KB`** | **Vượt xa yêu cầu `>= 80 KB` (`REQ-NFR-002`)** |

---

## 8. Error Handling, Safe States & Watchdog Strategy

- **Error Model:** Mọi hàm lõi trả về mã lỗi `enum` tường minh; mọi lỗi giao thức trả về `NACK(error_code)` (`0x01..0x07`), đồng thời tăng bộ đếm `rx_err_cnt` trên MCU2 và in `[ERROR]` kèm `tick_ms`, `SEQ`, `REASON` ra PC Console.
- **Watchdog & Reset-Cause Strategy (V1.1 — 2-Week Scope):**
  - **MCU1 (ESP32 `TWDT`):** Giữ mặc định ESP-IDF `5000 ms` (`CONFIG_ESP_TASK_WDT_TIMEOUT_S=5`), `app_master_task` gọi `esp_task_wdt_reset()` mỗi vòng `ulTaskNotifyTake(20 ms)`.
  - **MCU2 (STM32):** Để tối ưu khối lượng cho 2 tuần theo `SPEC.pdf` V1.1, **hoãn `IWDG` sang V2** (`ADR-005`). Khi POR/NRST/Brownout reset, đầu `main()` thiết lập ngay trạng thái an toàn phần cứng (`PWMA=0`, `AIN1=0`, `AIN2=0`, `STBY=0` trong khi init rồi `HIGH`, `PB0 SLAVE_RDY = LOW`) trong `< 50 ms`, sau đó hiển thị Splash Screen `2000 ms`.

| Failure Mode | Detection | Timeout | Safe State | Recovery |
| :--- | :--- | :--- | :--- | :--- |
| **BLE Disconnect** | NimBLE `BLE_GAP_EVENT_DISCONNECT` | Immediate | Log `[BLE] DISCONNECTED` ra Console | MCU1 tự phát quảng bá lại `MINI_VCU_BLE` trong `<= 1000 ms` |
| **SPI MISO / `SLAVE_RDY` Wire Loss** | MCU1 timeout chờ `SLAVE_RDY` hoặc byte đầu Read `!= 0xA5` | `300 ms` / lần thử (tối đa 3 lần = `~900 ms`) | MCU1 nhả `CS=HIGH`, hủy giao dịch, in `[ERROR] TIMEOUT`, về `IDLE` không treo BLE/Console | Cắm lại dây → giao dịch kế tiếp tự thành công ngay không cần reset |
| **SPI Hardware Fault (`OVR` / `MODF`)** | Cờ `SPI1->SR` (`OVR` / `MODF`) trong `SPI1_IRQn` | Immediate | Đọc `DR` rồi `SR` xóa `OVR`, đặt cờ `g_spi_ovr_fault` (tăng `rx_err_cnt`), bỏ khung lỗi | Cạnh lên `CS` tắt `TXEIE` + xả shift register (`SPE=0/1`), khung Retry kế tiếp thành công |
| **Ring Buffer / BLE Queue Full** | `rb_push() == RB_ERR_FULL` / `q_count >= 4` | Immediate | Drop byte/lệnh mới (không ghi tràn), tăng `overflow_count` / in `[WARN] BUSY` | Tự giải phóng khi luồng tiêu thụ rút dữ liệu |
| **OLED I2C NACK / Không cắm màn hình** | Software I2C không nhận ACK từ `0x3C` | Bounded bit-bang loop (không `while` vô hạn!) | Bỏ qua khung vẽ OLED hiện tại, không chặn vòng `main()` hay làm treo SPI/Motor | Cắm lại OLED hoặc lần vẽ kế tiếp vẫn chạy bình thường |
| **Power Loss / MCU2 Reset** | STM32 POR/PDR | `< 50 ms` boot | Motor ở `Coast` (`0%`), `SLAVE_RDY = LOW`, `has_last_seq = false` | Sau Splash `2000 ms`, MCU2 sẵn sàng nhận mọi lệnh `SEQ` bất kỳ (kể cả `SEQ=0`) |

---

## 9. Architecture Decision Records (ADRs)

### ADR-001: Fixed 16-Byte SPI Read Phase & `MOSI[0]` Phase Detection
- **Context:** Khung phản hồi `ACK/NACK` có độ dài biến thiên (`7–12 bytes` trong V1.1), trong khi `spi_master` ESP-IDF cần biết trước số byte transaction; đồng thời Retry của Master có thể va chạm lúc `SLAVE_RDY == HIGH`.
- **Options Considered:** (1) Đọc 2 lần ở pha Read (Header rồi Payload). (2) Clock cố định `FIXED_READ_LEN = 16 bytes` (đệm `0xFF`) kết hợp phân biệt pha theo `MOSI[0]` (`0xA5` = Write, `0xFF` = Read).
- **Decision:** Chọn **Option 2**. Mọi `ACK/NACK` V1.1 giới hạn `LEN <= 9 bytes` (tổng `<= 16 bytes`).
- **Consequences:** Giảm nửa số lần gạt `CS`, loại bỏ race condition Retry vs `SLAVE_RDY`. Trade-off: truyền dư 4–9 byte `0xFF` (~128–288 µs ở 250 kHz, không đáng kể).

### ADR-002: STM32F103 Hardware NSS (`SSM=0`) + `EXTI4` Rising Edge + `TXEIE` Preload & `SPE` Flush
- **Context:** Ở SPI Mode 0, Slave phải chốt bit MSB của byte đầu (`0xA5`) ra `MISO` ngay tại cạnh xuống `CS`, và phải nạp kịp byte thứ 2 trước khi byte 0 dịch xong (nếu chỉ nạp trong `RXNE` dễ bị TX underrun ở tốc độ cao).
- **Options Considered:** (1) Software NSS (`SSM=1`) + chỉ dùng `RXNEIE`. (2) Hardware NSS (`SSM=0`, `PA4`) + `EXTI4` cạnh lên + nạp sẵn `0xA5` vào `DR` kèm bật `TXEIE` lúc chuẩn bị pha Read; tắt `TXEIE` ngay khi phát hiện `MOSI[0] == 0xA5` hoặc `CS` lên `HIGH` + xả shift register (`SPE=0/1`).
- **Decision:** Chọn **Option 2**.
- **Consequences:** 0 µs latency chốt bit MSB đầu tiên, triệt tiêu TX underrun ở byte 1 và rác shift register giữa các phiên. Đòi hỏi `CS` setup `>= 50 µs` trên ESP32.

### ADR-003: ESP32 SPSC `ring_buffer` + Static DMA Staging (`spi_device_queue_trans` + `spi_device_get_trans_result`)
- **Context:** `REQ-FUNC-007/008` yêu cầu cả 2 MCU dùng Interrupt + Circular Buffer, còn ESP-IDF `spi_master` cần buffer tuyến tính căn biên 4-byte (`DMA_ATTR`) và yêu cầu thu hồi descriptor sau mỗi lần queue để tránh cạn hàng đợi nội bộ của driver.
- **Options Considered:** (1) Dùng `spi_device_polling_transmit` (vi phạm yêu cầu interrupt). (2) Dùng `ring_buffer` SPSC kết hợp `static DMA_ATTR uint8_t dma_tx_buf[40], dma_rx_buf[16]`, `spi_device_queue_trans()` + `post_cb` notify task + `spi_device_get_trans_result()` thu hồi kết quả rồi đẩy vào `rx_rb`.
- **Decision:** Chọn **Option 2**.
- **Consequences:** An toàn 100% với FreeRTOS/ESP-IDF, không rò rỉ transaction slot trong driver SPI, chỉ tốn thêm `56 B` RAM tĩnh.

### ADR-004: Software I2C Open-Drain trên `PB6/PB7` & Zero-Float 21-Point LUT cho OLED SSD1306
- **Context:** STM32F103 có nhiều errata kinh điển trên ngoại vi phần cứng `I2C1` (treo cờ `BUSY`/`SB`/`ADDR` khi bị ngắt ưu tiên cao xen ngang), đồng thời Cortex-M3 không có FPU (dùng `sinf`/`cosf`/`float` để vẽ kim đồng hồ kéo thư viện soft-float nặng Flash và chậm).
- **Options Considered:** (1) Hardware `I2C1` + `float sinf/cosf`. (2) Software I2C Open-Drain trên đúng chân `PB6 (SCL)` / `PB7 (SDA)` + bảng tra tọa độ tĩnh 21 điểm (`0%, 5%, ..., 100%`) + thuật toán đường thẳng Bresenham số nguyên.
- **Decision:** Chọn **Option 2**.
- **Consequences:** Không bao giờ treo bus I2C do errata F103; `SPI1_IRQn` (prio 0) preempt thoải mái giữa chừng mà không làm hỏng giao dịch I2C; `0` byte thư viện soft-float; vẫn giữ đúng chân `PB6/PB7` trên mạch đục lỗ nếu V2 muốn chuyển Hardware I2C. Trade-off: tốn `1,024 B` RAM tĩnh cho framebuffer (hoàn toàn dư trong `20 KB` SRAM) và ~50–80 ms CPU ở `main()` mỗi lần refresh (~10 FPS khi tốc độ đang đổi).

### ADR-005: Split Host Test Runners & 2-Week V1.1 Scope Reduction
- **Context:** Trong V1, `tests/CMakeLists.txt` gộp cả `mocks/` và `fake_spi_wire.cpp` vào 1 executable duy nhất gây trùng lặp symbol (duplicate definition) cho `hal_spi_master_*` và `hal_spi_slave_*` tại Link-time seam. Đồng thời thời lượng đồ án rút xuống **2 tuần**.
- **Options Considered:** (1) Giữ 1 binary test + dùng con trỏ hàm/vtable (phức tạp hơn) và giữ toàn bộ ADC/LED/E-Stop/IWDG. (2) Tách 2 binary test độc lập (`unit_test_runner` link `mocks/`; `integration_test_runner` link `fake_spi_wire.cpp` + các mock non-SPI); hoãn LED/ADC/E-Stop/STM32 IWDG sang V2 để tập trung hoàn hảo vào SPI Protocol + Motor Ramp + OLED Speedometer Kiểu A.
- **Decision:** Chọn **Option 2**.
- **Consequences:** Link-time seam sạch 100%, không cần đổi kiến trúc HAL; khối lượng code của Dev 2 giảm ~35% và bám sát tiến độ 2 tuần mà vẫn giữ nguyên tiêu chí 9–10đ của giảng viên.

---

## 10. Requirement Allocation

| REQ ID | ARCH Element(s) |
| :--- | :--- |
| `REQ-FUNC-001`, `002` | `ARCH-BSP-M1` (`ble_gatt_svc`: `MINI_VCU_BLE`) |
| `REQ-FUNC-003` | `ARCH-M1-01` (`ble_cmd_parser`) |
| `REQ-FUNC-004`, `005` | `ARCH-M1-01`, `ARCH-M1-02` (`master_session`), `ARCH-BSP-M1` (`ble_gatt_svc`, `esp32_console`) |
| `REQ-FUNC-006`, `007` | `ARCH-BSP-M1` (`esp32_spi_hal`), `ARCH-BSP-M2` (`bsp_spi_slave`) |
| `REQ-FUNC-008` | `ARCH-COM-02` (`ring_buffer`) |
| `REQ-FUNC-009`, `010` | `ARCH-COM-01` (`spi_proto`) |
| `REQ-FUNC-011`, `012` | `ARCH-M1-02` (`master_session`), `ARCH-M2-01` (`slave_handler`), `ARCH-BSP-M2` (`bsp_spi_slave`) |
| `REQ-FUNC-013` | `ARCH-M2-02` (`vcu_ctrl`), `ARCH-BSP-M2` (`bsp_motor_oled` — TIM1 + TB6612FNG) |
| `REQ-FUNC-014` | `ARCH-M2-02` (`vcu_ctrl`), `ARCH-BSP-M2` (`bsp_motor_oled` — Soft-I2C SSD1306 Kiểu A) |
| `REQ-NFR-001`, `002` | Toàn bộ Static Allocation Policy, Linker Map & `sdkconfig.defaults` |
| `REQ-NFR-003`, `004`, `006` | `ARCH-BSP-M2` (Interrupt Priority Table, `TXEIE`, `OVR`/`MODF` recovery), `ARCH-BSP-M1` (`ADR-001..003`) |
| `REQ-NFR-005` | `ARCH-M2-02`, `ARCH-BSP-M2` (`ADR-004` — Zero-Float LUT + Bresenham) |
| `REQ-NFR-007`, `008` | `ARCH-BSP-M2` (Safe Boot), `ARCH-BSP-M1` (`TWDT`), Hardware Power Isolation (`ADR-005`) |
| `REQ-NFR-009` | `ARCH-HAL-01` (7 `hal/` headers), `ARCH-TST-01` (`unit_test_runner` + `integration_test_runner`) |

---

## 11. Gate 2 Self-Review Checklist (`firmware-review-checklist.md`)

- [x] **PASS** — Layers defined; dependencies strictly one-way; no upward includes.
- [x] **PASS** — Hardware-independent code (`shared/`) has zero direct register or vendor-header access.
- [x] **PASS** — Folder structure separates target builds (`firmware/`) from host tests (`tests/` with split runners).
- [x] **PASS** — Execution models justified for both MCUs; task/context tables specify priority, stack, trigger/period, deadline, and IPC.
- [x] **PASS** — Interrupt Priority Tables exist for both MCUs; `SPI1_IRQn` (prio 0) preempts Soft-I2C OLED rendering cleanly.
- [x] **PASS** — RAM and Flash budgets specified with `>= 30%` headroom (STM32: 68.7% Flash / 81.1% RAM including 1 KB OLED FB; ESP32: 65% Flash / >220 KB free DRAM).
- [x] **PASS** — Zero dynamic allocation after init across all project code.
- [x] **PASS** — Memory/Flash maps cover vector table alignment (STM32) and bootloader/partitions/NVS/factory (ESP32).
- [x] **PASS** — Watchdog & safe-boot strategy explicitly documented (`TWDT` on ESP32; STM32 `IWDG` deferred to V2 in `ADR-005` with safe boot `< 50 ms`).
- [x] **PASS** — Safe states defined for BLE disconnect, MISO/SLAVE_RDY loss, SPI faults, buffer full, OLED I2C NACK, and power loss/reset.
- [x] **PASS** — All 5 significant trade-offs documented as ADRs (`ADR-001`..`ADR-005`).
- [x] **PASS** — No priority inversion or unbounded blocking in critical paths.
