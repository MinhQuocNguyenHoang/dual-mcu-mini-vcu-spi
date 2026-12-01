# Requirement Specification — BLE-to-SPI Dual-MCU Automotive Mini VCU

## 1. Project Overview & Objectives
- **Project Name:** BLE-Controlled Dual-MCU Automotive Mini VCU over Custom Interrupt-Driven SPI Protocol
- **Target Score Tier:** 9–10 / 10 (đáp ứng trọn vẹn phần bắt buộc 7–8đ và phần nâng cao tự thiết kế giao thức 9–10đ)
- **System Summary:** Hệ thống nhúng gồm 2 vi điều khiển (MCU1 — ESP32-WROOM-32 và MCU2 — STM32F103C8T6) giao tiếp có dây qua bus **SPI** sử dụng cơ chế **Interrupt + Circular Buffer** và **giao thức giao dịch nhị phân tự thiết kế** (tham khảo tư duy đóng khung Header/Command/Length/CRC từ tài liệu Analog Devices Analog Dialogue Vol. 54, No. 4, nhưng thiết kế mới hoàn toàn cho kiến trúc SPI Master–Slave có đồng bộ 2 chiều, chống thực thi trùng và phát hiện lỗi dây). Người dùng điều khiển từ điện thoại (BLE Scanner — app Simplicity Connect) gửi lệnh tới MCU1 (BLE Advertiser); MCU1 chuyển lệnh qua SPI xuống MCU2 (Mini VCU) để điều khiển **xi nhan 4 chế độ**, **tốc độ động cơ DC qua PWM ramping**, **phanh hãm động năng dừng gấp (Active Brake)** và **khóa liên động an toàn (E-Stop Latch & BLE Fail-Safe)**, sau đó in kết quả thực thi có cấu trúc ra Serial Console.
- **Team Size:** 3 thành viên (2 Firmware Developers + 1 QA/Test Engineer dùng **CppUTest + CppUMock**).

---

## 2. System Topology & End-to-End Flow

```text
[Smartphone: BLE Scanner]
   (Simplicity Connect)
           |  BLE GATT Write (Command) / Notify (Result - Optional)
           v
[MCU1: ESP32-WROOM-32 (ESP-IDF) — BLE Advertiser + SPI Master] ---> [PC Serial Console (USB-UART0)]
           |  Wired SPI 3.3V (SCK, MOSI, MISO, CS) + SLAVE_RDY (EXTI) + GND
           |  SPI Interrupt + Circular Buffer + Custom SPI Transaction Protocol
           v
[MCU2: STM32F103C8T6 (Bare-metal) — SPI Slave + Mini VCU]
   ├── 2x Yellow LEDs (Turn Signal Left PB12 / Right PB13, 1.5 Hz)
   ├── 1x Red LED (Brake / E-Stop Indicator PB14)
   └── 1x DC Motor via TB6612FNG H-Bridge Driver (PA8 PWM + PB1/PB10 Coast & Active Brake)
       (Separate VMOT Power Supply 5V-12V, Common GND with MCU2)
```

**Luồng giao dịch chuẩn 3 bước (End-to-End Transaction):**
1. **Nhận lệnh không dây (BLE):** MCU1 phát quảng bá BLE (**Advertiser / Peripheral**). Điện thoại (**Scanner / Central**, app Simplicity Connect) quét, kết nối và ghi chuỗi lệnh vào GATT Characteristic.
2. **Pha Ghi lệnh SPI (Write Phase — MCU1 → MCU2):**
   - MCU1 chuẩn hóa và kiểm tra cú pháp lệnh BLE, đóng gói khung nhị phân (`REQ` với số thứ tự `SEQ` tăng dần), đẩy vào TX Circular Buffer.
   - MCU1 kéo `CS` xuống `LOW`, giữ trễ chuẩn bị tối thiểu `50 µs`, truyền trọn khung bằng ngắt SPI TX/RX rồi nhả `CS` lên `HIGH`.
   - MCU2 nhận từng byte trong SPI RX ISR đưa vào RX Circular Buffer; ngoài ISR, bộ giải mã FSM đọc byte, kiểm tra `SOF`, `VER`, `LEN`, `CRC-16`.
