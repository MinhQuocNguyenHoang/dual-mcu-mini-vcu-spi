# Spec: Dual-MCU Smart Shared Laundry Manager — BLE-to-SPI System (V3.0)

## 1. Objective
Thiết kế và xây dựng hệ thống **Dual-MCU quản lý 3 máy giặt dùng chung tại ký túc xá / chung cư** qua **BLE → Custom SPI Protocol** cho đồ án môn *Giao tiếp và thu thập dữ liệu máy tính* (**thời lượng 2 tuần**, mục tiêu điểm **9–10/10 + Bonus**):

- **Bối cảnh ứng dụng thực tiễn (Bonus):** Thay vì phải xuống tận phòng giặt để kiểm tra máy trống, sinh viên/cư dân mở điện thoại (**Simplicity Connect**) kết nối BLE với **MCU1 (ESP32)** để xem trạng thái + thời gian còn lại của **3 máy giặt**, đặt trước máy đang trống (`BOOK`), hủy đặt (`CANCEL`), bắt đầu/gia hạn chu trình (`START`/`EXT`) hoặc xác nhận lấy đồ (`RESET`). **MCU1** đóng gói lệnh qua giao thức nhị phân SPI tự thiết kế gửi sang **MCU2 (STM32F103C8T6 Bare-metal)**. **MCU2** chạy máy trạng thái độc lập cho cả 3 máy giặt (`IDLE → BOOKED → WASHING → DONE`), điều khiển **3 LED RGB** hiển thị trạng thái theo màu, đọc **3 nút nhấn vật lý (có chống dội)** mô phỏng thao tác người dùng tại máy giặt, đếm ngược thời gian giặt/giữ chỗ bằng timer `SysTick` (và tùy chọn hiển thị đồng hồ đếm ngược lên **OLED SSD1306**). Cả 2 MCU đều xuất log chi tiết ra PC Serial Console để đối chiếu trực tiếp khi demo.
- **Đáp ứng trọn vẹn thang điểm giảng viên:**
  - *Phần không dây (BLE):* ESP32 chạy BLE Advertiser (`LAUNDRY_BLE`), smartphone dùng **Simplicity Connect** làm Scanner gửi lệnh, nhận phản hồi và in kết quả ra PC Console.
  - *Mức 7–8đ (Bắt buộc):* Truyền thông có dây **SPI** giữa 2 MCU sử dụng **Interrupt** và **Circular Buffer** tự cài đặt.
  - *Mức 9–10đ (Nâng cao):* **Custom Binary SPI Transaction Protocol** (tham khảo tư duy framing & kiểm tra lỗi từ *UART: A Hardware Communication Protocol* — Analog Devices, Analog Dialogue Vol. 54, No. 4): `SOF`, `VER_TYPE`, `SEQ`, `CMD`, `LEN`, `PAYLOAD`, `CRC-16/CCITT-FALSE`, `ACK/NACK`, `Timeout/Retry`, Idempotency theo `SEQ` (retry lệnh `BOOK` không bị báo nhầm `ERR_BUSY`), phân biệt pha Write/Read theo `MOSI[0]`, kèm **6 lệnh Fault Injection (`TEST CRC`, `TEST IDEMP`, `TEST NOISE`, `TEST VER`, `TEST CMD`, `TEST BURST`)**.

---

## 2. System Topology & End-to-End Flow

### 2.1. Sơ đồ kiến trúc hệ thống (System Topology)

