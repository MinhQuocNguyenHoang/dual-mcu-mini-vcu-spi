# Spec: Dual-MCU Mini-VCU — Smart BLE-to-SPI Motor & Car Speedometer (V1.1)

## 1. Objective
Thiết kế và xây dựng hệ thống **Dual-MCU Mini-VCU điều khiển tốc độ động cơ DC và hiển thị bảng đồng hồ tốc độ xe hơi trên OLED** theo kiến trúc 2 vi điều khiển trên cùng bo mạch đục lỗ cho đồ án môn *Giao tiếp và thu thập dữ liệu máy tính* (**thời lượng thực hiện: 2 tuần**, mục tiêu điểm **9–10/10**):

- **Bối cảnh ứng dụng:** Người dùng dùng điện thoại (app BLE Scanner — **Simplicity Connect**) gửi lệnh điều chỉnh tốc độ xe/động cơ không dây. **MCU1 (ESP32)** nhận lệnh BLE, đóng gói truyền qua đường SPI có dây sang **MCU2 (STM32F103C8T6 Bare-metal)**. MCU2 điều khiển động cơ DC tăng/giảm tốc mượt mà qua PWM, đồng thời cập nhật **bảng đồng hồ tốc độ bán nguyệt có kim quay (Kiểu A)** và **MSSV thành viên nhóm** lên màn hình **OLED SSD1306 I2C**, rồi trả gói `ACK/NACK` ngược lại SPI để MCU1 in kết quả chi tiết ra **PC Serial Console**.
- **Đáp ứng trọn vẹn thang điểm giảng viên:**
  - *Phần không dây (BLE):* ESP32 chạy BLE Advertiser (`MINI_VCU_BLE`), smartphone dùng **Simplicity Connect** làm Scanner gửi lệnh điều khiển, nhận phản hồi và in kết quả ra PC Console.
  - *Mức 7–8đ (Bắt buộc):* Truyền thông có dây **SPI** sử dụng **Interrupt** và **Circular Buffer** tự cài đặt.
  - *Mức 9–10đ (Nâng cao):* **Custom Binary SPI Transaction Protocol** (tham khảo tư duy framing và kiểm tra lỗi của bài báo *UART: A Hardware Communication Protocol* — Analog Devices, Analog Dialogue Vol. 54, No. 4; thiết kế riêng cho giao tiếp SPI Master–Slave 2 chiều: `SOF`, `VER_TYPE`, `SEQ`, `CMD`, `LEN`, `PAYLOAD`, `CRC-16/CCITT-FALSE`, `ACK/NACK`, `Timeout/Retry`, Idempotency theo `SEQ`, và phân biệt pha Write/Read theo `MOSI[0]`).

---

## 2. System Topology & End-to-End Flow

```text
[Smartphone: BLE Scanner]
   (Simplicity Connect)
           |  BLE GATT Write (UTF-8 Command) / Notify (Result - Optional)
           v
[MCU1: ESP32-WROOM-32 (ESP-IDF v5.x) — BLE Advertiser + SPI Master] ---> [PC Serial Console (USB-UART0, 115200)]
           |  On-Board Wired SPI 3.3V (SCK, MOSI, MISO, CS) + SLAVE_RDY (EXTI) + Common GND
           |  Interrupt-Driven SPI + Static Circular Buffer + Custom Binary SPI Protocol
           v
[MCU2: STM32F103C8T6 (100% Bare-metal CMSIS/Register) — SPI Slave + Motor Ramp + OLED Dashboard]
   ├── 1x DC Motor via TB6612FNG H-Bridge (PA8 TIM1_CH1 10 kHz PWM + PB1/PB10/PB11)
   │      (Separate VMOT Power Supply 5V–12V + 470uF // 100nF decoupling, Common GND)
   └── 1x OLED 0.96" SSD1306 128x64 I2C (PB6 SCL, PB7 SDA — Software I2C Bare-metal)
          Hiển thị MSSV thành viên + Bảng đồng hồ tốc độ bán nguyệt có kim quay (0..120 km/h)
```

**Chu trình giao dịch 3 bước (End-to-End SPI Transaction):**
1. **Nhận lệnh không dây (BLE):** MCU1 phát quảng bá BLE với tên `MINI_VCU_BLE`. Điện thoại (Simplicity Connect) kết nối và ghi chuỗi lệnh UTF-8 (VD `SPD 70`, `SPD +`, `STOP`, `STAT`, `PING`) vào Command Characteristic.
2. **Pha Ghi lệnh SPI (Write Phase — MCU1 → MCU2):**
   - MCU1 kiểm tra cú pháp lệnh BLE qua `ble_cmd_parser(data, len)`, đóng gói khung `REQ` nhị phân (`SOF = 0xA5`, `SEQ` tăng dần), đẩy vào TX Circular Buffer.
   - MCU1 kéo `CS` xuống `LOW`, giữ trễ chuẩn bị tối thiểu `>= 50 µs`, thực hiện giao dịch SPI không chặn (`spi_device_queue_trans` + interrupt callback `post_cb` + `spi_device_get_trans_result`) để đẩy trọn khung `REQ`, rồi nhả `CS` lên `HIGH`.
   - MCU2 nhận từng byte trong `SPI1_IRQn` (`RXNE`) đưa vào RX Circular Buffer; vì `MOSI[0] == 0xA5`, MCU2 xác nhận đây là **Write Phase** (và tắt `TXEIE` nếu đang bật). Ngoài ISR, FSM parser giải mã khung, kiểm tra `SOF`, `VER`, `LEN`, `CRC-16`.