3. **Thực thi & Pha Đọc phản hồi SPI (Execution & Read Phase — MCU2 → MCU1):**
   - MCU2 kiểm tra điều kiện an toàn (E-Stop Latch, ưu tiên Hazard, idempotency theo `SEQ`), thực thi lệnh trên ngoại vi (Xi nhan / Motor DC / Đèn phanh), đóng gói khung `ACK` hoặc `NACK`, nạp vào TX Circular Buffer, nạp sẵn byte đầu (`0xA5`) vào thanh ghi SPI TX và kéo chân **`SLAVE_RDY` lên `HIGH`**.
   - MCU1 nhận ngắt ngoài EXTI (cạnh lên `SLAVE_RDY`, chỉ đặt cờ trong ISR). Ở luồng chính, MCU1 kéo `CS` xuống `LOW`, giữ `>= 50 µs`, đẩy dummy bytes (`0xFF`) để đọc khung phản hồi về RX Circular Buffer bằng ngắt SPI, sau đó nhả `CS` lên `HIGH` (MCU2 phát hiện cạnh lên `CS` thì kéo `SLAVE_RDY` về `LOW`).
   - MCU1 giải mã khung phản hồi, đối chiếu `SEQ` và `CRC-16`, in kết quả chi tiết ra **Console** (và tùy chọn gửi BLE Notification về điện thoại).

---

## 3. Team Roles & Architectural Ownership Constraints
Kiến trúc phải phân tách sao cho 3 thành viên triển khai song song ngay sau khi đóng băng các file header `.h` ở Gate 3:
- **Shared Hardware-Independent Core (Dùng chung cho cả MCU1 & MCU2):**
  - `ring_buffer`: Circular Buffer cấp phát tĩnh, an toàn giữa ISR và main loop/task.
  - `spi_proto`: Bộ đóng gói Encoder, bộ giải mã FSM Decoder, bộ tính `CRC-16/CCITT-FALSE`.
- **Dev 1 (MCU1 — ESP32 Wireless Gateway & SPI Master):** Tích hợp BLE Stack trên ESP-IDF (NimBLE Advertising + GATT + Fail-Safe khi mất kết nối), bộ phân tích lệnh BLE (`ble_cmd_parser`), driver SPI Master Interrupt + Circular Buffer + EXTI `SLAVE_RDY`, máy trạng thái quản lý giao dịch (`master_session`: Timeout/Retry/Queue), bộ xuất log Console.
- **Dev 2 (MCU2 — STM32 Bare-metal SPI Slave & Mini VCU):** Driver SPI Slave thanh ghi/CMSIS dùng Interrupt + Circular Buffer + EXTI `CS` + điều khiển `SLAVE_RDY`, bộ xử lý phiên Slave (`slave_handler` có chống thực thi trùng theo `SEQ`), và lõi điều khiển xe (`vcu_ctrl`: Turn Signal FSM, Motor PWM Ramp, Active Brake Timer, E-Stop Interlock cho TB6612FNG).
- **QA / Test Engineer (CppUTest + CppUMock):**
  - Xây dựng hạ tầng chạy test tự động trên Host PC bằng **CppUTest + CppUMock** (CMake/Makefile).
  - Viết Unit Test toàn diện cho `ring_buffer`, `spi_proto`, `ble_cmd_parser`, `master_session`, `slave_handler`, `vcu_ctrl`.
  - Viết Integration Test nối vòng Master ↔ Slave có bơm lỗi (lật bit CRC, mất `SLAVE_RDY`, trùng `SEQ` trên lệnh `SPD +`, tràn buffer) và thực hiện đo kiểm HIL trên mạch thật (Logic Analyzer + Simplicity Connect).

---

## 4. Functional Requirements

### 4.1. Wireless Subsystem — BLE (MCU1)
- **REQ-FUNC-001 (BLE Roles):** MCU1 hoạt động ở chế độ BLE Peripheral / Advertiser với tên thiết bị `FW_MINI_VCU`. Điện thoại đóng vai trò BLE Central / Scanner sử dụng ứng dụng Simplicity Connect.
- **REQ-FUNC-002 (BLE GATT Service):** Cung cấp tối thiểu 1 Custom GATT Service gồm:
  - **Command Characteristic** (`Write` / `Write Without Response`): nhận chuỗi lệnh UTF-8 từ điện thoại.
  - **Status Characteristic** (`Read`, `Notify` — khuyến khích): phản hồi trạng thái thực thi ngắn gọn về điện thoại.