```mermaid
flowchart LR
    PHONE["Smartphone\n(Simplicity Connect BLE Scanner)"]
    PC1["PC Console 1\n(ESP32 USB-UART0, 115200)"]
    PC2["PC Console 2\n(STM32 PA9 -> USB-TTL, 115200)"]

    subgraph MCU1["MCU1: ESP32-WROOM-32 (ESP-IDF v5.x)"]
        BLE["NimBLE Advertiser\nLAUNDRY_BLE"]
        CORE1["ble_cmd_parser + master_session\n+ spi_proto (CRC-16, Retry, TEST)"]
        SPIM["VSPI Master (250 kHz, Mode 0)\nqueue_trans + TX/RX RingBuffer"]
        BLE --> CORE1 --> SPIM
    end

    subgraph MCU2["MCU2: STM32F103C8T6 (100% Bare-metal)"]
        SPIS["SPI1 Slave ISR + EXTI4 (CS)\nTX/RX RingBuffer + PB0 SLAVE_RDY"]
        CORE2["slave_handler (Idempotency)\n+ spi_proto + laundry_ctrl (3x FSM)"]
        IO["GPIO Driver + SysTick 1ms Timer\n(3x RGB LED + 3x Debounced Button)"]
        SPIS --> CORE2 --> IO
    end

    M1["Washer #1\nRGB LED 1 + Button 1"]
    M2["Washer #2\nRGB LED 2 + Button 2"]
    M3["Washer #3\nRGB LED 3 + Button 3"]
    OLED["Optional OLED SSD1306\n(PB6 SCL / PB7 SDA, 0x3C)"]

    PHONE <-->|"BLE GATT Write / Notify"| BLE
    CORE1 -->|"Structured Log"| PC1
    SPIM <-->|"SCK, MOSI, MISO, CS, SLAVE_RDY + GND"| SPIS
    IO <--> M1
    IO <--> M2
    IO <--> M3
    CORE2 -.->|"Optional I2C Status"| OLED
    CORE2 -->|"USART1 TX Log"| PC2
```

### 2.2. Lưu đồ giao dịch SPI 2 pha & Vòng đời 1 máy giặt

```mermaid
sequenceDiagram
    participant Phone as Smartphone (Simplicity Connect)
    participant ESP as MCU1 (ESP32 Master)
    participant STM as MCU2 (STM32 Slave)
    participant HW as Washer #1 (RGB LED + Button)
    participant PC as Dual PC Console

    Phone->>ESP: BLE GATT Write ("BOOK 1")
    ESP->>PC: [Console 1] [BLE] RX_CMD -> [TX_REQ] SEQ=k CMD=BOOK
    Note over ESP: ble_cmd_parse() -> spi_proto_encode() -> TX RingBuffer

    rect rgb(235, 245, 255)
        Note over ESP,STM: Pha 1: SPI Write Phase (MOSI[0] = 0xA5)
        ESP->>STM: Pull CS LOW (delay 60 us)
        ESP->>STM: Clock REQ [0xA5, 0x11, SEQ, 0x03, 0x01, 0x01, CRC16]
        STM-->>STM: SPI1_IRQn (RXNE) pushes bytes into RX RingBuffer
        ESP->>STM: Release CS HIGH (triggers STM32 EXTI4)
    end

    STM->>STM: FSM Parser checks SOF/VER/LEN/CRC16 & Idempotency (SEQ)
    STM->>HW: Washer #1 IDLE -> BOOKED (RGB = YELLOW, timer = 30s)
    STM->>PC: [Console 2] [SPI_RX] SEQ=k CMD=BOOK M1 -> BOOKED (30s) -> TX_ACK
    STM->>STM: Preload 0xA5 into SPI1->DR, enable TXEIE
    STM->>ESP: Pull SLAVE_RDY HIGH (PB0 -> GPIO27 EXTI Rising)

    rect rgb(235, 255, 240)
        Note over ESP,STM: Pha 2: SPI Read Phase (FIXED_READ_LEN = 16 bytes, MOSI[0] = 0xFF)
        ESP->>STM: Pull CS LOW (delay 60 us)
        ESP->>STM: Clock 16 dummy bytes (0xFF)
        STM->>ESP: MISO returns ACK [M1, BOOKED, 30s] + 0xFF padding
        ESP->>STM: Release CS HIGH -> EXTI4 sets SLAVE_RDY LOW & resets FSM
    end

    ESP->>PC: [Console 1] [RESULT] SEQ=k CMD=BOOK M1=BOOKED(30s) RTT=6ms
    ESP-->>Phone: BLE Notify ("M1 BOOKED 30s")

    Note over HW,STM: Nguoi dung den may giat bam Button 1
    HW->>STM: Button 1 pressed (debounced 30ms)
    STM->>HW: Washer #1 BOOKED -> WASHING (RGB = BLUE, countdown 15s)
    STM->>PC: [Console 2] [BTN] M1 START WASHING (15s)
```

