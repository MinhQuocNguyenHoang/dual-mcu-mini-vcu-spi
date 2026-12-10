# Dual-MCU Smart Environmental Node — BLE-to-SPI Sensor Telemetry & Alert System (V2.0)

Dự án đồ án môn *Giao tiếp và thu thập dữ liệu máy tính* (**thời lượng 2 tuần**, mục tiêu **9–10/10 + Bonus**) — Kiến trúc Dual-MCU (**ESP32-WROOM-32** + **STM32F103C8T6 Bare-metal**) giao tiếp qua **Custom Interrupt-Driven SPI Protocol + Circular Buffer**, nhận lệnh không dây qua **BLE (Simplicity Connect)** để đọc cảm biến nhiệt độ/độ ẩm **AHT20**, đổi chu kỳ lấy mẫu, cài ngưỡng cảnh báo, điều khiển LED và hiển thị lên **OLED SSD1306** (dùng **chung 1 bus I2C `PB6/PB7`**), kèm **6 lệnh Fault Injection** chứng minh trực tiếp trên **2 cửa sổ Console của cả 2 MCU**.

## Tài liệu chính
- [SPEC.md](SPEC.md) — Đặc tả chuẩn V2.0 (Single Source of Truth: sơ đồ Mermaid, sơ đồ chân, BOM linh kiện, bảng lệnh BLE/SPI, 6 lệnh `TEST`)
- [docs/dev1-esp32-work-guide.md](docs/dev1-esp32-work-guide.md) — Chi tiết công việc, kết quả & flowchart của **Dev 1 (MCU1 — ESP32)**
- [docs/dev2-stm32-work-guide.md](docs/dev2-stm32-work-guide.md) — Chi tiết công việc, kết quả & flowchart của **Dev 2 (MCU2 — STM32 Bare-metal)**
- [docs/dev3-qa-test-work-guide.md](docs/dev3-qa-test-work-guide.md) — Chi tiết công việc, kết quả & flowchart của **Dev 3 (QA / Test Engineer)**
- [docs/uart-a-hardware-communication-protocol.pdf](docs/uart-a-hardware-communication-protocol.pdf) — Tài liệu tham khảo bài báo giao thức phần cứng của giảng viên

## Phân chia quyền sở hữu (Nhóm 3 người)
- **Dev 1 (MCU1 — ESP32):** `shared/*/spi_proto.*`, `shared/*/ble_cmd_parser.*`, `shared/*/master_session.*`, `hal/common/hal_time.h`, `hal/mcu1/*`, `firmware/mcu1_esp32/`
- **Dev 2 (MCU2 — STM32 Bare-metal):** `shared/*/ring_buffer.*`, `shared/*/slave_handler.*`, `shared/*/env_ctrl.*`, `hal/mcu2/*`, `firmware/mcu2_stm32/`
- **Dev 3 (QA / Test Engineer):** `tests/host/test_core.c`, `tests/hil/hil_test_runner.py`, kịch bản test BLE/SPI Fault-Injection & báo cáo kiểm thử

## Sơ đồ chân nhanh (Toàn bộ 3.3V, chung GND)
- **SPI (Mode 0, 250 kHz):** ESP32 `18/23/19/5/27` ↔ STM32 `PA5(SCK) / PA7(MOSI) / PA6(MISO) / PA4(CS) / PB0(SLAVE_RDY)`
- **Shared I2C (STM32):** `PB6 (SCL)` & `PB7 (SDA)` nối song song **AHT20 (`0x38`)** + **OLED SSD1306 (`0x3C`)**
- **Alert LED (STM32):** Onboard `PC13` (+ tùy chọn LED/Buzzer ngoài `PB1`)
- **Dual Console (115200 bps):** ESP32 qua USB-UART0 | STM32 qua `PA9 (USART1_TX)` → USB-TTL

## Lệnh Build & Test nhanh
```bash
# 1. Host Self-Test (C99 thuần, 0 thư viện ngoài)
gcc -std=c99 -Wall -Wextra -Werror \
    -Ishared/include -Ihal/common -Ihal/mcu1 -Ihal/mcu2 \
    tests/host/test_core.c \
    shared/src/ring_buffer.c shared/src/spi_proto.c shared/src/ble_cmd_parser.c \
    shared/src/slave_handler.c shared/src/env_ctrl.c \
    -o build/test_core && ./build/test_core

# 2. MCU1 (ESP32 — ESP-IDF v5.x)
idf.py -C firmware/mcu1_esp32 set-target esp32
idf.py -C firmware/mcu1_esp32 build
idf.py -C firmware/mcu1_esp32 -p /dev/ttyUSB0 flash monitor

# 3. MCU2 (STM32F103C8T6 — Bare-metal arm-none-eabi-gcc)
cmake -S firmware/mcu2_stm32 -B build/stm32 -DCMAKE_TOOLCHAIN_FILE=firmware/mcu2_stm32/cmake/arm-none-eabi.cmake
cmake --build build/stm32
openocd -f interface/stlink.cfg -f target/stm32f1x.cfg -c "program build/stm32/mcu2_stm32.elf verify reset exit"

# 4. Theo dõi log song song 2 MCU (HIL Python)
python3 tests/hil/hil_test_runner.py --esp /dev/ttyUSB0 --stm /dev/ttyUSB1
```
