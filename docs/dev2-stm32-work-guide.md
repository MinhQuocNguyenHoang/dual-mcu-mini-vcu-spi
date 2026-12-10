# Hướng Dẫn & Phạm Vi Công Việc — Dev 2 (MCU2: STM32F103C8T6 Bare-metal)

**Dự án:** Dual-MCU Smart Shared Laundry Manager — 3 Máy Giặt KTX/Chung Cư (V3.0)  
**Vai trò:** Phụ trách toàn bộ phía **MCU2 (STM32F103C8T6 Bare-metal C99 + CMSIS, không dùng STM32 HAL/Arduino)** và **thư viện Circular Buffer (`ring_buffer`) dùng chung cho cả 2 MCU**.

---

## 1. Phạm vi file sở hữu

| Nhóm | Đường dẫn file | Vai trò |
| :--- | :--- | :--- |
| **Shared Core (dùng chung 2 MCU)** | `shared/include/ring_buffer.h`, `shared/src/ring_buffer.c` | **Ưu tiên số 1:** Circular Buffer SPSC tĩnh (`>= 128 B`, lũy thừa của 2) dùng chung cho cả ESP32 & STM32 |
| **Shared Core (MCU2)** | `shared/include/slave_handler.h`, `shared/src/slave_handler.c` | FSM phiên SPI Slave, phân biệt Write/Read theo `MOSI[0]`, Idempotency theo `SEQ` + cache `ACK/NACK` |
| **Shared Core (MCU2)** | `shared/include/laundry_ctrl.h`, `shared/src/laundry_ctrl.c` | Quản lý FSM 3 máy giặt (`IDLE/BOOKED/WASHING/DONE`), đếm ngược giữ chỗ `30s` & giặt `15s`, chống dội 3 nút nhấn, điều khiển 3 LED RGB |
| **HAL Interfaces** | `hal/mcu2/hal_spi_slave.h`, `hal_laundry_io.h`, `hal_oled.h`, `hal_uart_log.h` | 4 hợp đồng phần cứng cho MCU2 |
| **STM32 Bare-metal BSP** | `firmware/mcu2_stm32/src/bsp_rcc_systick.h/.c` | HSE 8 MHz → PLL 72 MHz, SysTick `1 ms` (`hal_time_get_ms()`) |
| **STM32 Bare-metal BSP** | `firmware/mcu2_stm32/src/bsp_spi_slave.h/.c` | `SPI1` Slave (`SSM=0`, Mode 0, `SPI1_IRQn`: `RXNE/TXE/ERR`) + `EXTI4` (`PA4 CS`) + `PB0` (`SLAVE_RDY`) |
| **STM32 Bare-metal BSP** | `firmware/mcu2_stm32/src/bsp_laundry_io.h/.c` | Driver thanh ghi GPIO cho 3 LED RGB (9 chân output) + 3 nút nhấn (3 chân Input Pull-Up) + `PC13` Heartbeat |
| **STM32 Bare-metal BSP** | `firmware/mcu2_stm32/src/bsp_i2c_bus.h/.c`, `bsp_oled.h/.c` | *(Tùy chọn)* Soft-I2C `PB6/PB7` + OLED SSD1306 (`0x3C`) hiện đồng hồ đếm ngược 3 máy & MSSV |
| **STM32 Bare-metal BSP** | `firmware/mcu2_stm32/src/bsp_uart_log.h/.c` | `USART1` TX bare-metal trên `PA9` (`115200 bps`, 8N1) xuất PC Console 2 qua USB-TTL |
| **STM32 Entry** | `firmware/mcu2_stm32/src/main.c` | Khởi tạo toàn bộ BSP & chạy siêu vòng lặp non-blocking |

---

## 2. Chi tiết công việc: Làm gì & Làm như thế nào?

### 2.1. Circular Buffer SPSC tĩnh (`ring_buffer`) — **Làm đầu tiên!**
- Hoàn thiện và push trước để Dev 1 biên dịch được firmware ESP32 (`esp32_spi_hal.c` phụ thuộc `ring_buffer`).
- Dùng chỉ số đơn điệu `volatile size_t head, tail` và phép mặt nạ `idx & mask` (`capacity` lũy thừa của 2, VD `128`).
- Khi đầy: không ghi đè dữ liệu cũ, tăng `overflow_count` và trả `RB_ERR_FULL`.