### 2.3. Máy trạng thái của từng máy giặt (`laundry_ctrl` — 3 máy độc lập)

```mermaid
stateDiagram-v2
    [*] --> IDLE: Boot (LED = GREEN)
    IDLE --> BOOKED: BLE "BOOK id" (LED = YELLOW, hold 30s)
    IDLE --> WASHING: Button pressed / BLE "START id" (LED = BLUE, 15s)
    BOOKED --> IDLE: BLE "CANCEL id" OR hold timeout 30s (LED = GREEN)
    BOOKED --> WASHING: Button pressed / BLE "START id" (LED = BLUE, 15s)
    WASHING --> WASHING: BLE "EXT id" (+10s, max 240s)
    WASHING --> DONE: Countdown reaches 0s (LED = RED/MAGENTA)
    WASHING --> IDLE: BLE "RESET id" (Emergency/admin reset)
    DONE --> IDLE: Button pressed (collect clothes) OR BLE "RESET id"
```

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
| **Dev 1 (MCU1 — ESP32)** | `shared/*/spi_proto.*`, `shared/*/ble_cmd_parser.*`, `shared/*/master_session.*`, `hal/common/hal_time.h`, `hal/mcu1/*`, `firmware/mcu1_esp32/` | NimBLE `LAUNDRY_BLE`, parser 7 lệnh nghiệp vụ máy giặt + 6 lệnh `TEST`, SPI Master FSM + Retry/Fault Injection, Console 1 |
| **Dev 2 (MCU2 — STM32)** | `shared/*/ring_buffer.*`, `shared/*/slave_handler.*`, `shared/*/laundry_ctrl.*`, `hal/mcu2/*`, `firmware/mcu2_stm32/` | Circular Buffer SPSC, SPI1 Slave ISR + `EXTI4`, FSM quản lý 3 máy giặt + timer đếm ngược, 3 LED RGB + 3 nút nhấn chống dội, tùy chọn OLED (`PB6/PB7`), `USART1` Console 2 |
| **Dev 3 (QA / Test Engineer)** | `tests/host/`, `tests/hil/`, kịch bản kiểm thử & báo cáo test | Viết & mở rộng `test_core.c` (C99 thuần kiểm tra `ring_buffer`, `spi_proto`, `ble_cmd_parser`, `slave_handler`, `laundry_ctrl`), viết script Python `hil_test_runner.py` đọc log 2 MCU, thực hiện kiểm thử BLE + nút nhấn + 6 lệnh `TEST` Fault-Injection & tổng hợp báo cáo |

---

## 4. Hardware Pinout & Shopping List (Toàn bộ 3.3V — Siêu gọn, 0 nhiễu nguồn)

### 4.1. Danh sách linh kiện cần mua (BOM)
| STT | Linh kiện | SL | Ghi chú |
| :-: | :--- | :-: | :--- |
| 1 | **ESP32-WROOM-32 DevKit v1** + cáp USB dữ liệu | 1 | MCU1 (BLE `LAUNDRY_BLE` + SPI Master + Console 1) |
| 2 | **STM32F103C8T6 Blue Pill** | 1 | MCU2 (SPI Slave + quản lý 3 máy giặt + Console 2) |
| 3 | **Mạch nạp ST-Link V2** | 1 | Nạp & debug STM32 qua SWD (`PA13/PA14`) |
| 4 | **LED RGB 4 chân (Common Cathode)** *(ưu tiên cực âm chung)* | 3 | Mô phỏng màu trạng thái cho 3 máy giặt |
| 5 | **Điện trở 220Ω – 330Ω** | 9 | Hạn dòng cho 9 chân màu (3 LED RGB × 3 màu) |
| 6 | **Nút nhấn 2 chân / 4 chân (Tactile Switch)** | 3 | Mô phỏng thao tác bấm bắt đầu giặt / xác nhận lấy đồ (dùng Internal Pull-Up của STM32, nối về GND) |
| 7 | **Mạch USB-TTL (CP2102 hoặc CH340, chọn mức 3.3V)** | 1 | Xem log Console 2 của STM32 (`PA9`) song song ESP32 |
| 8 | **Breadboard / Bo đục lỗ + Dây jumper** | 1 bộ | Đấu nối 3.3V, chung GND |
| 9 | *(Tùy chọn)* **OLED 0.96" SSD1306 I2C (`0x3C`)** | 1 | Nối `PB6/PB7` hiện đếm ngược 3 máy + MSSV nhóm |

