# Smart BLE-to-SPI Actuator Test Bench (V1)

Dự án đồ án môn *Giao tiếp và thu thập dữ liệu máy tính* — Kiến trúc Dual-MCU trên cùng bo mạch (**ESP32-WROOM-32** + **STM32F103C8T6 Bare-metal**) giao tiếp qua **Custom Interrupt-Driven SPI Protocol + Circular Buffer** và điều khiển/giám sát qua **BLE (Simplicity Connect)**.

## Tài liệu thiết kế V-Model
- `SPEC.md` — Đặc tả yêu cầu V1 (Single Source of Truth)
- `docs/01-requirements-audit.md` — Gate 1: Requirements & Hardware Constraint Audit
- `docs/02-hld.md` — Gate 2: High-Level Design, Folder Structure, Execution Model, Memory Budget & ADRs
- `docs/03-lld.md` — Gate 3: Low-Level Design, 9 Frozen `.h` Contracts & 5 FSM Tables
- `docs/04-dev-plan.md` — Gate 4: Implementation Plan & Work Packages (`WP-01..WP-10`)
- `docs/05-test-plan.md` — Gate 5: Verification & Test Plan (`TC-U`, `TC-I`, `TC-H` + Traceability Matrix)

## Phân chia quyền sở hữu (Nhóm 3 người)
- **Dev 1 (MCU1 — ESP32):** `shared/*/spi_proto.*`, `shared/*/ble_cmd_parser.*`, `shared/*/master_session.*`, `hal/common/hal_time.h`, `hal/mcu1/*`, `firmware/mcu1_esp32/`
- **Dev 2 (MCU2 — STM32 Bare-metal):** `shared/*/ring_buffer.*`, `shared/*/slave_handler.*`, `shared/*/vcu_ctrl.*`, `hal/mcu2/*`, `firmware/mcu2_stm32/`
- **QA / Test Engineer (CppUTest + CppUMock + HIL):** `tests/`
