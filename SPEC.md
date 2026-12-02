# Spec: Smart BLE-to-SPI Actuator Test Bench — V1

## 1. Objective
Thiết kế và xây dựng **Thiết bị kiểm thử cuối chuyền cho cụm chấp hành & đèn tín hiệu (Smart BLE-to-SPI Actuator & Lighting Test Bench)** theo kiến trúc **Dual-MCU tích hợp trên cùng một bo mạch điều khiển** cho đồ án môn *Giao tiếp và thu thập dữ liệu máy tính* (mục tiêu điểm **9–10/10**):

- **Bối cảnh ứng dụng thực tiễn:** Tại dây chuyền QC linh kiện hoặc xưởng bảo trì cụm cơ cấu chấp hành (motor DC gạt mưa/nâng kính/bơm mini, cụm đèn tín hiệu), kỹ thuật viên đứng cách bàn test một khoảng an toàn, dùng điện thoại (BLE Scanner — app **Simplicity Connect**) kích hoạt từng bài test chủ động (Active Test) và thu thập dữ liệu vận hành/điện áp nguồn tải (`VMOT`) ghi log tự động lên PC Console.
- **Lý do kỹ thuật của kiến trúc Dual-MCU nối SPI:**
  - **MCU1 (ESP32-WROOM-32 — Wireless HMI & PC Data Logger):** Chạy BLE Peripheral/Advertiser nhận lệnh từ điện thoại, đóng gói giao thức SPI và ghi biên bản kiểm thử có cấu trúc ra PC Console.
  - **MCU2 (STM32F103C8T6 — Real-time Test Executor & DAQ Engine, 100% Bare-metal):** Đặt cạnh MCU1 trên cùng thiết bị test nên giao tiếp nội bộ qua **SPI** tốc độ cao; trực tiếp điều khiển cụm đèn tín hiệu, xung PWM ramping motor DC, phanh chủ động (Active Brake), khóa liên động an toàn (E-Stop Latch) và đọc **ADC1 đo điện áp nguồn tải `VMOT`** theo thời gian thực. Tách riêng 2 MCU giúp khi MCU1 mất kết nối BLE hoặc treo, MCU2 vẫn kiểm soát an toàn phần cứng tải.
- **Đáp ứng yêu cầu giảng viên:**
  - *Mức 7–8đ (Bắt buộc):* Truyền thông có dây **SPI** sử dụng **Interrupt** và **Circular Buffer** tự cài đặt.
  - *Mức 9–10đ (Nâng cao):* **Custom Binary SPI Transaction Protocol** (tham khảo tư duy framing/CRC của tài liệu Analog Devices Analog Dialogue Vol. 54, No. 4, thiết kế mới hoàn toàn cho kiến trúc SPI Master–Slave 2 chiều: `SOF`, `VER_TYPE`, `SEQ`, `CMD`, `LEN`, `PAYLOAD`, `CRC-16/CCITT-FALSE`, `ACK/NACK`, `Timeout/Retry`, Idempotency theo `SEQ`, phân biệt pha chống race condition, và Hardware Fail-Safe).

---

## 2. System Topology & End-to-End Flow

```text
[Smartphone: BLE Scanner]
   (Simplicity Connect)
           |  BLE GATT Write (UTF-8 Command) / Notify (Result - Optional)
           v
[MCU1: ESP32-WROOM-32 (ESP-IDF v5.x) — BLE Advertiser + SPI Master] ---> [PC Serial Console (USB-UART0, 115200)]
           |  On-Board Wired SPI 3.3V (SCK, MOSI, MISO, CS) + SLAVE_RDY (EXTI) + Common GND
           |  Interrupt-Driven SPI + Circular Buffer + Custom Binary SPI Protocol
           v
[MCU2: STM32F103C8T6 (100% Bare-metal CMSIS/Register) — SPI Slave + Test Executor + ADC DAQ]
   ├── 2x Yellow LEDs (Turn Signal Left PB12 / Right PB13, 1.5 Hz)
   ├── 1x Red LED (Brake / E-Stop Indicator PB14)
   ├── 1x DC Motor via TB6612FNG H-Bridge (PA8 TIM1_CH1 PWM + PB1/PB10 Coast & Active Brake + PB11 STBY)
   │      (Separate VMOT Power Supply 5V–12V + 470uF // 100nF decoupling, Common GND)
   └── 1x Voltage Divider (10kΩ + 3.3kΩ) -> PA0 (ADC1_IN0) đo điện áp thực VMOT (mV)
```

**Chu trình giao dịch 3 bước (End-to-End SPI Transaction):**
1. **Nhận lệnh không dây (BLE):** MCU1 phát quảng bá BLE với tên `FW_ACT_BENCH`. Điện thoại (Simplicity Connect) kết nối và ghi chuỗi lệnh vào Command Characteristic.
2. **Pha Ghi lệnh SPI (Write Phase — MCU1 → MCU2):**
   - MCU1 kiểm tra cú pháp lệnh BLE qua `ble_cmd_parser(data, len)`, đóng gói khung `REQ` nhị phân (`SOF=0xA5`, `SEQ` tăng dần), đẩy vào TX Circular Buffer.
   - MCU1 kéo `CS` xuống `LOW`, giữ trễ chuẩn bị tối thiểu `>= 50 µs`, thực hiện giao dịch SPI không chặn (`spi_device_queue_trans` + interrupt callback `post_cb`) để đẩy trọn khung `REQ`, rồi nhả `CS` lên `HIGH`.
   - MCU2 nhận từng byte trong `SPI1_IRQn` (RXNE) đưa vào RX Circular Buffer; vì `MOSI[0] == 0xA5`, MCU2 xác định đây là **Write Phase**. Ngoài ISR, FSM parser giải mã khung, kiểm tra `SOF`, `VER`, `LEN`, `CRC-16`.