- **REQ-FUNC-003 (BLE Command Grammar):** Hỗ trợ bộ lệnh văn bản dễ thao tác trên Simplicity Connect (không phân biệt hoa/thường, tự cắt bỏ khoảng trắng đầu/cuối và `\r\n`):
  - `SIG L` / `SIG R` / `SIG H` / `SIG OFF` — Điều khiển xi nhan Trái / Phải / Hazard / Tắt.
  - `SPD <0..100>` — Đặt tốc độ mục tiêu theo phần trăm (ví dụ `SPD 60`, `SPD 0`).
  - `SPD +` / `SPD -` — Tăng / giảm tốc độ mục tiêu mỗi bước `10%` (kẹp trong biên `0..100%`).
  - `BRAKE` — Phanh chủ động dừng gấp động cơ (Active Brake + đèn phanh đỏ).
  - `ESTOP` — Phanh khẩn cấp + chốt khóa an toàn + bật đèn Hazard.
  - `RESET` — Mở khóa trạng thái `ESTOP_LATCHED` (tắt khóa an toàn để cho phép chạy lại).
  - `STAT` — Đọc toàn bộ thông số Telemetry hiện tại từ MCU2.
  - `PING` — Kiểm tra sống/chết kết nối SPI với MCU2.
- **REQ-FUNC-004 (Invalid BLE Input & Command Queue):**
  - Chuỗi sai cú pháp hoặc vượt `MAX_BLE_CMD_LEN = 32 bytes` → không phát gói SPI, in báo lỗi cú pháp rõ ràng ra Console.
  - Hỗ trợ hàng đợi lệnh tĩnh (tối thiểu `4` lệnh) trên MCU1 để không mất lệnh khi người dùng gửi liên tiếp; nếu hàng đợi đầy thì báo `BUSY` ra Console.
- **REQ-FUNC-005 (BLE Re-advertising & Disconnect Fail-Safe):**
  - Khi điện thoại ngắt kết nối BLE, MCU1 phải tự động quảng bá lại trong vòng `<= 1000 ms` không cần reset.
  - **Fail-Safe khi mất BLE:** Ngay khi phát hiện mất kết nối BLE, nếu trạng thái xe gần nhất đang chạy (`speed > 0` hoặc chưa chắc chắn đã dừng), MCU1 tự động phát lệnh `CMD_ESTOP` xuống MCU2 để dừng xe an toàn và in cảnh báo `[FAILSAFE] BLE disconnected -> Sent CMD_ESTOP` ra Console.

### 4.2. Wired Physical & Driver Layer — SPI + Interrupt + Circular Buffer (Tiêu chuẩn 7–8đ)
- **REQ-FUNC-006 (SPI Bus & Handshake Configuration):** Kết nối có dây giữa MCU1 (Master) và MCU2 (Slave) gồm 5 đường tín hiệu (`SCK`, `MOSI`, `MISO`, `CS`, `SLAVE_RDY`) và `GND` chung:
  - Chế độ SPI: **Mode 0 (`CPOL = 0, CPHA = 0`)**, khung 8-bit, **MSB First**, Full-Duplex.
  - Tốc độ `SCK`: mặc định `250 kHz` (cấu hình được lúc biên dịch trong dải `100 kHz – 1 MHz` để SPI Slave ISR kịp xử lý từng byte mà không xảy ra Overrun `OVR`).
  - Chân `CS` (Active-Low): MCU1 điều khiển theo từng pha Write/Read; giữ khoảng trễ chuẩn bị tối thiểu `>= 50 µs` từ lúc kéo `CS` xuống tới xung `SCK` đầu tiên.
  - Chân `SLAVE_RDY` (Active-High): MCU2 cấu hình Output Push-Pull (khởi tạo `LOW`); MCU1 cấu hình Input **Pull-Down** kèm ngắt ngoài EXTI cạnh lên (đảm bảo khi rút dây, MCU1 luôn đọc `LOW`).
- **REQ-FUNC-007 (Interrupt-Driven SPI I/O):** Cả MCU1 và MCU2 **bắt buộc** sử dụng ngắt SPI (RX/TX Interrupt) cho truyền nhận dữ liệu. Cấm vòng lặp `while` blocking polling chờ từng byte SPI trong luồng chính.
- **REQ-FUNC-008 (Circular Buffer):** Cả MCU1 và MCU2 **bắt buộc** dùng **Circular Buffer (Ring Buffer)** tự cài đặt cho cả TX và RX để tách tầng ISR khỏi tầng protocol:
  - Cấp phát tĩnh, dung lượng lũy thừa của 2 (tối thiểu `128 bytes`).
  - Cung cấp đủ API: `init`, `push`, `pop`, `peek`, `is_empty`, `is_full`, `count`, `reset`.
  - Khi đầy: không ghi tràn bộ nhớ, drop byte mới và tăng bộ đếm chẩn đoán `overflow_count`.

### 4.3. Custom SPI Transaction Protocol (Tự thiết kế mới — Tiêu chuẩn 9–10đ)
- **REQ-FUNC-009 (Binary Frame Layout):** Mọi gói `REQ`, `ACK`, `NACK` trên đường SPI tuân thủ đúng cấu trúc sau:

| Thứ tự | Trường | Kích thước | Chi tiết |
| :--- | :--- | :--- | :--- |
| 1 | **SOF** | 1 byte | `0xA5` — Start-of-Frame cố định (tránh nhầm với đường MISO rảnh `0x00` hoặc `0xFF`). |
| 2 | **VER_TYPE** | 1 byte | Bit `[7:4]`: Protocol Version (`0x1`). Bit `[3:0]`: Frame Type (`0x1 = REQ`, `0x2 = ACK`, `0x3 = NACK`, `0x4 = EVT`). |
| 3 | **SEQ** | 1 byte | Số thứ tự giao dịch (`0..255`), MCU1 tăng 1 sau mỗi giao dịch mới; `ACK`/`NACK` bắt buộc phản hồi khớp `SEQ`. |
| 4 | **CMD** | 1 byte | Mã lệnh nghiệp vụ (xem REQ-FUNC-010). |
| 5 | **LEN** | 1 byte | Độ dài trường Payload (`0` đến `MAX_PAYLOAD_LEN = 32`). |
| 6 | **PAYLOAD** | `LEN` bytes | Dữ liệu đi kèm (0 byte nếu `LEN == 0`). |
| 7 | **CRC16** | 2 bytes | **CRC-16/CCITT-FALSE** (Poly `0x1021`, Init `0xFFFF`), Big-Endian (MSB trước), tính trên toàn bộ byte từ `SOF` đến hết `PAYLOAD`. |

  - *Kích thước khung:* Tối thiểu `7 bytes` (`LEN = 0`), tối đa `39 bytes` (`LEN = 32`).
- **REQ-FUNC-010 (Command, Telemetry & Error Code Table):**

| Mã `CMD` | Tên lệnh | `REQ` Payload | `ACK` Payload |
| :--- | :--- | :--- | :--- |
| `0x01` | `CMD_PING` | `LEN = 0` | `LEN = 1`: `[0x55]` |
| `0x02` | `CMD_SET_SIGNAL` | `LEN = 1`: `[sig_mode]` (`0=OFF, 1=LEFT, 2=RIGHT, 3=HAZARD`) | `LEN = 1`: `[active_sig_mode]` |
| `0x03` | `CMD_SET_SPEED` | `LEN = 1`: `[target_pct]` (`0..100`) | `LEN = 2`: `[current_pct, target_pct]` |
| `0x04` | `CMD_STEP_SPEED` | `LEN = 1`: `[delta]` (`int8_t`, VD `+10` / `-10`) | `LEN = 2`: `[current_pct, target_pct]` |
| `0x05` | `CMD_BRAKE` | `LEN = 0` | `LEN = 2`: `[current_pct=0, motor_state]` |
| `0x06` | `CMD_ESTOP` | `LEN = 0` | `LEN = 2`: `[current_pct=0, active_sig_mode=3]` |
| `0x07` | `CMD_ESTOP_RESET` | `LEN = 0` | `LEN = 2`: `[estop_latched=0, active_sig_mode]` |
| `0x08` | `CMD_GET_TELEMETRY` | `LEN = 0` | `LEN = 5`: `[sig_mode, current_pct, target_pct, motor_state, fault_flags]` |

  - Quy ước `motor_state`: `0 = COAST_STOP`, `1 = RUNNING`, `2 = ACTIVE_BRAKING`, `3 = ESTOP_LATCHED`.
  - Quy ước `NACK` (`LEN = 1`: `[error_code]`): `0x01 ERR_CRC`, `0x02 ERR_UNSUPPORTED_VER`, `0x03 ERR_UNKNOWN_CMD`, `0x04 ERR_INVALID_LEN`, `0x05 ERR_OUT_OF_RANGE`, `0x06 ERR_ESTOP_ACTIVE`, `0x07 ERR_HAZARD_PRIORITY`, `0x08 ERR_BUSY`, `0x09 ERR_EXEC_FAILED`.
- **REQ-FUNC-011 (SPI Frame Parser & Resynchronization):**
  - Giải mã khung bằng FSM đọc byte từ RX Circular Buffer ở ngoài ISR: chờ `SOF == 0xA5` → đọc `VER_TYPE`, `SEQ`, `CMD`, `LEN` → chặn ngay nếu `LEN > MAX_PAYLOAD_LEN` → đọc `LEN` byte payload → kiểm tra `CRC-16`.
  - Khi kết thúc phiên `CS` (cạnh lên `CS` trên MCU2 hoặc khi MCU1 nhả `CS`), FSM parser bắt buộc reset sạch về trạng thái chờ `SOF` để phiên kế tiếp không bị trượt byte.
  - Trong pha Read Response, nếu MCU1 đọc byte đầu khác `0xA5` (như `0xFF` hay `0x00` do đứt dây MISO), hủy đọc ngay và chuyển sang cơ chế Retry.