### 2.2. Driver SPI1 Slave ngắt + `EXTI4` (`bsp_spi_slave`)
- **Chân:** `PA4 (NSS + EXTI4)`, `PA5 (SCK)`, `PA6 (MISO AF Push-Pull)`, `PA7 (MOSI)`, `PB0 (SLAVE_RDY Output Push-Pull, init LOW)`.
- **Cấu hình thanh ghi:** SPI1 Slave, Mode 0 (`CPOL=0, CPHA=0`), 8-bit, MSB First, **Hardware NSS (`SSM=0`)**, bật `RXNEIE` và `ERRIE`.
- **Phân biệt pha Write/Read ở byte đầu (`MOSI[0]`):**
  - `MOSI[0] == 0xA5` → **Write Phase**: tắt `TXEIE`, đẩy byte vào `rx_rb`.
  - `MOSI[0] == 0xFF` → **Read Phase**: bỏ qua dummy MOSI, ngắt `TXE` bơm khung từ `tx_rb` ra `SPI1->DR` (hết byte thì đệm `0xFF`).
- **Xóa cờ lỗi `OVR`/`MODF`:** Đọc `SPI1->DR` rồi `SPI1->SR` trong `SPI1_IRQn` để không bao giờ treo ngắt.
- **Chuẩn bị pha Read:** Khi `CS == HIGH`, tắt/bật `SPE` xả shift register, nạp sẵn byte đầu `0xA5` vào `SPI1->DR`, bật `TXEIE`, rồi kéo `PB0 (SLAVE_RDY) = HIGH`.
- **`EXTI4` cạnh lên `PA4 (CS)`:** Kéo ngay `SLAVE_RDY = LOW`, tắt `TXEIE`, đặt cờ `cs_rising_event = true` để `main()` reset parser.

### 2.3. Phiên Slave & Idempotency (`slave_handler`)
- Gọi lại `spi_parser_feed_byte()` từ `spi_proto.c` của Dev 1 ngoài ISR để giải mã gói `REQ`.
- Bắt lỗi khung: `BAD_VER -> NACK(ERR_UNSUPPORTED_VER)`, `BAD_LEN -> NACK(ERR_INVALID_LEN)`, `BAD_CRC -> NACK(ERR_CRC)`, tăng `rx_err_cnt`.
- **Idempotency an toàn gói đầu (`SEQ=0`):**
  - Dùng `bool has_last_seq` (init `false`), `uint8_t last_seq`, và `last_resp_buf`.
  - Nếu `has_last_seq && (req.seq == last_seq)`: **không thực thi lại lệnh** (VD: retry gói `BOOK 1` sẽ trả lại `ACK M1=BOOKED(30s)` đã cache thay vì báo lỗi `ERR_BUSY`!), in log `[IDEMP] DUP SEQ=... -> REPLAY CACHE`.
- Gọi các hàm `laundry_ctrl_*` cho 7 lệnh V3.0 (`PING`, `STAT`, `BOOK`, `CANCEL`, `START`, `EXT`, `RESET`), đóng gói `ACK` hoặc `NACK` tương ứng rồi lưu vào cache.

### 2.4. Bộ điều khiển 3 máy giặt, 3 LED RGB, 3 nút nhấn & Console 2 (`laundry_ctrl`, `bsp_laundry_io`, `bsp_uart_log`)
- **Sơ đồ chân chốt trên Blue Pill:**
  - Máy 1: `PA0(R1)`, `PA1(G1)`, `PA2(B1)`, `PA3(BTN1)`
  - Máy 2: `PB12(R2)`, `PB13(G2)`, `PB14(B2)`, `PB15(BTN2)`
  - Máy 3: `PB1(R3)`, `PB10(G3)`, `PB11(B3)`, `PB8(BTN3)`
  - Console 2: `PA9 (USART1_TX)` → USB-TTL (`115200 bps`)
  - Optional OLED: `PB6 (SCL)`, `PB7 (SDA)` (`0x3C`)