3. **Thực thi, Thu thập dữ liệu & Pha Đọc phản hồi SPI (Execution & Read Phase — MCU2 → MCU1):**
   - MCU2 kiểm tra điều kiện an toàn (E-Stop Latch, ưu tiên Hazard, idempotency theo `SEQ` với cờ `has_last_seq`), thực thi lệnh trên tải và đọc giá trị `VMOT` mới nhất từ ADC1, đóng gói `ACK` hoặc `NACK` vào TX Circular Buffer.
   - Khi đường `CS == HIGH`, MCU2 đồng bộ xóa shift register SPI (tắt/bật `SPE`), nạp sẵn byte đầu tiên (`0xA5`) vào `SPI1->DR` rồi kéo `SLAVE_RDY` lên `HIGH`.
   - MCU1 bắt ngắt ngoài EXTI cạnh lên `SLAVE_RDY` (chỉ đặt cờ/signal trong ISR). Ở task chính, MCU1 kéo `CS` xuống `LOW` (giữ `>= 50 µs`), clock cố định **`FIXED_READ_LEN = 16 bytes`** dummy `0xFF` để đọc khung phản hồi về RX Circular Buffer, rồi nhả `CS` lên `HIGH`.
   - Trên MCU2, nhận `MOSI[0] == 0xFF` xác nhận là **Read Phase**; các byte dư sau `CRC-16` được đệm `0xFF`. Khi `EXTI4` bắt cạnh lên `CS`, MCU2 kéo `SLAVE_RDY` về `LOW` và reset sạch parser FSM.
   - MCU1 giải mã khung phản hồi, kiểm tra `SEQ` và `CRC-16`, in log kiểm thử có cấu trúc ra **PC Serial Console** (và tùy chọn gửi BLE Notify về điện thoại).

---

## 3. Tech Stack & Module Ownership (Nhóm 3 người)

### Tech Stack
| Thành phần | Công nghệ / Phiên bản |
| :--- | :--- |
| **MCU1 Firmware** | ESP32-WROOM-32, **ESP-IDF v5.x**, NimBLE BLE Stack, SPI Master Driver (interrupt/queue mode), FreeRTOS |
| **MCU2 Firmware** | STM32F103C8T6 (72 MHz), **C99/C11 Bare-metal (Register-level + CMSIS device headers only; KHÔNG dùng STM32 HAL/LL/Arduino)**, `arm-none-eabi-gcc` |
| **Shared Core Libraries** | Portable C99/C11 (`stdint.h`, `stdbool.h`, `stddef.h`), zero vendor dependencies |
| **Host Unit & Integration Test** | **CppUTest + CppUMock** (C++ test runner gọi code C qua `extern "C"`), **CMake + GCC/G++** |
| **Mobile Scanner / HIL Tools** | Simplicity Connect (hoặc nRF Connect), Logic Analyzer 8 kênh 3.3V, ST-Link V2, `idf.py monitor` |

### Module Ownership & Dependency Map
Tách lõi độc lập phần cứng để cả 3 thành viên triển khai song song ngay sau khi đóng băng các file `.h` trong `shared/include/`:

| Module | Phụ trách chính | Phụ thuộc | Trách nhiệm |
| :--- | :--- | :--- | :--- |
| `ring_buffer` | Dev 2 (STM32) — Shared Core | — | Circular Buffer tĩnh, SPSC an toàn giữa ISR và main loop (dùng chung 2 MCU) |
| `spi_proto` | Dev 1 (ESP32) — Shared Core | `ring_buffer` | Encoder, FSM Decoder, `CRC-16/CCITT-FALSE`, định nghĩa Frame/CMD/ERR (dùng chung 2 MCU) |
| `ble_cmd_parser` | Dev 1 (ESP32) | `spi_proto` | Parse chuỗi lệnh UTF-8 `(data, len)` từ BLE thành struct lệnh |
| `master_session` | Dev 1 (ESP32) | `spi_proto`, `ring_buffer` | FSM giao dịch SPI Master: Queue, Write/Read 2-pha, Timeout `300 ms`, Retry tối đa 2 lần, Console logger |
| `esp32_app` | Dev 1 (ESP32) | `ble_cmd_parser`, `master_session` | NimBLE GATT Server, BLE Disconnect Fail-Safe, SPI Master `spi_device_queue_trans` + EXTI `SLAVE_RDY`, TWDT |
| `vcu_ctrl` | Dev 2 (STM32) | `spi_proto` | Logic tải: Turn Signal FSM 1.5 Hz, Motor PWM Ramp, Active Brake Timer, E-Stop Interlock, ADC `VMOT` undervoltage check |
| `slave_handler` | Dev 2 (STM32) | `spi_proto`, `vcu_ctrl` | FSM phiên Slave, Idempotency (`has_last_seq` + cache response), phân biệt Write/Read theo `MOSI[0]` |
| `stm32_bsp` | Dev 2 (STM32) | `ring_buffer`, `slave_handler` | Bare-metal RCC 72 MHz, SysTick 1 ms, GPIO, `TIM1_CH1` PWM (`BDTR.MOE=1`), `ADC1_IN0`, `SPI1` Slave ISR (`SSM=0`) + `EXTI4` `CS` + `SLAVE_RDY`, `IWDG` |
| `tests` | QA / Test Engineer | Toàn bộ module lõi (chỉ đọc `.h`/`.c`) | 100% chuyên trách kiểm thử: CMake + CppUTest/CppUMock harness, Mocks, Unit Tests, Loopback Fault-Injection Integration Tests, HIL Logic Analyzer verification |