3. **Thực thi, Cập nhật OLED & Pha Đọc phản hồi SPI (Execution & Read Phase — MCU2 → MCU1):**
   - MCU2 kiểm tra idempotency theo `SEQ` (dùng cờ `has_last_seq`), cập nhật mục tiêu tốc độ `target_pct` trong `vcu_ctrl`, đóng gói `ACK` hoặc `NACK` vào TX Circular Buffer.
   - Khi đường `CS == HIGH`, MCU2 xả sạch shift register SPI (tắt/bật `SPE`), nạp sẵn byte đầu tiên (`0xA5`) vào `SPI1->DR`, bật `TXEIE` (để nạp kịp byte thứ 2 ngay khi byte 0 bắt đầu dịch ra MISO, chống TX underrun), rồi kéo `SLAVE_RDY` lên `HIGH`.
   - Vòng lặp chính STM32 tự thực hiện ramp tốc độ động cơ (`±5%` mỗi `50 ms`) và vẽ lại đồng hồ tốc độ có kim quay trên OLED (`~10 FPS` khi tốc độ đang thay đổi) mà **không chặn ngắt SPI**.
   - MCU1 bắt ngắt ngoài EXTI cạnh lên `SLAVE_RDY`. Ở task chính, MCU1 kéo `CS` xuống `LOW` (`>= 50 µs`), clock cố định **`FIXED_READ_LEN = 16 bytes`** dummy `0xFF` để đọc khung phản hồi về RX Circular Buffer, rồi nhả `CS` lên `HIGH`.
   - Trên MCU2, `MOSI[0] == 0xFF` xác nhận **Read Phase**; các byte dư sau `CRC-16` được đệm `0xFF`. Khi `EXTI4` bắt cạnh lên `CS`, MCU2 kéo `SLAVE_RDY` về `LOW`, tắt `TXEIE`, và reset sạch parser FSM.
   - MCU1 giải mã phản hồi, xác thực `SEQ` và `CRC-16`, in dòng kết quả có cấu trúc ra **PC Serial Console** (và tùy chọn gửi BLE Notify).

---

## 3. Tech Stack & Module Ownership (Nhóm 3 người — 2 tuần)

### Tech Stack
| Thành phần | Công nghệ / Phiên bản |
| :--- | :--- |
| **MCU1 Firmware** | ESP32-WROOM-32, **ESP-IDF v5.x**, NimBLE BLE Stack, SPI Master Driver (interrupt/queue mode), FreeRTOS |
| **MCU2 Firmware** | STM32F103C8T6 (72 MHz), **100% Bare-metal C99 (Register-level + CMSIS device headers only; KHÔNG dùng STM32 HAL/LL/Arduino)**, `arm-none-eabi-gcc` |
| **Shared Core Libraries** | Portable C99 (`stdint.h`, `stdbool.h`, `stddef.h`), zero vendor dependencies |
| **Host Unit & Integration Test** | **CppUTest + CppUMock** (C++ test runner gọi code C qua `extern "C"`), **CMake + GCC/G++ + Ninja** |
| **Mobile Scanner / HIL Tools** | Simplicity Connect (hoặc nRF Connect), Logic Analyzer 8 kênh 3.3V, ST-Link V2, `idf.py monitor` |

### Module Ownership & Dependency Map
Phân quyền rạch ròi theo từng file sau khi đóng băng **13 file `.h`** (`6` file `shared/include/` + `7` file `hal/`) để 3 thành viên làm song song không xung đột git:

| Module | Phụ trách chính | Phụ thuộc | Trách nhiệm |
| :--- | :--- | :--- | :--- |
| `ring_buffer` | Dev 2 (STM32) — Shared Core | — | Circular Buffer tĩnh, SPSC an toàn giữa ISR và main loop (dùng chung 2 MCU) |
| `spi_proto` | Dev 1 (ESP32) — Shared Core | `ring_buffer` | Encoder, FSM Decoder, `CRC-16/CCITT-FALSE`, định nghĩa Frame/CMD/NACK (dùng chung 2 MCU) |
| `ble_cmd_parser` | Dev 1 (ESP32) | `spi_proto` | Parse chuỗi lệnh UTF-8 `(data, len)` từ BLE thành struct lệnh |
| `master_session` | Dev 1 (ESP32) | `spi_proto`, `ring_buffer` | FSM giao dịch SPI Master: Queue tĩnh `4` lệnh, Write/Read 2-pha, Timeout `300 ms`, Retry tối đa `2 lần`, Console logger |
| `esp32_app` | Dev 1 (ESP32) | `ble_cmd_parser`, `master_session` | NimBLE GATT Server (`MINI_VCU_BLE`), SPI Master `spi_device_queue_trans` + EXTI `SLAVE_RDY`, Console |
| `vcu_ctrl` | Dev 2 (STM32) | `spi_proto` | Logic điều khiển motor PWM Ramp (`±5% / 50 ms`), `STOP`, cập nhật trạng thái cho OLED Dashboard (`~100 ms`), thống kê gói SPI |
| `slave_handler` | Dev 2 (STM32) | `spi_proto`, `vcu_ctrl` | FSM phiên Slave, Idempotency (`has_last_seq` + cache response), phân biệt Write/Read theo `MOSI[0]` |
| `stm32_bsp` | Dev 2 (STM32) | `ring_buffer`, `slave_handler` | Bare-metal RCC 72 MHz, SysTick 1 ms, `TIM1_CH1` PWM (`BDTR.MOE=1`), `SPI1` Slave ISR (`SSM=0`, `RXNE+TXE+ERR`) + `EXTI4` `CS`, Software I2C + SSD1306 OLED (Kiểu A: đồng hồ bán nguyệt có kim quay + MSSV) |
| `tests` | QA / Test Engineer | Toàn bộ module lõi (chỉ đọc `.h`/`.c`) | CMake + CppUTest/CppUMock harness, HAL Mocks, Unit Tests, Loopback Fault-Injection Integration Tests, HIL Logic Analyzer verification |

---

## 4. Commands

```bash
# 1. Host Unit & Integration Tests (CppUTest + CppUMock)
cmake -S tests -B build/tests -G Ninja
cmake --build build/tests
ctest --test-dir build/tests --output-on-failure

# 2. MCU1 (ESP32 — ESP-IDF v5.x)
idf.py -C firmware/mcu1_esp32 set-target esp32
idf.py -C firmware/mcu1_esp32 build
idf.py -C firmware/mcu1_esp32 -p /dev/ttyUSB0 flash monitor

# 3. MCU2 (STM32F103C8T6 — Bare-metal arm-none-eabi-gcc)
cmake -S firmware/mcu2_stm32 -B build/stm32 -DCMAKE_TOOLCHAIN_FILE=firmware/mcu2_stm32/cmake/arm-none-eabi.cmake
cmake --build build/stm32
openocd -f interface/stlink.cfg -f target/stm32f1x.cfg -c "program build/stm32/mcu2_stm32.elf verify reset exit"
```

---

## 5. Project Structure

```text
.
├── SPEC.md                                 # Đặc tả nguồn sự thật duy nhất (bản V1.1)
├── README.md                               # Tổng quan dự án và phân quyền
├── docs/                                   # Tài liệu V-Model Gate 1..5 + SPEC.pdf + ảnh Logic Analyzer
├── shared/                                 # Thư viện C99 thuần dùng chung cho MCU1, MCU2 và Host Tests
│   ├── CMakeLists.txt
│   ├── include/                            # 6 Frozen logic contracts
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
├── hal/                                    # 7 HAL Interface Headers (Link-time seam)
│   ├── CMakeLists.txt
│   ├── common/
│   │   └── hal_time.h
│   ├── mcu1/
│   │   ├── hal_spi_master.h
│   │   ├── hal_console.h
│   │   └── hal_ble_notify.h
│   └── mcu2/
│       ├── hal_spi_slave.h
│       ├── hal_motor.h
│       └── hal_oled.h
├── firmware/
│   ├── mcu1_esp32/                         # ESP-IDF v5.x (NimBLE + VSPI + EXTI + Console)
│   │   ├── CMakeLists.txt
│   │   ├── sdkconfig.defaults
│   │   └── main/
│   └── mcu2_stm32/                         # Bare-metal STM32F103C8T6 (CMSIS + Register)
│       ├── CMakeLists.txt
│       ├── cmake/arm-none-eabi.cmake
│       ├── linker/stm32f103c8t6.ld
│       ├── startup/startup_stm32f103xb.s
│       ├── third_party/cmsis/
│       └── src/
│           ├── main.c
│           ├── bsp_rcc_systick.c/.h
│           ├── bsp_spi_slave.c/.h
│           └── bsp_motor_oled.c/.h         # TIM1 PWM + TB6612FNG + Soft-I2C SSD1306 Kiểu A
└── tests/                                  # CppUTest + CppUMock (tách unit_test_runner & integration_test_runner)
    ├── CMakeLists.txt
    ├── test_main.cpp
    ├── mocks/                              # 7 CppUMock implementations cho hal/**/*.h
    ├── unit/                               # Unit tests cho 6 module trong shared/
    └── integration/                        # fake_spi_wire + loopback fault-injection tests
```

