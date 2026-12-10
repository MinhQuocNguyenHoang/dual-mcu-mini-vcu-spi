# Spec: Dual-MCU Smart Environmental Node — BLE-to-SPI Sensor Telemetry & Alert System (V2.0)

## 1. Objective
Thiết kế và xây dựng hệ thống **Dual-MCU giám sát nhiệt độ/độ ẩm (AHT20), hiển thị OLED SSD1306 và điều khiển cảnh báo qua BLE → SPI** cho đồ án môn *Giao tiếp và thu thập dữ liệu máy tính* (**thời lượng 2 tuần**, mục tiêu điểm **9–10/10 + Bonus**):

- **Bối cảnh ứng dụng thực tiễn (Bonus):** Người dùng dùng điện thoại (app **Simplicity Connect**) kết nối BLE với **MCU1 (ESP32)** để đọc dữ liệu cảm biến nhiệt độ/độ ẩm theo thời gian thực, thay đổi chu kỳ lấy mẫu (`RATE`), cài đặt ngưỡng cảnh báo nhiệt độ (`TH`), điều khiển chế độ đèn cảnh báo (`LED`), và chạy trực tiếp bộ lệnh kiểm thử giao thức (`TEST ...`). **MCU1** đóng gói lệnh theo giao thức nhị phân SPI tự thiết kế gửi sang **MCU2 (STM32F103C8T6 Bare-metal)**. **MCU2** đọc cảm biến **AHT20**, cập nhật màn hình **OLED SSD1306** (dùng **chung 1 bus I2C `PB6/PB7`**), điều khiển LED cảnh báo và trả gói `ACK/NACK` ngược về **MCU1**. Cả 2 MCU đều xuất log chi tiết ra PC Serial Console để đối chiếu trực tiếp khi demo.
- **Đáp ứng trọn vẹn thang điểm giảng viên:**
  - *Phần không dây (BLE):* ESP32 chạy BLE Advertiser (`MINI_ENV_BLE`), smartphone dùng **Simplicity Connect** làm Scanner gửi lệnh điều khiển, nhận kết quả và in ra PC Console.
  - *Mức 7–8đ (Bắt buộc):* Truyền thông có dây **SPI** giữa 2 MCU sử dụng **Interrupt** và **Circular Buffer** tự cài đặt.
  - *Mức 9–10đ (Nâng cao):* **Custom Binary SPI Transaction Protocol** (tham khảo tư duy framing & kiểm tra lỗi từ *UART: A Hardware Communication Protocol* — Analog Devices, Analog Dialogue Vol. 54, No. 4): `SOF`, `VER_TYPE`, `SEQ`, `CMD`, `LEN`, `PAYLOAD`, `CRC-16/CCITT-FALSE`, `ACK/NACK`, `Timeout/Retry`, Idempotency theo `SEQ`, phân biệt pha Write/Read theo `MOSI[0]`, kèm **bộ lệnh Fault Injection (`TEST CRC`, `TEST IDEMP`, `TEST NOISE`, `TEST VER`, `TEST CMD`, `TEST BURST`)** để chứng minh trực tiếp trên log 2 MCU.

---

## 2. System Topology & End-to-End Flow

### 2.1. Sơ đồ kiến trúc hệ thống (System Topology)

```mermaid
flowchart LR
    PHONE["Smartphone\n(Simplicity Connect BLE Scanner)"]
    PC1["PC Console 1\n(ESP32 USB-UART0, 115200)"]
    PC2["PC Console 2\n(STM32 PA9 -> USB-TTL, 115200)"]

    subgraph MCU1["MCU1: ESP32-WROOM-32 (ESP-IDF v5.x)"]
        BLE["NimBLE Advertiser\nMINI_ENV_BLE"]
        CORE1["ble_cmd_parser + master_session\n+ spi_proto (CRC-16, Retry, TEST)"]
        SPIM["VSPI Master (250 kHz, Mode 0)\nqueue_trans + TX/RX RingBuffer"]
        BLE --> CORE1 --> SPIM
    end

    subgraph MCU2["MCU2: STM32F103C8T6 (100% Bare-metal)"]
        SPIS["SPI1 Slave ISR + EXTI4 (CS)\nTX/RX RingBuffer + PB0 SLAVE_RDY"]
        CORE2["slave_handler (Idempotency)\n+ spi_proto + env_ctrl"]
        I2CBUS["Shared Soft-I2C Bus\nPB6 (SCL) / PB7 (SDA)"]
        SPIS --> CORE2 --> I2CBUS
    end

    AHT["AHT20 Sensor\n(I2C Addr: 0x38, 3.3V)"]
    OLED["OLED SSD1306 128x64\n(I2C Addr: 0x3C, 3.3V)"]
    LED["Alert LED\n(PC13 Onboard / PB1 Ext)"]

    PHONE <-->|"BLE GATT Write / Notify"| BLE
    CORE1 -->|"Structured Log"| PC1
    SPIM <-->|"SCK, MOSI, MISO, CS, SLAVE_RDY + GND"| SPIS
    I2CBUS <--> AHT
    I2CBUS --> OLED
    CORE2 --> LED
    CORE2 -->|"USART1 TX Log"| PC2
```