---

## 4. Commands
*(Các lệnh chuẩn sẽ được dùng xuyên suốt quá trình phát triển và CI/verify; đường dẫn build cố định từ thư mục gốc repo)*

```bash
# 1. Host Unit & Integration Tests (CppUTest + CppUMock)
cmake -S tests -B build/tests -G Ninja
cmake --build build/tests
ctest --test-dir build/tests --output-on-failure

# 2. MCU1 (ESP32 - ESP-IDF v5.x)
idf.py -C firmware/mcu1_esp32 set-target esp32
idf.py -C firmware/mcu1_esp32 build
idf.py -C firmware/mcu1_esp32 -p COMx flash monitor

# 3. MCU2 (STM32F103C8T6 - Bare-metal arm-none-eabi-gcc)
cmake -S firmware/mcu2_stm32 -B build/stm32 -DCMAKE_TOOLCHAIN_FILE=firmware/mcu2_stm32/cmake/arm-none-eabi.cmake
cmake --build build/stm32
openocd -f interface/stlink.cfg -f target/stm32f1x.cfg -c "program build/stm32/mcu2_stm32.elf verify reset exit"
```

---

## 5. Project Structure

```text
.
├── SPEC.md                          # Tài liệu đặc tả nguồn sự thật duy nhất (file này)
├── docs/                            # Sơ đồ đấu dây, ảnh Logic Analyzer, báo cáo đồ án
├── shared/                          # Thư viện C thuần dùng chung cho MCU1, MCU2 và Host Tests
│   ├── include/
│   │   ├── ring_buffer.h
│   │   ├── spi_proto.h
│   │   ├── ble_cmd_parser.h
│   │   ├── master_session.h
│   │   ├── slave_handler.h
│   │   └── vcu_ctrl.h
│   └── src/
│       ├── ring_buffer.c
│       ├── spi_proto.c
│       ├── ble_cmd_parser.c
│       ├── master_session.c
│       ├── slave_handler.c
│       └── vcu_ctrl.c
├── hal/                             # Lớp trừu tượng phần cứng (HAL Interface Headers — Link-time seam)
│   ├── CMakeLists.txt
│   ├── common/
│   │   └── hal_time.h               # System tick (ms) dùng chung
│   ├── mcu1/                        # HAL contracts cho MCU1 (ESP32 / CppUMock)
│   │   ├── hal_spi_master.h
│   │   ├── hal_console.h
│   │   └── hal_ble_notify.h
│   └── mcu2/                        # HAL contracts cho MCU2 (STM32 / CppUMock)
│       ├── hal_spi_slave.h
│       ├── hal_led.h
│       ├── hal_motor.h
│       ├── hal_adc.h
│       └── hal_safety.h
├── firmware/
│   ├── mcu1_esp32/                  # Project ESP-IDF (NimBLE + SPI Master + EXTI + Console)
│   │   ├── CMakeLists.txt
│   │   └── main/
│   └── mcu2_stm32/                  # Project Bare-metal STM32F103C8T6 (CMSIS + Register)
│       ├── CMakeLists.txt
│       ├── cmake/arm-none-eabi.cmake
│       ├── linker/stm32f103c8t6.ld
│       ├── startup/
│       └── src/
└── tests/                           # Bộ test CppUTest + CppUMock chạy trên Host PC
    ├── CMakeLists.txt
    ├── mocks/                       # CppUMock implementations cho hal_if.h
    ├── unit/                        # Test từng module lõi
    └── integration/                 # Test nối vòng Master <-> Slave + bơm lỗi (Fault Injection)
```

---

## 6. Functional Requirements

### 6.1. Wireless Subsystem — BLE (MCU1)
- **REQ-FUNC-001 (BLE Roles):** MCU1 chạy BLE Peripheral / Advertiser tên **`FW_ACT_BENCH`**. Smartphone chạy BLE Central / Scanner bằng **Simplicity Connect** (tương thích nRF Connect).
- **REQ-FUNC-002 (BLE GATT Service):** 1 Custom GATT Service gồm:
  - **Command Characteristic** (`Write` / `Write Without Response`): nhận lệnh UTF-8 từ điện thoại.
  - **Status Characteristic** (`Read`, `Notify` — khuyến khích): trả kết quả ngắn gọn về điện thoại.
- **REQ-FUNC-003 (BLE Command Grammar):** Không phân biệt hoa/thường, tự cắt khoảng trắng đầu/cuối và `\r\n`; bộ parser **bắt buộc nhận `(const uint8_t *data, size_t len)`** (không giả định có ký tự `'\0'`):
  - `SIG L` / `SIG R` / `SIG H` / `SIG OFF` — Kiểm thử đèn tín hiệu Trái / Phải / Hazard / Tắt.
  - `SPD <0..100>` — Đặt tốc độ motor mục tiêu theo % (VD `SPD 60`, `SPD 0`).
  - `SPD +` / `SPD -` — Tăng / giảm tốc độ mục tiêu mỗi bước `10%` (kẹp trong `0..100%`).
  - `BRAKE` — Kích bài test phanh chủ động dừng gấp (Active Brake + đèn phanh đỏ).
  - `ESTOP` — Dừng khẩn cấp + chốt khóa an toàn + bật đèn Hazard.
  - `RESET` — Mở khóa trạng thái `ESTOP_LATCHED`.
  - `STAT` — Đọc Telemetry đầy đủ gồm cả điện áp nguồn tải `VMOT` (mV) và `fault_flags`.
  - `PING` — Kiểm tra sống/chết đường truyền SPI với MCU2.