---

## 6. Functional Requirements

### 6.1. Wireless Subsystem — BLE & PC Console (MCU1)
- **REQ-FUNC-001 (BLE Roles):** MCU1 chạy BLE Peripheral / Advertiser tên **`MINI_VCU_BLE`**. Smartphone chạy BLE Central / Scanner bằng **Simplicity Connect** (tương thích nRF Connect).
- **REQ-FUNC-002 (BLE GATT Service):** 1 Custom GATT Service gồm:
  - **Command Characteristic** (`Write` / `Write Without Response`): nhận chuỗi lệnh UTF-8 từ điện thoại.
  - **Status Characteristic** (`Read`, `Notify` — tùy chọn): trả kết quả ngắn gọn về điện thoại.
- **REQ-FUNC-003 (BLE Command Grammar):** Không phân biệt hoa/thường, tự cắt khoảng trắng đầu/cuối và `\r\n`; bộ parser **bắt buộc nhận `(const uint8_t *data, size_t len)`** (không giả định có ký tự `'\0'`):
  - `PING` — Kiểm tra kết nối SPI giữa MCU1 và MCU2.
  - `SPD <0..100>` — Đặt tốc độ động cơ mục tiêu theo % (VD `SPD 60`, `SPD 0`).
  - `SPD +` / `SPD -` — Tăng / giảm tốc độ mục tiêu mỗi bước `10%` (kẹp trong `0..100%`).
  - `STOP` — Dừng động cơ ngay lập tức về `0%` (Coast).
  - `STAT` — Đọc trạng thái hiện tại (`current_pct`, `target_pct`, `motor_state`, bộ đếm gói SPI OK/ERR).
- **REQ-FUNC-004 (Invalid Input, Queue & Re-advertising):**
  - Chuỗi sai cú pháp, tham số ngoài biên (`SPD 150`, `SPD -5`), hoặc `len > MAX_BLE_CMD_LEN (32 bytes)` → không gửi SPI, in báo lỗi cú pháp ra PC Console.
  - Hàng đợi lệnh tĩnh dung lượng `4` lệnh trên MCU1; nếu đầy thì từ chối lệnh mới và in `[WARN] BUSY` ra Console.
  - Tự động phát quảng bá BLE lại trong vòng `<= 1000 ms` sau khi điện thoại ngắt kết nối.
- **REQ-FUNC-005 (Structured PC Console Output):** In log kèm mốc `tick_ms` qua USB-UART0 (`115200 bps`) cho sự kiện BLE (`ADV_START`, `CONNECTED`, `DISCONNECTED`, `RX_CMD`), sự kiện SPI (`TX_REQ`, `RETRY`, `RX_ACK`, `RX_NACK`, `TIMEOUT`) và dòng kết quả chuẩn:
  - `[10240ms][RESULT] SEQ=5 CMD=SET_SPEED STATUS=ACK CUR=35% TGT=70% RTT=6ms`
  - `[12800ms][RESULT] SEQ=6 CMD=STOP STATUS=ACK CUR=0% STATE=STOP RTT=5ms`
  - `[13500ms][STAT]   SEQ=7 CUR=70% TGT=70% STATE=RUN RX_OK=12 RX_ERR=0 RTT=6ms`
  - `[15100ms][ERROR]  SEQ=8 CMD=SET_SPEED STATUS=NACK REASON=ERR_OUT_OF_RANGE`

### 6.2. Wired Physical & Driver Layer — SPI + Interrupt + Circular Buffer (Tiêu chuẩn 7–8đ)
- **REQ-FUNC-006 (SPI Bus & Handshake Configuration):** 5 dây tín hiệu (`SCK`, `MOSI`, `MISO`, `CS`, `SLAVE_RDY`) + `GND` chung:
  - **SPI Mode 0 (`CPOL=0, CPHA=0`)**, 8-bit, **MSB First**, Full-Duplex.
  - Tốc độ `SCK`: mặc định **`250 kHz`** (cấu hình biên dịch được trong `100 kHz – 1 MHz`).
  - `CS` (Active-Low): MCU1 điều khiển bằng tay (`spics_io_num = -1`), giữ trễ chuẩn bị tối thiểu **`>= 50 µs`** từ cạnh xuống `CS` tới xung `SCK` đầu tiên. Trên STM32F103, `PA4` cấu hình **Hardware NSS (`SSM=0`)** kết hợp `EXTI4` cạnh lên để phần cứng chốt bit MSB của `0xA5` tức thời.
  - `SLAVE_RDY` (Active-High): MCU2 Output Push-Pull (`PB0`, init `LOW`); MCU1 Input **Pull-Down** (`GPIO27`) + EXTI cạnh lên.