### 2.2. Lưu đồ chu trình giao dịch SPI 2 pha (End-to-End Sequence)

```mermaid
sequenceDiagram
    participant Phone as Smartphone (Simplicity Connect)
    participant ESP as MCU1 (ESP32 Master)
    participant STM as MCU2 (STM32 Slave)
    participant I2C as Shared I2C (AHT20 + OLED)
    participant PC as Dual PC Console

    Phone->>ESP: BLE GATT Write ("READ" / "TH 30" / "TEST CRC")
    ESP->>PC: [Console 1] [BLE] RX_CMD -> [TX_REQ] SEQ=k
    Note over ESP: ble_cmd_parse() -> spi_proto_encode() -> TX RingBuffer

    rect rgb(235, 245, 255)
        Note over ESP,STM: Pha 1: SPI Write Phase (MOSI[0] = 0xA5)
        ESP->>STM: Pull CS LOW (delay 60 us)
        ESP->>STM: Clock REQ frame [0xA5, VER_TYPE, SEQ, CMD, LEN, PAYLOAD, CRC16]
        STM-->>STM: SPI1_IRQn (RXNE) pushes bytes into RX RingBuffer
        ESP->>STM: Release CS HIGH (triggers STM32 EXTI4)
    end

    STM->>STM: FSM Parser checks SOF/VER/LEN/CRC16 & Idempotency (SEQ)
    STM->>I2C: Update/Read AHT20 (0x38) & mark OLED (0x3C) dirty
    STM->>PC: [Console 2] [SPI_RX] SEQ=k CRC=OK -> EXEC -> TX_ACK
    STM->>STM: Preload 0xA5 into SPI1->DR, enable TXEIE
    STM->>ESP: Pull SLAVE_RDY HIGH (PB0 -> GPIO27 EXTI Rising)

    rect rgb(235, 255, 240)
        Note over ESP,STM: Pha 2: SPI Read Phase (FIXED_READ_LEN = 16 bytes, MOSI[0] = 0xFF)
        ESP->>STM: Pull CS LOW (delay 60 us)
        ESP->>STM: Clock 16 dummy bytes (0xFF)
        STM->>ESP: MISO returns ACK/NACK frame + 0xFF padding
        ESP->>STM: Release CS HIGH -> EXTI4 sets SLAVE_RDY LOW & resets FSM
    end

    ESP->>ESP: Verify SOF, CRC16, SEQ (Retry up to 2x on Timeout/CRC/BUSY)
    ESP->>PC: [Console 1] [RESULT] SEQ=k STATUS=ACK T=28.5C H=65.4% RTT=6ms
    ESP-->>Phone: BLE Notify ("T=28.5C H=65.4% OK")
```

**Tóm tắt chu trình 3 bước:**
1. **Nhận lệnh BLE:** Smartphone kết nối `MINI_ENV_BLE` và ghi chuỗi UTF-8 (VD `READ`, `RATE 2000`, `TH 30`, `TEST CRC`) vào Command Characteristic.
2. **Pha Write (MCU1 → MCU2):**
   - MCU1 kiểm tra cú pháp qua `ble_cmd_parse(data, len)`. Nếu là lệnh nghiệp vụ, đóng gói khung `REQ` (`SOF=0xA5`, `SEQ` tăng dần); nếu là lệnh `TEST ...`, MCU1 chủ động tạo khung thử nghiệm (lật bit CRC, gửi rác trước `SOF`, lặp `SEQ`, sai `VER`/`CMD`, hoặc bắn burst).
   - MCU1 kéo `CS` xuống `LOW` (giữ trễ `>= 50 µs`), truyền khung không chặn (`spi_device_queue_trans` + `post_cb` + `spi_device_get_trans_result`) qua TX Circular Buffer, rồi nhả `CS` lên `HIGH`.
   - MCU2 nhận từng byte trong `SPI1_IRQn` (`RXNE`) vào RX Circular Buffer; byte đầu `MOSI[0] == 0xA5` xác nhận **Write Phase** (tắt `TXEIE`). Vòng `main()` chạy FSM parser kiểm tra `SOF`, `VER`, `LEN`, `CRC-16`.