- **REQ-FUNC-004 (Invalid Input & Static Queue):**
  - Chuỗi sai cú pháp hoặc `len > MAX_BLE_CMD_LEN (32 bytes)` → không gửi SPI, in báo lỗi cú pháp ra Console.
  - Hàng đợi lệnh tĩnh tối thiểu `4` lệnh trên MCU1; nếu đầy thì từ chối lệnh mới và in `BUSY` ra Console.
- **REQ-FUNC-005 (Re-advertising & BLE Disconnect Fail-Safe):**
  - Tự động phát quảng bá lại trong vòng `<= 1000 ms` sau khi điện thoại ngắt kết nối.
  - Khi mất kết nối BLE trong lúc tải đang chạy (`speed > 0` hoặc chưa chắc chắn đã dừng), MCU1 tự động đẩy lệnh `CMD_ESTOP` xuống MCU2 và in `[FAILSAFE] BLE disconnected -> Sent CMD_ESTOP` ra Console.

### 6.2. Wired Physical & Driver Layer — SPI + Interrupt + Circular Buffer (Tiêu chuẩn 7–8đ)
- **REQ-FUNC-006 (SPI Bus & Handshake Configuration):** 5 dây tín hiệu (`SCK`, `MOSI`, `MISO`, `CS`, `SLAVE_RDY`) + `GND` chung:
  - **SPI Mode 0 (`CPOL=0, CPHA=0`)**, 8-bit, **MSB First**, Full-Duplex.
  - Tốc độ `SCK`: mặc định **`250 kHz`** (cấu hình biên dịch được trong `100 kHz – 1 MHz`).
  - `CS` (Active-Low): MCU1 điều khiển theo pha; giữ trễ chuẩn bị tối thiểu **`>= 50 µs`** từ cạnh xuống `CS` tới xung `SCK` đầu tiên. Trên STM32F103, `PA4` cấu hình **Hardware NSS (`SSM=0`)** kết hợp `EXTI4` cạnh lên để phần cứng chốt bit MSB của `0xA5` tức thời khi `CS` xuống `LOW`.
  - `SLAVE_RDY` (Active-High): MCU2 Output Push-Pull (init `LOW`); MCU1 Input **Pull-Down** + EXTI cạnh lên (rút dây luôn đọc `LOW`).
- **REQ-FUNC-007 (Interrupt-Driven SPI I/O):**
  - **MCU2 (STM32):** Bắt buộc dùng ngắt `SPI1_IRQn` (RXNE/TXE/ERR) từng byte nối trực tiếp Circular Buffer. Cấm polling `while` chờ cờ SPI trong luồng chính.
  - **MCU1 (ESP32):** Dùng giao dịch không chặn `spi_device_queue_trans()` + interrupt callback `post_cb` (cấm dùng `spi_device_polling_transmit`), kết hợp Circular Buffer đệm giữa tầng Protocol và tầng SPI Driver.
- **REQ-FUNC-008 (Static Circular Buffer):**
  - Cấp phát tĩnh, dung lượng lũy thừa của 2 (tối thiểu `128 bytes`) cho TX và RX ở cả 2 MCU.
  - API tối thiểu: `init`, `push`, `pop`, `peek`, `is_empty`, `is_full`, `count`, `reset`.
  - Khi đầy: không ghi tràn bộ nhớ, drop byte mới và tăng `overflow_count`.

### 6.3. Custom Binary SPI Transaction Protocol (Tiêu chuẩn 9–10đ)
- **REQ-FUNC-009 (Binary Frame Layout):** Áp dụng thống nhất cho mọi gói `REQ`, `ACK`, `NACK`:

| STT | Trường | Kích thước | Chi tiết |
| :--- | :--- | :--- | :--- |
| 1 | **SOF** | 1 byte | `0xA5` — Start-of-Frame cố định (tránh trùng đường dây rảnh `0x00`/`0xFF`). |
| 2 | **VER_TYPE** | 1 byte | Bit `[7:4]`: Version (`0x1`). Bit `[3:0]`: Type (`0x1=REQ`, `0x2=ACK`, `0x3=NACK`, `0x4=EVT`). |
| 3 | **SEQ** | 1 byte | Số thứ tự giao dịch (`0..255`), tăng 1 mỗi giao dịch mới; `ACK`/`NACK` bắt buộc khớp `SEQ`. |
| 4 | **CMD** | 1 byte | Mã lệnh nghiệp vụ (xem REQ-FUNC-010). |
| 5 | **LEN** | 1 byte | Độ dài Payload (`0` đến `MAX_PAYLOAD_LEN = 32`). |
| 6 | **PAYLOAD** | `LEN` bytes | Dữ liệu đi kèm (Big-Endian cho trường nhiều byte). |
| 7 | **CRC16** | 2 bytes | **CRC-16/CCITT-FALSE** (`Poly=0x1021`, `Init=0xFFFF`, `RefIn/Out=false`, `XorOut=0x0000`), Big-Endian, tính từ `SOF` đến hết `PAYLOAD`. |

  - *Kích thước khung:* Tối thiểu `7 bytes` (`LEN=0`), tối đa `39 bytes` (`LEN=32`).
  - *Pha Read cố định:* **`FIXED_READ_LEN = 16 bytes`** (đủ chứa gói `ACK` dài nhất hiện tại là `14 bytes`; MCU2 đệm `0xFF` cho các byte dư sau `CRC16`).