- **Chống dội nút nhấn (Software Debounce):** Quét mỗi `10 ms`, xác nhận nhấn hợp lệ sau `3` mẫu liên tiếp (`30 ms`) mức `LOW` (Input Pull-Up).
  - Nhấn khi máy `IDLE` hoặc `BOOKED` → chuyển sang `WASHING` (`15s`).
  - Nhấn khi máy `DONE` → xác nhận đã lấy đồ → về `IDLE`.
- **Timer đếm ngược không chặn (`1000 ms`):**
  - `BOOKED`: giảm `rem_sec` từ `30s` về `0` → hết giờ tự hủy về `IDLE`.
  - `WASHING`: giảm `rem_sec` về `0` → chuyển sang `DONE` (nháy tím mỗi `500 ms`).
- **Quy ước màu 3 LED RGB:** `IDLE = Xanh lá`, `BOOKED = Vàng`, `WASHING = Xanh dương`, `DONE = Tím nháy`.

---

## 3. Lưu đồ thiết kế (Mermaid Flowcharts)

### 3.1. Luồng ngắt SPI1 Slave (`SPI1_IRQn`) & `EXTI4 (CS Rising)`

```mermaid
flowchart TD
    IRQ["SPI1_IRQn triggered"] --> ERR{"OVR or MODF\nflag set?"}
    ERR -->|"Yes"| CLR["Read DR then SR\n(clear error flags)"] --> RXCHK
    ERR -->|"No"| RXCHK{"RXNE flag set?"}

    RXCHK -->|"Yes"| RD["rx_byte = SPI1->DR"]
    RD --> FIRST{"First byte\nin CS session?"}
    FIRST -->|"Yes & byte == 0xA5"| WRMODE["phase = WRITE\nDisable TXEIE\nrb_push(rx_rb, byte)"]
    FIRST -->|"Yes & byte == 0xFF"| RDMODE["phase = READ\n(ignore dummy MOSI)"]
    FIRST -->|"No"| INPH{"phase == WRITE?"}
    INPH -->|"Yes"| PUSH["rb_push(rx_rb, rx_byte)"]
    INPH -->|"No"| TXCHK
    WRMODE --> TXCHK
    RDMODE --> TXCHK
    PUSH --> TXCHK

    RXCHK -->|"No"| TXCHK{"TXEIE & TXE\nflag set?"}
    TXCHK -->|"Yes"| POP{"rb_pop(tx_rb, &b)"}
    POP -->|"OK"| WRDR["SPI1->DR = b"]
    POP -->|"Empty"| PAD["SPI1->DR = 0xFF"]
    TXCHK -->|"No"| DONE["Exit SPI1_IRQn"]
    WRDR --> DONE
    PAD --> DONE

    EXTI["EXTI4 ISR\n(PA4 CS Rising Edge)"] --> E1["PB0 SLAVE_RDY = LOW\nDisable TXEIE\nReset session first-byte flag\ncs_rising_event = true"]
```

### 3.2. Siêu vòng lặp chính `main()` trên STM32 (SPI Slave + 3 Washers + RGB + Buttons)