> **Lưu ý chọn LED RGB:** Chọn **Common Cathode (âm chung)** thì chân chung nối `GND`, xuất mức `HIGH (1)` là sáng; nếu lỡ mua **Common Anode (dương chung)** thì chân chung nối `3.3V` và chỉ cần đổi 1 macro `#define LED_RGB_ACTIVE_LOW (1)` trong `bsp_laundry_io.h`.

### 4.2. Sơ đồ đấu chân chốt trên Blue Pill (Không đụng JTAG `PA15/PB3/PB4`, không đụng USB `PA11/PA12`, không đụng `BOOT1 PB2`)

| Nhóm tín hiệu | MCU1 (ESP32-WROOM-32) | MCU2 (STM32F103C8T6) | Ngoại vi / Ghi chú |
| :--- | :--- | :--- | :--- |
| **SPI SCK** | `GPIO18` (VSPI) | `PA5` (SPI1_SCK) | Mode 0 (`CPOL=0, CPHA=0`), `250 kHz` |
| **SPI MOSI** | `GPIO23` (VSPI) | `PA7` (SPI1_MOSI) | Master → Slave |
| **SPI MISO** | `GPIO19` (VSPI) | `PA6` (SPI1_MISO) | Slave → Master |
| **SPI CS** | `GPIO5` (Manual Output) | `PA4` (SPI1_NSS + `EXTI4`) | Active-Low, setup delay `>= 50 µs` (`60 µs`) |
| **SLAVE_RDY** | `GPIO27` (Input Pull-Down + EXTI Rising) | `PB0` (Output Push-Pull) | Active-High, init `LOW` |
| **Common GND** | `GND` | `GND` | Nối chung ESP32, STM32, USB-TTL, 3 LED RGB, 3 Button |
| **Washer #1** | — | `PA0 (R1)`, `PA1 (G1)`, `PA2 (B1)`, `PA3 (BTN1)` | 4 chân liền kề bên trái Blue Pill; `BTN1` Input Pull-Up về GND |
| **Washer #2** | — | `PB12 (R2)`, `PB13 (G2)`, `PB14 (B2)`, `PB15 (BTN2)` | 4 chân liền kề bên phải Blue Pill; `BTN2` Input Pull-Up về GND |
| **Washer #3** | — | `PB1 (R3)`, `PB10 (G3)`, `PB11 (B3)`, `PB8 (BTN3)` | `BTN3` Input Pull-Up về GND |
| **Optional OLED** | — | `PB6 (SCL)`, `PB7 (SDA)` | Soft-I2C Open-Drain, SSD1306 `0x3C` (3.3V) |
| **Heartbeat LED** | — | `PC13` (Onboard) | Nháy chậm mỗi 1s báo STM32 đang chạy bình thường |
| **PC Console 1** | USB-UART0 (`115200 bps`) | — | Log BLE, SPI Master, Kết quả, Báo cáo Test |
| **PC Console 2** | — | `PA9` (`USART1_TX`, `115200 bps`) | Nối vào `RXD` của USB-TTL (cùng `GND`) |
| **Flash / Debug** | USB | `PA13 (SWDIO)`, `PA14 (SWCLK)` | Nạp bằng ST-Link V2 |