- **REQ-FUNC-010 (Command, DAQ Telemetry & Error Code Table):**

| Mã `CMD` | Tên lệnh | `REQ` Payload | `ACK` Payload |
| :--- | :--- | :--- | :--- |
| `0x01` | `CMD_PING` | `LEN = 0` | `LEN = 1`: `[0x55]` |
| `0x02` | `CMD_SET_SIGNAL` | `LEN = 1`: `[sig_mode]` (`0=OFF, 1=LEFT, 2=RIGHT, 3=HAZARD`) | `LEN = 1`: `[active_sig_mode]` |
| `0x03` | `CMD_SET_SPEED` | `LEN = 1`: `[target_pct]` (`0..100`) | `LEN = 2`: `[current_pct, target_pct]` |
| `0x04` | `CMD_STEP_SPEED` | `LEN = 1`: `[delta]` (`int8_t`, VD `+10` / `-10`) | `LEN = 2`: `[current_pct, target_pct]` |
| `0x05` | `CMD_BRAKE` | `LEN = 0` | `LEN = 2`: `[current_pct=0, motor_state]` |
| `0x06` | `CMD_ESTOP` | `LEN = 0` | `LEN = 2`: `[current_pct=0, active_sig_mode=3]` |
| `0x07` | `CMD_ESTOP_RESET` | `LEN = 0` | `LEN = 2`: `[estop_latched=0, active_sig_mode]` |
| `0x08` | `CMD_GET_TELEMETRY` | `LEN = 0` | `LEN = 7`: `[sig_mode, current_pct, target_pct, motor_state, fault_flags, vmot_mv_hi, vmot_mv_lo]` |

  - `motor_state`: `0=COAST_STOP`, `1=RUNNING`, `2=ACTIVE_BRAKING`, `3=ESTOP_LATCHED`.
  - `fault_flags` (bitmask): `bit 0 = FAULT_UNDERVOLTAGE` (`vmot_mv < VMOT_UNDERVOLT_MV`), `bit 1 = FAULT_SPI_OVR`, `bit 2 = FAULT_ESTOP_ACTIVE`, `bit 3 = FAULT_WDT_RESET` (đọc từ `RCC->CSR` lúc STM32 boot).
  - `NACK` (`LEN = 1`: `[error_code]`): `0x01 ERR_CRC`, `0x02 ERR_UNSUPPORTED_VER`, `0x03 ERR_UNKNOWN_CMD`, `0x04 ERR_INVALID_LEN`, `0x05 ERR_OUT_OF_RANGE`, `0x06 ERR_ESTOP_ACTIVE`, `0x07 ERR_HAZARD_PRIORITY`, `0x08 ERR_BUSY`, `0x09 ERR_EXEC_FAILED`.

- **REQ-FUNC-011 (Phase Detection, Parser FSM & Resynchronization):**
  - **Phân biệt pha chống Race Condition trên MCU2:** Tại byte đầu tiên của mỗi phiên `CS == LOW`, MCU2 kiểm tra `MOSI[0]`:
    - `MOSI[0] == 0xA5` → **Write Phase** (lệnh mới hoặc Retry — kể cả khi `SLAVE_RDY` đang `HIGH`).
    - `MOSI[0] == 0xFF` → **Read Phase** (Master đang đọc khung `ACK/NACK` đã nạp sẵn).
  - Parser FSM chạy ngoài ISR: chờ `SOF == 0xA5` → đọc header → chặn ngay nếu `LEN > MAX_PAYLOAD_LEN` → đọc payload → kiểm tra `CRC-16`.
  - Tại cạnh lên `CS`: MCU2 kéo `SLAVE_RDY = LOW`, reset sạch FSM về chờ `SOF` và đồng bộ xả shift register SPI (`SPE=0` rồi `SPE=1`) trước khi chuẩn bị phiên mới.
  - Ở pha Read, nếu MCU1 nhận byte đầu khác `0xA5` (VD `0xFF`/`0x00` do đứt dây MISO), loại bỏ ngay và kích hoạt Retry.

- **REQ-FUNC-012 (Timeout, Retry & First-Packet-Safe Idempotency):**
  - MCU1 chờ `SLAVE_RDY == HIGH` tối đa `300 ms`. Nếu timeout hoặc khung Read sai `CRC-16`/lệch `SEQ`, gửi lại `REQ` **giữ nguyên `SEQ` cũ** tối đa `2 lần` (tổng 3 lần thử) trước khi báo lỗi ra Console.
  - **Idempotency an toàn trên MCU2:** Lưu `bool has_last_seq` (khởi tạo `false`), `uint8_t last_seq`, và bản sao khung phản hồi gần nhất. Chỉ coi là gói trùng khi **`has_last_seq == true && req.seq == last_seq`** (tránh nhận nhầm gói đầu tiên `SEQ = 0` khi vừa boot). Khi trùng, không thực thi lại lệnh mà trả về khung phản hồi cũ (bảo vệ `CMD_STEP_SPEED` không bị cộng dồn `+20%`).