- **REQ-FUNC-007 (Interrupt-Driven SPI I/O):**
  - **MCU2 (STM32):** Bắt buộc dùng ngắt `SPI1_IRQn` (`RXNE`, `TXE`, `ERR`) từng byte nối trực tiếp Circular Buffer. Bật `TXEIE` khi chuẩn bị pha Read để nạp sớm byte thứ 2 vào TX buffer, tránh TX underrun; tắt `TXEIE` ngay nếu byte đầu `MOSI[0] == 0xA5` (Write Phase). Cấm polling `while` chờ cờ SPI trong luồng chính.
  - **MCU1 (ESP32):** Dùng giao dịch không chặn `spi_device_queue_trans()` + interrupt callback `post_cb` + thu hồi kết quả bằng `spi_device_get_trans_result()` (cấm `spi_device_polling_transmit`), kết hợp Circular Buffer đệm giữa tầng Protocol và SPI Driver.
- **REQ-FUNC-008 (Static Circular Buffer):**
  - Cấp phát tĩnh, dung lượng lũy thừa của 2 (tối thiểu `128 bytes`) cho TX và RX ở cả 2 MCU.
  - API tối thiểu: `init`, `push`, `pop`, `peek`, `is_empty`, `is_full`, `count`, `overflow_count`, `reset`.
  - Khi đầy: không ghi tràn bộ nhớ, drop byte mới và tăng `overflow_count`.

### 6.3. Custom Binary SPI Transaction Protocol (Tiêu chuẩn 9–10đ)
- **REQ-FUNC-009 (Binary Frame Layout):** Áp dụng thống nhất cho mọi gói `REQ`, `ACK`, `NACK`:

| STT | Trường | Kích thước | Chi tiết |
| :--- | :--- | :--- | :--- |
| 1 | **SOF** | 1 byte | `0xA5` — Start-of-Frame cố định (tránh trùng đường dây rảnh `0x00`/`0xFF`). |
| 2 | **VER_TYPE** | 1 byte | Bit `[7:4]`: Version (`0x1`). Bit `[3:0]`: Type (`0x1=REQ`, `0x2=ACK`, `0x3=NACK`). |
| 3 | **SEQ** | 1 byte | Số thứ tự giao dịch (`0..255`), tăng 1 mỗi giao dịch mới; `ACK`/`NACK` bắt buộc khớp `SEQ`. |
| 4 | **CMD** | 1 byte | Mã lệnh nghiệp vụ (`0x01..0x05`). |
| 5 | **LEN** | 1 byte | Độ dài Payload (`0` đến `MAX_PAYLOAD_LEN = 32`). |
| 6 | **PAYLOAD** | `LEN` bytes | Dữ liệu đi kèm (Big-Endian nếu có trường nhiều byte). |
| 7 | **CRC16** | 2 bytes | **CRC-16/CCITT-FALSE** (`Poly=0x1021`, `Init=0xFFFF`, `RefIn/Out=false`, `XorOut=0x0000`), Big-Endian, tính từ `SOF` đến hết `PAYLOAD`. |

  - *Kích thước khung:* Tối thiểu `7 bytes` (`LEN = 0`), tối đa `39 bytes` (`LEN = 32`).
  - *Pha Read cố định:* **`FIXED_READ_LEN = 16 bytes`** (mọi `ACK/NACK` V1.1 giới hạn `LEN <= 9 bytes` → tổng tối đa `16 bytes`; MCU2 đệm `0xFF` cho các byte dư sau `CRC16`).

- **REQ-FUNC-010 (Command & Error Code Table):**

| Mã `CMD` | Tên lệnh | `REQ` Payload | `ACK` Payload |
| :--- | :--- | :--- | :--- |
| `0x01` | `CMD_PING` | `LEN = 0` | `LEN = 1`: `[0x55]` |
| `0x02` | `CMD_SET_SPEED` | `LEN = 1`: `[target_pct]` (`0..100`) | `LEN = 2`: `[current_pct, target_pct]` |
| `0x03` | `CMD_STEP_SPEED` | `LEN = 1`: `[delta]` (`int8_t`, VD `+10` / `-10`) | `LEN = 2`: `[current_pct, target_pct]` |
| `0x04` | `CMD_STOP` | `LEN = 0` | `LEN = 2`: `[current_pct=0, motor_state=0]` |
| `0x05` | `CMD_GET_STAT` | `LEN = 0` | `LEN = 5`: `[current_pct, target_pct, motor_state, rx_ok_cnt, rx_err_cnt]` |

  - `motor_state`: `0 = MOTOR_STATE_STOP`, `1 = MOTOR_STATE_RUNNING`.
  - `rx_ok_cnt`, `rx_err_cnt`: bộ đếm 8-bit tự cuộn (`uint8_t`) số khung `REQ` hợp lệ và số khung lỗi (`CRC` / `VER` / `LEN` / `OVR`) trên MCU2.
  - `NACK` (`LEN = 1`: `[error_code]`): `0x01 ERR_CRC`, `0x02 ERR_UNSUPPORTED_VER`, `0x03 ERR_UNKNOWN_CMD`, `0x04 ERR_INVALID_LEN`, `0x05 ERR_OUT_OF_RANGE`, `0x06 ERR_BUSY`, `0x07 ERR_EXEC_FAILED`.

