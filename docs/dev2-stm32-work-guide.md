# Hướng Dẫn & Phạm Vi Công Việc — Dev 2 (MCU2: STM32F103C8T6 Bare-metal)

**Dự án:** Dual-MCU Smart Environmental Node — BLE-to-SPI Sensor Telemetry & Alert System (V2.0)  
**Vai trò:** Phụ trách toàn bộ phía **MCU2 (STM32F103C8T6 Bare-metal C99 + CMSIS, không dùng STM32 HAL/Arduino)** và **thư viện Circular Buffer (`ring_buffer`) dùng chung cho cả 2 MCU**.

---

## 1. Phạm vi file sở hữu

| Nhóm | Đường dẫn file | Vai trò |
| :--- | :--- | :--- |
| **Shared Core (dùng chung 2 MCU)** | `shared/include/ring_buffer.h`, `shared/src/ring_buffer.c` | **Ưu tiên số 1:** Circular Buffer SPSC tĩnh (`>= 128 B`, lũy thừa của 2) dùng chung cho cả ESP32 & STM32 |
| **Shared Core (MCU2)** | `shared/include/slave_handler.h`, `shared/src/slave_handler.c` | FSM phiên SPI Slave, phân biệt Write/Read theo `MOSI[0]`, Idempotency theo `SEQ` + cache `ACK/NACK` |
| **Shared Core (MCU2)** | `shared/include/env_ctrl.h`, `shared/src/env_ctrl.c` | Chu kỳ lấy mẫu AHT20 (`500..10000 ms`), logic cảnh báo nhiệt độ (`TH`), chế độ LED (`AUTO/ON/OFF`), cờ `oled_dirty`, đếm `RX_OK/RX_ERR` |
| **HAL Interfaces** | `hal/mcu2/hal_spi_slave.h`, `hal_aht20.h`, `hal_oled.h`, `hal_led.h`, `hal_uart_log.h` | 5 hợp đồng phần cứng cho MCU2 |
| **STM32 Bare-metal BSP** | `firmware/mcu2_stm32/src/bsp_rcc_systick.h/.c` | Cấu hình HSE 8 MHz → PLL 72 MHz, SysTick ngắt mỗi `1 ms` (`hal_time_get_ms()`) |
| **STM32 Bare-metal BSP** | `firmware/mcu2_stm32/src/bsp_spi_slave.h/.c` | `SPI1` Slave (`SSM=0`, Mode 0, `SPI1_IRQn`: `RXNE/TXE/ERR`) + `EXTI4` (`PA4 CS`) + `PB0` (`SLAVE_RDY`) |
| **STM32 Bare-metal BSP** | `firmware/mcu2_stm32/src/bsp_i2c_bus.h/.c` | **Shared Software I2C Open-Drain** trên `PB6 (SCL)` / `PB7 (SDA)` dùng chung cho AHT20 (`0x38`) & OLED (`0x3C`) |
| **STM32 Bare-metal BSP** | `firmware/mcu2_stm32/src/bsp_aht20.h/.c` | Khởi tạo, kích đo không chặn (`0xAC 0x33 0x00`), đọc 6 byte và quy đổi số nguyên `temp_x10`, `humi_x10` (0 float) |
| **STM32 Bare-metal BSP** | `firmware/mcu2_stm32/src/bsp_oled_led.h/.c` | Driver OLED SSD1306 128×64 (font 5×7, splash MSSV, dashboard nhiệt độ/độ ẩm/ngưỡng) + Alert LED (`PC13` & `PB1`) |
| **STM32 Bare-metal BSP** | `firmware/mcu2_stm32/src/bsp_uart_log.h/.c` | `USART1` TX bare-metal trên `PA9` (`115200 bps`, 8N1) xuất PC Console 2 qua USB-TTL |
| **STM32 Entry** | `firmware/mcu2_stm32/src/main.c` | Khởi tạo toàn bộ BSP & chạy siêu vòng lặp non-blocking |

---

## 2. Chi tiết công việc: Làm gì & Làm như thế nào?

