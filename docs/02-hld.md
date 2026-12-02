# High-Level Design (HLD) — Smart BLE-to-SPI Actuator Test Bench

Version: 1.0 | Status: Ready for Gate 2 Review | Date: 2026-12-02

---

## 1. Scope and Inputs
- **Requirement Spec:** `SPEC.md` (V1)
- **Gate 1 Audit:** `docs/01-requirements-audit.md` (Approved — 7/7 PASS)
- **Requirement IDs covered:** `REQ-FUNC-001`..`REQ-FUNC-018`, `REQ-NFR-001`..`REQ-NFR-010`
- **Role Ownership Rule:** Phân tách rạch ròi 3 vai trò: **Dev 1** (MCU1 ESP32 + `spi_proto`), **Dev 2** (MCU2 STM32 Bare-metal + `ring_buffer` + `vcu_ctrl`), **QA** (100% kiểm thử CppUTest/CppUMock + HIL, không viết code production).

---

## 2. Assumptions and Constraints

| ID | Item | Value | Status |
| :--- | :--- | :--- | :--- |
| `C-01` | MCU1 / MCU2 | ESP32-WROOM-32 (`240 MHz`, `520 KB SRAM`, `4 MB Flash`) / STM32F103C8T6 (`72 MHz`, `20 KB SRAM`, `64 KB Flash`) | Confirmed |
| `C-02` | Clock | ESP32: 40 MHz XTAL -> 240 MHz; STM32F103: HSE 8 MHz -> PLL x9 = 72 MHz (`APB2=72 MHz`, `APB1=36 MHz`, `ADCCLK=12 MHz`) | Confirmed |
| `C-03` | Execution Model | MCU1: FreeRTOS (ESP-IDF v5.x + NimBLE); MCU2: 100% Bare-metal Superloop + Interrupts (CMSIS/Register only) | Confirmed |
| `C-04` | Wired Bus | On-board SPI Mode 0 (`CPOL=0, CPHA=0`), 8-bit, MSB First, `250 kHz` mặc định (`100 kHz–1 MHz`), `CS` setup `>= 50 µs`, `SLAVE_RDY` EXTI Active-High | Confirmed |
| `C-05` | Power & ADC | Logic `3.3V` chung `GND`; nguồn tải `VMOT` tách riêng `6V–12V` + tụ `470µF // 100nF`; cầu phân áp `10kΩ / 3.3kΩ` vào `PA0` (`VMOT_UNDERVOLT_MV = 4500 mV`) | Confirmed |
| `C-06` | Watchdog | STM32: `IWDG` (`1000 ms`, LSI 40 kHz); ESP32: `TWDT` (`5000 ms`); `bit 3 = FAULT_WDT_RESET` trong `fault_flags` | Confirmed |
| `C-07` | Toolchain & Test | ESP-IDF v5.x, `arm-none-eabi-gcc` + CMake + OpenOCD/ST-Link V2; Host Test: CMake + GCC/G++ + Ninja + CppUTest/CppUMock (WSL2 / MSYS2 / Linux) | Confirmed |

---

## 3. Layered Architecture

Hai MCU dùng chung tầng lõi độc lập phần cứng (`shared/`) và chỉ giao tiếp với phần cứng qua hợp đồng `.h` trừu tượng (`hal_if.h`), cho phép toàn bộ tầng Application & Services biên dịch và chạy Unit/Integration Test trực tiếp trên Host PC bằng CppUTest + CppUMock.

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

  HAL_IF["HAL Abstract Interfaces (.h — Link-Time Seam)<br/>hal/common/hal_time.h<br/>hal/mcu1/: spi_master, console, ble_notify<br/>hal/mcu2/: spi_slave, led, motor, adc, safety<br/>(ARCH-HAL-01)"]

  MASTER_SESS --> HAL_IF
  SLAVE_HND --> HAL_IF
  VCU_CTRL --> HAL_IF

  subgraph TARGET_BSP["Target BSP & Peripheral Drivers (Hardware-Dependent)"]
    direction LR
    ESP_BSP["MCU1 ESP32 BSP (Dev 1)<br/>NimBLE GATT + Fail-Safe<br/>VSPI queue_trans + GPIO27 EXTI<br/>USB-UART0 Console + TWDT<br/>(ARCH-BSP-M1)"]
    STM_BSP["MCU2 STM32F103 Bare-metal BSP (Dev 2)<br/>RCC 72MHz + SysTick 1ms + IWDG<br/>SPI1 Slave ISR SSM=0 + EXTI4 CS + PB0 RDY<br/>TIM1_CH1 PWM + TB6612 + LEDs + ADC1_IN0<br/>(ARCH-BSP-M2)"]
  end

  MOCK_HAL["CppUMock HAL Stubs (QA)<br/>tests/mocks/<br/>(ARCH-TST-01)"]

  HAL_IF -.->|"Target Build (MCU1)"| ESP_BSP
  HAL_IF -.->|"Target Build (MCU2)"| STM_BSP
  HAL_IF -.->|"Host Test Build (PC)"| MOCK_HAL