### 4.3. Bảng quy ước màu LED RGB (trực quan cho từng máy)
| Trạng thái máy giặt | Mã enum | Màu LED RGB (`R, G, B`) | Ý nghĩa |
| :--- | :---: | :--- | :--- |
| `LAUNDRY_ST_IDLE` | `0` | **Xanh lá** `(0, 1, 0)` | Máy trống, sẵn sàng đặt hoặc bấm giặt ngay |
| `LAUNDRY_ST_BOOKED` | `1` | **Vàng** `(1, 1, 0)` | Đã đặt qua BLE (giữ chỗ `30s`, quá hạn tự trả về `IDLE`) |
| `LAUNDRY_ST_WASHING` | `2` | **Xanh dương** `(0, 0, 1)` | Đang chạy chu trình giặt (đếm ngược timer) |
| `LAUNDRY_ST_DONE` | `3` | **Đỏ / Tím nháy** `(1, 0, 1)` nháy `500 ms` | Đã giặt xong, chờ người dùng nhấn nút lấy đồ hoặc `RESET` |

---

## 5. Project Structure (V3.0)

```text
.
├── SPEC.md                                 # Đặc tả nguồn sự thật duy nhất (V3.0 — 3 Máy giặt KTX)
├── README.md                               # Hướng dẫn build, pinout & phân công
├── docs/                                   # Hướng dẫn chi tiết Dev 1/2/3 (Mermaid) + PDF tham khảo
│   ├── dev1-esp32-work-guide.md
│   ├── dev2-stm32-work-guide.md
│   ├── dev3-qa-test-work-guide.md
│   └── uart-a-hardware-communication-protocol.pdf
├── shared/                                 # Thư viện C99 thuần dùng chung MCU1, MCU2 và Host Self-Test
│   ├── CMakeLists.txt
│   ├── include/
│   │   ├── ring_buffer.h                   # Dev 2: Static SPSC Circular Buffer (>= 128 B)
│   │   ├── spi_proto.h                     # Dev 1: Custom Binary SPI Protocol V3.0 + CRC-16
│   │   ├── ble_cmd_parser.h                # Dev 1: Parse 7 lệnh máy giặt + 6 lệnh TEST
│   │   ├── master_session.h                # Dev 1: SPI Master 2-pha FSM + Retry + Fault Injection
│   │   ├── slave_handler.h                 # Dev 2: SPI Slave FSM + Idempotency cache
│   │   └── laundry_ctrl.h                  # Dev 2: FSM 3 máy giặt + timer đếm ngược + nút nhấn + stats
│   └── src/
│       ├── ring_buffer.c
│       ├── spi_proto.c
│       ├── ble_cmd_parser.c
│       ├── master_session.c
│       ├── slave_handler.c
│       └── laundry_ctrl.c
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
│       ├── hal_laundry_io.h                # Dev 2: 3x LED RGB (R/G/B) + 3x Button read + Heartbeat PC13
│       ├── hal_oled.h                      # Dev 2: Optional OLED SSD1306 128x64 (3 máy + MSSV)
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
│           ├── bsp_laundry_io.c/.h         # 3x RGB LED + 3x Button (Pull-Up + debounce) + PC13
│           ├── bsp_i2c_bus.c/.h            # Optional Soft-I2C (PB6/PB7) cho OLED
│           ├── bsp_oled.c/.h               # Optional OLED SSD1306 (0x3C)
│           └── bsp_uart_log.c/.h           # USART1 TX (PA9, 115200 bps) cho Console 2
└── tests/                                  # Kiểm thử gọn nhẹ (không dùng CppUTest)
    ├── host/
    │   └── test_core.c                     # Self-test C99 thuần (assert, 1 lệnh gcc)
    └── hil/
        ├── hil_test_runner.py              # Script Python đọc log song song 2 MCU & lưu báo cáo
        └── requirements.txt
```

---

## 6. Functional Requirements