### 6.4. Actuator Control, ADC DAQ (MCU2) & Console Reporting (MCU1)
- **REQ-FUNC-013 (Turn Signal FSM — 2 LED Vàng):**
  - 4 trạng thái: `SIG_OFF` (mặc định), `SIG_LEFT`, `SIG_RIGHT`, `SIG_HAZARD`.
  - Nhấp nháy **1.5 Hz** (`333 ms` bật / `333 ms` tắt) dùng `sys_get_tick_ms()` hoàn toàn non-blocking; `SIG_HAZARD` nháy đồng pha 2 LED.
  - Ưu tiên `SIG_HAZARD`: khi đang `SIG_HAZARD`, lệnh `SIG L`/`SIG R` trả `NACK (ERR_HAZARD_PRIORITY)`; chỉ rời `SIG_HAZARD` bằng `SIG OFF` khi không bị khóa E-Stop.
- **REQ-FUNC-014 (Motor DC PWM Control & Slew-Rate Ramping):**
  - PWM `10 kHz` trên `PA8` (`TIM1_CH1` — bắt buộc bật `TIM1->BDTR |= TIM_BDTR_MOE`) cấp cho TB6612FNG (`STBY=PB11 HIGH`).
  - Slew-rate: cập nhật `current_pct` từng bước `±5%` mỗi `50 ms` hướng về `target_pct`.
  - Khi giảm bình thường về `0%` → chế độ **Coast (`AIN1=0, AIN2=0`)**, LED Đỏ giữ TẮT.
  - `target_pct > 100` → trả `NACK (ERR_OUT_OF_RANGE)`.
- **REQ-FUNC-015 (Active Brake & H-Bridge Protection):**
  - `CMD_BRAKE`: đặt `target_pct = 0`, `current_pct = 0`, kích **Short/Active Brake** (`AIN1=1, AIN2=1`, `PWMA=0%`) ngay lập tức và bật LED Đỏ.
  - Giữ Active Brake trong **`500 ms`** rồi tự nhả sang **Coast (`AIN1=0, AIN2=0`)** để chống nóng cầu H; LED Đỏ giữ sáng tổng **`1500 ms`** rồi tự tắt. Không chốt khóa — chấp nhận lệnh `SPD` lại ngay sau đó.
- **REQ-FUNC-016 (E-Stop Latch & Safety Interlock):**
  - `CMD_ESTOP`: kích Active Brake (`500 ms` rồi nhả Coast), chốt `ESTOP_LATCHED`, bật LED Đỏ sáng liên tục, bật `SIG_HAZARD`.
  - Khi `ESTOP_LATCHED`: từ chối `CMD_SET_SPEED`, `CMD_STEP_SPEED` và `CMD_SET_SIGNAL` (`OFF`/`L`/`R`) với `NACK (ERR_ESTOP_ACTIVE)`.
  - Chỉ mở khóa bằng `CMD_ESTOP_RESET` (`RESET`): xóa latch, tắt LED Đỏ, đặt `SIG_OFF`, giữ motor ở `0%` Coast.
- **REQ-FUNC-017 (Real-Time ADC DAQ — Đo điện áp nguồn tải `VMOT`):**
  - STM32F103 cấu hình **ADC1 kênh 0 (`PA0`)** bare-metal (lấy mẫu định kỳ mỗi `50 ms` kèm lọc trung bình trượt 4–8 mẫu), quy đổi từ giá trị 12-bit (`0..4095`, `VREF = 3300 mV`) qua hệ số cầu phân áp `10kΩ / 3.3kΩ` (tỉ lệ `4.0303`, đo tối đa `~13.3V`) sang `vmot_mv` (`uint16_t`).
  - Nếu `vmot_mv < VMOT_UNDERVOLT_MV` (mặc định `4500 mV`, cấu hình được): bật cờ `FAULT_UNDERVOLTAGE` trong `fault_flags` và trả về trong `CMD_GET_TELEMETRY`.
- **REQ-FUNC-018 (Structured Test Bench Console Output on MCU1):** In log kèm mốc `tick_ms` qua USB-UART0 (`115200 bps`):
  - Sự kiện BLE (`ADV_START`, `CONNECTED`, `DISCONNECTED`, `RX_CMD`, `FAILSAFE`).
  - Sự kiện SPI (`TX_REQ`, `SLAVE_RDY`, `RETRY`, `RX_ACK`, `RX_NACK`, `TIMEOUT`).
  - Dòng kết quả chuẩn cho biên bản kiểm thử, ví dụ:
    - `[10240ms][RESULT] SEQ=5 CMD=SET_SPEED STATUS=ACK CUR=45% TGT=60% RTT=7ms`
    - `[12800ms][RESULT] SEQ=6 CMD=BRAKE STATUS=ACK CUR=0% MOTOR=ACTIVE_BRAKING RTT=6ms`
    - `[13500ms][TELEM]  SEQ=7 SIG=OFF CUR=0% TGT=0% MOTOR=COAST VMOT=7420mV FAULT=0x00 RTT=6ms`
    - `[15100ms][ERROR]  SEQ=8 CMD=SET_SPEED STATUS=NACK REASON=ERR_ESTOP_ACTIVE`

---

## 7. Hardware Constraints & Pinout (Finalized)