```

### Quy tắc phụ thuộc một chiều (One-Way Dependency Rules)
1. **Không include ngược lên trên:** `BSP/Drivers` tuyệt đối không được include trực tiếp bởi `shared/`. Mọi lời gọi xuống phần cứng đi qua các header C trong `hal/common/`, `hal/mcu1/`, `hal/mcu2/` (Link-time seam).
2. **Sạch vendor header ở `shared/`:** `shared/` chỉ được `#include` thư viện chuẩn C99 (`<stdint.h>`, `<stdbool.h>`, `<stddef.h>`, `<string.h>`). Cấm include `esp_*.h`, `freertos/*.h`, `stm32f10x.h` trong `shared/`.
3. **Host-first compilation:** Toàn bộ `shared/src/*.c` phải biên dịch sạch bằng Host GCC với `-std=c99 -Wall -Wextra -Werror` không cần cross-compiler.

---

## 4. Repository and Folder Structure

Cấu trúc thư mục tách biệt tuyệt đối vùng sở hữu của **Dev 1**, **Dev 2**, và **QA** để tránh merge conflict khi code song song:

```text
test_idea/
├── SPEC.md                                 # Frozen Spec V1
├── docs/                                   # Architecture & V-Model Artifacts
│   ├── 01-requirements-audit.md
│   ├── 02-hld.md
│   ├── 03-lld.md                           # (Gate 3) API contracts & FSM tables
│   ├── 04-dev-plan.md                      # (Gate 4) Work packages & milestones
│   └── 05-test-plan.md                     # (Gate 5) Test cases & traceability
├── shared/                                 # Hardware-independent C99 core
│   ├── include/                            # Frozen logic contracts (Gate 3)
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
├── hal/                                    # Abstract HAL Interface layer (zero vendor code, Link-time seam)
│   ├── CMakeLists.txt
│   ├── common/
│   │   └── hal_time.h                      # [Owner: Dev 1 / Shared]
│   ├── mcu1/                               # [Owner: Dev 1]
│   │   ├── hal_spi_master.h
│   │   ├── hal_console.h
│   │   └── hal_ble_notify.h
│   └── mcu2/                               # [Owner: Dev 2]
│       ├── hal_spi_slave.h
│       ├── hal_led.h
│       ├── hal_motor.h
│       ├── hal_adc.h
│       └── hal_safety.h
├── firmware/
│   ├── mcu1_esp32/                         # [Owner: Dev 1] ESP-IDF v5.x project
│   │   ├── CMakeLists.txt
│   │   ├── sdkconfig.defaults              # NimBLE enabled, TWDT 5s, Flash/RAM config
│   │   └── main/
│   │       ├── CMakeLists.txt
│   │       ├── app_main.c                  # Init, FreeRTOS task creation, TWDT
│   │       ├── ble_gatt_svc.c/.h           # NimBLE Advertiser FW_ACT_BENCH + GATT + Fail-Safe
│   │       ├── esp32_spi_hal.c/.h          # hal_master_if impl (VSPI queue_trans + GPIO27 EXTI)
│   │       └── esp32_console.c/.h          # Structured USB-UART0 logger
│   └── mcu2_stm32/                         # [Owner: Dev 2] STM32F103C8T6 Bare-metal
│       ├── CMakeLists.txt
│       ├── cmake/arm-none-eabi.cmake
│       ├── third_party/cmsis/              # CMSIS core_cm3.h + stm32f103xb.h (headers only)
│       ├── linker/stm32f103c8t6.ld         # 64KB Flash / 20KB SRAM
│       ├── startup/startup_stm32f103xb.s   # Vector table (512B aligned) + Reset_Handler
│       └── src/
│           ├── main.c                      # Bare-metal init + superloop + IWDG kick
│           ├── bsp_rcc_systick.c/.h        # HSE 8MHz -> 72MHz, SysTick 1ms, RCC->CSR reset cause
│           ├── bsp_spi_slave.c/.h          # SPI1 Slave ISR (SSM=0) + EXTI4 CS + PB0 SLAVE_RDY
│           ├── bsp_actuator_adc.c/.h       # TIM1_CH1 PWM, TB6612 GPIO, 3 LEDs, ADC1_IN0 PA0
│           └── bsp_iwdg.c/.h               # Independent Watchdog (1000 ms)
├── tests/                                  # [Owner: QA] Host PC Test Suite (CppUTest + CppUMock)
│   ├── CMakeLists.txt                      # Out-of-tree host build (WSL2 / MSYS2 / Linux)
│   ├── test_main.cpp
│   ├── mocks/                              # CppUMock link-time implementations of hal/**/*.h
│   │   ├── mock_hal_time.cpp
│   │   ├── mock_hal_spi_master.cpp
│   │   ├── mock_hal_console.cpp
│   │   ├── mock_hal_ble_notify.cpp
│   │   ├── mock_hal_spi_slave.cpp
│   │   ├── mock_hal_led.cpp
│   │   ├── mock_hal_motor.cpp
│   │   ├── mock_hal_adc.cpp
│   │   └── mock_hal_safety.cpp
│   ├── unit/
│   │   ├── test_ring_buffer.cpp
│   │   ├── test_spi_proto.cpp
│   │   ├── test_ble_cmd_parser.cpp
│   │   ├── test_vcu_ctrl.cpp
│   │   ├── test_master_session.cpp
│   │   └── test_slave_handler.cpp
│   └── integration/
│       ├── fake_spi_wire.cpp/.h            # Virtual 5-wire SPI bus + fault injector
│       └── test_master_slave_loopback.cpp
└── build/                                  # Out-of-tree build outputs (gitignored)
    ├── tests/
    └── stm32/
```