- **REQ-FUNC-012 (Timeout, Retry & Idempotency):**
  - Sau pha Write, MCU1 chờ `SLAVE_RDY == HIGH` tối đa `300 ms`. Nếu timeout hoặc khung Read sai `CRC-16`/lệch `SEQ`, MCU1 gửi lại gói `REQ` **giữ nguyên `SEQ` cũ** tối đa `2 lần` (tổng 3 lần thử) trước khi báo lỗi giao dịch ra Console.
  - **Tính Idempotent trên MCU2:** MCU2 lưu `last_seq` và bản tin phản hồi gần nhất. Nếu nhận lại gói `REQ` hợp lệ có `SEQ == last_seq`, MCU2 **không thực thi lại tác vụ** mà nạp lại phản hồi cũ để trả MCU1 (đặc biệt quan trọng với `CMD_STEP_SPEED` để tránh retry làm tăng/giảm tốc 2 lần `+20%` thay vì `+10%`).

### 4.4. Automotive Mini VCU Control Logic (MCU2) & Console Reporting (MCU1)
- **REQ-FUNC-013 (Turn Signal FSM — 2 LED Vàng):**
  - Quản lý 4 trạng thái: `SIG_OFF` (mặc định khi reset), `SIG_LEFT`, `SIG_RIGHT`, `SIG_HAZARD`.
  - Chu kỳ nhấp nháy chuẩn ô tô **1.5 Hz** (`333 ms` bật / `333 ms` tắt) dùng mốc thời gian `sys_get_tick_ms()` hoàn toàn non-blocking; khi chuyển sang `SIG_HAZARD`, cả 2 LED phải nháy đồng pha.
  - **Quy tắc ưu tiên:** `SIG_HAZARD` có độ ưu tiên cao hơn `LEFT`/`RIGHT`. Khi đang ở `SIG_HAZARD`, lệnh `SIG L` hoặc `SIG R` bị từ chối với `NACK (ERR_HAZARD_PRIORITY)`; chỉ rời `SIG_HAZARD` khi nhận `SIG OFF` (và không bị khóa bởi E-Stop).
- **REQ-FUNC-014 (Motor DC PWM Speed Control & Slew-Rate Ramping):**
  - Điều khiển tốc độ động cơ DC theo dải `0..100%` bằng xung **PWM** (`10 kHz` mặc định trên `TIM1_CH1`) đưa vào mạch cầu H **TB6612FNG**.
  - **Slew-Rate Limiting (Tăng/giảm tốc mượt):** Khi `target_pct != current_pct`, MCU2 cập nhật `current_pct` từng bước `±5%` mỗi `50 ms` (cấu hình được) cho tới khi đạt `target_pct`.
  - Khi giảm tốc bình thường về `0%` (`SPD 0` hoặc `SPD -`), động cơ chuyển về chế độ **Thả trôi (Coast: `AIN1=0, AIN2=0`)** và đèn phanh đỏ giữ trạng thái **TẮT**.
  - Lệnh `CMD_SET_SPEED` có giá trị `> 100` phải bị từ chối với `NACK (ERR_OUT_OF_RANGE)`.
- **REQ-FUNC-015 (Active Brake — Phanh dừng gấp & Bảo vệ Cầu H):**
  - Khi nhận `CMD_BRAKE`: lập tức đặt `target_pct = 0`, `current_pct = 0`, cắt tiến trình ramp và kích chế độ **Active / Short Brake** trên TB6612FNG (`AIN1=1, AIN2=1`) để động cơ dừng khựng ngay lập tức, đồng thời bật **LED Đỏ (Brake)**.
  - Để tránh nóng mạch cầu H khi motor đã dừng hẳn, trạng thái Active Brake chỉ duy trì trong **`500 ms`** (non-blocking timer) rồi tự chuyển cầu H sang **Coast (`AIN1=0, AIN2=0`)**; LED Đỏ giữ sáng tổng cộng **`1500 ms`** rồi tự tắt.
  - Sau lệnh `CMD_BRAKE`, hệ thống **không** bị khóa; người dùng có thể gửi `SPD` để chạy lại ngay.