3. **Thực thi & Pha Read (MCU2 → MCU1):**
   - MCU2 kiểm tra Idempotency (`has_last_seq && req.seq == last_seq`), thực thi lệnh trên `env_ctrl`, đóng gói `ACK`/`NACK` vào TX Circular Buffer, xả shift register SPI (`SPE=0→1`), nạp trước byte `0xA5` vào `SPI1->DR`, bật `TXEIE`, rồi kéo `SLAVE_RDY = HIGH`.
   - MCU1 bắt ngắt `SLAVE_RDY` cạnh lên, kéo `CS = LOW` (`>= 50 µs`), clock cố định **`FIXED_READ_LEN = 16 bytes`** dummy `0xFF` để đọc phản hồi về RX Circular Buffer, nhả `CS = HIGH`.
   - Tại cạnh lên `CS`, `EXTI4` của MCU2 kéo `SLAVE_RDY = LOW`, tắt `TXEIE`, reset sạch parser FSM.
   - MCU1 kiểm tra `SEQ` và `CRC-16`:
     - Nếu `ACK` hợp lệ → in `[RESULT]`/`[STAT]` ra Console + BLE Notify.
     - Nếu `NACK(ERR_CRC)` hoặc `NACK(ERR_BUSY)` hoặc lỗi CRC/Timeout → **tự động Retry tối đa 2 lần giữ nguyên `SEQ`**.
     - Nếu `NACK` lỗi logic (`ERR_UNSUPPORTED_VER`, `ERR_UNKNOWN_CMD`, `ERR_INVALID_LEN`, `ERR_OUT_OF_RANGE`) → không Retry, in `[ERROR]` ngay.
   - Song song trên MCU2, vòng `main()` tự động đọc **AHT20** định kỳ theo `sample_rate_ms` (`500..10000 ms`), cập nhật LED cảnh báo nếu `temp_x10 >= thresh_c * 10`, vẽ lại **OLED** khi dữ liệu thay đổi và in log qua **USART1 (`PA9`)** mà không chặn ngắt SPI.

---

## 3. Tech Stack & Module Ownership (Nhóm 3 người — 2 tuần)

### Tech Stack
| Thành phần | Công nghệ / Công cụ |
| :--- | :--- |
| **MCU1 Firmware** | ESP32-WROOM-32, **ESP-IDF v5.x**, NimBLE BLE Stack, VSPI Master (interrupt/queue mode), FreeRTOS |
| **MCU2 Firmware** | STM32F103C8T6 (72 MHz), **Bare-metal C99 (CMSIS + Register-level)**, `arm-none-eabi-gcc` |
| **Shared Core Libraries** | Portable C99 (`stdint.h`, `stdbool.h`, `stddef.h`), zero vendor dependencies |
| **Testing & Verification** | **Host Self-Test C99 thuần (`tests/host/test_core.c`, 0 thư viện ngoài)** + **Python HIL Monitor (`tests/hil/hil_test_runner.py`)** + **Simplicity Connect + Dual Serial Console** |

### Phân chia quyền sở hữu (Nhóm 3 người)
| Thành viên | Phạm vi sở hữu | Trách nhiệm chính |
| :--- | :--- | :--- |
| **Dev 1 (MCU1 — ESP32)** | `shared/*/spi_proto.*`, `shared/*/ble_cmd_parser.*`, `shared/*/master_session.*`, `hal/common/hal_time.h`, `hal/mcu1/*`, `firmware/mcu1_esp32/` | NimBLE `MINI_ENV_BLE`, parser 7 lệnh nghiệp vụ + 6 lệnh `TEST`, SPI Master FSM + Retry/Fault Injection, Console 1 |
| **Dev 2 (MCU2 — STM32)** | `shared/*/ring_buffer.*`, `shared/*/slave_handler.*`, `shared/*/env_ctrl.*`, `hal/mcu2/*`, `firmware/mcu2_stm32/` | Circular Buffer SPSC, SPI1 Slave ISR + `EXTI4`, Soft-I2C chung cho AHT20 (`0x38`) & OLED (`0x3C`), Alert LED, `USART1` Console 2 |
| **Dev 3 (QA / Test Engineer)** | `tests/host/`, `tests/hil/`, kịch bản kiểm thử & báo cáo test | Viết & mở rộng `test_core.c` (C99 thuần kiểm tra `ring_buffer`, `spi_proto`, `ble_cmd_parser`, `slave_handler`, `env_ctrl`), viết script Python `hil_test_runner.py` đọc log 2 MCU & chấm báo cáo tự động, thực hiện kiểm thử BLE (Simplicity Connect) + 6 lệnh `TEST` Fault-Injection + tổng hợp bằng chứng log cho báo cáo |