### 2.1. Circular Buffer SPSC tĩnh (`ring_buffer`) — **Làm đầu tiên!**
- Viết xong trước để Dev 1 build được firmware ESP32 (`esp32_spi_hal.c` gọi `rb_init`, `rb_push`, `rb_pop`, `rb_reset`).
- Dùng chỉ số đơn điệu `volatile size_t head, tail` và phép mặt nạ `idx & mask` (`capacity` bắt buộc là lũy thừa của 2, VD `128`).
- Khi đầy (`(head - tail) >= capacity`): không ghi đè dữ liệu cũ, tăng `overflow_count` và trả `RB_ERR_FULL`.
- An toàn SPSC (Single-Producer Single-Consumer): ISR chỉ gọi `rb_push` vào RX (và `rb_pop` từ TX), còn `main()` chỉ gọi `rb_pop` từ RX (và `rb_push` vào TX).

### 2.2. Driver SPI1 Slave ngắt + `EXTI4` (`bsp_spi_slave`)
- **Chân:** `PA4 (NSS + EXTI4)`, `PA5 (SCK)`, `PA6 (MISO AF Push-Pull)`, `PA7 (MOSI)`, `PB0 (SLAVE_RDY Output Push-Pull, init LOW)`.
- **Cấu hình thanh ghi:** SPI1 Slave, Mode 0 (`CPOL=0, CPHA=0`), 8-bit, MSB First, **Hardware NSS (`SSM=0`)**, bật `RXNEIE` và `ERRIE`.
- **Phân biệt pha Write / Read ngay ở byte đầu (`MOSI[0]`):**
  - `MOSI[0] == 0xA5` → **Write Phase**: tắt ngay `TXEIE` (nếu đang bật) và đẩy toàn bộ byte nhận được vào `rx_rb`.
  - `MOSI[0] == 0xFF` → **Read Phase**: bỏ qua byte dummy trên MOSI, chỉ để ngắt `TXE` bơm khung phản hồi từ `tx_rb` ra `SPI1->DR` (hết byte thì đệm `0xFF`).
- **Xử lý lỗi phần cứng trong `SPI1_IRQn`:** Khi cờ `OVR` hoặc `MODF` bật, đọc `DR` rồi `SR` để xóa sạch cờ lỗi, tránh treo ngắt vĩnh viễn.
- **Chuẩn bị pha Read (chống TX underrun):** Khi `CS == HIGH`, nạp khung phản hồi vào `tx_rb`, tắt/bật `SPE` để xả shift register cũ, nạp sẵn byte đầu tiên (`0xA5`) vào `SPI1->DR`, bật `TXEIE`, sau đó mới kéo `PB0 (SLAVE_RDY) = HIGH`.
- **Ngắt `EXTI4` cạnh lên `PA4 (CS)`:** Kéo ngay `SLAVE_RDY = LOW`, tắt `TXEIE`, đặt cờ `cs_rising_event = true` để `main()` reset sạch parser FSM.

### 2.3. Phiên Slave & Idempotency (`slave_handler`)
- Gọi lại `spi_parser_feed_byte()` từ `spi_proto.c` của Dev 1 để giải mã từng byte lấy ra từ `rx_rb` (chạy hoàn toàn **ngoài ISR**).
- Kiểm tra lỗi khung:
  - `PROTO_PARSE_ERR_BAD_VER` → tăng `rx_err_cnt`, đóng gói `NACK(ERR_UNSUPPORTED_VER)`.
  - `PROTO_PARSE_ERR_BAD_LEN` → tăng `rx_err_cnt`, đóng gói `NACK(ERR_INVALID_LEN)`.
  - `PROTO_PARSE_ERR_BAD_CRC` → tăng `rx_err_cnt`, đóng gói `NACK(ERR_CRC)`.