---

## 5. Execution Model

### 5.1. MCU1 — ESP32-WROOM-32 (FreeRTOS — Event-Driven)
**Rationale:** NimBLE BLE stack và `spi_master` trên ESP-IDF v5.x chạy sẵn trên FreeRTOS. Tách riêng 1 task ứng dụng duy nhất (`app_master_task`) giúp tránh mutex phức tạp giữa các tầng giao thức (`master_session` sở hữu độc quyền SPI bus và command queue, triệt tiêu nguy cơ priority inversion).

| Task / Context | Priority (ESP-IDF) | Stack (bytes) | Trigger / Period | Deadline | IPC / Synchronization |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `nimble_host_task` (SDK) | `5` (default) | `4096` | BLE HCI events | BLE conn interval (`15–50 ms`) | Ghi vào Static BLE Cmd Queue (`xQueueSend`, non-blocking, depth 4) + Notify `app_master_task` |
| `app_master_task` (App) | `6` | `4096` | Event-driven (`ulTaskNotifyTake` timeout `20 ms` để xử lý timeout FSM & kick TWDT) | End-to-End `<= 500 ms` | Nhận event bitmask: `EVT_BLE_CMD`, `EVT_BLE_DISCONN`, `EVT_SPI_TX_DONE`, `EVT_SLAVE_RDY` |
| `IDLE0 / IDLE1` (SDK) | `0` | `1536` | Idle | — | Feed idle watchdog (nếu bật) |

*Chống Priority Inversion:* Không dùng mutex chia sẻ giữa ISR và Task. `ble_gatt_svc` chỉ đẩy bản sao `ble_raw_cmd_t` (34 bytes) vào `StaticQueue_t` (`xQueueCreateStatic`, depth `4`) rồi báo `xTaskNotify`; chỉ có `app_master_task` gọi `master_session_step()` và đọc/ghi SPI.

### 5.2. MCU2 — STM32F103C8T6 (Bare-metal Superloop + Interrupts)
**Rationale:** RAM hạn chế (`20 KB`) và yêu cầu **100% Bare-metal** (không RTOS/HAL). Superloop kết hợp 3 nguồn ngắt gọn nhẹ cho hành vi hoàn toàn tất định (deterministic), không overhead context-switch và dễ chứng minh thời gian đáp ứng `SPI1_IRQn <= 15 µs`.

| Execution Context | Trigger / Period | Max Budget | Data Handoff / Shared Owner |
| :--- | :--- | :--- | :--- |
| `SPI1_IRQn` | Byte RXNE / TXE / ERR trên bus SPI (`250 kHz` = `32 µs/byte`) | `<= 10 µs` | SPSC `rx_ring_buffer` (ISR=Producer) & `tx_ring_buffer` (ISR=Consumer); đặt cờ `volatile g_spi_phase` từ `MOSI[0]` |
| `EXTI4_IRQn` (`PA4` CS) | Cạnh lên `CS` (kết thúc phiên SPI) | `<= 5 µs` | Hạ `PB0 (SLAVE_RDY = LOW)`, đặt cờ `volatile g_cs_rising_evt = true` |
| `SysTick_IRQn` | Chu kỳ `1 ms` | `<= 3 µs` | Tăng `volatile uint32_t g_tick_ms` (atomic 32-bit trên Cortex-M3) |
| **Main Superloop (`while(1)`)** | Liên tục (~50–200 µs/vòng) | Non-blocking | 1) Xử lý `g_cs_rising_evt` (reset parser + flush SPI shift register khi `CS==HIGH`); 2) Rút byte `rx_rb` -> `slave_handler_process()`; 3) Khi `g_tick_ms` thay đổi: gọi `vcu_ctrl_tick(now_ms)` (LED 333 ms, Ramp 50 ms, Active Brake 500/1500 ms); 4) Mỗi `50 ms`: kích/đọc `ADC1_IN0` (`vmot_mv`); 5) Kick `IWDG` nếu `g_tick_ms` đang tiến triển. |