---

## 4. Hardware Pinout & Shopping List (Mạch đục lỗ / Breadboard — Toàn bộ 3.3V)

### 4.1. Danh sách linh kiện cần mua (BOM siêu gọn)
| STT | Linh kiện | SL | Ghi chú |
| :-: | :--- | :-: | :--- |
| 1 | **ESP32-WROOM-32 DevKit v1** + cáp USB dữ liệu | 1 | MCU1 (BLE + SPI Master + Console 1) |
| 2 | **STM32F103C8T6 Blue Pill** | 1 | MCU2 (SPI Slave + I2C + Console 2) |
| 3 | **Mạch nạp ST-Link V2** | 1 | Nạp & debug STM32 qua SWD (`PA13/PA14`) |
| 4 | **Cảm biến AHT20 (module I2C 3.3V)** | 1 | Địa chỉ cố định `0x38`, chung bus I2C với OLED |
| 5 | **OLED 0.96" SSD1306 128×64 I2C (4 chân)** | 1 | Địa chỉ `0x3C`, chung bus I2C với AHT20 |
| 6 | **Mạch USB-TTL (CP2102 hoặc CH340, chọn mức 3.3V)** | 1 | Xem log Console 2 của STM32 (`PA9`) song song ESP32 |
| 7 | **Bo đục lỗ (hoặc Breadboard) + Header cái + Dây jumper** | 1 bộ | Nối 6 dây SPI/GND + 4 dây I2C chung |
| 8 | *(Tùy chọn)* **1 LED đỏ 5mm + trở 330Ω** *(hoặc Buzzer 3.3V)* | 1 | Nối `PB1` cho nổi bật hơn LED onboard `PC13` |
| 9 | *(Dự phòng)* **2 điện trở 4.7kΩ** | 2 | Dự phòng pull-up I2C nếu module AHT20/OLED không có sẵn |

> **Xác nhận dùng chung 1 bus I2C trên STM32F103C8T6:**
> - **Hoàn toàn đủ và tối ưu:** AHT20 (`0x38`) và OLED SSD1306 (`0x3C`) khác địa chỉ nên mắc song song chung 2 chân **`PB6 (SCL)`** và **`PB7 (SDA)`**.
> - **Nguồn chung 3.3V sạch:** Cả AHT20 (~1 mA) và OLED (~20 mA) đều cấp `3.3V` từ chân `3V3` của Blue Pill. Không cần nguồn rời 5V–12V hay IC cầu H.
> - **Lưu ý bắt buộc khi đấu dây:** Nối **chung dây `GND`** giữa ESP32, STM32 Blue Pill và USB-TTL; giữ dây SPI ngắn (`<= 15 cm`) để sóng sạch ở `250 kHz`.

### 4.2. Sơ đồ đấu chân chốt (Finalized Pinout)

| Nhóm tín hiệu | MCU1 (ESP32-WROOM-32) | MCU2 (STM32F103C8T6) | Ngoại vi / Ghi chú |
| :--- | :--- | :--- | :--- |
| **SPI SCK** | `GPIO18` (VSPI) | `PA5` (SPI1_SCK) | Mode 0 (`CPOL=0, CPHA=0`), `250 kHz` |
| **SPI MOSI** | `GPIO23` (VSPI) | `PA7` (SPI1_MOSI) | Master → Slave |
| **SPI MISO** | `GPIO19` (VSPI) | `PA6` (SPI1_MISO) | Slave → Master |
| **SPI CS** | `GPIO5` (Manual Output) | `PA4` (SPI1_NSS + `EXTI4`) | Active-Low, setup delay `>= 50 µs` (`60 µs`) |
| **SLAVE_RDY** | `GPIO27` (Input Pull-Down + EXTI Rising) | `PB0` (Output Push-Pull) | Active-High, init `LOW` |
| **Common GND** | `GND` | `GND` | Nối chung cả ESP32, STM32, USB-TTL |
| **Shared I2C SCL** | — | `PB6` (Soft-I2C Open-Drain) | Nối song song `SCL` của **AHT20 (`0x38`)** & **OLED (`0x3C`)** |
| **Shared I2C SDA** | — | `PB7` (Soft-I2C Open-Drain) | Nối song song `SDA` của **AHT20 (`0x38`)** & **OLED (`0x3C`)** |
| **Alert LED** | — | `PC13` (Onboard, Active-Low) + `PB1` (Ext, Active-High) | Sáng khi quá ngưỡng `T >= TH` (chế độ `AUTO`) hoặc `LED ON` |
| **PC Console 1** | USB-UART0 (`115200 bps`) | — | Log BLE, SPI Master, Kết quả, Báo cáo Test |
| **PC Console 2** | — | `PA9` (`USART1_TX`, `115200 bps`) | Nối vào chân `RXD` của USB-TTL (cùng `GND`) |
| **Flash / Debug** | USB | `PA13 (SWDIO)`, `PA14 (SWCLK)` | Nạp bằng ST-Link V2 |