```mermaid
flowchart TD
    BOOT["Boot STM32 (72 MHz, SysTick 1ms)\nInit USART1, SPI1 Slave, 3x RGB LED,\n3x Buttons (Pull-Up), Optional OLED"] --> LOOP["main() while(1)"]

    LOOP --> CS{"cs_rising_event?"}
    CS -->|"Yes"| RST["Clear flag\nspi_parser_reset()"] --> RX
    CS -->|"No"| RX{"rx_rb has bytes?"}

    RX -->|"Yes"| PARSE["Pop byte -> spi_parser_feed_byte()"]
    PARSE -->|"IN_PROGRESS"| RX
    PARSE -->|"ERR (VER/LEN/CRC)"| NACK["rx_err++\nBuild NACK + Log USART1\nPreload SPI1->DR + SLAVE_RDY=HIGH"] --> TICK
    PARSE -->|"FRAME_OK"| IDEMP{"has_last_seq &&\nreq.seq == last_seq?"}

    IDEMP -->|"Yes (Duplicate)"| CACHE["Log [IDEMP] REPLAY CACHE\nLoad cached ACK/NACK\nSLAVE_RDY=HIGH"] --> TICK
    IDEMP -->|"No (New SEQ)"| EXEC["rx_ok++, run laundry_ctrl cmd\nCache response + Log USART1\nPreload 0xA5 + TXEIE + SLAVE_RDY=HIGH"] --> TICK

    RX -->|"No"| TICK["laundry_ctrl_tick(now_ms)"]
    TICK --> BTN["Every 10ms: scan & debounce 3 Buttons\n(IDLE/BOOKED -> WASH 15s | DONE -> IDLE)"]
    BTN --> SEC["Every 1000ms: countdown BOOKED/WASHING\n(BOOK 0s -> IDLE | WASH 0s -> DONE)"]
    SEC --> RGB["Every 500ms / on change:\nUpdate 3x RGB LEDs (blink DONE) + PC13"]
    RGB --> OLED{"Optional OLED dirty?"}
    OLED -->|"Yes"| DRAW["Update SSD1306 (0x3C)"] --> LOOP
    OLED -->|"No"| LOOP
```

---

## 4. Kết quả đạt được & Tiêu chí nghiệm thu (Deliverables)

### Tiêu chí hoàn thành của Dev 2
- [ ] `ring_buffer.h/.c` hoàn thành sớm nhất, pass test wrap-around/overflow và giúp Dev 1 build thành công ESP32.
- [ ] Firmware STM32 build 0 error bằng `arm-none-eabi-gcc` và nạp chạy ổn định trên Blue Pill qua ST-Link V2.
- [ ] Giao tiếp SPI1 Slave bằng ngắt (`SPI1_IRQn` + `EXTI4`) chạy mượt với ESP32 trên đủ 7 lệnh máy giặt + 6 lệnh `TEST`.
- [ ] Cả 3 máy giặt hoạt động độc lập, 3 LED RGB đổi đúng 4 màu trạng thái (`Xanh lá / Vàng / Xanh dương / Tím nháy`), 3 nút nhấn chống dội hoạt động chính xác, tự hủy `BOOKED` sau `30s` và tự chuyển `DONE` khi hết giờ giặt.
- [ ] Console 2 (`USART1 PA9`, `115200 bps`) in đầy đủ log SPI, Idempotency, sự kiện nút nhấn và hết giờ giặt để đối chiếu trực tiếp với Console 1 của ESP32.

### Ví dụ kết quả đầu ra mong đợi
**Trên Console 2 (STM32 — USB-TTL `PA9`):**
```text
[0ms][STM32] Boot 72MHz | SPI1 Slave | 3 Washers Ready (M1/M2/M3 = IDLE)
[8202ms][SPI_RX] SEQ=1 CMD=BOOK M1 -> BOOKED (30s, RGB=YELLOW) -> TX_ACK
[10302ms][SPI_RX] SEQ=2 CMD=BOOK M1 -> ALREADY BOOKED -> TX_NACK(ERR_BUSY)
[14502ms][SPI_RX] SEQ=3 CMD=BOOK M2 -> BOOKED (30s) -> TX_ACK
[14508ms][IDEMP]  DUP SEQ=3 -> REPLAY CACHED ACK (M2=BOOKED 30s)
[19200ms][BTN]    M1 pressed -> START WASHING (15s, RGB=BLUE)
[34200ms][TIMER]  M1 WASHING FINISHED -> DONE (RGB=BLINK_MAGENTA)
[39100ms][BTN]    M1 pressed -> COLLECTED -> IDLE (RGB=GREEN)
```

**Bố cục màn hình OLED SSD1306 (nếu gắn thêm):**
```text
+------------------------------+
| LAUNDRY KTX   MSSV: 221xxxx  |
| M1: WASH   12s               |
| M2: BOOKED 24s               |
| M3: IDLE    0s   OK:18  E:1  |
+------------------------------+
```