- **REQ-FUNC-011 (Phase Detection, Parser FSM & Resynchronization):**
  - Tại byte đầu của mỗi phiên `CS == LOW`, MCU2 kiểm tra `MOSI[0]`:
    - `MOSI[0] == 0xA5` → **Write Phase** (lệnh mới hoặc Retry — kể cả khi `SLAVE_RDY` đang `HIGH`).
    - `MOSI[0] == 0xFF` → **Read Phase** (Master đang đọc khung `ACK/NACK` đã nạp sẵn).
  - Parser FSM chạy ngoài ISR: chờ `SOF == 0xA5` → đọc header → chặn ngay nếu `VER != 0x1` hoặc `LEN > 32` → đọc payload → kiểm tra `CRC-16`.
  - Tại cạnh lên `CS`: MCU2 kéo `SLAVE_RDY = LOW`, tắt `TXEIE`, reset sạch FSM về chờ `SOF` và đồng bộ xả shift register SPI (`SPE=0` → `SPE=1`) trước khi chuẩn bị phiên mới.
  - Ở pha Read, nếu MCU1 nhận byte đầu khác `0xA5` (VD `0xFF`/`0x00` do đứt dây MISO), hủy đọc ngay và kích hoạt Retry.

- **REQ-FUNC-012 (Timeout, Retry & First-Packet-Safe Idempotency):**
  - MCU1 chờ `SLAVE_RDY == HIGH` tối đa `300 ms`. Nếu timeout hoặc khung Read sai `CRC-16`/lệch `SEQ`, gửi lại `REQ` **giữ nguyên `SEQ` cũ** tối đa `2 lần` (tổng 3 lần thử) trước khi báo `[ERROR]` ra Console.
  - **Idempotency an toàn trên MCU2:** Lưu `bool has_last_seq` (khởi tạo `false`), `uint8_t last_seq`, và bản sao khung phản hồi gần nhất. Chỉ coi là gói trùng khi **`has_last_seq == true && req.seq == last_seq`** (tránh lỗi với gói đầu tiên `SEQ = 0` khi vừa boot). Khi trùng, không thực thi lại lệnh mà trả khung phản hồi đã cache (bảo vệ `CMD_STEP_SPEED` không bị cộng dồn thành `+20%`).

### 6.4. Motor Control & OLED Car Speedometer Dashboard (MCU2)
- **REQ-FUNC-013 (Motor DC PWM Control & Smooth Slew-Rate Ramp):**
  - PWM `10 kHz` trên `PA8` (`TIM1_CH1` — bắt buộc bật `TIM1->BDTR |= TIM_BDTR_MOE`) điều khiển TB6612FNG (`STBY = PB11 HIGH`, quay thuận `AIN1=1, AIN2=0`).
  - **Slew-Rate Ramp:** cập nhật `current_pct` từng bước `±5%` mỗi `50 ms` tiến dần về `target_pct` (từ `0% → 100%` trong `1.0 s`, giúp cả động cơ lẫn kim đồng hồ tốc độ trên OLED tăng/giảm êm từ từ như xe hơi thật).
  - Khi `current_pct == 0 && target_pct == 0` → chuyển về **Coast (`AIN1=0, AIN2=0, PWMA=0`)** và `motor_state = MOTOR_STATE_STOP`.
  - `CMD_STOP`: đặt ngay `target_pct = 0`, `current_pct = 0`, chuyển về **Coast** ngay lập tức.
  - `target_pct > 100` → trả `NACK (ERR_OUT_OF_RANGE)`.
- **REQ-FUNC-014 (OLED SSD1306 I2C — Kiểu A: Bảng đồng hồ tốc độ bán nguyệt có kim quay & MSSV):**
  - Điều khiển trực tiếp bởi MCU2 (STM32F103 Bare-metal) qua **Software I2C Open-Drain** trên `PB6 (SCL)` và `PB7 (SDA)` (đúng chân phần cứng I2C1 để không cần hàn lại mạch đục lỗ nếu muốn chuyển đổi, đồng thời tránh hoàn toàn errata I2C1 của dòng F103).
  - **Màn hình chào (Splash Screen — `2000 ms` lúc khởi động):** Hiển thị tiêu đề `MINI-VCU SPI` và đầy đủ **MSSV của cả 3 thành viên** (khai báo tập trung bằng macro để dễ cấu hình).
  - **Màn hình đồng hồ chính (Kiểu A — Classic Car Speedometer, `128×64`):**
    - Hàng trên (`y = 0..11`): Hiển thị MSSV nhóm (cố định rút gọn hoặc luân phiên từng thành viên mỗi `3000 ms`).
    - Vùng đồng hồ (`y = 12..63`): Cung bán nguyệt + vạch chia `0 / 60 / 120`, **kim đồng hồ quay mượt theo `current_pct` sử dụng bảng tra tọa độ tĩnh 21 điểm (`0%, 5%, ..., 100%`, không dùng `float`/`sin`/`cos`)** kết hợp thuật toán vẽ đường thẳng **Bresenham**.
    - Ở tâm cung hiển thị số tốc độ quy đổi tuyến tính `0..120 km/h` (`kmh = (uint16_t)current_pct * 120U / 100U`), giá trị `%` mục tiêu/hiện tại và trạng thái `RUN` / `STOP`.
  - **Kỷ luật thời gian thực:** Chỉ cập nhật màn hình OLED trong vòng `main()` khi dữ liệu thay đổi (`oled_dirty = true`, tối đa mỗi `100 ms` `~10 FPS`) và **sau khi đã nạp `ACK` kéo `SLAVE_RDY = HIGH`**; trong lúc vẽ OLED, ngắt `SPI1_IRQn` vẫn hoạt động bình thường không mất byte.