---

## 5. Project Structure (V2.0)

```text
.
├── SPEC.md                                 # Đặc tả nguồn sự thật duy nhất (V2.0)
├── README.md                               # Hướng dẫn build, pinout & phân công
├── docs/                                   # Tài liệu thiết kế V-Model + hướng dẫn vấn đáp
├── shared/                                 # Thư viện C99 thuần dùng chung MCU1, MCU2 và Host Self-Test
│   ├── CMakeLists.txt
│   ├── include/
│   │   ├── ring_buffer.h                   # Dev 2: Static SPSC Circular Buffer (>= 128 B)
│   │   ├── spi_proto.h                     # Dev 1: Custom Binary SPI Protocol V2.0 + CRC-16
│   │   ├── ble_cmd_parser.h                # Dev 1: Parse 7 lệnh nghiệp vụ + 6 lệnh TEST
│   │   ├── master_session.h                # Dev 1: SPI Master 2-pha FSM + Retry + Fault Injection
│   │   ├── slave_handler.h                 # Dev 2: SPI Slave FSM + Idempotency cache
│   │   └── env_ctrl.h                      # Dev 2: AHT20 sampling + Threshold Alert + LED + OLED + Stat
│   └── src/
│       ├── ring_buffer.c
│       ├── spi_proto.c
│       ├── ble_cmd_parser.c
│       ├── master_session.c
│       ├── slave_handler.c
│       └── env_ctrl.c
├── hal/                                    # Header giao diện phần cứng (Link-Time Seam)
│   ├── CMakeLists.txt
│   ├── common/
│   │   └── hal_time.h                      # Dev 1: uint32_t hal_time_get_ms(void)
│   ├── mcu1/
│   │   ├── hal_spi_master.h                # Dev 1: VSPI non-blocking + CS + SLAVE_RDY + RB
│   │   ├── hal_console.h                   # Dev 1: PC Console 1 (USB-UART0)
│   │   └── hal_ble_notify.h                # Dev 1: BLE Status Characteristic Notify
│   └── mcu2/
│       ├── hal_spi_slave.h                 # Dev 2: SPI1 Slave ISR + TX/RX RB + SLAVE_RDY
│       ├── hal_aht20.h                     # Dev 2: Đọc nhiệt độ/độ ẩm AHT20 (số nguyên x10)
│       ├── hal_oled.h                      # Dev 2: Hiển thị OLED 128x64 (T, H, TH, Alert, MSSV)
│       ├── hal_led.h                       # Dev 2: Điều khiển LED cảnh báo (PC13 / PB1)
│       └── hal_uart_log.h                  # Dev 2: In log STM32 ra USART1 (PA9)
├── firmware/
│   ├── mcu1_esp32/                         # ESP-IDF v5.x (NimBLE + VSPI + EXTI + Console 1)
│   │   ├── CMakeLists.txt
│   │   ├── sdkconfig.defaults
│   │   └── main/
│   │       ├── app_main.c
│   │       ├── ble_gatt_svc.c/.h
│   │       ├── esp32_spi_hal.c/.h
│   │       └── esp32_console.c/.h
│   └── mcu2_stm32/                         # Bare-metal STM32F103C8T6 (CMSIS + Register)
│       ├── CMakeLists.txt
│       ├── cmake/arm-none-eabi.cmake
│       ├── linker/stm32f103c8t6.ld
│       ├── startup/startup_stm32f103xb.s
│       ├── third_party/cmsis/
│       └── src/
│           ├── main.c
│           ├── bsp_rcc_systick.c/.h        # Clock 72 MHz + SysTick 1 ms
│           ├── bsp_spi_slave.c/.h          # SPI1 Slave ISR + EXTI4 (CS) + PB0 (SLAVE_RDY)
│           ├── bsp_i2c_bus.c/.h            # Shared Soft-I2C Open-Drain (PB6 SCL / PB7 SDA)
│           ├── bsp_aht20.c/.h              # Driver AHT20 (0x38), chuyển đổi số nguyên 0 float
│           ├── bsp_oled_led.c/.h           # Driver SSD1306 (0x3C) + LED PC13/PB1
│           └── bsp_uart_log.c/.h           # USART1 TX (PA9, 115200 bps) cho Console 2
└── tests/                                  # Kiểm thử gọn nhẹ (không dùng CppUTest)
    ├── host/
    │   └── test_core.c                     # Self-test C99 thuần (assert, biên dịch 1 lệnh gcc)
    └── hil/
        ├── hil_test_runner.py              # Script Python đọc log song song 2 MCU & tổng hợp báo cáo
        └── requirements.txt
```

