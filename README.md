# Dual-MCU Mini-VCU — Smart BLE-to-SPI Motor & Car Speedometer (V1.1)

Dự án đồ án môn *Giao tiếp và thu thập dữ liệu máy tính* (thời lượng **2 tuần**, mục tiêu 9–10/10) — Kiến trúc Dual-MCU trên cùng bo mạch đục lỗ (**ESP32-WROOM-32** + **STM32F103C8T6 Bare-metal**) giao tiếp qua **Custom Interrupt-Driven SPI Protocol + Circular Buffer**, điều khiển tốc độ motor DC mượt qua **BLE (Simplicity Connect)** và hiển thị **bảng đồng hồ tốc độ bán nguyệt có kim quay (Kiểu A) + MSSV nhóm** trên **OLED SSD1306 I2C**.

## Tài liệu thiết kế V-Model (V1.1)
- `SPEC.md` — Đặc tả yêu cầu V1.1 (Single Source of Truth, đồng bộ từ `SPEC.pdf`)
- `docs/01-requirements-audit.md` — Gate 1: Requirements & Hardware Constraint Audit
- `docs/02-hld.md` — Gate 2: High-Level Design, Folder Structure, Execution Model, Memory Budget & ADRs
- `docs/03-lld.md` — Gate 3: Low-Level Design, 13 Frozen `.h` Contracts (`6 shared + 7 hal`) & 4 FSM Tables
- `docs/04-dev-plan.md` — Gate 4: Implementation Plan (2 tuần) & Work Packages (`WP-01..WP-10`)
- `docs/05-test-plan.md` — Gate 5: Verification & Test Plan (`TC-U`, `TC-I`, `TC-H` + Traceability Matrix)

## Phân chia quyền sở hữu (Nhóm 3 người)
- **Dev 1 (MCU1 — ESP32):** `shared/*/spi_proto.*`, `shared/*/ble_cmd_parser.*`, `shared/*/master_session.*`, `hal/common/hal_time.h`, `hal/mcu1/*`, `firmware/mcu1_esp32/`
- **Dev 2 (MCU2 — STM32 Bare-metal):** `shared/*/ring_buffer.*`, `shared/*/slave_handler.*`, `shared/*/vcu_ctrl.*`, `hal/mcu2/*`, `firmware/mcu2_stm32/`
- **QA / Test Engineer (CppUTest + CppUMock + HIL):** `tests/` (`unit_test_runner` + `integration_test_runner`)

## Lệnh Build & Test nhanh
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