---

## 7. Hardware Constraints & Pinout (Finalized — Mạch đục lỗ)

| Thông số | MCU1 (ESP32-WROOM-32 — Master) | MCU2 (STM32F103C8T6 — Slave Bare-metal) |
| :--- | :--- | :--- |
| **Chip / Board** | ESP32-WROOM-32 DevKit v1 (240 MHz, 3.3V) | STM32F103C8T6 Blue Pill (72 MHz, 3.3V) |
| **SPI Bus (`Mode 0`)** | VSPI: `SCK=GPIO18`, `MOSI=GPIO23`, `MISO=GPIO19`, `CS=GPIO5` | SPI1 (`SSM=0`): `SCK=PA5`, `MOSI=PA7`, `MISO=PA6`, `CS=PA4` (+ `EXTI4`) |
| **Handshake `SLAVE_RDY`** | `GPIO27` (Input Pull-Down + EXTI Rising) | `PB0` (Output Push-Pull, Init `LOW`) |
| **Console / Debug** | USB-UART0 (`GPIO1/GPIO3`, 115200 bps) | SWD (`PA13/PA14`, ST-Link V2) |
| **Motor Driver TB6612FNG** | N/A | `PWMA=PA8` (`TIM1_CH1`, 10 kHz), `AIN1=PB1`, `AIN2=PB10`, `STBY=PB11` |
| **Nguồn Motor (`VMOT`)** | N/A | Nguồn rời `5V–12V` tách khỏi logic `3.3V`, tụ `470 µF // 100 nF` sát `VMOT`, chung `GND` |
| **OLED 0.96" SSD1306 I2C** | N/A | `SCL=PB6`, `SDA=PB7` (3.3V, Software I2C Open-Drain, trở kéo lên sẵn trên module OLED) |

---

## 8. Code Style & Embedded Constraints
- **Deterministic Static Memory:** Cấm `malloc`/`calloc`/`free` trong toàn bộ code production (`shared/` và `firmware/`) sau pha khởi tạo.
- **ISR Discipline:** ISR chỉ đọc/ghi thanh ghi SPI, push/pop `ring_buffer`, hoặc đặt cờ `volatile`/signal FreeRTOS. Cấm chạy parser, tính CRC, vẽ OLED hay `printf` trong ISR.
- **SPI Fault Recovery:** Bắt buộc xử lý và xóa sạch cờ `OVR` (đọc `DR` rồi `SR`) và `MODF` trên STM32 để không treo ngắt khi rút/cắm dây nóng hoặc nhiễu motor.
- **Zero Floating-Point trên STM32F103:** Toàn bộ tính toán tốc độ `km/h` và tọa độ kim đồng hồ dùng số nguyên (`uint16_t` / `int8_t` + Lookup Table) để tránh kéo thư viện soft-float nặng Flash.
- **C/C++ Interop & Compiler Cleanliness:**
  - Code lõi viết bằng C99 chuẩn (`stdint.h`, `stdbool.h`, `stddef.h`), bọc `extern "C"` trong mọi file `.h`.
  - Biên dịch 0 warning với `-Wall -Wextra -Werror` trên Host Test và `-Wall -Wextra` trên cross-compiler.

---