---

## 6. Functional Requirements

### 6.1. Wireless Subsystem — BLE & PC Console 1 (MCU1)
- **REQ-FUNC-001 (BLE Roles):** MCU1 chạy BLE Peripheral / Advertiser tên **`MINI_ENV_BLE`**. Smartphone chạy **Simplicity Connect** (hoặc nRF Connect) làm Scanner.
- **REQ-FUNC-002 (GATT Service):** 1 Custom GATT Service gồm Command Characteristic (`Write` / `Write Without Response`) và Status Characteristic (`Read`, `Notify`).
- **REQ-FUNC-003 (BLE Business Command Grammar):** Không phân biệt hoa/thường, cắt khoảng trắng đầu/cuối và `\r\n`, parser nhận `(const uint8_t *data, size_t len)` không giả định `'\0'`, tối đa `32 bytes`:
  - `PING` — Kiểm tra kết nối SPI.
  - `READ` — Đọc ngay nhiệt độ & độ ẩm từ AHT20, cập nhật OLED và trả kết quả về Console.
  - `RATE <500..10000>` — Đổi chu kỳ tự động lấy mẫu AHT20 trên STM32 (đơn vị `ms`, mặc định `1000 ms`, làm tròn bội số `100 ms`).
  - `TH <10..80>` — Cài ngưỡng cảnh báo nhiệt độ (`°C`, mặc định `30°C`).
  - `TH +` / `TH -` — Tăng / giảm ngưỡng cảnh báo `±2°C` (kẹp trong `10..80°C`).
  - `LED <AUTO|ON|OFF>` — Chế độ đèn cảnh báo (`AUTO`: bật khi `T >= TH`, `ON`: bật cưỡng bức, `OFF`: tắt cưỡng bức).
  - `STAT` — Đọc toàn bộ thông số (`T`, `H`, `TH`, `RATE`, `MODE/LED/ALERT`, `RX_OK`, `RX_ERR`).
- **REQ-FUNC-004 (BLE SPI Protocol Fault-Injection Test Commands — chạy cục bộ trên MCU1):**
  - `TEST CRC` — Cố tình đảo 1 bit CRC ở lần gửi đầu để kiểm chứng STM32 trả `NACK(ERR_CRC)` và ESP32 tự Retry cùng `SEQ` thành công.
  - `TEST IDEMP` — Gửi `TH +` thành công rồi cố tình gửi trùng lại đúng khung `SEQ` cũ lần 2 để kiểm chứng STM32 trả cache `ACK` và **không tăng ngưỡng 2 lần**.
  - `TEST NOISE` — Gửi `4 byte` rác (`0x00 0xFF 0x12 0x34`) ngay trước khung `PING` (`0xA5 ...`) để kiểm chứng FSM Resync của STM32.
  - `TEST VER` — Gửi khung sai phiên bản (`VER = 0x02`) để kiểm chứng STM32 trả `NACK(ERR_UNSUPPORTED_VER)` và Master không retry.
  - `TEST CMD` — Gửi khung hợp lệ CRC nhưng mã lệnh lạ (`CMD = 0x7F`) để kiểm chứng `NACK(ERR_UNKNOWN_CMD)`.
  - `TEST BURST [1..50]` — Bắn liên tiếp `N` gói (mặc định `20`) kiểm tra tải Interrupt + Circular Buffer và in thống kê `OK/FAIL`, `RTT min/avg/max`.
- **REQ-FUNC-005 (Invalid Input, Queue & Re-advertising):**
  - Chuỗi sai cú pháp, ngoài biên (`TH 99`, `RATE 100`), hoặc `> 32 bytes` → không gửi SPI, in `[ERROR] BLE_PARSE`.
  - Hàng đợi tĩnh `4` lệnh trên MCU1; đầy → từ chối và in `[WARN] BUSY`.
  - Tự phát quảng bá BLE lại trong `<= 1000 ms` sau khi ngắt kết nối.