- **REQ-FUNC-016 (Emergency Stop Latch & Safety Interlock):**
  - Khi nhận `CMD_ESTOP`: thực hiện **Active Brake** lập tức (giữ `500 ms` rồi nhả Coast bảo vệ mạch), chốt hệ thống vào trạng thái **`ESTOP_LATCHED`**, bật **LED Đỏ sáng liên tục**, và tự động chuyển xi nhan sang **`SIG_HAZARD`**.
  - **Khóa liên động (Interlock):** Trong khi `ESTOP_LATCHED` đang kích hoạt, mọi lệnh điều khiển tốc độ (`CMD_SET_SPEED`, `CMD_STEP_SPEED`) và lệnh tắt Hazard (`SIG OFF` / `SIG L` / `SIG R`) đều bị từ chối bằng `NACK (ERR_ESTOP_ACTIVE)`.
  - Chỉ thoát khỏi `ESTOP_LATCHED` khi nhận đúng lệnh **`CMD_ESTOP_RESET`** (`RESET`): khi đó xóa cờ latch, tắt LED Đỏ, tắt `SIG_HAZARD` về `SIG_OFF` và giữ tốc độ ở `0%` (Coast) chờ lệnh tốc độ mới.
- **REQ-FUNC-017 (Structured Console Output on MCU1):** In log có mốc thời gian (`tick_ms`) rõ ràng ra Serial Console cho từng giai đoạn:
  - Sự kiện BLE (`ADV_START`, `CONNECTED`, `DISCONNECTED`, `RX_CMD`, `FAILSAFE`).
  - Sự kiện SPI (`TX_REQ`, `SLAVE_RDY`, `RETRY`, `RX_ACK`, `RX_NACK`, `TIMEOUT`).
  - Dòng tổng kết kết quả chuẩn, ví dụ:
    - `[10240ms][RESULT] SEQ=5 CMD=SET_SPEED STATUS=ACK CUR=45% TGT=60% RTT=7ms`
    - `[12800ms][RESULT] SEQ=6 CMD=BRAKE STATUS=ACK CUR=0% MOTOR=ACTIVE_BRAKING RTT=6ms`
    - `[15100ms][ERROR]  SEQ=7 CMD=SET_SPEED STATUS=NACK REASON=ERR_ESTOP_ACTIVE`

---

## 5. Non-Functional & Embedded Firmware Constraints
- **REQ-NFR-001 (Deterministic Static Memory):** Tuyệt đối không dùng `malloc`/`calloc`/`free` trong toàn bộ code production sau pha khởi tạo. Mọi Circular Buffer, frame buffer và hàng đợi lệnh BLE đều cấp phát tĩnh.
- **REQ-NFR-002 (ISR Discipline & Concurrency Safety):**
  - SPI RX/TX ISR chỉ thao tác thanh ghi SPI và đẩy/lấy byte qua `ring_buffer`; EXTI ISR (`SLAVE_RDY` / `CS`) chỉ cập nhật cờ `volatile` hoặc signal event. **Cấm** chạy parser, tính CRC, điều khiển ramp hay gọi `printf` trong ISR.
  - Dữ liệu dùng chung giữa ISR và luồng chính phải an toàn đồng thời (Single-Producer Single-Consumer lock-free hoặc critical section ngắn).
- **REQ-NFR-003 (SPI Hardware Fault Recovery):** Xử lý bắt buộc các cờ lỗi phần cứng SPI (Overrun `OVR`, Mode Fault `MODF`) trên cả Master và Slave để không bị treo ngắt vĩnh viễn khi rút/cắm dây nóng hoặc có nhiễu từ động cơ DC.
- **REQ-NFR-004 (Electrical Isolation for DC Motor):** Nguồn cấp động cơ (`VMOT` cho TB6612FNG) **bắt buộc tách riêng** khỏi nguồn logic 3.3V của ESP32 và STM32 (chỉ nối chung dây `GND`), kèm tụ lọc nguồn (`470µF` song song `100nF`) sát chân `VMOT` của TB6612FNG để ngăn xung dòng ngược khi Active Brake gây reset MCU hoặc nhiễu SPI.
- **REQ-NFR-005 (End-to-End Latency):** Thời gian từ lúc bấm gửi lệnh trên Simplicity Connect đến khi in xong kết quả trên Console không quá `500 ms` trong điều kiện bình thường (không retry).
- **REQ-NFR-006 (Portability & CppUTest / CppUMock Compatibility):**
  - Toàn bộ module lõi (`ring_buffer`, `spi_proto`, `ble_cmd_parser`, `master_session`, `slave_handler`, `vcu_ctrl`) viết bằng C chuẩn (`C99/C11`, dùng `stdint.h`, `stdbool.h`), không include header riêng của hãng MCU.
  - Mọi file `.h` production bắt buộc có `#ifdef __cplusplus extern "C" { #endif` guard và không sử dụng từ khóa C++ (`new`, `class`, `delete`, `operator`, `template`) làm tên biến/trường struct.
  - Mọi phụ thuộc phần cứng (SPI transfer, GPIO `CS`/`SLAVE_RDY`/LEDs, TB6612FNG PWM/Coast/Active Brake, System Tick, Console log) phải đi qua tầng HAL interface trừu tượng (link-time seam hoặc struct function pointers) để mock được bằng **CppUMock**.