| Thông số | MCU1 (ESP32-WROOM-32 — Master) | MCU2 (STM32F103C8T6 — Slave Bare-metal) |
| :--- | :--- | :--- |
| **Chip / Board** | ESP32-WROOM-32 DevKit v1 (240 MHz, 3.3V) | STM32F103C8T6 Blue Pill (72 MHz, 3.3V) |
| **SPI Bus (`Mode 0`)** | VSPI: `SCK=GPIO18`, `MOSI=GPIO23`, `MISO=GPIO19`, `CS=GPIO5` | SPI1 (`SSM=0`): `SCK=PA5`, `MOSI=PA7`, `MISO=PA6`, `CS=PA4` (+ `EXTI4`) |
| **Handshake `SLAVE_RDY`** | `GPIO27` (Input Pull-Down + EXTI Rising Edge) | `PB0` (Output Push-Pull, Init `LOW`) |
| **Console / Debug** | USB-UART0 (`GPIO1/GPIO3`, 115200 bps) | SWD (`PA13/PA14`, ST-Link V2), tùy chọn `USART1` (`PA9/PA10`) |
| **Motor Driver TB6612FNG** | N/A | `PWMA=PA8` (`TIM1_CH1`, 10 kHz), `AIN1=PB1`, `AIN2=PB10`, `STBY=PB11` |
| **Nguồn Motor (`VMOT`)** | N/A | Nguồn rời `5V–12V` tách khỏi logic 3.3V, tụ `470µF // 100nF` sát `VMOT`, chung `GND` |
| **ADC DAQ (`VMOT`)** | N/A | `PA0` (`ADC1_IN0`) qua cầu phân áp `R_top = 10kΩ`, `R_bot = 3.3kΩ` (+ tụ lọc `100nF` xuống GND) |
| **3 LEDs Tín hiệu** | N/A | Vàng Trái=`PB12`, Vàng Phải=`PB13`, Đỏ Brake/E-Stop=`PB14` (trở hạn dòng `220Ω–330Ω`) |

---

## 8. Code Style & Embedded Constraints
- **Deterministic Static Memory:** Cấm `malloc`/`calloc`/`free` trong toàn bộ code production sau khởi tạo.
- **ISR Discipline:** ISR chỉ đọc/ghi thanh ghi SPI, push/pop `ring_buffer`, hoặc set cờ `volatile`/signal FreeRTOS. Cấm chạy parser, tính CRC, điều khiển ramp hay `printf` trong ISR.
- **SPI Fault Recovery:** Xử lý bắt buộc cờ `OVR` và `MODF` trên STM32 để không treo ngắt khi rút/cắm dây nóng hoặc nhiễu động cơ.
- **C/C++ Interop & Compiler Cleanliness:**
  - Code lõi viết bằng C99/C11 chuẩn (`stdint.h`, `stdbool.h`), không dùng từ khóa C++ (`new`, `class`, `delete`, `operator`, `template`) làm định danh.
  - Biên dịch 0 warning với `-Wall -Wextra -Werror` trên host test và `-Wall -Wextra` trên cross-compiler.
  - Mọi header dùng chung tuân theo mẫu:

```c
#ifndef SPI_PROTO_H
#define SPI_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SPI_PROTO_SOF            (0xA5U)
#define SPI_PROTO_VERSION        (0x01U)
#define SPI_PROTO_MAX_PAYLOAD    (32U)
#define SPI_PROTO_FIXED_READ_LEN (16U)

typedef struct {
    uint8_t ver_type;
    uint8_t seq;
    uint8_t cmd;
    uint8_t len;
    uint8_t payload[SPI_PROTO_MAX_PAYLOAD];
} spi_frame_t;

uint16_t spi_proto_crc16(const uint8_t *buf, size_t len);
size_t spi_proto_encode(const spi_frame_t *frame, uint8_t *out_buf, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* SPI_PROTO_H */
```

---

## 9. Testing Strategy (CppUTest + CppUMock + HIL)
1. **Level 1 — Host Unit Tests (`tests/unit/`, CppUTest + CppUMock, 0 memory leaks):**
   - `ring_buffer`: push/pop, wrap-around, full/empty, `overflow_count`, reset.
   - `spi_proto`: encode/decode đủ 8 mã `CMD` (kể cả `CMD_GET_TELEMETRY` 7 bytes), bắt lỗi `SOF` (`0x00`/`0xFF`), sai `VER`, `LEN > 32`, sai `CRC-16`, khung cụt, reset FSM.
   - `ble_cmd_parser`: parse không cần `\0`, hoa/thường/khoảng trắng, từ chối vượt `32 bytes` hoặc tham số ngoài biên (`SPD 150`, `SPD -10`, `SIG X`).
   - `vcu_ctrl` (mock HAL qua `hal_if.h`): xi nhan `333 ms` non-blocking, ưu tiên Hazard, ramp `±5% / 50 ms`, Coast vs Active Brake (`500 ms` motor / `1500 ms` LED), E-Stop Latch + `RESET`, quy đổi ADC `vmot_mv` và kích `FAULT_UNDERVOLTAGE`.
   - `master_session` & `slave_handler`: luồng 2-pha Write/Read, timeout `300 ms`, retry 2 lần giữ nguyên `SEQ`, kiểm tra gói đầu tiên `SEQ = 0` (`has_last_seq == false`), idempotency trên `SPD +` (retry không tăng thành `+20%`), phân biệt pha `MOSI[0] == 0xA5` vs `0xFF` khi Retry trúng lúc `SLAVE_RDY == HIGH`.
2. **Level 2 — Host Integration & Fault-Injection Tests (`tests/integration/`):**
   - Nối vòng `master_session` ↔ `slave_handler` ↔ `vcu_ctrl` qua SPI bus giả lập: lật 1 bit CRC, mất `SLAVE_RDY`, giả lập mất kết nối BLE khi đang chạy `60%` để xác nhận tự phát `CMD_ESTOP`.