---

## 6. Interrupt Priority Table

### 6.1. MCU2 — STM32F103C8T6 (NVIC Priority Group 4: 4-bit Preemption, `0` = Highest)

| IRQ | Priority | Handler Work (Max) | Hand-off Mechanism | Max Latency |
| :--- | :--- | :--- | :--- | :--- |
| `SPI1_IRQn` | `0` (Highest) | Kiểm tra `OVR`/`MODF`; đọc `SPI1->DR`, phát hiện `MOSI[0]` nếu byte đầu phiên, push vào `rx_rb`; nếu Read Phase thì pop `tx_rb` (hoặc `0xFF`) ghi `SPI1->DR`. | Lock-free SPSC `ring_buffer` + `volatile` flags | `<= 10 µs` |
| `EXTI4_IRQn` (`PA4` CS Rising) | `1` | Xóa `EXTI->PR`; kéo `PB0 (SLAVE_RDY) = LOW`; đặt `g_cs_rising_evt = true`. | `volatile bool` flag | `<= 5 µs` |
| `SysTick_IRQn` | `2` | `g_tick_ms++` (1 lệnh tăng 32-bit). | `volatile uint32_t` (single-cycle LDR/STR trên Cortex-M3) | `<= 3 µs` |

### 6.2. MCU1 — ESP32-WROOM-32 (ESP-IDF Interrupt Allocation)

| IRQ / Callback | Priority / Type | Handler Work (Max) | Hand-off Mechanism (RTOS-Safe) | Max Latency |
| :--- | :--- | :--- | :--- | :--- |
| `GPIO27` EXTI (`SLAVE_RDY` Rising) | Level 1 (`ESP_INTR_FLAG_IRAM`) | Gọi `xTaskNotifyFromISR(app_master_task, EVT_SLAVE_RDY, eSetBits, &hpw)`. | FreeRTOS Task Notification (`FromISR`) | `<= 5 µs` |
| `VSPI` (`SPI3`) `post_cb` | Level 1 (ESP-IDF SPI ISR) | Đẩy byte đã đọc từ `dma_rx_buf` vào `rx_rb` (nếu pha Read); gọi `xTaskNotifyFromISR(app_master_task, EVT_SPI_DONE, ...)`. | SPSC `ring_buffer` + FreeRTOS Task Notification | `<= 15 µs` |

---

## 7. Memory Map and Resource Budget

### 7.1. MCU2 — STM32F103C8T6 (`64 KB Flash` / `20 KB SRAM`)

**Flash Map (`0x08000000` – `0x0800FFFF`):**
| Region | Start | Size | Content |
| :--- | :--- | :--- | :--- |
| Vector Table | `0x08000000` | `0x00000130` (304 B, căn biên 512 B) | Initial MSP + Reset/Fault/Peripheral IRQ vectors |
| Application `.text` + `.rodata` | `0x08000130` | `~14 KB` (ước lượng tối đa `18 KB`) | `stm32_bsp`, `ring_buffer`, `spi_proto`, `slave_handler`, `vcu_ctrl` |
| Reserved / Free Flash Headroom | `~0x08004800` | `~46 KB` (**72% headroom** ≥ 30%) | Dự phòng mở rộng V2 / Calibration NVM page cuối (`0x0800FC00`, 1 KB) |

*(Không dùng Bootloader hoặc OTA trên STM32 trong V1 — nạp trực tiếp qua SWD ST-Link V2.)*

**RAM Budget (`0x20000000` – `0x20004FFF`, tổng `20,480 bytes`):**
| Item | Bytes | Notes |
| :--- | :--- | :--- |
| `rx_ring_buffer` + `tx_ring_buffer` | `288` | 2 x 128 B data + control structs |
| `spi_proto` parser + TX/RX working frames | `192` | `spi_frame_t` + encoded buffers (`<= 40 B` mỗi buffer) |
| `slave_handler` (idempotency cache + state) | `128` | Cache response gần nhất (`40 B`) + `has_last_seq` + `last_seq` |
| `vcu_ctrl` (LED, Motor, Brake, ADC filter 8 mẫu) | `128` | State struct + 8 x `uint16_t` moving average window |
| `stm32_bsp` flags & driver state | `128` | `volatile` ISR flags, tick, reset cause |
| Main Stack (MSP, ở đỉnh RAM `0x20005000`) | `2,048` | Dư dả cho độ sâu call tree ~6 tầng + lồng tối đa 3 mức ngắt |
| **Tổng RAM ước tính** | **`2,912 B (~2.9 KB)`** | **Còn dư `17.5 KB` (85.7% headroom — vượt xa mục tiêu `>= 30%`)** |

- **Dynamic allocation after init:** **Cấm tuyệt đối (`0 bytes` heap, không định nghĩa `_sbrk` / không link `malloc`).**