- **REQ-NFR-007 (Compiler Cleanliness):** Biên dịch sạch không warning với `-Wall -Wextra` trên cả cross-compiler cho MCU và host compiler (GCC/G++) chạy CppUTest.

---

## 6. Hardware & Toolchain Constraints (Finalized)

> **Lưu ý phần cứng TB6612FNG:** Chân `STBY` nối với `PB11` (kéo mức `HIGH` khi khởi tạo) để kích hoạt mạch cầu H.

| Thông số | MCU1 (BLE Advertiser + SPI Master) | MCU2 (SPI Slave + Mini VCU) |
| :--- | :--- | :--- |
| **Tên bo mạch / Chip MCU** | **ESP32-WROOM-32** (DevKit v1, 240 MHz, 520 KB SRAM, 4 MB Flash) | **STM32F103C8T6** (Blue Pill, 72 MHz, 20 KB SRAM, 64 KB Flash) |
| **SDK / Framework** | **ESP-IDF v5.x** (NimBLE BLE Stack, SPI Master Driver) | **Bare-metal (Register-level / CMSIS only — KHÔNG dùng STM32 HAL/LL hay Arduino)** |
| **Mô hình thực thi** | FreeRTOS (mặc định của ESP-IDF) | Bare-metal Superloop + Interrupts (`SPI1_IRQn`, `EXTI4_IRQn`, `SysTick_IRQn` 1 ms) |
| **Chân SPI (`SCK/MOSI/MISO/CS`)** | **VSPI (SPI3):** `SCK=GPIO18`, `MOSI=GPIO23`, `MISO=GPIO19`, `CS=GPIO5` (SW GPIO Output) | **SPI1 Slave:** `SCK=PA5`, `MOSI=PA7`, `MISO=PA6`, `CS=PA4` (Input Pull-Up + EXTI4) |
| **Chân `SLAVE_RDY`** | `GPIO27` (Input Pull-Down + EXTI Rising Edge) | `PB0` (Output Push-Pull, Init `LOW`) |
| **Kênh Console** | USB-UART0 (`GPIO1/GPIO3`, 115200 bps qua `idf.py monitor`) | Tùy chọn debug `USART1` (`PA9/PA10`, 115200 bps) hoặc SWO |
| **Mạch Cầu H & Motor DC** | N/A | **TB6612FNG** + Motor DC (nguồn `VMOT` 5V–12V tách riêng + tụ `470µF // 100nF`, nối chung `GND`) |
| **Chân điều khiển TB6612FNG** | N/A | `PWMA=PA8` (`TIM1_CH1`, 10 kHz), `AIN1=PB1`, `AIN2=PB10`, `STBY=PB11` |
| **Chân 3 LED (Vàng L/R + Đỏ Brake)** | N/A | LED Vàng Trái = `PB12`, LED Vàng Phải = `PB13`, LED Đỏ Phanh/E-Stop = `PB14` (Output Push-Pull, điện trở hạn dòng 220Ω–330Ω) |
| **Mức điện áp logic** | **3.3V** (nối trực tiếp với STM32, không cần level shifter) | **3.3V** (nối trực tiếp với ESP32 và TB6612FNG) |
| **Thiết bị đo kiểm** | Logic Analyzer 8 kênh (3.3V), USB-TTL, nguồn rời cho Motor DC (`VMOT`) | ST-Link V2 (nạp & debug SWD), đồng hồ vạn năng |

---

## 7. Verification & Acceptance Criteria (Cho QA / Test Engineer — CppUTest + CppUMock)
Hệ thống kiểm thử được xây dựng bằng **CppUTest + CppUMock** (build tách biệt trên Host PC) kết hợp đo kiểm phần cứng thực tế:

1. **Level 1 — Host Unit Tests (CppUTest + CppUMock):**
   - `ring_buffer`: push/pop chuẩn, wrap-around qua biên cuối mảng, xử lý full/empty, kiểm tra `overflow_count`, reset.
   - `spi_proto`: đóng gói/giải mã đúng tất cả 8 mã `CMD`, kiểm tra phát hiện sai `SOF` (gồm chuỗi `0x00`/`0xFF`), sai `VER`, `LEN > 32`, sai `CRC-16`, khung cắt cụt, và reset sạch FSM sau cạnh lên `CS`.
   - `ble_cmd_parser`: kiểm tra parse đúng mọi biến thể hoa/thường/khoảng trắng (`spd 60`, `SPD +`, `sig h`, `brake`, `estop`, `reset`), từ chối chuỗi quá dài hoặc sai cú pháp (`SPD 150`, `SPD -10`, `SIG X`).
   - `vcu_ctrl` (mock HAL bằng **CppUMock**):
     - Xi nhan: kiểm tra đảo trạng thái đúng chu kỳ `333 ms` khi giả lập `sys_get_tick_ms()`; kiểm tra đồng pha 2 LED ở `HAZARD`; kiểm tra `SIG L`/`SIG R` bị từ chối bằng `ERR_HAZARD_PRIORITY` khi đang bật `HAZARD`.
     - Motor Ramp & Coast: kiểm tra `SPD 0 → 20` tăng đúng từng nấc `5%` mỗi `50 ms`; kiểm tra giảm về `0%` gọi `hal_motor_coast()` và **không** gọi `hal_motor_active_brake()`.
     - Active Brake: kiểm tra `BRAKE` gọi ngay `hal_motor_active_brake()` và bật LED đỏ; sau `500 ms` tự chuyển sang `hal_motor_coast()`; sau `1500 ms` tự tắt LED đỏ; lệnh `SPD 30` gửi sau đó được chấp nhận bình thường.
     - E-Stop Interlock: kiểm tra `ESTOP` kích Active Brake + bật LED đỏ liên tục + bật `HAZARD`; mọi lệnh `SPD 50`, `SPD +`, `SIG OFF` gửi sau đó bị trả `ERR_ESTOP_ACTIVE` và **không** gọi `hal_motor_set_pwm()`; chỉ sau `RESET` mới xóa latch và cho chạy lại.
   - `master_session` & `slave_handler` (dùng **CppUMock**):
     - Kiểm tra đầy đủ luồng Write → chờ `SLAVE_RDY` → Read → in Console; timeout `300 ms`; retry tối đa 2 lần giữ nguyên `SEQ`.
     - Kiểm tra tính **idempotent** trên `CMD_STEP_SPEED` (`SPD +`): gửi lặp lại 2 lần cùng `SEQ` nhưng tốc độ mục tiêu chỉ tăng đúng **1 lần (+10%)**, không bị tăng thành +20%.
   - Bật **Memory Leak Detector** của CppUTest đảm bảo `0 memory leaks` trên toàn bộ test suite.
2. **Level 2 — Integration & Fault Injection Tests:**
   - Nối vòng `master_session` ↔ `slave_handler` ↔ `vcu_ctrl` qua lớp giả lập SPI bus trên PC: bơm lỗi lật 1 bit CRC, giả lập mất `SLAVE_RDY`, giả lập ngắt BLE khi xe đang chạy `60%` để xác minh chuỗi Fail-Safe tự gửi `CMD_ESTOP`.
   - Chụp dạng sóng 5 kênh (`SCK`, `MOSI`, `MISO`, `CS`, `SLAVE_RDY`) trên Logic Analyzer khi chạy thật để xác nhận SPI Mode 0, độ trễ chuẩn bị `CS >= 50 µs` và đúng cấu trúc gói tin.
3. **Level 3 — System / HIL & Demo Acceptance (Simplicity Connect):**
   - Quét và kết nối `FW_MINI_VCU` bằng Simplicity Connect.
   - Demo tuần tự: `PING` → `SIG L` (LED trái nháy 1.5 Hz) → `SPD 50` (motor tăng tốc mượt) → `SPD +` (lên 60%) → `BRAKE` (motor khựng gấp, LED đỏ sáng 1.5s rồi tắt) → `SPD 40` (chạy lại bình thường) → `ESTOP` (motor khựng gấp, LED đỏ sáng liên tục, 2 LED vàng chớp Hazard) → gửi `SPD 50` (Console báo `NACK: ERR_ESTOP_ACTIVE`, motor đứng im) → `RESET` → `STAT`.
   - Demo Fail-Safe & Fault Recovery: cho motor chạy `SPD 40` rồi tắt Bluetooth trên điện thoại → motor tự dừng gấp, bật Hazard, Console báo Fail-Safe; kết nối lại Bluetooth chạy bình thường; rút nóng dây `MISO` gửi lệnh để thấy Retry + Timeout sạch rồi cắm lại tự phục hồi.