### 6.1. Wireless Subsystem — BLE & PC Console 1 (MCU1)
- **REQ-FUNC-001 (BLE Roles):** MCU1 chạy BLE Peripheral / Advertiser tên **`LAUNDRY_BLE`**. Smartphone chạy **Simplicity Connect** (hoặc nRF Connect) làm Scanner.
- **REQ-FUNC-002 (GATT Service):** 1 Custom GATT Service gồm Command Characteristic (`Write` / `Write Without Response`) và Status Characteristic (`Read`, `Notify`).
- **REQ-FUNC-003 (BLE Business Commands — 3 Washing Machines):** Không phân biệt hoa/thường, cắt khoảng trắng/`\r\n`, parser nhận `(const uint8_t *data, size_t len)` tối đa `32 bytes`:
  - `PING` — Kiểm tra kết nối SPI giữa 2 MCU.
  - `STAT` — Xem trạng thái & thời gian còn lại (giây) của cả 3 máy giặt (`M1`, `M2`, `M3`) + bộ đếm gói SPI `OK/ERR`.
  - `BOOK <1..3>` — Đặt trước máy giặt `1`, `2` hoặc `3` (yêu cầu máy đang `IDLE`, giữ chỗ `30s`; nếu máy bận trả `NACK(ERR_BUSY)`).
  - `CANCEL <1..3>` — Hủy đặt trước cho máy đang `BOOKED` → trả về `IDLE`.
  - `START <1..3> [5..240]` — Bắt đầu chu trình giặt từ xa cho máy đang `IDLE` hoặc `BOOKED` với thời gian `5..240s` (bỏ trống mặc định `15s` để dễ demo).
  - `EXT <1..3>` — Gia hạn thêm `+10s` cho máy đang `WASHING` (kẹp tối đa `240s`).
  - `RESET <1..3>` — Xác nhận lấy đồ / đưa máy `1..3` về `IDLE`.
- **REQ-FUNC-004 (BLE SPI Protocol Fault-Injection Test Commands — chạy cục bộ trên MCU1):**
  - `TEST CRC` — Đảo 1 bit CRC ở lần gửi đầu của `PING` để chứng minh STM32 trả `NACK(ERR_CRC)` và ESP32 tự Retry giữ nguyên `SEQ` thành công.
  - `TEST IDEMP [1..3]` — Gửi lệnh `BOOK <id>` (mặc định máy `1`) thành công rồi **tự gửi trùng lại đúng khung `SEQ` cũ lần 2** để chứng minh STM32 trả ACK cache (không báo lỗi nhầm `ERR_BUSY`).
  - `TEST NOISE` — Gửi `4 byte` rác (`0x00 0xFF 0x12 0x34`) ngay trước khung `PING` (`0xA5 ...`) để chứng minh FSM Resync của STM32.
  - `TEST VER` — Gửi khung sai phiên bản (`VER = 0x02`) để chứng minh STM32 trả `NACK(ERR_UNSUPPORTED_VER)` và Master không retry.
  - `TEST CMD` — Gửi khung hợp lệ CRC nhưng mã lệnh lạ (`CMD = 0x7F`) để chứng minh `NACK(ERR_UNKNOWN_CMD)`.
  - `TEST BURST [1..50]` — Bắn liên tiếp `N` gói `PING` (mặc định `20`) kiểm tra tải Interrupt + Circular Buffer và in thống kê `OK/FAIL`, `RTT min/avg/max`.
- **REQ-FUNC-005 (Invalid Input, Queue & Re-advertising):**
  - Cú pháp sai, ID máy ngoài `1..3` (`BOOK 4`, `BOOK 0`), thời gian ngoài `5..240`, hoặc `> 32 bytes` → chặn ở ESP32, in `[ERROR] BLE_PARSE`.
  - Hàng đợi tĩnh `4` lệnh trên MCU1; đầy → in `[WARN] BUSY`.
  - Tự phát quảng bá BLE lại trong `<= 1000 ms` sau khi điện thoại ngắt kết nối.