### 6.2. Wired SPI Driver & Circular Buffer (Mức 7–8đ)
- **REQ-FUNC-006 (SPI Bus):** Mode 0 (`CPOL=0, CPHA=0`), 8-bit, MSB First, mặc định `250 kHz`, Manual `CS` (`>= 50 µs` setup time), `SLAVE_RDY` EXTI cạnh lên.
- **REQ-FUNC-007 (Interrupt-Driven SPI):**
  - MCU2 dùng ngắt `SPI1_IRQn` (`RXNE`, `TXE`, `ERR`) nối trực tiếp Circular Buffer + `EXTI4` cạnh lên `CS`. Cấm polling SPI trong `main()`.
  - MCU1 dùng `spi_device_queue_trans()` + `post_cb` + `spi_device_get_trans_result()` kết hợp TX/RX Circular Buffer.
- **REQ-FUNC-008 (Static Circular Buffer):** Cấp phát tĩnh, dung lượng lũy thừa của 2 (`>= 128 bytes`), SPSC an toàn giữa ISR và main loop; đầy thì drop byte mới và tăng `overflow_count`.

### 6.3. Custom Binary SPI Transaction Protocol V2.0 (Mức 9–10đ)
- **REQ-FUNC-009 (Binary Frame Layout):**
  - `[SOF=0xA5 (1B)] [VER_TYPE (1B)] [SEQ (1B)] [CMD (1B)] [LEN (1B)] [PAYLOAD (0..32B)] [CRC16 Big-Endian (2B)]`
  - `VER = 0x1`, `TYPE`: `0x1=REQ`, `0x2=ACK`, `0x3=NACK`.
  - `CRC-16/CCITT-FALSE` (`Poly=0x1021`, `Init=0xFFFF`, `"123456789" -> 0x29B1`), tính từ `SOF` đến hết `PAYLOAD`.
  - Pha Read cố định **`FIXED_READ_LEN = 16 bytes`** (mọi `ACK`/`NACK` có `LEN <= 9 bytes`, byte dư đệm `0xFF`).
- **REQ-FUNC-010 (Command & Error Code Table V2.0):**

| Mã `CMD` | Tên lệnh | `REQ` Payload | `ACK` Payload (`<= 9 bytes`) |
| :--- | :--- | :--- | :--- |
| `0x01` | `CMD_PING` | `LEN = 0` | `LEN = 1`: `[0x55]` |
| `0x02` | `CMD_READ_SENSOR` | `LEN = 0` | `LEN = 5`: `[temp_hi, temp_lo, humi_hi, humi_lo, alert]` |
| `0x03` | `CMD_SET_THRESH` | `LEN = 1`: `[thresh_c]` (`10..80`) | `LEN = 2`: `[thresh_c, alert]` |
| `0x04` | `CMD_STEP_THRESH` | `LEN = 1`: `[delta]` (`int8_t`, `+2`/`-2`) | `LEN = 2`: `[thresh_c, alert]` |
| `0x05` | `CMD_SET_LED` | `LEN = 1`: `[mode]` (`0=OFF, 1=ON, 2=AUTO`) | `LEN = 2`: `[mode, led_state]` |
| `0x06` | `CMD_SET_RATE` | `LEN = 2`: `[rate_hi, rate_lo]` (`500..10000 ms`, BE) | `LEN = 2`: `[rate_hi, rate_lo]` |
| `0x07` | `CMD_GET_STAT` | `LEN = 0` | `LEN = 9`: `[temp_hi, temp_lo, humi_hi, humi_lo, thresh_c, rate_100ms, flags, rx_ok, rx_err]` |

  - **Định dạng số nguyên không dùng `float`:**
    - `temp_x10`: `int16_t` Big-Endian (đơn vị `0.1°C`, VD `28.5°C` = `285`).
    - `humi_x10`: `uint16_t` Big-Endian (đơn vị `0.1%RH`, VD `65.4%` = `654`).
    - `rate_100ms`: `uint8_t` = `sample_rate_ms / 100U` (`5..100` ứng với `500..10000 ms`).
    - `flags`: bit `0` = `alert (0/1)`, bit `1` = `led_state (0/1)`, bit `3:2` = `led_mode (0=OFF, 1=ON, 2=AUTO)`, bit `4` = `sensor_ok (1=OK, 0=ERR)`.
  - **`NACK` (`LEN = 1`: `[error_code]`):** `0x01 ERR_CRC`, `0x02 ERR_UNSUPPORTED_VER`, `0x03 ERR_UNKNOWN_CMD`, `0x04 ERR_INVALID_LEN`, `0x05 ERR_OUT_OF_RANGE`, `0x06 ERR_BUSY`, `0x07 ERR_EXEC_FAILED`.