- **Idempotency an toàn gói đầu tiên (`SEQ=0`):**
  - Lưu `bool has_last_seq` (khởi tạo `false`), `uint8_t last_seq`, và bản sao khung phản hồi gần nhất `last_resp_buf`.
  - Nếu `has_last_seq && (req.seq == last_seq)`: **không thực thi lại lệnh** (đặc biệt bảo vệ `CMD_STEP_THRESH` không bị tăng 2 lần khi `TEST IDEMP` hoặc retry), in log `[IDEMP] DUP SEQ=... -> REPLAY CACHE` và nạp lại `last_resp_buf`.
- Thực thi đủ 7 lệnh V2.0 (`PING`, `READ`, `SET_THRESH`, `STEP_THRESH`, `SET_LED`, `SET_RATE`, `GET_STAT`), kiểm tra biên tham số (trả `NACK(ERR_OUT_OF_RANGE)` / `ERR_UNKNOWN_CMD` / `ERR_INVALID_LEN`), lưu cache phản hồi và gọi chuẩn bị pha Read.

### 2.4. Bus I2C dùng chung cho AHT20 (`0x38`) & OLED (`0x3C`) + LED + Console 2
- **`bsp_i2c_bus`:** Software I2C Open-Drain trên `PB6 (SCL)` và `PB7 (SDA)` (~100 kHz). Tránh hoàn toàn lỗi silicon errata I2C1 trên STM32F103 và không bị treo nếu rút dây cảm biến.
- **`bsp_aht20` + `env_ctrl` (Non-blocking, 0 float):**
  - Định kỳ mỗi `sample_rate_ms` (`500..10000 ms`, mặc định `1000 ms`), gửi lệnh kích đo `0xAC 0x33 0x00` tới địa chỉ `0x38` rồi **thoát ngay về vòng `main()`** (không dùng `delay_ms(80)`!).
  - Sau khi đủ `>= 85 ms`, đọc 6 byte dữ liệu từ AHT20, kiểm tra bit Busy `[7] == 0`, tính toán bằng số nguyên:
    - `temp_x10 = (int16_t)(((int64_t)raw_temp * 2000LL) >> 20) - 500;`
    - `humi_x10 = (uint16_t)(((uint64_t)raw_humi * 1000ULL) >> 20);`
  - Cập nhật trạng thái cảnh báo `alert = (sensor_ok && temp_x10 >= thresh_c * 10)` và điều khiển LED (`PC13` Active-Low + `PB1` Active-High).
- **`bsp_oled_led`:** Khởi tạo SSD1306 (`0x3C`), hiện màn hình chào `2000 ms` có MSSV 3 thành viên; sau đó chỉ vẽ lại khi `oled_dirty == true` (tối đa mỗi `200 ms`, luôn vẽ **sau khi** đã kéo `SLAVE_RDY = HIGH` để không làm trễ SPI).
- **`bsp_uart_log`:** Cấu hình `USART1` `PA9` TX `115200 bps` để in các sự kiện SPI, Idempotency, đọc AHT20 và cảnh báo `ALERT` ra PC Console 2.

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

### 3.2. Siêu vòng lặp chính `main()` trên STM32 (Non-blocking)