### 7.2. MCU1 — ESP32-WROOM-32 (`4 MB Flash` / `520 KB SRAM`)

**Flash Partition Map (`4 MB`):**
| Region | Start | Size | Content |
| :--- | :--- | :--- | :--- |
| Second-stage Bootloader | `0x00001000` | `28 KB` | ESP-IDF standard bootloader |
| Partition Table | `0x00008000` | `4 KB` | Partition descriptors |
| `nvs` | `0x00009000` | `24 KB` | NimBLE / PHY calibration storage |
| `phy_init` | `0x0000F000` | `4 KB` | RF PHY init data |
| `factory` (App) | `0x00010000` | `1,536 KB` | MCU1 Firmware (ước lượng thực tế `~550 KB` → **64% headroom**) |
| Reserved (Future OTA V2) | `0x00190000` | `2,496 KB` | Dự phòng `ota_0`/`ota_1` cho V2 |

**RAM Budget (App Layer trên nền ESP-IDF + NimBLE):**
| Item | Bytes | Notes |
| :--- | :--- | :--- |
| ESP-IDF FreeRTOS + NimBLE Stack (SDK) | `~90 KB` | Quản lý bởi ESP-IDF (`sdkconfig.defaults` tắt Classic BT để tiết kiệm ~50 KB) |
| `app_master_task` stack (`StaticTask_t`) | `4,096` | Đủ cho `snprintf` Console log và `master_session` |
| Static BLE Cmd Queue (4 x 36 B) | `256` | `xQueueCreateStatic` |
| `tx_ring_buffer` + `rx_ring_buffer` + DMA staging (`40B` + `16B`, 4-byte aligned) | `384` | `DMA_ATTR` static buffers |
| `master_session` + `ble_cmd_parser` + Console line buffer (`160 B`) | `512` | Hoàn toàn cấp phát tĩnh |
| **Free DRAM sau khi khởi tạo BLE** | **`> 220 KB`** | **Vượt xa yêu cầu `>= 80 KB` (`REQ-NFR-002`)** |

- **Dynamic allocation after init:** **Cấm hoàn toàn trong toàn bộ code `shared/` và `firmware/mcu1_esp32/main/`** (xem `ADR-005` về ngoại lệ cấp phát nội bộ của NimBLE SDK lúc khởi tạo).

---

## 8. Error Handling and Watchdog Strategy

- **Error Model:** Mọi hàm lõi trả về mã lỗi tường minh (`enum` rõ ràng, không dùng `int` magic number); mọi lỗi giao thức được phản ánh qua `NACK(error_code)` và in `[ERROR]` kèm `tick_ms`, `SEQ`, `REASON` ra PC Console.
- **Watchdog Design:**
  - **MCU2 (STM32 `IWDG`):** Timeout `1000 ms` (`LSI ~40 kHz`, prescaler `/64`, reload `625`). **Kicker:** cuối vòng `while(1)` trong `main.c`. **Liveness condition:** chỉ kick khi `g_tick_ms` đã tăng ít nhất 1 ms kể từ lần kick trước (chứng minh `SysTick_IRQn` vẫn sống và superloop không bị treo ở bất kỳ vòng lặp nào).
  - **MCU1 (ESP32 `TWDT`):** Timeout `5000 ms` (`esp_task_wdt_add(app_master_task)`). **Kicker:** `app_master_task` gọi `esp_task_wdt_reset()` mỗi chu kỳ `ulTaskNotifyTake(timeout=20ms)` khi FSM không kẹt.
- **Reset-Cause Handling (MCU2):**
  - Ngay đầu `bsp_rcc_systick_init()`: đặt ngay trạng thái an toàn phần cứng (`TIM1` tắt `MOE=0`, `AIN1=0, AIN2=0, STBY=0`, 3 LED `OFF`, `PB0 SLAVE_RDY = LOW`) trong `< 5 ms`.
  - Đọc thanh ghi `RCC->CSR`: nếu bit `IWDGRSTF` (hoặc `WWDGRSTF`) được set → bật cờ `FAULT_WDT_RESET` (`bit 3`) trong `vcu_ctrl` để báo về MCU1 ở lần `STAT` kế tiếp; sau đó ghi `RCC_CSR_RMVF` để xóa cờ reset.