- **REQ-FUNC-011 (Retry Policy & Idempotency):**
  - Timeout chờ `SLAVE_RDY`: `300 ms`; tối đa `2 lần` Retry (giữ nguyên `SEQ`).
  - **Retry có chọn lọc:** Chỉ tự động Retry khi gặp Timeout, lỗi `BAD_SOF`/`BAD_CRC`/lệch `SEQ`, hoặc nhận `NACK(ERR_CRC)` / `NACK(ERR_BUSY)`. **Không Retry** các `NACK` lỗi logic (`VER`, `CMD`, `LEN`, `OUT_OF_RANGE`).
  - **Idempotency an toàn trên MCU2:** Dùng `bool has_last_seq` (init `false`) + `last_seq` + bản sao khung phản hồi gần nhất. Trùng `SEQ` khi `has_last_seq == true` → không thực thi lại, trả khung cache.

### 6.4. AHT20 Sensor, OLED Dashboard, Alert LED & STM32 Debug Console (MCU2)
- **REQ-FUNC-012 (AHT20 Acquisition — Zero Float):**
  - Giao tiếp I2C địa chỉ `0x38` qua Soft-I2C dùng chung với OLED (`PB6/PB7`).
  - Công thức số nguyên từ 20-bit raw AHT20:
    - `temp_x10 = (int16_t)(((int64_t)raw_temp * 2000LL) >> 20) - 500;`
    - `humi_x10 = (uint16_t)(((uint64_t)raw_humi * 1000ULL) >> 20);`
  - Tự động lấy mẫu định kỳ theo `sample_rate_ms` (`500..10000 ms`, mặc định `1000 ms`) trong vòng `main()` (dùng máy trạng thái không chặn `>= 80 ms` sau lệnh trigger `0xAC` để không bao giờ treo vòng lặp hay trễ phản hồi SPI!).
- **REQ-FUNC-013 (Alert Logic & LED):**
  - `alert = (sensor_ok && temp_x10 >= (int16_t)thresh_c * 10)`.
  - `LED_MODE_OFF` → LED tắt; `LED_MODE_ON` → LED bật; `LED_MODE_AUTO` → LED bật khi `alert == true`.
- **REQ-FUNC-014 (OLED SSD1306 128×64 Dashboard):**
  - Màn hình chào `2000 ms`: tên dự án + MSSV 3 thành viên.
  - Màn hình chính (chỉ vẽ lại khi dữ liệu thay đổi, tối đa `5 FPS`, sau khi đã nạp ACK SPI):
    - Hàng 1: MSSV rút gọn + `AUTO/ON/OFF` + cờ `ALERT!` khi quá ngưỡng.
    - Hàng 2–3: Nhiệt độ (`28.5 C`) & Độ ẩm (`65.4 %`).
    - Hàng 4: `TH:30C` | `R:1.0s` | `OK:12 E:0`.
- **REQ-FUNC-015 (STM32 Dual-Console Log — `USART1` `PA9`, 115200 bps):**
  - In log gọn theo sự kiện: nhận khung SPI (`SEQ`, `CMD`, `CRC=OK/ERR`), phát hiện trùng `SEQ` (`IDEMP`), chu kỳ đọc AHT20, kích hoạt `ALERT`.

---

## 7. Embedded Constraints & Verification
- **Zero `malloc`**, **Zero `float` trên STM32**, **ISR siêu ngắn** (chỉ thao tác thanh ghi/ring buffer/task notify), xử lý xóa cờ lỗi `OVR`/`MODF` trên SPI1 STM32, dùng phép trừ không dấu `(uint32_t)(now - start) >= period` tránh tràn 32-bit tick.
- **Level 1 — Host C99 Self-Test (`tests/host/test_core.c`):** Biên dịch 1 lệnh `gcc` (0 thư viện ngoài), kiểm tra `ring_buffer`, `spi_proto`, `ble_cmd_parser`, `slave_handler`, `env_ctrl`.
- **Level 2 — Dual-Console & Python HIL (`tests/hil/hil_test_runner.py`):** Chạy trọn bộ kịch bản từ Simplicity Connect (`PING` → `READ` → `RATE 500` → `TH 28` → hà hơi lên AHT20 thấy `ALERT` + LED bật → `LED OFF` → `TEST CRC` → `TEST IDEMP` → `TEST NOISE` → `TEST VER` → `TEST CMD` → `TEST BURST 20` → rút/cắm dây `MISO` test Timeout & phục hồi), ghi log 2 MCU song song.