### 6.2. Wired SPI Driver & Circular Buffer (Mức 7–8đ)
- **REQ-FUNC-006 (SPI Bus):** Mode 0 (`CPOL=0, CPHA=0`), 8-bit, MSB First, mặc định `250 kHz`, Manual `CS` (`>= 50 µs` setup time), `SLAVE_RDY` EXTI cạnh lên.
- **REQ-FUNC-007 (Interrupt-Driven SPI):**
  - MCU2 dùng ngắt `SPI1_IRQn` (`RXNE`, `TXE`, `ERR`) nối trực tiếp Circular Buffer + `EXTI4` cạnh lên `CS`. Cấm polling SPI trong `main()`.
  - MCU1 dùng `spi_device_queue_trans()` + `post_cb` + `spi_device_get_trans_result()` kết hợp TX/RX Circular Buffer.
- **REQ-FUNC-008 (Static Circular Buffer):** Cấp phát tĩnh, dung lượng lũy thừa của 2 (`>= 128 bytes`), SPSC an toàn giữa ISR và main loop; đầy thì drop byte mới và tăng `overflow_count`.

### 6.3. Custom Binary SPI Transaction Protocol V3.0 (Mức 9–10đ)
- **REQ-FUNC-009 (Binary Frame Layout):**
  - `[SOF=0xA5 (1B)] [VER_TYPE (1B)] [SEQ (1B)] [CMD (1B)] [LEN (1B)] [PAYLOAD (0..32B)] [CRC16 Big-Endian (2B)]`
  - `VER = 0x1`, `TYPE`: `0x1=REQ`, `0x2=ACK`, `0x3=NACK`.
  - `CRC-16/CCITT-FALSE` (`Poly=0x1021`, `Init=0xFFFF`, `"123456789" -> 0x29B1`), tính từ `SOF` đến hết `PAYLOAD`.
  - Pha Read cố định **`FIXED_READ_LEN = 16 bytes`** (mọi `ACK`/`NACK` có `LEN <= 9 bytes`, byte dư đệm `0xFF`).
- **REQ-FUNC-010 (Command & Error Code Table V3.0):**

| Mã `CMD` | Tên lệnh | `REQ` Payload | `ACK` Payload (`<= 8 bytes`, tổng khung `<= 15B <= 16B`) |
| :--- | :--- | :--- | :--- |
| `0x01` | `CMD_PING` | `LEN = 0` | `LEN = 1`: `[0x55]` |
| `0x02` | `CMD_GET_STAT` | `LEN = 0` | `LEN = 8`: `[m1_st, m1_sec, m2_st, m2_sec, m3_st, m3_sec, rx_ok, rx_err]` |
| `0x03` | `CMD_BOOK` | `LEN = 1`: `[machine_id]` (`1..3`) | `LEN = 3`: `[machine_id, state, rem_sec]` |
| `0x04` | `CMD_CANCEL` | `LEN = 1`: `[machine_id]` (`1..3`) | `LEN = 3`: `[machine_id, state, rem_sec]` |
| `0x05` | `CMD_START` | `LEN = 2`: `[machine_id, dur_sec]` (`0`→`15s`) | `LEN = 3`: `[machine_id, state, rem_sec]` |
| `0x06` | `CMD_EXTEND` | `LEN = 2`: `[machine_id, add_sec]` (`+10s`) | `LEN = 3`: `[machine_id, state, rem_sec]` |
| `0x07` | `CMD_RESET` | `LEN = 1`: `[machine_id]` (`1..3`) | `LEN = 3`: `[machine_id, state, rem_sec]` |

  - `m*_st`: `0 = IDLE`, `1 = BOOKED`, `2 = WASHING`, `3 = DONE`.
  - `m*_sec`: `uint8_t` thời gian còn lại tính bằng giây (`0` khi `IDLE` hoặc `DONE`).
  - **`NACK` (`LEN = 1`: `[error_code]`):** `0x01 ERR_CRC`, `0x02 ERR_UNSUPPORTED_VER`, `0x03 ERR_UNKNOWN_CMD`, `0x04 ERR_INVALID_LEN`, `0x05 ERR_OUT_OF_RANGE`, `0x06 ERR_BUSY` *(máy giặt đang bận)*, `0x07 ERR_EXEC_FAILED` *(sai trạng thái chuyển đổi)*.