| Failure Mode | Detection | Timeout | Safe State | Recovery |
| :--- | :--- | :--- | :--- | :--- |
| **BLE Signal Loss (Disconnect)** | NimBLE `BLE_GAP_EVENT_DISCONNECT` | Immediate (`< 500 ms` BLE supervision timeout) | Nếu motor đang chạy (`speed > 0` hoặc chưa chắc chắn dừng), MCU1 tự phát `CMD_ESTOP` → Motor Active Brake `500 ms` rồi Coast + Hazard + LED Đỏ | MCU1 tự quảng bá lại trong `<= 1000 ms`; người dùng kết nối lại và gửi `RESET` |
| **SPI MISO / `SLAVE_RDY` Wire Loss** | MCU1 timeout chờ `SLAVE_RDY` hoặc byte đầu Read `!= 0xA5` | `300 ms` / lần thử (tổng 3 lần = `~900 ms`) | MCU1 hủy giao dịch, in `[ERROR] TIMEOUT`, không treo BLE hay Console | Cắm lại dây → giao dịch tiếp theo tự chạy bình thường không cần reset |
| **SPI Hardware Fault (`OVR` / `MODF`)** | Cờ `SPI1->SR` (`OVR` / `MODF`) trong `SPI1_IRQn` | Immediate | Xóa `OVR` (đọc `DR` rồi `SR`), bật `FAULT_SPI_OVR` (`bit 1`), bỏ khung lỗi | Chờ cạnh lên `CS` xả shift register (`SPE=0/1`), khung Retry kế tiếp thành công |
| **Ring Buffer / BLE Queue Full** | `rb_push() == false` / `xQueueSend() == errQUEUE_FULL` | Immediate | Drop byte/lệnh mới (không ghi đè), tăng `overflow_count` / in `[WARN] BUSY` | Tự giải phóng khi luồng tiêu thụ rút dữ liệu |
| **Power Loss / `VMOT` Undervoltage** | `ADC1_IN0` đo `vmot_mv < 4500 mV` liên tiếp `3` chu kỳ (`150 ms`) | `150 ms` | Bật bit `FAULT_UNDERVOLTAGE` (`bit 0`) báo qua `STAT` (không khóa cứng để kỹ thuật viên vẫn test/đọc được trạng thái) | Tự xóa cờ `FAULT_UNDERVOLTAGE` khi `vmot_mv >= 4700 mV` (hysteresis `200 mV` chống nhấp nháy) |
| **MCU2 Watchdog / Brownout Reset** | `IWDG` timeout `1000 ms` / POR-PDR | `1000 ms` | Boot lập tức về `PWM=0%`, `Coast`, `LEDs=OFF`, `SLAVE_RDY=LOW`; set `FAULT_WDT_RESET` (`bit 3`) | MCU1 gửi lệnh kế tiếp hoạt động lại sạch sẽ và thấy cờ `FAULT_WDT_RESET` trên Console |

---

## 9. Architecture Decision Records (ADRs)

### ADR-001: Fixed 16-Byte SPI Read Phase & `MOSI[0]` Phase Detection
- **Context:** Khung phản hồi `ACK/NACK` có chiều dài biến thiên (`7–14 bytes` trong V1), nhưng `spi_master` của ESP-IDF yêu cầu biết trước số byte của transaction. Ngoài ra, nếu MCU1 hết timeout `300 ms` và gửi lại `REQ` (Retry) đúng lúc MCU2 vừa kéo `SLAVE_RDY = HIGH`, hai bên có thể hiểu lệch nhau giữa Write Phase và Read Phase.
- **Options Considered:**
  1. Đọc 2 lần ở pha Read (đọc 5 byte Header → parse `LEN` → đọc tiếp `LEN + 2` byte).
  2. Luôn clock cố định `FIXED_READ_LEN = 16 bytes` (đệm `0xFF`) + phân biệt Write/Read bằng byte đầu `MOSI[0]`.
- **Decision:** Chọn **Option 2**. Mọi gói `ACK/NACK` của V1 bị giới hạn `LEN <= 9 bytes` (tổng `<= 16 bytes`). Trên STM32, tại byte đầu của mỗi phiên `CS == LOW`: `MOSI[0] == 0xA5` luôn là **Write Phase** (kể cả khi `SLAVE_RDY == HIGH`), còn `MOSI[0] == 0xFF` là **Read Phase**.
- **Consequences:** Giảm một nửa số giao dịch SPI (nhanh hơn, ít chuyển đổi `CS`), loại bỏ hoàn toàn race condition Retry vs `SLAVE_RDY`. Nhược điểm nhỏ: truyền dư 2–9 byte `0xFF` ở pha Read (~64–288 µs ở 250 kHz, hoàn toàn không đáng kể) và nếu V2 có gói `ACK` > 9 bytes payload thì phải tăng `FIXED_READ_LEN`.

### ADR-002: STM32F103 Hardware NSS (`SSM=0`) + `EXTI4` Rising Edge + `SPE` Shift-Register Flush
- **Context:** Ở SPI Mode 0 (`CPOL=0, CPHA=0`), Slave phải đẩy bit MSB của `0xA5` ra chân `MISO` ngay tại cạnh xuống `CS` (trước cạnh xung `SCK` đầu tiên). Nếu dùng Software NSS (`SSM=1`) và xử lý cạnh xuống `CS` bằng phần mềm, độ trễ ngắt dễ làm trượt bit đầu; ngoài ra thanh ghi dịch SPI1 có thể còn giữ byte rác từ phiên trước.
- **Options Considered:**
  1. Software NSS (`SSM=1`) kết hợp `EXTI4` cả 2 cạnh lên/xuống.
  2. Hardware NSS (`SSM=0` trên `PA4`) kết hợp `EXTI4` cạnh lên để đánh dấu kết thúc phiên và xả shift register lúc `CS == HIGH`.