3. **Level 3 — Hardware-in-the-Loop (HIL) & Demo Acceptance:**
   - Logic Analyzer 5 kênh (`SCK`, `MOSI`, `MISO`, `CS`, `SLAVE_RDY`) xác nhận Mode 0, trễ `CS >= 50 µs`, `FIXED_READ_LEN = 16 bytes`, và đúng khung nhị phân.
   - Test thực tế với Simplicity Connect theo kịch bản: `PING` → `SIG L` → `SPD 50` → `SPD +` → `BRAKE` → `SPD 40` → `ESTOP` → `SPD 50` (phải bị `NACK: ERR_ESTOP_ACTIVE`) → `RESET` → `STAT` (kiểm tra `VMOT` khớp đồng hồ vạn năng ±5%).
   - Test lỗi thực tế: tắt Bluetooth giữa lúc motor chạy `SPD 40` (xác nhận Fail-Safe tự phanh + Hazard) và rút/cắm lại dây `MISO` (xác nhận Retry/Timeout sạch + tự phục hồi).

---

## 10. Boundaries
- **Always do:**
  - Chạy toàn bộ Host Unit/Integration Tests (`ctest`) đạt 100% pass và 0 memory leaks trước khi merge PR.
  - Mọi module lõi trong `shared/` chỉ tương tác phần cứng thông qua `hal_if.h`.
  - Cập nhật `SPEC.md` trước nếu có thay đổi mã lệnh, cấu trúc khung SPI, hoặc pinout.
- **Ask first:**
  - Thay đổi cấu trúc khung `spi_frame_t`, bảng mã `CMD`/`NACK`, hoặc `FIXED_READ_LEN`.
  - Thay đổi sơ đồ chân (pinout) giữa ESP32, STM32, TB6612FNG hoặc cầu phân áp ADC.
  - Thêm thư viện bên thứ ba vào firmware MCU1/MCU2.
- **Never do:**
  - Dùng STM32 HAL/LL hoặc Arduino framework cho MCU2 (STM32F103C8T6).
  - Dùng `malloc`/`free` hoặc vòng lặp blocking polling SPI (`spi_device_polling_transmit`, `while (!(SPI1->SR & ...))` kéo dài ở luồng chính).
  - Chạy parser, CRC hoặc `printf` trong ISR.
  - Cấp nguồn motor `VMOT` trực tiếp từ chân 3.3V/5V của ESP32 hoặc STM32.

---

## 11. Success Criteria
1. 100% bài test CppUTest/CppUMock (Unit + Integration + Fault Injection) pass với `0 memory leaks` và `0 compiler warnings`.
2. Trên phần cứng thật, độ trễ end-to-end từ lúc gửi lệnh trên Simplicity Connect đến khi in `[RESULT]` trên PC Console `<= 500 ms` (trường hợp không retry).
3. Chụp được dạng sóng Logic Analyzer 5 kênh chứng minh đúng SPI Mode 0, `CS setup >= 50 µs`, gói `REQ` và `ACK/NACK` đúng `CRC-16`.
4. `STAT` báo `VMOT` thực tế sai số trong khoảng `±5%` so với đo bằng đồng hồ vạn năng và kích đúng `FAULT_UNDERVOLTAGE` khi hạ nguồn dưới ngưỡng.
5. Vượt qua trọn vẹn kịch bản demo: Active Test đầy đủ lệnh, BLE Disconnect Fail-Safe, và rút nóng dây `MISO` rồi cắm lại tự phục hồi không cần reset 2 MCU.

---

## 12. Out of Scope (Deferred — V2 Backlog)
- **Giao tiếp CAN / LIN (OBD-II):** Không thuộc phạm vi thiết bị test nội bộ Dual-MCU; để cho phiên bản mở rộng test ECU rời.
- **Cảm biến dòng (INA219/ACS712) & Encoder vòng kín PID tốc độ:** Tạm hoãn để giữ phần cứng gọn, ưu tiên hoàn thiện ADC `VMOT` và độ tin cậy giao thức SPI.
- **App Mobile tự viết (Flutter/Android/iOS):** Dùng sẵn Simplicity Connect / nRF Connect.
- **Wi-Fi / MQTT / Cloud Dashboard:** Chỉ dùng BLE cục bộ và PC Serial Console theo đúng yêu cầu đề tài.
- **DMA cho SPI1 Slave trên STM32F103:** Dùng SPI1 RXNE/TXE Interrupt từng byte nối Circular Buffer để thể hiện trực tiếp tiêu chí 7–8đ của giảng viên.

---

## 13. Open Questions
1. **Ngưỡng `VMOT` thực tế nhóm dùng:** Bạn dự kiến cấp nguồn rời `VMOT` bao nhiêu Volt cho motor DC (`5V`, `6V`, `9V`, hay `12V`) để mình chốt chính xác hằng số `VMOT_UNDERVOLT_MV` (hiện tạm đặt `4500 mV` cho nguồn `5V–12V`) và kiểm tra lại cặp điện trở cầu phân áp (`10kΩ / 3.3kΩ`)?
2. **Phân tải cho Dev 2 (STM32 Bare-metal):** Nhóm có đồng ý để Dev 1 hoặc QA phụ code phần logic thuần C (`vcu_ctrl.c`) để Dev 2 dồn toàn lực hoàn thành lớp driver bare-metal STM32 (`RCC`, `TIM1`, `SPI1 Slave`, `EXTI4`, `ADC1`) sớm hơn không?
3. **Nền tảng chạy CppUTest trên máy nhóm:** Nhóm dự kiến chạy CppUTest trên Windows (MSYS2/MinGW), WSL2 (Ubuntu), hay Linux/macOS? (Sẽ ảnh hưởng đến file cấu hình CMake/toolchain ở Phase 2.)