## 9. Testing Strategy (CppUTest + CppUMock + HIL)
1. **Level 1 — Host Unit Tests (`unit_test_runner`, CppUTest + CppUMock, 0 memory leaks):**
   - `ring_buffer`: init/capacity power-of-2, push/pop/peek, wrap-around, overflow policy, reset.
   - `spi_proto`: vectơ chuẩn `CRC-16/CCITT-FALSE` (`"123456789"` → `0x29B1`), encode/decode 5 mã `CMD` & `NACK`, bỏ qua rác `0x00`/`0xFF`, bắt lỗi `VER`/`LEN`/`CRC`, reset FSM.
   - `ble_cmd_parser`: parse buffer không có `'\0'`, hoa/thường/khoảng trắng, từ chối vượt `32 bytes` và tham số ngoài biên (`SPD 150`, `SPD -5`, `FOO`).
   - `vcu_ctrl` (mock `hal_motor.h` & `hal_oled.h` bằng CppUMock): ramp `±5% / 50 ms`, kẹp biên `SPD +`/`-` (`0..100%`), `CMD_STOP` về Coast ngay, kích gọi `hal_oled_render_speed()` mỗi `100 ms` chỉ khi tốc độ thay đổi, xử lý wraparound `uint32_t`.
   - `master_session` & `slave_handler`: luồng 2-pha Write/Read, queue `4` lệnh + `BUSY`, timeout `300 ms`, retry `2 lần` giữ nguyên `SEQ`, kiểm tra gói đầu `SEQ = 0` (`has_last_seq == false`), idempotency `CMD_STEP_SPEED` (retry không tăng thành `+20%`).
2. **Level 2 — Host Integration & Fault-Injection Tests (`integration_test_runner`, `fake_spi_wire`):**
   - Tách riêng binary khỏi `unit_test_runner` để không đụng Link-time seam giữa `mocks/` và `fake_spi_wire`.
   - Nối vòng `ble_cmd_parser` → `master_session` ↔ `slave_handler` ↔ `vcu_ctrl`: chạy đủ 5 lệnh, lật 1 bit CRC (xác nhận Retry + Idempotency), race condition Retry trùng `SLAVE_RDY == HIGH`, đứt dây `MISO` rồi nối lại.
3. **Level 3 — Hardware-in-the-Loop (HIL) & Demo Acceptance:**
   - Logic Analyzer 5 kênh (`SCK`, `MOSI`, `MISO`, `CS`, `SLAVE_RDY`) xác nhận Mode 0, trễ `CS >= 50 µs`, `FIXED_READ_LEN = 16 bytes`, đúng khung `REQ`/`ACK`/`NACK` và `CRC-16`.
   - Kịch bản demo thực tế với Simplicity Connect: bật nguồn thấy màn hình chào đủ MSSV 3 thành viên → gửi `PING` → `SPD 60` (motor & kim đồng hồ OLED tăng từ từ lên `72 km/h`) → `SPD +` (lên `70%` / `84 km/h`) → `SPD 150` (Console báo lỗi cú pháp / ngoài biên) → `STAT` (in tốc độ và bộ đếm gói OK) → `STOP` (dừng ngay về `0 km/h`) → rút/cắm dây `MISO` (xác nhận Retry/Timeout sạch + tự phục hồi).

---

## 10. Boundaries
- **Always do:**
  - Chạy toàn bộ Host Tests (`ctest`: cả `unit_test_runner` và `integration_test_runner`) đạt 100% pass và `0 memory leaks` trước khi merge PR.
  - Mọi module lõi trong `shared/` chỉ gọi xuống phần cứng qua 7 header trong `hal/`.
  - Cập nhật `SPEC.md` trước nếu thay đổi bảng lệnh, cấu trúc khung SPI, hoặc sơ đồ chân.
- **Never do:**
  - Dùng STM32 HAL/LL hoặc Arduino framework cho MCU2 (STM32F103C8T6).
  - Dùng `malloc`/`free` hoặc vòng lặp blocking polling SPI (`spi_device_polling_transmit`, `while (!(SPI1->SR & ...))` kéo dài ở luồng chính).
  - Chạy parser, CRC, vẽ OLED hoặc `printf` trong ISR.
  - Cấp nguồn motor `VMOT` trực tiếp từ chân 3.3V/5V của ESP32 hoặc STM32.

---

## 11. Success Criteria (Mục tiêu hoàn thành trong 2 tuần)
1. 100% bài test CppUTest/CppUMock (`unit_test_runner` + `integration_test_runner`) pass với `0 memory leaks` và `0 compiler warnings`.
2. Trên mạch thật (mạch đục lỗ), độ trễ end-to-end từ lúc gửi lệnh trên Simplicity Connect đến khi in `[RESULT]` trên PC Console `<= 500 ms` (không retry).
3. Chụp được dạng sóng Logic Analyzer 5 kênh chứng minh SPI Mode 0, `CS setup >= 50 µs`, khung `REQ` và `ACK/NACK` đúng `CRC-16`.
4. Động cơ DC tăng/giảm tốc mượt theo ramp `±5% / 50 ms`, đồng thời OLED SSD1306 (Kiểu A) hiển thị rõ MSSV nhóm và kim đồng hồ tốc độ quay mượt tương ứng `0..120 km/h` không gây mất gói SPI.
5. Vượt qua trọn vẹn kịch bản demo: đủ 5 lệnh qua BLE, xử lý lỗi cú pháp/NACK, và rút nóng dây `MISO` rồi cắm lại tự phục hồi không cần bấm reset 2 MCU.