- **Decision:** Chọn **Option 2**. Khi `CS` chuyển lên `HIGH`, `EXTI4` hạ `SLAVE_RDY = LOW` và báo cờ về superloop; superloop khi thấy `CS == HIGH` sẽ tắt/bật `SPI1->CR1.SPE` (xả sạch shift register), nạp byte đầu `0xA5` vào `SPI1->DR` khi có response, rồi mới kéo `SLAVE_RDY = HIGH`.
- **Consequences:** Phần cứng chốt bit MSB tức thời (0 µs latency), loại bỏ hoàn toàn lỗi trượt 1 bit kinh điển trên STM32F103 SPI Slave. Đòi hỏi MCU1 tuân thủ trễ `CS >= 50 µs` và không kéo `CS` xuống trước khi `SLAVE_RDY` lên (ngoại trừ pha Write).

### ADR-003: ESP32 `ring_buffer` SPSC + Static DMA Staging Buffers cho `spi_device_queue_trans()`
- **Context:** `REQ-FUNC-007/008` yêu cầu cả 2 MCU dùng Interrupt + Circular Buffer, nhưng ESP-IDF `spi_master` yêu cầu buffer truyền/nhận tuyến tính (DMA-capable, không đọc trực tiếp wrap-around).
- **Options Considered:**
  1. Dùng `spi_device_polling_transmit()` trực tiếp với mảng cục bộ (vi phạm yêu cầu interrupt).
  2. Tự viết bare-metal SPI3 register ISR trên ESP32 (rủi ro xung đột với FreeRTOS/ESP-IDF).
  3. Dùng `ring_buffer` ở tầng giữa `master_session` và `esp32_spi_hal`, kết hợp mảng tĩnh `DMA_ATTR` (`dma_tx_buf[40]`, `dma_rx_buf[16]`) truyền qua `spi_device_queue_trans()` (non-blocking interrupt) và đẩy kết quả vào `rx_ring_buffer` trong `post_cb`.
- **Decision:** Chọn **Option 3**.
- **Consequences:** An toàn 100% với FreeRTOS/ESP-IDF, đúng chuẩn interrupt-driven + circular buffer (không polling), tiêu tốn thêm đúng `56 bytes` RAM tĩnh.

### ADR-004: Strict 3-Role Ownership trên nền Frozen `.h` Contracts
- **Context:** Nhóm 3 sinh viên muốn phân công rạch ròi: Dev 1 chuyên MCU1 (ESP32), Dev 2 chuyên MCU2 (STM32 Bare-metal), QA chuyên 100% kiểm thử (CppUTest/CppUMock + HIL), không lẫn lộn code production.
- **Options Considered:**
  1. Mọi người cùng sửa chung các file trong `shared/`.
  2. Mỗi file trong `shared/` và `firmware/` chỉ có **đúng 1 Owner duy nhất**; QA chỉ sở hữu `tests/` và chạy test dựa trên các file `.h` đóng băng sau Gate 3.
- **Decision:** Chọn **Option 2**: Dev 1 sở hữu `spi_proto`, `ble_cmd_parser`, `master_session`, `firmware/mcu1_esp32/`; Dev 2 sở hữu `ring_buffer`, `slave_handler`, `vcu_ctrl`, `firmware/mcu2_stm32/`; QA sở hữu toàn bộ `tests/` (mocks, unit, integration, HIL scripts).
- **Consequences:** Triệt tiêu 100% git merge conflict; 3 thành viên code song song ngay sau Gate 3. Rủi ro cần quản lý ở Gate 4: Dev 2 có khối lượng lớn nhất (bare-metal + `vcu_ctrl`) nên phải làm `ring_buffer` và `vcu_ctrl` (test ngay được với QA trên PC) song song với mốc bring-up phần cứng STM32.

### ADR-005: Watchdog (`IWDG` + `TWDT`) & Static-Only Memory Policy
- **Context:** Động cơ DC khi Active Brake có thể gây xung nhiễu điện từ/sụt áp dẫn đến treo MCU; đồng thời hệ thống nhúng phải có bộ nhớ tất định không phân mảnh heap.
- **Options Considered:**
  1. Không dùng Watchdog để dễ debug bằng ST-Link.
  2. Bật STM32 `IWDG (1000 ms)` (kèm cấu hình `DBGMCU->CR |= DBG_IWDG_STOP` để tự dừng khi halt bằng ST-Link!) và ESP32 `TWDT (5000 ms)`, kết hợp báo cờ `FAULT_WDT_RESET` (`bit 3`) trong `fault_flags`. Cấm hoàn toàn `malloc`/`free` ở tầng ứng dụng/shared (chỉ chấp nhận cấp phát khởi tạo nội bộ của NimBLE SDK trên ESP32 lúc boot).