- **REQ-FUNC-011 (Selective Retry & Idempotency):**
  - Timeout chờ `SLAVE_RDY`: `300 ms`; tối đa `2 lần` Retry giữ nguyên `SEQ`.
  - **Retry có chọn lọc:** Chỉ tự động Retry khi gặp Timeout, lỗi `BAD_SOF`/`BAD_FRAME`, hoặc nhận **`NACK(ERR_CRC)`**. **Không Retry** các `NACK` logic/nghiệp vụ (`ERR_BUSY`, `ERR_UNSUPPORTED_VER`, `ERR_UNKNOWN_CMD`, `ERR_INVALID_LEN`, `ERR_OUT_OF_RANGE`, `ERR_EXEC_FAILED`).
  - **Idempotency an toàn trên MCU2:** Dùng `bool has_last_seq` (init `false`) + `last_seq` + bản sao khung phản hồi gần nhất. Trùng `SEQ` khi `has_last_seq == true` → không thực thi lại, trả khung cache.

### 6.4. Laundry Controller, 3x RGB LED, 3x Button & STM32 Debug Console (MCU2)
- **REQ-FUNC-012 (3-Machine Non-Blocking FSM & Timers):**
  - Cập nhật mỗi `1000 ms` bằng phép trừ không dấu `(uint32_t)(now_ms - last_sec_ms) >= 1000U`:
    - `BOOKED`: giảm `rem_sec` từ `30s` về `0` → hết giờ tự hủy đặt chỗ về `IDLE` và in log `[TIMEOUT] M<id> BOOK EXPIRED -> IDLE`.
    - `WASHING`: giảm `rem_sec` về `0` → tự chuyển sang `DONE` và in log `[DONE] M<id> WASHING FINISHED`.
- **REQ-FUNC-013 (3 Physical Buttons with Software Debounce):**
  - Đọc định kỳ mỗi `10 ms`, xác nhận nhấn ổn định sau `30 ms` (chống dội, chỉ kích 1 lần theo cạnh nhấn xuống `HIGH -> LOW`):
    - Khi máy đang `IDLE` hoặc `BOOKED` → chuyển sang `WASHING` (`15s`).
    - Khi máy đang `DONE` → xác nhận đã lấy đồ, chuyển về `IDLE`.
    - Khi máy đang `WASHING` → bỏ qua (hoặc giữ nguyên trạng thái đang giặt).
- **REQ-FUNC-014 (3x RGB LED & Optional OLED):**
  - Cập nhật màu LED RGB tức thì theo bảng 4.3; trạng thái `DONE` nháy tím mỗi `500 ms`.
  - Nếu có gắn OLED SSD1306 (`PB6/PB7`, `0x3C`): hiển thị MSSV nhóm + 3 dòng trạng thái `M1/M2/M3` kèm giây đếm ngược (`~2–5 FPS` chỉ khi dữ liệu đổi).
- **REQ-FUNC-015 (STM32 Dual-Console Log — `USART1` `PA9`, `115200 bps`):**
  - In log gọn mọi sự kiện: SPI RX/CRC/NACK, Idempotency cache hit, nhấn nút vật lý, hết giờ giữ chỗ/giặt xong.

---

## 7. Embedded Constraints & Verification
- **Zero `malloc`**, **Zero `float`**, **ISR siêu ngắn**, xóa cờ lỗi `OVR`/`MODF` trên SPI1 STM32, dùng phép trừ không dấu tránh tràn tick `uint32_t`.
- **Level 1 — Host C99 Self-Test (`tests/host/test_core.c`):** Biên dịch 1 lệnh `gcc`, kiểm tra `ring_buffer`, `spi_proto`, `ble_cmd_parser`, `slave_handler`, `laundry_ctrl`.
- **Level 2 — Dual-Console & Python HIL (`tests/hil/hil_test_runner.py`):** Chạy kịch bản đầy đủ qua Simplicity Connect + 3 nút nhấn vật lý + 6 lệnh `TEST` + rút/cắm dây `MISO`.