```mermaid
flowchart TD
    BOOT["Boot STM32 (72 MHz, SysTick 1ms)\nInit USART1, SPI1 Slave, Soft-I2C,\nAHT20 (0x38), OLED (0x3C), LED"] --> SPLASH["OLED Splash Screen (2000ms)\nDisplay Group MSSV"]
    SPLASH --> LOOP["main() while(1)"]

    LOOP --> CS{"cs_rising_event?"}
    CS -->|"Yes"| RST["Clear flag\nspi_parser_reset()"] --> RX
    CS -->|"No"| RX{"rx_rb has bytes?"}

    RX -->|"Yes"| PARSE["Pop byte -> spi_parser_feed_byte()"]
    PARSE -->|"IN_PROGRESS"| RX
    PARSE -->|"ERR (VER/LEN/CRC)"| NACK["rx_err++\nBuild NACK + Log USART1\nPreload SPI1->DR + SLAVE_RDY=HIGH"] --> ENV
    PARSE -->|"FRAME_OK"| IDEMP{"has_last_seq &&\nreq.seq == last_seq?"}

    IDEMP -->|"Yes (Duplicate)"| CACHE["Log [IDEMP] REPLAY CACHE\nLoad cached ACK/NACK\nSLAVE_RDY=HIGH"] --> ENV
    IDEMP -->|"No (New SEQ)"| EXEC["rx_ok++, execute CMD on env_ctrl\nCache response + Log USART1\nPreload 0xA5 + TXEIE + SLAVE_RDY=HIGH"] --> ENV

    RX -->|"No"| ENV["env_ctrl_tick(now_ms)"]
    ENV --> AHT{"Time to trigger\nor 85ms elapsed?"}
    AHT -->|"Trigger"| TRIG["hal_aht20_trigger() (0x38)\naht_measuring = true"] --> OLED
    AHT -->|"Read >= 85ms"| READAHT["hal_aht20_read_result()\nUpdate temp_x10, humi_x10,\nAlert & LED, oled_dirty=true"] --> OLED
    AHT -->|"Idle"| OLED{"oled_dirty &&\n>= 200ms?"}

    OLED -->|"Yes"| DRAW["hal_oled_render_env() (0x3C)\noled_dirty = false"] --> LOOP
    OLED -->|"No"| LOOP
```

---

## 4. Kết quả đạt được & Tiêu chí nghiệm thu (Deliverables)

### Tiêu chí hoàn thành của Dev 2
- [ ] `ring_buffer.h/.c` hoàn thành sớm nhất, pass toàn bộ test wrap-around/overflow và giúp Dev 1 build thành công ESP32.
- [ ] Firmware STM32 build 0 error bằng `arm-none-eabi-gcc` và nạp chạy ổn định trên Blue Pill qua ST-Link V2.
- [ ] Giao tiếp SPI1 Slave bằng ngắt (`SPI1_IRQn` + `EXTI4`) chạy thông với ESP32 trên toàn bộ 7 lệnh V2.0 và 6 lệnh `TEST` (`CRC`, `IDEMP`, `NOISE`, `VER`, `CMD`, `BURST`).
- [ ] AHT20 (`0x38`) và OLED SSD1306 (`0x3C`) chạy ổn định **chung 1 bus I2C `PB6/PB7`** không treo bus, cập nhật nhiệt độ/độ ẩm thật và bật LED `PC13`/`PB1` khi `T >= TH`.
- [ ] Console 2 (`USART1 PA9`, `115200 bps`) in đầy đủ log nhận SPI, CRC, Idempotency và cảnh báo để đối chiếu trực tiếp với Console 1 của ESP32.

### Ví dụ kết quả đầu ra mong đợi
**Trên Console 2 (STM32 — USB-TTL `PA9`):**
```text
[0ms][STM32] Boot 72MHz | SPI1 Slave | I2C PB6/PB7 (AHT20=OK, OLED=OK)
[1005ms][AHT20] T=28.4C H=64.2% TH=30C ALERT=0 LED=OFF
[8102ms][SPI_RX] SEQ=0 CMD=READ CRC=OK -> TX_ACK (T=28.4C H=64.2%)
[11202ms][SPI_ERR] BAD_CRC -> rx_err=1 -> TX_NACK(ERR_CRC)
[11208ms][SPI_RX] SEQ=1 CMD=PING CRC=OK -> TX_ACK
[14010ms][SPI_RX] SEQ=2 CMD=STEP_THRESH (+2) -> TH=32C -> TX_ACK
[14018ms][IDEMP]  DUP SEQ=2 -> REPLAY CACHED ACK (TH=32C)
[20105ms][ALERT]  T=32.5C >= TH=32C -> LED=ON, OLED=ALERT!
```

**Bố cục màn hình OLED SSD1306 (128×64):**
```text
+------------------------------+
| MSSV: 221xxxx   AUTO  ALERT! |
|                              |
|  T: 32.5 C      H: 76.2 %    |
|                              |
| TH:32C  R:1.0s  OK:25  E:2   |
+------------------------------+
```