- **Decision:** Chọn **Option 2**.
- **Consequences:** Bảo vệ an toàn phần cứng thực sự khi nhiễu motor xảy ra mà vẫn debug bình thường qua ST-Link nhờ `DBG_IWDG_STOP`.

---

## 10. Requirement Allocation

| REQ ID | ARCH Element(s) |
| :--- | :--- |
| `REQ-FUNC-001`, `002`, `005` | `ARCH-BSP-M1` (`ble_gatt_svc`), `ARCH-M1-02` (`master_session`) |
| `REQ-FUNC-003`, `004` | `ARCH-M1-01` (`ble_cmd_parser`), `ARCH-M1-02` (`master_session`), `ARCH-BSP-M1` |
| `REQ-FUNC-006`, `007` | `ARCH-BSP-M1` (`esp32_spi_hal`), `ARCH-BSP-M2` (`bsp_spi_slave`) |
| `REQ-FUNC-008` | `ARCH-COM-02` (`ring_buffer`) |
| `REQ-FUNC-009`, `010` | `ARCH-COM-01` (`spi_proto`) |
| `REQ-FUNC-011`, `012` | `ARCH-M1-02` (`master_session`), `ARCH-M2-01` (`slave_handler`), `ARCH-BSP-M2` (`bsp_spi_slave`) |
| `REQ-FUNC-013`, `014`, `015`, `016` | `ARCH-M2-02` (`vcu_ctrl`), `ARCH-BSP-M2` (`bsp_actuator_adc`) |
| `REQ-FUNC-017` | `ARCH-M2-02` (`vcu_ctrl`), `ARCH-BSP-M2` (`bsp_actuator_adc`) |
| `REQ-FUNC-018` | `ARCH-M1-02` (`master_session`), `ARCH-BSP-M1` (`esp32_console`) |
| `REQ-NFR-001`, `002` | Toàn bộ kiến trúc Static Memory (`ADR-005`), Linker Map & `sdkconfig.defaults` |
| `REQ-NFR-003`, `004`, `006` | `ARCH-BSP-M2` (Interrupt Priority Table, `OVR`/`MODF` recovery), `ARCH-BSP-M1` (`ADR-001..003`) |
| `REQ-NFR-005`, `008` | `ARCH-BSP-M2` (`ADC1_IN0` 55.5 cycles + moving average), Hardware Power Isolation |
| `REQ-NFR-007` | `ARCH-BSP-M2` (`bsp_iwdg`, `RCC->CSR`), `ARCH-BSP-M1` (`TWDT`, `ADR-005`) |
| `REQ-NFR-009`, `010` | `ARCH-HAL-01` (`hal_*_if.h`), `ARCH-TST-01` (`tests/` CppUTest + CppUMock) |

---

## 11. Gate 2 Self-Review Checklist (`firmware-review-checklist.md`)

- [x] **PASS** — Layers defined; dependencies strictly one-way; no upward includes.
- [x] **PASS** — Hardware-independent code (`shared/`) has zero direct register or vendor-header access.
- [x] **PASS** — Folder structure separates target builds (`firmware/mcu1_esp32`, `firmware/mcu2_stm32`) from host unit-tests and mocks (`tests/`).
- [x] **PASS** — Execution models justified for both MCUs; task/context tables specify priority, stack, trigger/period, deadline, and IPC.
- [x] **PASS** — Interrupt Priority Tables exist for both MCUs; ESP32 ISRs strictly use FreeRTOS `FromISR` APIs.
- [x] **PASS** — RAM and Flash budgets specified with `>= 30%` headroom (STM32: 72% Flash / 85% RAM; ESP32: 64% Flash / >220 KB free DRAM) and stack estimates included.
- [x] **PASS** — Zero dynamic allocation after init across all project code (`ADR-005` documents NimBLE init exception).
- [x] **PASS** — Memory/Flash map covers vector table alignment (STM32), bootloader/partitions/NVS/factory/future OTA (ESP32).
- [x] **PASS** — Watchdog (`IWDG 1000 ms` + `TWDT 5000 ms`), liveness conditions, `DBG_IWDG_STOP`, and reset-cause handling (`RCC->CSR` -> `FAULT_WDT_RESET`) defined.
- [x] **PASS** — Safe states defined for BLE signal loss, MISO loss, SPI faults, buffer full, undervoltage, and brownout/watchdog reset.
- [x] **PASS** — All 5 significant architectural trade-offs documented as ADRs (`ADR-001`..`ADR-005`).
- [x] **PASS** — No single point of priority inversion or unbounded blocking in critical paths (`app_master_task` exclusively owns SPI & queue; bare-metal superloop is strictly non-blocking).
