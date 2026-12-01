# Low-Level Design (LLD) — BLE-to-SPI Dual-MCU Automotive Mini VCU

Version: 1.0 | Status: **FROZEN (Gate 3 Passed)** | Date: 2026-12-01

> **Quy tắc hợp đồng:** Tài liệu này chỉ đặc tả giao diện ở mức header (`.h`: kiểu cố định `stdint.h`, `enum`, `struct`, chữ ký hàm, tiền/hậu điều kiện, bảng FSM và đồng bộ đồng thời). **Tuyệt đối không chứa thân hàm `.c`.** Mọi `.h` bắt buộc có include guard + `#ifdef __cplusplus extern "C" { #endif` và không dùng từ khóa C++ làm định danh.

---

## 1. Danh sách 15 Hợp đồng `.h` Đóng băng (Frozen Contracts)

Sau Gate 3, 15 file header dưới đây được **đóng băng** để Dev 1, Dev 2 và QA phát triển song song không xung đột:

| # | Đường dẫn file `.h` | Module | Người dùng chung |
| :-: | :--- | :--- | :--- |
| 1 | `shared/include/ring_buffer.h` | `MOD-001` | Dev 1, Dev 2, QA |
| 2 | `shared/include/spi_proto.h` | `MOD-002` | Dev 1, Dev 2, QA |
| 3 | `hal/common/hal_time.h` | `MOD-003` | Dev 1, Dev 2, QA |
| 4 | `hal/mcu1/hal_spi_master.h` | `MOD-004` | Dev 1, QA |
| 5 | `hal/mcu1/hal_console.h` | `MOD-004` | Dev 1, QA |
| 6 | `hal/mcu1/hal_ble_notify.h` | `MOD-004` | Dev 1, QA |
| 7 | `hal/mcu2/hal_spi_slave.h` | `MOD-005` | Dev 2, QA |
| 8 | `hal/mcu2/hal_motor.h` | `MOD-005` | Dev 2, QA |
| 9 | `hal/mcu2/hal_led.h` | `MOD-005` | Dev 2, QA |
| 10 | `hal/mcu2/hal_safety.h` | `MOD-005` | Dev 2, QA |
| 11 | `firmware/mcu1_esp32/components/app_mcu1/include/ble_cmd_parser.h` | `MOD-006` | Dev 1, QA |
| 12 | `firmware/mcu1_esp32/components/app_mcu1/include/master_session.h` | `MOD-007` | Dev 1, QA |
| 13 | `firmware/mcu1_esp32/components/services_mcu1/include/ble_gatt_svc.h` | `MOD-008` | Dev 1 |
| 14 | `firmware/mcu2_stm32/app/include/vcu_ctrl.h` | `MOD-009` | Dev 2, QA |
| 15 | `firmware/mcu2_stm32/app/include/slave_handler.h` | `MOD-010` | Dev 2, QA |

---

## 2. Thiết kế Chi tiết từng Module (`MOD-001` .. `MOD-012`)

### Module: `MOD-001` — `ring_buffer`
- **Trách nhiệm:** Bộ đệm vòng (Circular Buffer) cấp phát tĩnh, dung lượng lũy thừa của 2 (`>= 128 bytes`), an toàn Single-Producer Single-Consumer (SPSC) giữa ISR và Task/Superloop.
- **Tầng:** Shared (`ARCH-SH-01`) | **Phụ thuộc:** Không (`stdint.h`, `stdbool.h` only)
- **Yêu cầu:** `REQ-FUNC-014`, `REQ-NFR-001`, `REQ-NFR-002`, `REQ-NFR-004`, `REQ-NFR-009`, `REQ-NFR-010`
- **Ngữ cảnh thực thi:** Producer (ISR hoặc Main/Task), Consumer (Main/Task hoặc ISR); **ISR-safe: Có** (khi tuân thủ đúng 1 Producer và 1 Consumer).

#### Public API Contract (`shared/include/ring_buffer.h`)
```c
/* ring_buffer.h - contract only (include guard + extern "C" required) */
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    RB_OK = 0U,
    RB_ERR_INVALID_ARG,
    RB_ERR_NOT_POW2,
    RB_ERR_FULL,
    RB_ERR_EMPTY
} rb_status_t;

typedef struct {
    uint8_t           *storage;
    uint16_t           capacity;       /* Power of 2, >= 128; usable = capacity - 1 */
    uint16_t           mask;           /* capacity - 1 */
    volatile uint16_t  head;           /* Written ONLY by Producer */
    volatile uint16_t  tail;           /* Written ONLY by Consumer */
    volatile uint32_t  overflow_count; /* Incremented by Producer on full */
} ring_buffer_t;

rb_status_t rb_init(ring_buffer_t *rb, uint8_t *backing_buf, uint16_t capacity);
rb_status_t rb_push(ring_buffer_t *rb, uint8_t byte_val);
rb_status_t rb_pop(ring_buffer_t *rb, uint8_t *out_byte);
rb_status_t rb_peek(const ring_buffer_t *rb, uint8_t *out_byte);
bool        rb_is_empty(const ring_buffer_t *rb);
bool        rb_is_full(const ring_buffer_t *rb);
uint16_t    rb_count(const ring_buffer_t *rb);
void        rb_reset(ring_buffer_t *rb);
uint32_t    rb_get_overflow_count(const ring_buffer_t *rb);
```

| Hàm | Tiền điều kiện | Hậu điều kiện | Mã lỗi | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :--- | :---: | :---: | :---: | :---: |
| `rb_init` | `rb != NULL`, `backing_buf != NULL`, `capacity >= 128` và là lũy thừa của 2 | `head=tail=0`, `overflow_count=0`, `mask=capacity-1` | `RB_OK`, `RB_ERR_INVALID_ARG`, `RB_ERR_NOT_POW2` | No | No | No | `< 1 µs` |
| `rb_push` | `rb` đã init | Nếu không đầy: ghi byte rồi cập nhật `head` sau memory barrier; nếu đầy: drop & `overflow_count++` | `RB_OK`, `RB_ERR_INVALID_ARG`, `RB_ERR_FULL` | No | SPSC | **Yes** | `< 0.5 µs` |
| `rb_pop` | `rb` đã init, `out_byte != NULL` | Nếu không rỗng: đọc byte rồi cập nhật `tail` sau memory barrier | `RB_OK`, `RB_ERR_INVALID_ARG`, `RB_ERR_EMPTY` | No | SPSC | **Yes** | `< 0.5 µs` |
| `rb_peek` | `rb` đã init, `out_byte != NULL` | Đọc byte tại `tail`, không thay đổi `tail` | `RB_OK`, `RB_ERR_INVALID_ARG`, `RB_ERR_EMPTY` | No | SPSC | **Yes** | `< 0.5 µs` |
| `rb_is_empty` / `rb_is_full` / `rb_count` | `rb != NULL` (trả `true`/`true`/`0` an toàn nếu `NULL`) | Trả snapshot nhất quán `(head - tail) & mask` | N/A | No | SPSC | **Yes** | `< 0.3 µs` |
| `rb_reset` | `rb != NULL`, **ISR liên quan đã tắt** | `head = 0`, `tail = 0` (giữ nguyên `overflow_count` cho chẩn đoán) | N/A | No | No | No | `< 0.3 µs` |
| `rb_get_overflow_count` | `rb != NULL` | Trả tổng số byte bị drop | N/A | No | Yes | **Yes** | `< 0.2 µs` |

---

### Module: `MOD-002` — `spi_proto`
- **Trách nhiệm:** Đóng gói khung nhị phân `REQ`/`ACK`/`NACK`, giải mã từng byte bằng FSM (`FSM-001`), tính và kiểm tra `CRC-16/CCITT-FALSE`, định nghĩa toàn bộ mã lệnh/lỗi/telemetry/fault bitmask.
- **Tầng:** Shared (`ARCH-SH-02`) | **Phụ thuộc:** Không (`stdint.h`, `stdbool.h` only)
- **Yêu cầu:** `REQ-FUNC-015`, `REQ-FUNC-016`, `REQ-FUNC-017`, `REQ-NFR-001`, `REQ-NFR-009`, `REQ-NFR-010`
- **Ngữ cảnh thực thi:** Task (MCU1) / Superloop (MCU2); **ISR-safe: Không** (cấm gọi trong ISR theo `REQ-NFR-004`).

#### Public API Contract (`shared/include/spi_proto.h`)
```c
/* spi_proto.h - contract only (include guard + extern "C" required) */
#include <stdint.h>
#include <stdbool.h>

#define SPI_PROTO_SOF             ((uint8_t)0xA5U)
#define SPI_PROTO_VERSION         ((uint8_t)0x01U)
#define SPI_PROTO_MAX_PAYLOAD     ((uint8_t)32U)
#define SPI_PROTO_HEADER_LEN      ((uint8_t)5U)
#define SPI_PROTO_CRC_LEN         ((uint8_t)2U)
#define SPI_PROTO_MIN_FRAME_LEN   ((uint8_t)7U)
#define SPI_PROTO_MAX_FRAME_LEN   ((uint8_t)39U)
#define SPI_PROTO_PING_ACK_BYTE   ((uint8_t)0x55U)

typedef enum {
    SPI_FRAME_REQ  = 0x01U,
    SPI_FRAME_ACK  = 0x02U,
    SPI_FRAME_NACK = 0x03U,
    SPI_FRAME_EVT  = 0x04U   /* Reserved in v1 */
} spi_frame_type_t;

typedef enum {
    CMD_PING          = 0x01U,
    CMD_SET_SIGNAL    = 0x02U,
    CMD_SET_SPEED     = 0x03U,
    CMD_STEP_SPEED    = 0x04U,
    CMD_BRAKE         = 0x05U,
    CMD_ESTOP         = 0x06U,
    CMD_ESTOP_RESET   = 0x07U,
    CMD_GET_TELEMETRY = 0x08U
} spi_cmd_id_t;

typedef enum {
    ERR_NONE            = 0x00U,
    ERR_CRC             = 0x01U,
    ERR_UNSUPPORTED_VER = 0x02U,
    ERR_UNKNOWN_CMD     = 0x03U,
    ERR_INVALID_LEN     = 0x04U,
    ERR_OUT_OF_RANGE    = 0x05U,
    ERR_ESTOP_ACTIVE    = 0x06U,
    ERR_HAZARD_PRIORITY = 0x07U,
    ERR_BUSY            = 0x08U,
    ERR_EXEC_FAILED     = 0x09U
} spi_nack_err_t;

typedef enum {
    VCU_SIG_OFF    = 0U,
    VCU_SIG_LEFT   = 1U,
    VCU_SIG_RIGHT  = 2U,
    VCU_SIG_HAZARD = 3U
} vcu_sig_mode_t;

typedef enum {
    VCU_MOTOR_COAST_STOP     = 0U,
    VCU_MOTOR_RUNNING        = 1U,
    VCU_MOTOR_ACTIVE_BRAKING = 2U,
    VCU_MOTOR_ESTOP_LATCHED  = 3U
} vcu_motor_state_t;

/* Bitmask cho byte fault_flags trong CMD_GET_TELEMETRY (Gate 1 Q4) */
typedef enum {
    FAULT_BIT_SPI_OVR          = (1U << 0),
    FAULT_BIT_SPI_MODF         = (1U << 1),
    FAULT_BIT_RX_BUF_OVF       = (1U << 2),
    FAULT_BIT_TX_BUF_OVF       = (1U << 3),
    FAULT_BIT_CRC_ERR          = (1U << 4),
    FAULT_BIT_WDT_OR_BOR_RESET = (1U << 5),
    FAULT_BIT_ESTOP_LATCHED    = (1U << 6),
    FAULT_BIT_RESERVED         = (1U << 7)
} vcu_fault_bit_t;

typedef enum {
    PROTO_STATUS_OK = 0U,
    PROTO_STATUS_NEED_MORE,
    PROTO_STATUS_FRAME_READY,
    PROTO_STATUS_ERR_INVALID_ARG,
    PROTO_STATUS_ERR_BUF_TOO_SMALL,
    PROTO_STATUS_ERR_BAD_VER,
    PROTO_STATUS_ERR_BAD_TYPE,
    PROTO_STATUS_ERR_BAD_LEN,
    PROTO_STATUS_ERR_BAD_CRC
} spi_proto_status_t;

typedef enum {
    DEC_STATE_WAIT_SOF = 0U,
    DEC_STATE_VER_TYPE,
    DEC_STATE_SEQ,
    DEC_STATE_CMD,
    DEC_STATE_LEN,
    DEC_STATE_PAYLOAD,
    DEC_STATE_CRC_HI,
    DEC_STATE_CRC_LO
} spi_dec_state_t;

typedef struct {
    uint8_t ver;
    uint8_t frame_type;
    uint8_t seq;
    uint8_t cmd;
    uint8_t len;
    uint8_t payload[SPI_PROTO_MAX_PAYLOAD];
} spi_frame_t;

typedef struct {
    spi_dec_state_t state;
    spi_frame_t     frame;
    uint8_t         payload_idx;
    uint16_t        running_crc;
    uint16_t        rx_crc;
} spi_decoder_t;

uint16_t           spi_proto_crc16(const uint8_t *data, uint16_t len);
spi_proto_status_t spi_proto_encode(const spi_frame_t *frame,
                                    uint8_t *out_buf,
                                    uint16_t out_buf_cap,
                                    uint16_t *out_len);
void               spi_proto_decoder_init(spi_decoder_t *dec);
void               spi_proto_decoder_reset(spi_decoder_t *dec);
spi_proto_status_t spi_proto_decoder_feed(spi_decoder_t *dec,
                                          uint8_t byte_val,
                                          spi_frame_t *out_frame);
```

| Hàm | Tiền điều kiện | Hậu điều kiện | Mã lỗi | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :--- | :---: | :---: | :---: | :---: |
| `spi_proto_crc16` | `data != NULL` hoặc `len == 0` | Trả CRC-16/CCITT-FALSE (`Poly 0x1021`, `Init 0xFFFF`) | N/A | No | Yes | No | `< 40 µs` (37B @ 72 MHz) |
| `spi_proto_encode` | `frame != NULL`, `out_buf != NULL`, `out_len != NULL`, `frame->len <= 32`, `out_buf_cap >= frame->len + 7` | Ghi wire bytes tuần tự (CRC16 Big-Endian MSB trước), cập nhật `*out_len` | `OK`, `ERR_INVALID_ARG`, `ERR_BAD_LEN`, `ERR_BAD_VER`, `ERR_BAD_TYPE`, `ERR_BUF_TOO_SMALL` | No | Yes | No | `< 50 µs` |
| `spi_proto_decoder_init` / `reset` | `dec != NULL` | Đưa `state = DEC_STATE_WAIT_SOF`, xóa bộ đếm & `running_crc = 0xFFFF` | N/A | No | Per-instance | No | `< 1 µs` |
| `spi_proto_decoder_feed` | `dec != NULL`, `out_frame != NULL` | Tiến FSM 1 byte; khi đủ khung hợp lệ chép sang `*out_frame`, tự reset `dec` về `WAIT_SOF` và trả `FRAME_READY` | `NEED_MORE`, `FRAME_READY`, `ERR_INVALID_ARG`, `ERR_BAD_VER`, `ERR_BAD_TYPE`, `ERR_BAD_LEN`, `ERR_BAD_CRC` | No | Per-instance | No | `< 5 µs/byte` |

#### Wire Format, Packing, Alignment & Endianness
- **Không dùng `__attribute__((packed))` để cast trực tiếp buffer wire sang struct** (tránh lỗi unaligned access và phụ thuộc endianness/padding trình biên dịch).
- Mọi trường serialize/deserialize tường minh theo từng byte:
  - Byte `0`: `SOF = 0xA5`
  - Byte `1`: `VER_TYPE = ((ver & 0x0FU) << 4) | (frame_type & 0x0FU)`
  - Byte `2`: `SEQ` (`uint8_t`, tăng vòng `0..255` theo modulo 256)
  - Byte `3`: `CMD` (`uint8_t`)
  - Byte `4`: `LEN` (`uint8_t`, `0..32`)
  - Byte `5 .. 5+LEN-1`: `PAYLOAD` (`int8_t delta` của `CMD_STEP_SPEED` mã hóa bù 2 chuẩn `uint8_t` truyền trên dây)
  - Byte `5+LEN`: `CRC16_HI = (uint8_t)(crc >> 8)` (**Big-Endian**, MSB trước)
  - Byte `6+LEN`: `CRC16_LO = (uint8_t)(crc & 0xFFU)`

---

### Module: `MOD-003` — `hal_time` (Common HAL)
- **Trách nhiệm:** Cung cấp mốc thời gian đơn điệu 1 ms và trễ vi giây chính xác cho CS setup time (`>= 50 µs`).
- **Tầng:** HAL (`ARCH-M1-05` / `ARCH-M2-03`) | **Yêu cầu:** `REQ-FUNC-011`, `REQ-FUNC-019`, `REQ-FUNC-021`, `REQ-FUNC-023`, `REQ-FUNC-025`, `REQ-NFR-005`

#### Public API Contract (`hal/common/hal_time.h`)
```c
/* hal_time.h - contract only */
#include <stdint.h>
#include <stdbool.h>

uint32_t sys_get_tick_ms(void);
void     hal_delay_us(uint32_t delay_us);
```

| Hàm | Tiền điều kiện | Hậu điều kiện | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :---: | :---: | :---: | :---: |
| `sys_get_tick_ms` | Clock/SysTick đã init | Trả tick ms đơn điệu `uint32_t` (wrap sau `49.7` ngày) | No | Yes | **Yes** | `< 0.5 µs` |
| `hal_delay_us` | `delay_us <= 1000U` | Trễ tối thiểu `delay_us` (dùng cho `CS setup >= 50 µs` trên MCU1) | Yes (bounded `<= 1 ms`) | Yes | No | `delay_us + 5 µs` |

> **Quy tắc số học chống tràn tick (Wraparound Arithmetic):** Mọi phép kiểm tra hết hạn trong `master_session` và `vcu_ctrl` **bắt buộc** dùng phép trừ không dấu: `(uint32_t)(now_ms - start_ms) >= period_ms`. Không bao giờ so sánh `now_ms >= start_ms + period_ms`.

---

### Module: `MOD-004` — MCU1 HAL Contracts (`hal_spi_master`, `hal_console`, `hal_ble_notify`)
- **Trách nhiệm:** Trừu tượng hóa toàn bộ phần cứng MCU1 qua link-time seam để `master_session` và `ble_cmd_parser` test độc lập bằng CppUMock.
- **Tầng:** HAL (`ARCH-M1-05`) | **Yêu cầu:** `REQ-FUNC-003`, `REQ-FUNC-010`–`013`, `REQ-FUNC-018`, `REQ-FUNC-019`, `REQ-FUNC-029`, `REQ-NFR-009`

#### Public API Contracts (`hal/mcu1/*.h`)
```c
/* hal/mcu1/hal_spi_master.h - contract only */
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    HAL_SPI_M_OK = 0U,
    HAL_SPI_M_ERR_INVALID_ARG,
    HAL_SPI_M_ERR_BUSY,
    HAL_SPI_M_ERR_HW
} hal_spi_m_status_t;

hal_spi_m_status_t hal_spi_m_init(uint32_t sck_hz);
void               hal_spi_m_cs_assert(void);
void               hal_spi_m_cs_deassert(void);
hal_spi_m_status_t hal_spi_m_start_transfer(const uint8_t *tx_buf, uint16_t len);
bool               hal_spi_m_is_transfer_done(void);
uint16_t           hal_spi_m_read_rx_bytes(uint8_t *out_buf, uint16_t max_len);
void               hal_spi_m_clear_slave_rdy_flag(void);
bool               hal_spi_m_take_slave_rdy_flag(void);
bool               hal_spi_m_get_slave_rdy_level(void);

/* hal/mcu1/hal_console.h - contract only */
void hal_console_write_line(const char *line);

/* hal/mcu1/hal_ble_notify.h - contract only */
#include <stdint.h>
#include <stdbool.h>
bool hal_ble_notify_status(const char *ascii_status, uint16_t len);
```

| Hàm | Tiền điều kiện | Hậu điều kiện | Mã lỗi | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :--- | :---: | :---: | :---: | :---: |
| `hal_spi_m_init` | `100000U <= sck_hz <= 1000000U` | Khởi tạo SPI3 Mode 0, `GPIO5=HIGH`, `GPIO27` Pull-Down EXTI↑, TX/RX `ring_buffer` | `OK`, `ERR_INVALID_ARG`, `ERR_HW` | No | No | No | `< 2 ms` |
| `hal_spi_m_cs_assert` / `deassert` | Đã init | Kéo `GPIO5` `LOW` / `HIGH` | N/A | No | No | No | `< 1 µs` |
| `hal_spi_m_start_transfer` | `len` trong `1..39`; `tx_buf == NULL` nghĩa là đẩy dummy `0xFF`; không có transfer đang chạy | Nạp `spi_device_queue_trans()` bất đồng bộ (`post_cb` đẩy RX vào `spi_rx_rb`) | `OK`, `ERR_INVALID_ARG`, `ERR_BUSY`, `ERR_HW` | **No** | No | No | `< 20 µs` |
| `hal_spi_m_is_transfer_done` | Đã init | Trả `true` khi `post_cb` ISR báo hoàn tất chặng SPI | N/A | No | Yes | No | `< 1 µs` |
| `hal_spi_m_read_rx_bytes` | `out_buf != NULL`, `max_len > 0` | Rút tối đa `max_len` byte từ RX `ring_buffer` | Trả số byte đọc được | No | No | No | `< 5 µs` |
| `hal_spi_m_clear_slave_rdy_flag` / `take` | Đã init | Xóa hoặc đọc-và-xóa nguyên tử cờ EXTI `slave_rdy_flag` (dùng critical section ngắn) | `bool` | No | Yes | No | `< 1 µs` |
| `hal_console_write_line` | `line != NULL` kết thúc `\0` | Xuất 1 dòng hoàn chỉnh ra UART0 (`115200 bps`) | N/A | Bounded (`<= 5 ms`) | No | No | `<= 5 ms` |
| `hal_ble_notify_status` | `ascii_status != NULL`, `len <= 32` | Gửi BLE Notify nếu client đã subscribe; trả `false` nếu chưa kết nối/subscribe | `bool` | No | No | No | `< 1 ms` |

---

### Module: `MOD-005` — MCU2 HAL Contracts (`hal_spi_slave`, `hal_motor`, `hal_led`, `hal_safety`)
- **Trách nhiệm:** Trừu tượng hóa toàn bộ ngoại vi STM32F103C8T6 cho `vcu_ctrl` và `slave_handler`.
- **Tầng:** HAL (`ARCH-M2-03`) | **Yêu cầu:** `REQ-FUNC-010`–`014`, `REQ-FUNC-021`–`028`, `REQ-NFR-004`, `REQ-NFR-006`–`009`

#### Public API Contracts (`hal/mcu2/*.h`)
```c
/* hal/mcu2/hal_spi_slave.h - contract only */
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    HAL_SPI_S_OK = 0U,
    HAL_SPI_S_ERR_INVALID_ARG,
    HAL_SPI_S_ERR_BUS_BUSY
} hal_spi_s_status_t;

void               hal_spi_s_init(void);
bool               hal_spi_s_pop_rx_byte(uint8_t *out_byte);
hal_spi_s_status_t hal_spi_s_arm_tx_frame(const uint8_t *frame_buf, uint16_t len);
bool               hal_spi_s_take_cs_rising_event(void);
uint8_t            hal_spi_s_consume_hw_faults(void); /* Bitmask: FAULT_BIT_SPI_OVR | FAULT_BIT_SPI_MODF */
uint32_t           hal_spi_s_get_rx_overflow_count(void);
uint32_t           hal_spi_s_get_tx_overflow_count(void);

/* hal/mcu2/hal_motor.h - contract only */
#include <stdint.h>
#include <stdbool.h>
void hal_motor_init(void);
void hal_motor_set_standby(bool active_run); /* true: STBY=HIGH, false: STBY=LOW */
void hal_motor_set_pwm(uint8_t duty_pct);    /* 1..100 => AIN1=1, AIN2=0, PWM=duty_pct; 0 => Coast */
void hal_motor_coast(void);                  /* AIN1=0, AIN2=0, PWM=0% */
void hal_motor_active_brake(void);           /* AIN1=1, AIN2=1, PWM=100% (Short Brake TB6612FNG) */

/* hal/mcu2/hal_led.h - contract only */
#include <stdbool.h>
typedef enum {
    HAL_LED_SIGNAL_LEFT  = 0U, /* PB12 Yellow */
    HAL_LED_SIGNAL_RIGHT = 1U, /* PB13 Yellow */
    HAL_LED_BRAKE_RED    = 2U  /* PB14 Red */
} hal_led_id_t;
void hal_led_init(void);
void hal_led_set(hal_led_id_t led, bool on);

/* hal/mcu2/hal_safety.h - contract only */
#include <stdint.h>
#include <stdbool.h>
void    hal_safety_init(void);
uint8_t hal_safety_get_boot_fault_bits(void); /* FAULT_BIT_WDT_OR_BOR_RESET nếu RCC->CSR báo reset bất thường */
bool    hal_safety_is_pvd_fault_active(void);
void    hal_safety_kick_watchdog(void);
```

| Hàm | Tiền điều kiện | Hậu điều kiện | Mã lỗi | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :--- | :---: | :---: | :---: | :---: |
| `hal_spi_s_pop_rx_byte` | Đã init, `out_byte != NULL` | Rút 1 byte từ `spi_rx_rb` (SPSC lock-free) | `bool` | No | SPSC | No | `< 1 µs` |
| `hal_spi_s_arm_tx_frame` | `frame_buf != NULL`, `7 <= len <= 39`, `CS == HIGH` | Tắt ngắt SPI ngắn -> reset sạch SPI1 (`APB2RSTR`) -> nạp `frame_buf[1..len-1]` vào `spi_tx_rb` -> ghi `frame_buf[0]` (`0xA5`) vào `SPI1->DR` -> bật `SPE` & ngắt -> kéo `PB0 (SLAVE_RDY)=HIGH` | `OK`, `ERR_INVALID_ARG`, `ERR_BUS_BUSY` | No | No | No | `< 15 µs` |
| `hal_spi_s_take_cs_rising_event` | Đã init | Đọc-và-xóa nguyên tử `g_cs_rising_evt` (dùng `__disable_irq()` 2 lệnh) | `bool` | No | No | No | `< 0.5 µs` |
| `hal_motor_set_pwm` | `duty_pct <= 100U` (kẹp an toàn nếu `> 100`) | Nếu `0` gọi `coast()`; ngược lại đặt `AIN1=1, AIN2=0`, cập nhật `TIM1->CCR1` | N/A | No | No | No | `< 2 µs` |
| `hal_motor_coast` / `active_brake` | Đã init | Cập nhật `PB1/PB10` nguyên tử qua `GPIOB->BSRR` và `TIM1->CCR1` | N/A | No | No | **Yes** (`coast` gọi được từ `PVD_IRQ`) | `< 1 µs` |
| `hal_led_set` | `led < 3` | Đặt `PB12/13/14` Active-HIGH qua `GPIOB->BSRR` | N/A | No | No | No | `< 0.5 µs` |
| `hal_safety_kick_watchdog` | Đủ điều kiện liveness trong `main.c` | Ghi `IWDG->KR = 0xAAAAU` | N/A | No | No | No | `< 0.5 µs` |

---

### Module: `MOD-006` — `ble_cmd_parser` (MCU1 Application)
- **Trách nhiệm:** Chuẩn hóa (trim, không phân biệt hoa/thường), kiểm tra biên và ánh xạ chuỗi UTF-8 BLE sang lệnh nhị phân SPI (`spi_cmd_id_t` + payload).
- **Tầng:** Application MCU1 (`ARCH-M1-01`) | **Phụ thuộc:** `MOD-002` (`spi_proto.h`)
- **Yêu cầu:** `REQ-FUNC-004`, `REQ-FUNC-005`, `REQ-FUNC-006`, `REQ-NFR-001`, `REQ-NFR-009`
- **Ngữ cảnh thực thi:** `vcu_master_task`; **ISR-safe: Không**.

#### Public API Contract (`firmware/mcu1_esp32/components/app_mcu1/include/ble_cmd_parser.h`)
```c
/* ble_cmd_parser.h - contract only */
#include <stdint.h>
#include <stdbool.h>
#include "spi_proto.h"

#define BLE_CMD_MAX_LEN ((uint16_t)32U)

typedef enum {
    BLE_PARSE_OK = 0U,
    BLE_PARSE_ERR_INVALID_ARG,
    BLE_PARSE_ERR_EMPTY,
    BLE_PARSE_ERR_TOO_LONG,
    BLE_PARSE_ERR_UNKNOWN_CMD,
    BLE_PARSE_ERR_BAD_SYNTAX,
    BLE_PARSE_ERR_OUT_OF_RANGE
} ble_parse_status_t;

typedef struct {
    spi_cmd_id_t cmd;
    uint8_t      payload_len;
    uint8_t      payload[SPI_PROTO_MAX_PAYLOAD];
} ble_parsed_cmd_t;

ble_parse_status_t ble_cmd_parse(const uint8_t *raw_data,
                                 uint16_t raw_len,
                                 ble_parsed_cmd_t *out_cmd);
const char        *ble_parse_status_str(ble_parse_status_t status);
```

| Hàm | Tiền điều kiện | Hậu điều kiện | Mã lỗi | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :--- | :---: | :---: | :---: | :---: |
| `ble_cmd_parse` | `raw_data != NULL`, `out_cmd != NULL` | Chặn nếu `raw_len > 32`; cắt trắng/`\r`/`\n`; map 12 cú pháp lệnh (`SIG L/R/H/OFF`, `SPD <0..100>`, `SPD +`/`-` thành `int8_t +10`/`-10`, `BRAKE`, `ESTOP`, `RESET`, `STAT`, `PING`) | Toàn bộ `ble_parse_status_t` | No | **Yes** | No | `< 20 µs` |

---

### Module: `MOD-007` — `master_session` (MCU1 Application)
- **Trách nhiệm:** Quản lý hàng đợi lệnh BLE tĩnh (`8` slot thường + `1` slot Fail-Safe ưu tiên tuyệt đối), chạy FSM giao dịch SPI 2 chặng Read (`FSM-002`) với timeout `300 ms` & tối đa `2` retry giữ nguyên `SEQ`, theo dõi trạng thái chuyển động của xe cho BLE Fail-Safe, xuất log Console có `tick_ms` và gửi BLE Status Notify.
- **Tầng:** Application MCU1 (`ARCH-M1-02`) | **Phụ thuộc:** `MOD-002`, `MOD-003`, `MOD-004`, `MOD-006`
- **Yêu cầu:** `REQ-FUNC-007`, `REQ-FUNC-009`, `REQ-FUNC-011`, `REQ-FUNC-018`, `REQ-FUNC-019`, `REQ-FUNC-029`, `REQ-NFR-001`, `REQ-NFR-003`
- **Ngữ cảnh thực thi:** `vcu_master_task` (Single-Owner); **ISR-safe: Không**.

#### Public API Contract (`firmware/mcu1_esp32/components/app_mcu1/include/master_session.h`)
```c
/* master_session.h - contract only */
#include <stdint.h>
#include <stdbool.h>
#include "spi_proto.h"
#include "ble_cmd_parser.h"

#define MASTER_CMD_QUEUE_CAP      ((uint8_t)8U)
#define MASTER_SLAVE_RDY_TOUT_MS  ((uint32_t)300U)
#define MASTER_MAX_RETRIES        ((uint8_t)2U)   /* Tổng 3 lần thử */
#define MASTER_CS_SETUP_US        ((uint32_t)50U)

typedef enum {
    MS_OK = 0U,
    MS_ERR_INVALID_ARG,
    MS_ERR_QUEUE_FULL,
    MS_ERR_PARSE_FAILED
} master_session_status_t;

typedef enum {
    MS_STATE_IDLE = 0U,
    MS_STATE_WRITE_TX,
    MS_STATE_WAIT_SLAVE_RDY,
    MS_STATE_READ_HDR,
    MS_STATE_READ_BODY,
    MS_STATE_RETRY_WAIT
} master_session_state_t;

typedef struct {
    uint32_t tx_count;
    uint32_t ack_count;
    uint32_t nack_count;
    uint32_t retry_count;
    uint32_t timeout_count;
    uint32_t crc_err_count;
    uint32_t queue_busy_count;
    uint32_t failsafe_count;
} master_session_stats_t;

typedef struct {
    master_session_state_t state;
    ble_parsed_cmd_t       queue[MASTER_CMD_QUEUE_CAP];
    uint8_t                q_head;
    uint8_t                q_tail;
    uint8_t                q_count;
    bool                   failsafe_slot_pending;
    bool                   vehicle_assumed_moving; /* true sau khi init/chạy, chỉ false khi xác nhận speed==0 */
    uint8_t                next_seq;               /* Khởi tạo = 1 */
    uint8_t                active_seq;
    ble_parsed_cmd_t       active_cmd;
    uint8_t                retry_idx;
    uint32_t               tx_start_ms;
    uint32_t               wait_start_ms;
    uint8_t                tx_buf[SPI_PROTO_MAX_FRAME_LEN];
    uint16_t               tx_len;
    uint8_t                rx_hdr_buf[SPI_PROTO_HEADER_LEN];
    uint8_t                rx_body_buf[SPI_PROTO_MAX_PAYLOAD + SPI_PROTO_CRC_LEN];
    uint8_t                expected_payload_len;
    spi_decoder_t          decoder;
    master_session_stats_t stats;
} master_session_t;

void                    master_session_init(master_session_t *ctx);
master_session_status_t master_session_submit_ble_raw(master_session_t *ctx,
                                                      const uint8_t *raw,
                                                      uint16_t raw_len,
                                                      uint32_t now_ms);
void                    master_session_on_ble_disconnect(master_session_t *ctx, uint32_t now_ms);
void                    master_session_step(master_session_t *ctx, uint32_t now_ms);
bool                    master_session_is_busy(const master_session_t *ctx);
void                    master_session_get_stats(const master_session_t *ctx,
                                                 master_session_stats_t *out_stats);
```

| Hàm | Tiền điều kiện | Hậu điều kiện | Mã lỗi | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :--- | :---: | :---: | :---: | :---: |
| `master_session_init` | `ctx != NULL` | `state=IDLE`, `next_seq=1`, `vehicle_assumed_moving=true` (an toàn mặc định) | N/A | No | No | No | `< 5 µs` |
| `master_session_submit_ble_raw` | `ctx != NULL`, `raw != NULL` | Parse qua `ble_cmd_parse`; nếu sai cú pháp in Console lỗi & trả `ERR_PARSE_FAILED`; nếu queue `8` đầy in `BUSY` & trả `ERR_QUEUE_FULL` | `master_session_status_t` | No | No | No | `< 50 µs` |
| `master_session_on_ble_disconnect` | `ctx != NULL` | Nếu `vehicle_assumed_moving` là `true`: bật `failsafe_slot_pending = true` (ưu tiên vượt qua queue thường) & in `[FAILSAFE] BLE disconnected -> Sent CMD_ESTOP` | N/A | No | No | No | `< 20 µs` |
| `master_session_step` | `ctx != NULL` | Tiến `FSM-002` không chặn; kiểm tra `SLAVE_RDY`, `300 ms` timeout, Read 2 chặng, Retry, in `[RESULT]`/`[ERROR]` & gửi BLE Notify | N/A | Bounded `50 µs` lúc assert CS | No | No | `< 200 µs` |

---

### Module: `MOD-008` — `ble_gatt_svc` (MCU1 Service — ESP-IDF NimBLE)
- **Trách nhiệm:** Quản lý BLE Advertising (`FW_MINI_VCU`), GATT Custom Service (`Command` Write + `Status` Read/Notify), tự động re-advertise `<= 1000 ms` sau disconnect, truyền sự kiện sang `vcu_master_task` không blocking.
- **Tầng:** Service MCU1 (`ARCH-M1-03`) | **Phụ thuộc:** ESP-IDF NimBLE, `MOD-004` (`hal_ble_notify.h`)
- **Yêu cầu:** `REQ-FUNC-001`, `REQ-FUNC-002`, `REQ-FUNC-003`, `REQ-FUNC-008`, `REQ-FUNC-009`

#### Public API Contract (`firmware/mcu1_esp32/components/services_mcu1/include/ble_gatt_svc.h`)
```c
/* ble_gatt_svc.h - contract only */
#include <stdint.h>
#include <stdbool.h>
#include "ble_cmd_parser.h"

#define BLE_DEVICE_NAME           "FW_MINI_VCU"
#define BLE_SUPERVISION_TOUT_MS   ((uint16_t)2000U)
#define BLE_READV_MAX_DELAY_MS    ((uint16_t)1000U)

/* Fixed Custom 128-bit UUIDs cho Simplicity Connect */
#define BLE_UUID_VCU_SERVICE_STR  "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define BLE_UUID_CMD_CHAR_STR     "6E400002-B5A3-F393-E0A9-E50E24DCCA9E" /* Write / Write No Rsp */
#define BLE_UUID_STATUS_CHAR_STR  "6E400003-B5A3-F393-E0A9-E50E24DCCA9E" /* Read / Notify */

typedef enum {
    BLE_EVT_NONE = 0U,
    BLE_EVT_ADV_STARTED,
    BLE_EVT_CONNECTED,
    BLE_EVT_DISCONNECTED,
    BLE_EVT_RX_RAW_CMD
} ble_svc_evt_type_t;

typedef struct {
    ble_svc_evt_type_t type;
    uint16_t           raw_len;
    uint8_t            raw_data[BLE_CMD_MAX_LEN + 4U]; /* Giữ dư để nhận diện lỗi > 32B */
} ble_svc_evt_t;

bool ble_gatt_svc_init(void *notify_task_handle);
bool ble_gatt_svc_is_connected(void);
bool ble_gatt_svc_pop_event(ble_svc_evt_t *out_evt);
```

---

### Module: `MOD-009` — `vcu_ctrl` (MCU2 Application)
- **Trách nhiệm:** Lõi điều khiển Mini VCU độc lập phần cứng: Turn Signal FSM `1.5 Hz` (`FSM-003`), ưu tiên Hazard, Motor PWM Slew-Rate Ramp `±5% / 50 ms`, Active Brake `500 ms` + LED Đỏ `1500 ms`, E-Stop Latch Interlock (`FSM-004`), và tổng hợp Telemetry + `fault_flags`.
- **Tầng:** Application MCU2 (`ARCH-M2-01`) | **Phụ thuộc:** `MOD-002` (`spi_proto.h`), `MOD-005` (`hal_motor.h`, `hal_led.h`)
- **Yêu cầu:** `REQ-FUNC-021`–`028`, `REQ-NFR-001`, `REQ-NFR-005`, `REQ-NFR-009`
- **Ngữ cảnh thực thi:** `main_superloop` (MCU2); **ISR-safe: Không**.

#### Public API Contract (`firmware/mcu2_stm32/app/include/vcu_ctrl.h`)
```c
/* vcu_ctrl.h - contract only */
#include <stdint.h>
#include <stdbool.h>
#include "spi_proto.h"

#define VCU_SIGNAL_HALF_PERIOD_MS  ((uint32_t)333U)
#define VCU_RAMP_PERIOD_MS         ((uint32_t)50U)
#define VCU_RAMP_STEP_PCT          ((uint8_t)5U)
#define VCU_ACTIVE_BRAKE_MS        ((uint32_t)500U)
#define VCU_BRAKE_LED_MS           ((uint32_t)1500U)
#define VCU_SPEED_MAX_PCT          ((uint8_t)100U)

typedef struct {
    uint8_t sig_mode;      /* vcu_sig_mode_t */
    uint8_t current_pct;   /* 0..100 */
    uint8_t target_pct;    /* 0..100 */
    uint8_t motor_state;   /* vcu_motor_state_t */
    uint8_t fault_flags;   /* vcu_fault_bit_t bitmask */
} vcu_telemetry_t;

typedef struct {
    vcu_sig_mode_t    sig_mode;
    bool              sig_led_phase_on;
    uint32_t          sig_last_toggle_ms;
    vcu_motor_state_t motor_state;
    uint8_t           current_pct;
    uint8_t           target_pct;
    uint32_t          ramp_last_step_ms;
    bool              active_brake_hw_on;
    uint32_t          brake_start_ms;
    bool              brake_led_timer_on;
    uint32_t          brake_led_start_ms;
    bool              estop_latched;
    uint8_t           fault_flags;
} vcu_ctrl_t;

void           vcu_ctrl_init(vcu_ctrl_t *ctx, uint32_t now_ms, uint8_t boot_fault_bits);
spi_nack_err_t vcu_ctrl_set_signal(vcu_ctrl_t *ctx, vcu_sig_mode_t mode, uint32_t now_ms);
spi_nack_err_t vcu_ctrl_set_speed(vcu_ctrl_t *ctx, uint8_t target_pct, uint32_t now_ms);
spi_nack_err_t vcu_ctrl_step_speed(vcu_ctrl_t *ctx, int8_t delta_pct, uint32_t now_ms);
spi_nack_err_t vcu_ctrl_brake(vcu_ctrl_t *ctx, uint32_t now_ms);
spi_nack_err_t vcu_ctrl_estop(vcu_ctrl_t *ctx, uint32_t now_ms);
spi_nack_err_t vcu_ctrl_estop_reset(vcu_ctrl_t *ctx, uint32_t now_ms);
void           vcu_ctrl_tick(vcu_ctrl_t *ctx, uint32_t now_ms);
void           vcu_ctrl_latch_fault_bits(vcu_ctrl_t *ctx, uint8_t bits);
void           vcu_ctrl_get_telemetry(const vcu_ctrl_t *ctx, vcu_telemetry_t *out_tel);
```

| Hàm | Tiền điều kiện | Hậu điều kiện | Mã lỗi trả về | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :--- | :---: | :---: | :---: | :---: |
| `vcu_ctrl_init` | `ctx != NULL` | Đặt `SIG_OFF`, `COAST_STOP`, `current=target=0`, gọi `hal_motor_coast()` + tắt 3 LED + `hal_motor_set_standby(true)` | N/A | No | No | No | `< 10 µs` |
| `vcu_ctrl_set_signal` | `ctx != NULL` | Kiểm tra `estop_latched` (`ERR_ESTOP_ACTIVE`), ưu tiên Hazard (`ERR_HAZARD_PRIORITY`), biên `mode <= 3` (`ERR_OUT_OF_RANGE`); bật pha ON đồng bộ ngay | `ERR_NONE`, `ERR_OUT_OF_RANGE`, `ERR_ESTOP_ACTIVE`, `ERR_HAZARD_PRIORITY` | No | No | No | `< 10 µs` |
| `vcu_ctrl_set_speed` | `ctx != NULL` | Chặn `estop_latched` (`ERR_ESTOP_ACTIVE`), chặn `target_pct > 100` (`ERR_OUT_OF_RANGE`); nếu đang `ACTIVE_BRAKING` và `target_pct > 0` hủy phanh & tắt LED Đỏ ngay (Gate 1 Q3c) | `ERR_NONE`, `ERR_OUT_OF_RANGE`, `ERR_ESTOP_ACTIVE` | No | No | No | `< 10 µs` |
| `vcu_ctrl_step_speed` | `ctx != NULL` | Chặn `estop_latched`; chặn `delta < -100 || delta > 100` (`ERR_OUT_OF_RANGE`); cộng `target_pct`, kẹp `[0..100]`, hủy `ACTIVE_BRAKING` nếu kết quả `> 0` | `ERR_NONE`, `ERR_OUT_OF_RANGE`, `ERR_ESTOP_ACTIVE` | No | No | No | `< 10 µs` |
| `vcu_ctrl_brake` | `ctx != NULL` | Nếu `estop_latched` trả `ERR_ESTOP_ACTIVE` (Gate 1 Q3b); ngược lại dừng ramp (`0%`), gọi `hal_motor_active_brake()`, bật LED Đỏ, chạy timer `500 ms` & `1500 ms` | `ERR_NONE`, `ERR_ESTOP_ACTIVE` | No | No | No | `< 10 µs` |
| `vcu_ctrl_estop` | `ctx != NULL` | Luôn chấp nhận (idempotent); kích `hal_motor_active_brake()` (timer `500 ms`), `estop_latched=true`, `motor_state=ESTOP_LATCHED`, LED Đỏ sáng liên tục, `SIG_HAZARD`, bật `FAULT_BIT_ESTOP_LATCHED` | `ERR_NONE` | No | No | No | `< 10 µs` |
| `vcu_ctrl_estop_reset` | `ctx != NULL` | Nếu đang latch: xóa latch & `FAULT_BIT_ESTOP_LATCHED`, tắt LED Đỏ, chuyển `SIG_OFF`, giữ Coast `0%`. Nếu chưa latch: no-op an toàn, giữ nguyên xi nhan (Gate 1 Q3d) | `ERR_NONE` | No | No | No | `< 10 µs` |
| `vcu_ctrl_tick` | `ctx != NULL` | Cập nhật non-blocking (tick-diff `uint32_t`): xi nhan `333 ms`, ramp `50 ms`, nhả Active Brake `500 ms` -> Coast, tắt LED phanh `1500 ms` | N/A | No | No | No | `< 25 µs` |

---

### Module: `MOD-010` — `slave_handler` (MCU2 Application)
- **Trách nhiệm:** Đọc byte từ `hal_spi_slave` (tối đa `40 B`/lần gọi), giải mã qua `spi_proto`, thực thi kiểm tra idempotency `(last_seq_valid && seq == last_seq && cmd == last_cmd)`, gọi `vcu_ctrl`, đóng gói `ACK`/`NACK`, lưu cache phản hồi, nạp TX & kéo `SLAVE_RDY = HIGH`, đồng bộ reset decoder theo `cs_rising_evt`, thu gom `fault_flags`.
- **Tầng:** Application MCU2 (`ARCH-M2-02`) | **Phụ thuộc:** `MOD-002`, `MOD-005` (`hal_spi_slave.h`), `MOD-009` (`vcu_ctrl.h`)
- **Yêu cầu:** `REQ-FUNC-016`, `REQ-FUNC-017`, `REQ-FUNC-020`, `REQ-NFR-001`, `REQ-NFR-006`, `REQ-NFR-009`
- **Ngữ cảnh thực thi:** `main_superloop` (MCU2); **ISR-safe: Không**.

#### Public API Contract (`firmware/mcu2_stm32/app/include/slave_handler.h`)
```c
/* slave_handler.h - contract only */
#include <stdint.h>
#include <stdbool.h>
#include "spi_proto.h"
#include "vcu_ctrl.h"

#define SLAVE_MAX_RX_BYTES_PER_POLL ((uint16_t)40U)

typedef struct {
    spi_decoder_t decoder;
    vcu_ctrl_t   *vcu;
    bool          last_seq_valid;
    uint8_t       last_seq;
    uint8_t       last_cmd;
    uint8_t       last_resp_buf[SPI_PROTO_MAX_FRAME_LEN];
    uint16_t      last_resp_len;
    uint32_t      prev_rx_ovf;
    uint32_t      prev_tx_ovf;
    uint32_t      rx_valid_frames;
    uint32_t      rx_crc_errors;
    uint32_t      rx_dup_replays;
} slave_handler_t;

void slave_handler_init(slave_handler_t *ctx, vcu_ctrl_t *vcu);
void slave_handler_poll(slave_handler_t *ctx, uint32_t now_ms);
```

| Hàm | Tiền điều kiện | Hậu điều kiện | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :---: | :---: | :---: | :---: |
| `slave_handler_init` | `ctx != NULL`, `vcu != NULL` | Khởi tạo decoder, `last_seq_valid = false`, gắn con trỏ `vcu` | No | No | No | `< 5 µs` |
| `slave_handler_poll` | `ctx != NULL` đã init | Thu gom lỗi HW/OVF đẩy vào `vcu_ctrl_latch_fault_bits`; rút tối đa `40 B` RX; xử lý `REQ` (hoặc replay cache nếu trùng `(seq, cmd)`); encode & gọi `hal_spi_s_arm_tx_frame()`; nếu `cs_rising_evt` thì reset decoder sạch | No | No | No | `< 150 µs` |

---

### Modules BSP: `MOD-011` (`bsp_esp32`) & `MOD-012` (`bsp_stm32`)
- **`MOD-011` (`firmware/mcu1_esp32/components/bsp_esp32/`):** Triển khai toàn bộ `MOD-003` + `MOD-004` trên ESP-IDF v5.x (`SPI3` Mode 0, `spi_device_queue_trans` + `post_cb` IRAM ISR + `ring_buffer`, `GPIO5` SW CS, `GPIO27` Pull-Down EXTI↑, `UART0`, `TWDT`, `esp_reset_reason()`).
- **`MOD-012` (`firmware/mcu2_stm32/bsp/`):** Triển khai toàn bộ `MOD-003` + `MOD-005` bằng thanh ghi/CMSIS (`HSE 8 MHz -> PLL 72 MHz` fallback `HSI 64 MHz`, `SysTick 1 ms`, `SPI1` Slave `SSM=0` + `SPI1_IRQHandler <= 3 µs` + xóa `OVR`/`MODF` + flush `APB2RSTR`, `PA4 EXTI4` cả 2 cạnh + `PB0 SLAVE_RDY`, `TIM1_CH1 PA8` 10 kHz `BDTR.MOE=1` + `PB1/PB10/PB11`, `PB12..PB14` Active-HIGH, `IWDG 1000 ms` + `PVD 2.9V` + `RCC->CSR`).

---

## 3. Quyền sở hữu Bộ đệm & Đồng bộ Đồng thời (Buffer Ownership & Concurrency)

| Bộ đệm / Dữ liệu dùng chung | Kích thước | Chủ sở hữu (Producer -> Consumer) | Vòng đời | Chính sách khi đầy (Overflow) | Cơ chế bảo vệ đồng thời |
| :--- | :---: | :--- | :--- | :--- | :--- |
| MCU1 `spi_rx_rb` | `128 B` | `SPI3 post_cb` ISR -> `vcu_master_task` | Static (`.bss`) | Drop byte mới, `overflow_count++` | SPSC Lock-Free (`volatile head/tail` + memory barrier) |
| MCU1 `spi_tx_dma_buf` / `rx_dma_buf` | `64 B` × 2 | `vcu_master_task` <-> `SPI3 DMA` | Static (DRAM 4B-aligned) | Cấm ghi khi `transfer_done == false` | Ownership chuyển giao tuần tự theo trạng thái FSM |
| MCU1 `ble_evt_queue` (`ble_gatt_svc`) | `8 × 40 B` | `nimble_host` (Core 0) -> `vcu_master_task` (Core 1) | Static (`.bss`) | Drop sự kiện thường, giữ cờ `failsafe_pending` độc lập | FreeRTOS spinlock `portENTER_CRITICAL(&mux)` (`< 2 µs`) |
| MCU1 `master_session.queue` + `failsafe_slot` | `8 × 36 B` + `1` cờ | `vcu_master_task` (Single-Owner) | Static (`.bss`) | Queue thường trả `BUSY`; `failsafe_slot` không bao giờ bị chặn | Single-Owner (chỉ `vcu_master_task` truy cập) |
| MCU1 `g_slave_rdy_flag` | `1 B` | `GPIO27` EXTI ISR -> `vcu_master_task` | Static (`DRAM_ATTR`) | Idempotent flag (`true`) | `portENTER_CRITICAL_ISR` / `portENTER_CRITICAL` |
| MCU2 `spi_rx_rb` | `128 B` | `SPI1_IRQHandler` -> `main_superloop` (`slave_handler`) | Static (`.bss`) | Drop byte mới, `overflow_count++`, bật `FAULT_BIT_RX_BUF_OVF` | SPSC Lock-Free (`volatile head/tail` + `__DMB()`) |
| MCU2 `spi_tx_rb` | `128 B` | `main_superloop` (`hal_spi_s_arm_tx_frame`) -> `SPI1_IRQHandler` | Static (`.bss`) | `arm_tx_frame` chỉ nạp tối đa `39 B` sau khi reset sạch buffer | Tắt `SPI1_IRQn` trong lúc reset & nạp trước khi bật `SPE` |
| MCU2 `g_cs_rising_evt` & `g_spi_err_flags` | `2 B` | `EXTI4_IRQ` / `SPI1_IRQ` -> `main_superloop` | Static (`.bss`) | Bitwise OR (không mất cờ lỗi) | Cặp đọc-và-xóa nguyên tử (`__disable_irq()` 2–3 chu kỳ CPU) |
| MCU2 `g_sys_tick_ms` | `4 B` | `SysTick_IRQHandler` -> `main_superloop` | Static (`.bss`) | Wraparound tự nhiên `uint32_t` (dùng phép trừ không dấu) | Đọc 32-bit căn lề 4-byte nguyên tử trên ARM Cortex-M3 |
| MCU2 `slave_handler.last_resp_buf` | `39 B` | `slave_handler` (Single-Owner) | Static (`.bss`) | Ghi đè khi có khung `REQ` hợp lệ mới (`seq != last_seq`) | Single-Owner (chỉ chạy trong `main_superloop`) |

---

## 4. Các Bảng Chuyển Trạng thái FSM Hoàn chỉnh (Complete FSM Transition Tables)

### FSM-001: `spi_proto` Frame Decoder (`MOD-002`)
- **Trạng thái:** `WAIT_SOF`, `VER_TYPE`, `SEQ`, `CMD`, `LEN`, `PAYLOAD`, `CRC_HI`, `CRC_LO`
- **Khởi tạo & Trạng thái an toàn:** `WAIT_SOF`
- **Chính sách sự kiện ngoài dự kiến:** Mọi lỗi hoặc `CS_RISING_RESET` đưa ngay về `WAIT_SOF` để đồng bộ lại sạch.

| Trạng thái hiện tại | Sự kiện (`byte` / `evt`) | Điều kiện (Guard) | Hành động | Trạng thái kế tiếp |
| :--- | :--- | :--- | :--- | :--- |
| `WAIT_SOF` | `EVT_BYTE` | `byte == 0xA5` | Khởi chạy `running_crc = crc_update(0xFFFF, 0xA5)` | `VER_TYPE` |
| `WAIT_SOF` | `EVT_BYTE` | `byte != 0xA5` | Bỏ qua byte rác (`0x00`/`0xFF`), trả `NEED_MORE` | `WAIT_SOF` |
| `VER_TYPE` | `EVT_BYTE` | `(byte>>4)==1 && (byte&0xF) in {1,2,3}` | Lưu `ver`, `frame_type`, cập nhật `running_crc` | `SEQ` |
| `VER_TYPE` | `EVT_BYTE` | `ver != 1` hoặc `type` không hợp lệ / `EVT (4)` | Reset decoder, trả `ERR_BAD_VER` / `ERR_BAD_TYPE` | `WAIT_SOF` |
| `SEQ` | `EVT_BYTE` | Luôn đúng | Lưu `seq`, cập nhật `running_crc` | `CMD` |
| `CMD` | `EVT_BYTE` | Luôn đúng | Lưu `cmd`, cập nhật `running_crc` | `LEN` |
| `LEN` | `EVT_BYTE` | `byte == 0` | Lưu `len=0`, cập nhật `running_crc` | `CRC_HI` |
| `LEN` | `EVT_BYTE` | `1 <= byte <= 32` | Lưu `len`, `payload_idx=0`, cập nhật `running_crc` | `PAYLOAD` |
| `LEN` | `EVT_BYTE` | `byte > 32` | Reset decoder ngay, trả `ERR_BAD_LEN` | `WAIT_SOF` |
| `PAYLOAD` | `EVT_BYTE` | `payload_idx + 1 < len` | Lưu `payload[payload_idx++]`, cập nhật `running_crc` | `PAYLOAD` |
| `PAYLOAD` | `EVT_BYTE` | `payload_idx + 1 == len` | Lưu byte cuối, cập nhật `running_crc` | `CRC_HI` |
| `CRC_HI` | `EVT_BYTE` | Luôn đúng | Lưu `rx_crc = (uint16_t)byte << 8` | `CRC_LO` |
| `CRC_LO` | `EVT_BYTE` | `(rx_crc \| byte) == running_crc` | Chép sang `*out_frame`, reset decoder, trả `FRAME_READY` | `WAIT_SOF` |
| `CRC_LO` | `EVT_BYTE` | `(rx_crc \| byte) != running_crc` | Reset decoder, trả `ERR_BAD_CRC` | `WAIT_SOF` |
| **MỌI TRẠNG THÁI** | `EVT_CS_RISING_RESET` | Luôn đúng | Reset sạch decoder (`spi_proto_decoder_reset`) | `WAIT_SOF` |

---

### FSM-002: `master_session` SPI Transaction FSM (`MOD-007`)
- **Trạng thái:** `IDLE`, `WRITE_TX`, `WAIT_SLAVE_RDY`, `READ_HDR`, `READ_BODY`, `RETRY_WAIT`
- **Khởi tạo & Trạng thái an toàn:** `IDLE` | **Timeout:** `WAIT_SLAVE_RDY` = `300 ms`; `WRITE_TX`/`READ_HDR`/`READ_BODY` transfer guard = `50 ms`; `RETRY_WAIT` backoff = `5 ms`.

| Trạng thái hiện tại | Sự kiện | Điều kiện (Guard) | Hành động | Trạng thái kế tiếp |
| :--- | :--- | :--- | :--- | :--- |
| `IDLE` | `EVT_STEP` | `failsafe_slot_pending == true` | Nạp `CMD_ESTOP` (ưu tiên vượt queue thường), xóa `failsafe_slot_pending`, gán `active_seq = next_seq++`, `retry_idx = 0`, encode `REQ`, xóa `slave_rdy_flag`, kéo `CS=LOW`, trễ `50 µs`, gọi `hal_spi_m_start_transfer(tx_buf, tx_len)` | `WRITE_TX` |
| `IDLE` | `EVT_STEP` | `!failsafe_slot_pending && q_count > 0` | Pop lệnh đầu `queue`, gán `active_seq = next_seq++`, `retry_idx = 0`, encode `REQ`, xóa `slave_rdy_flag`, kéo `CS=LOW`, trễ `50 µs`, gọi `hal_spi_m_start_transfer()` | `WRITE_TX` |
| `WRITE_TX` | `EVT_SPI_DONE` | `hal_spi_m_is_transfer_done()` | Nhả `CS=HIGH`, bỏ RX rác, lưu `wait_start_ms = now_ms`, log `TX_REQ` | `WAIT_SLAVE_RDY` |
| `WRITE_TX` | `EVT_TIMEOUT` / `EVT_FAULT` | `(now_ms - wait_start_ms) >= 50 ms` | Nhả `CS=HIGH`, chuyển xử lý Retry | `RETRY_WAIT` |
| `WAIT_SLAVE_RDY` | `EVT_SLAVE_RDY` | `hal_spi_m_take_slave_rdy_flag()` | Log `SLAVE_RDY`, kéo `CS=LOW`, trễ `50 µs`, bắt đầu **Chặng 1**: `hal_spi_m_start_transfer(NULL, 5)` | `READ_HDR` |
| `WAIT_SLAVE_RDY` | `EVT_TIMEOUT` | `(now_ms - wait_start_ms) >= 300 ms` | `stats.timeout_count++`, log `TIMEOUT` | `RETRY_WAIT` |
| `READ_HDR` | `EVT_SPI_DONE` | `hdr[0]==0xA5 && (hdr[1]>>4)==1 && hdr[4]<=32` | Feed 5 byte vào `decoder`, lưu `expected_payload_len = hdr[4]`, **giữ `CS=LOW`**, bắt đầu **Chặng 2**: `hal_spi_m_start_transfer(NULL, expected_payload_len + 2)` | `READ_BODY` |
| `READ_HDR` | `EVT_SPI_DONE` | `hdr[0] != 0xA5` hoặc header lỗi | **Hủy đọc ngay**, nhả `CS=HIGH`, reset decoder, log lỗi header | `RETRY_WAIT` |
| `READ_HDR` | `EVT_TIMEOUT` | `>= 50 ms` | Nhả `CS=HIGH`, reset decoder | `RETRY_WAIT` |
| `READ_BODY` | `EVT_SPI_DONE` | `decoder` trả `FRAME_READY` và `rx.seq == active_seq` | Nhả `CS=HIGH`, cập nhật `vehicle_assumed_moving` theo `ACK`/`NACK`, in `[RESULT]`/`[ERROR]` (kèm `RTT`), gửi BLE Status Notify | `IDLE` |
| `READ_BODY` | `EVT_SPI_DONE` | Sai `CRC-16` hoặc `rx.seq != active_seq` | Nhả `CS=HIGH`, `stats.crc_err_count++`, reset decoder | `RETRY_WAIT` |
| `READ_BODY` | `EVT_TIMEOUT` | `>= 50 ms` | Nhả `CS=HIGH`, reset decoder | `RETRY_WAIT` |
| `RETRY_WAIT` | `EVT_STEP` | `retry_idx < 2` và `(now_ms - wait_start_ms) >= 5 ms` | `retry_idx++`, `stats.retry_count++`, log `RETRY` (**giữ nguyên `active_seq`**), xóa `slave_rdy_flag`, kéo `CS=LOW`, trễ `50 µs`, gửi lại `tx_buf` | `WRITE_TX` |
| `RETRY_WAIT` | `EVT_STEP` | `retry_idx >= 2` (đã hết 3 lần thử) | Log `[ERROR] SEQ=.. CMD=.. STATUS=TIMEOUT/FAIL`, gửi BLE Status Notify lỗi | `IDLE` |

---

### FSM-003: `vcu_ctrl` Turn Signal FSM (`MOD-009`)
- **Trạng thái:** `SIG_OFF`, `SIG_LEFT`, `SIG_RIGHT`, `SIG_HAZARD`
- **Khởi tạo & Trạng thái an toàn:** `SIG_OFF` (khi boot) · `SIG_HAZARD` (khi `ESTOP_LATCHED`)
- **Timeout/Period:** Đảo pha LED mỗi `333 ms` (`1.5 Hz`).

| Trạng thái hiện tại | Sự kiện | Điều kiện (Guard) | Hành động | Trạng thái kế tiếp |
| :--- | :--- | :--- | :--- | :--- |
| **MỌI TRẠNG THÁI** | `EVT_ESTOP` | Luôn đúng | `sig_led_phase_on = true`, bật đồng pha L+R, nạp `sig_last_toggle_ms = now_ms` | `SIG_HAZARD` |
| `SIG_HAZARD` | `CMD_SET_SIGNAL(L/R/OFF/H)` | `estop_latched == true` | Từ chối trả `ERR_ESTOP_ACTIVE`, giữ nguyên Hazard | `SIG_HAZARD` |
| `SIG_HAZARD` | `CMD_SET_SIGNAL(L/R)` | `estop_latched == false` | Từ chối trả `ERR_HAZARD_PRIORITY`, giữ nguyên Hazard | `SIG_HAZARD` |
| `SIG_HAZARD` | `CMD_SET_SIGNAL(OFF)` | `estop_latched == false` | Tắt L & R, trả `ERR_NONE` | `SIG_OFF` |
| `SIG_HAZARD` | `EVT_ESTOP_RESET` | `estop_latched == true` | Tắt L & R | `SIG_OFF` |
| `SIG_OFF`/`LEFT`/`RIGHT` | `CMD_SET_SIGNAL(L/R/H)` | `estop_latched == false` | Tắt LED cũ, đặt `sig_led_phase_on = true`, bật LED mới (đồng pha nếu Hazard), nạp `sig_last_toggle_ms = now_ms`, trả `ERR_NONE` | `SIG_LEFT` / `RIGHT` / `HAZARD` |
| `SIG_LEFT`/`RIGHT` | `CMD_SET_SIGNAL(OFF)` | `estop_latched == false` | Tắt L & R, trả `ERR_NONE` | `SIG_OFF` |
| `SIG_LEFT`/`RIGHT`/`HAZARD` | `EVT_TICK` | `(now_ms - sig_last_toggle_ms) >= 333 ms` | Đảo `sig_led_phase_on`, cập nhật GPIO L/R đồng pha, `sig_last_toggle_ms = now_ms` | *(Giữ nguyên)* |
| `SIG_OFF` | `EVT_TICK` | Luôn đúng | Không làm gì (LEDs giữ OFF) | `SIG_OFF` |

---

### FSM-004: `vcu_ctrl` Motor & Safety Interlock FSM (`MOD-009`)
- **Trạng thái:** `COAST_STOP`, `RUNNING`, `ACTIVE_BRAKING`, `ESTOP_LATCHED`
- **Khởi tạo & Trạng thái an toàn:** `COAST_STOP` (khi boot) · `ESTOP_LATCHED` (khi khẩn cấp)
- **Timers:** Ramp `50 ms` (`±5%`); Active Brake protection `500 ms` -> Coast; Brake Red LED `1500 ms` -> OFF.

| Trạng thái hiện tại | Sự kiện | Điều kiện (Guard) | Hành động | Trạng thái kế tiếp |
| :--- | :--- | :--- | :--- | :--- |
| **MỌI TRẠNG THÁI** | `CMD_ESTOP` | Luôn đúng | `target=current=0`, gọi `hal_motor_active_brake()`, `active_brake_hw_on=true`, `brake_start_ms=now_ms`, `estop_latched=true`, bật LED Đỏ liên tục (`brake_led_timer_on=false`), bật `FAULT_BIT_ESTOP_LATCHED`, kích `FSM-003 -> SIG_HAZARD`, trả `ERR_NONE` | `ESTOP_LATCHED` |
| **MỌI TRẠNG THÁI** | `EVT_PVD_FAULT` | Brownout `2.9V` | `hal_motor_coast()` + `STBY=LOW` (đã làm ngay trong `PVD_IRQHandler`), bật cờ fault | `COAST_STOP` *(hoặc giữ latch)* |
| `COAST_STOP` | `CMD_SET_SPEED(v)` / `STEP` | `1 <= new_target <= 100` | `target_pct = new_target`, `ramp_last_step_ms = now_ms`, cập nhật bước đầu tiên hoặc chờ tick `50 ms`, trả `ERR_NONE` | `RUNNING` |
| `COAST_STOP` | `CMD_SET_SPEED(0)` | `new_target == 0` | Giữ `hal_motor_coast()`, trả `ERR_NONE` | `COAST_STOP` |
| `COAST_STOP` / `RUNNING` | `CMD_BRAKE` | Luôn đúng | `target=current=0`, gọi `hal_motor_active_brake()`, `active_brake_hw_on=true`, `brake_start_ms=now_ms`, bật LED Đỏ (`brake_led_timer_on=true`, `brake_led_start_ms=now_ms`), trả `ERR_NONE` | `ACTIVE_BRAKING` |
| `RUNNING` | `EVT_TICK` | `(now_ms - ramp_last_step_ms) >= 50 ms` | Tiến `current_pct` về `target_pct` theo `±5%` (kẹp đúng `target_pct`); nếu `current_pct > 0` gọi `hal_motor_set_pwm(current_pct)`; nếu `current_pct == 0 && target_pct == 0` gọi `hal_motor_coast()` (LED Đỏ giữ OFF) → sang `COAST_STOP` | `RUNNING` hoặc `COAST_STOP` |
| `ACTIVE_BRAKING` | `EVT_TICK` | `active_brake_hw_on && (now_ms - brake_start_ms) >= 500 ms` | Gọi `hal_motor_coast()`, `active_brake_hw_on = false` (bảo vệ nhiệt TB6612FNG) | `COAST_STOP` |
| `ACTIVE_BRAKING` | `CMD_SET_SPEED(v)` / `STEP` | `1 <= new_target <= 100` | **Hủy phanh ngay** (Gate 1 Q3c): `active_brake_hw_on=false`, tắt LED Đỏ (`brake_led_timer_on=false`), `target_pct = new_target`, `ramp_last_step_ms = now_ms` | `RUNNING` |
| `COAST_STOP`/`RUNNING` | `EVT_TICK` | `brake_led_timer_on && (now_ms - brake_led_start_ms) >= 1500 ms` | Tắt LED Đỏ (`hal_led_set(BRAKE_RED, false)`), `brake_led_timer_on = false` | *(Giữ nguyên)* |
| `ESTOP_LATCHED` | `EVT_TICK` | `active_brake_hw_on && (now_ms - brake_start_ms) >= 500 ms` | Gọi `hal_motor_coast()`, `active_brake_hw_on = false` (vẫn giữ `ESTOP_LATCHED` & LED Đỏ sáng liên tục) | `ESTOP_LATCHED` |
| `ESTOP_LATCHED` | `CMD_SET_SPEED` / `STEP` / `BRAKE` | Luôn đúng | Từ chối trả `ERR_ESTOP_ACTIVE`, **không** gọi `hal_motor_set_pwm()` | `ESTOP_LATCHED` |
| `ESTOP_LATCHED` | `CMD_ESTOP_RESET` | Luôn đúng | `estop_latched=false`, xóa `FAULT_BIT_ESTOP_LATCHED`, tắt LED Đỏ, `hal_motor_coast()`, kích `FSM-003 -> SIG_OFF`, trả `ERR_NONE` | `COAST_STOP` |
| `COAST_STOP`/`RUNNING`/`ACTIVE_BRAKING` | `CMD_ESTOP_RESET` | `estop_latched == false` | No-op an toàn, giữ nguyên xi nhan & trạng thái hiện tại, trả `ERR_NONE` | *(Giữ nguyên)* |

---

## 5. Sơ đồ Luồng Dữ liệu End-to-End (Data Flow & ISR Handoff)

```mermaid
sequenceDiagram
  participant BLE as Simplicity Connect / NimBLE (Core 0)
  participant MS as master_session (Core 1)
  participant M1_SPI as bsp_esp32_spi (SPI3 + post_cb ISR)
  participant M2_ISR as STM32 SPI1_IRQ & EXTI4_IRQ
  participant M2_RB as STM32 spi_rx_rb / spi_tx_rb
  participant SH as slave_handler + vcu_ctrl (Superloop)

  BLE->>MS: GATT Write "SPD 60" -> ble_evt_queue + xTaskNotify
  MS->>MS: ble_cmd_parse() -> encode REQ (SEQ=5, CRC16)
  MS->>M1_SPI: clear slave_rdy_flag, CS=LOW, delay 50µs, queue_trans(REQ)
  M1_SPI->>M2_ISR: CS Falling -> EXTI4 hạ SLAVE_RDY=LOW
  M1_SPI->>M2_ISR: SCK/MOSI (8 bytes REQ)
  M2_ISR->>M2_RB: SPI1_IRQ push từng byte vào spi_rx_rb (<= 3µs)
  M1_SPI-->>MS: post_cb ISR -> xTaskNotifyFromISR(EVT_SPI_DONE)
  MS->>M1_SPI: CS=HIGH -> đợi SLAVE_RDY (timeout 300ms)
  M1_SPI->>M2_ISR: CS Rising -> EXTI4 đặt cs_rising_evt=true
  SH->>M2_RB: Superloop pop bytes -> spi_proto FSM -> hợp lệ (SEQ=5)
  SH->>SH: Idempotency check -> vcu_ctrl_set_speed(60) -> encode ACK
  SH->>M2_RB: hal_spi_s_arm_tx_frame(): flush SPI1, nạp 0xA5 vào DR, kéo SLAVE_RDY=HIGH
  M2_ISR-->>M1_SPI: SLAVE_RDY Rising -> GPIO27 EXTI đặt slave_rdy_flag + xTaskNotifyFromISR
  MS->>M1_SPI: CS=LOW, delay 50µs -> Chặng 1: Read 5B Header (SOF..LEN)
  M1_SPI->>M2_ISR: CS Falling -> EXTI4 hạ SLAVE_RDY=LOW; clock 5B Header
  M1_SPI-->>MS: Header hợp lệ (SOF=0xA5, LEN=2) -> Chặng 2 (giữ CS=LOW): Read 4B (Payload+CRC)
  M1_SPI-->>MS: Body hợp lệ -> CS=HIGH -> kiểm tra SEQ=5 & CRC16
  MS->>BLE: In Console [RESULT] + gửi BLE Status Notify
```

---

## 6. Ma trận Truy vết Sơ bộ (`REQ -> ARCH -> MOD`)

| REQ ID | ARCH ID | MOD ID | API / FSM chính |
| :--- | :--- | :--- | :--- |
| `REQ-FUNC-001`, `002`, `003`, `008` | `ARCH-M1-03`, `05`, `06` | `MOD-008`, `MOD-004`, `MOD-011` | `ble_gatt_svc_init`, `hal_ble_notify_status` |
| `REQ-FUNC-004`, `005`, `006` | `ARCH-M1-01` | `MOD-006` | `ble_cmd_parse` |
| `REQ-FUNC-007`, `009`, `018`, `019` | `ARCH-M1-02`, `03` | `MOD-007`, `MOD-008` | `master_session_submit_ble_raw`, `on_ble_disconnect`, `FSM-002` |
| `REQ-FUNC-010`, `011`, `012`, `013` | `ARCH-M1-05/06`, `ARCH-M2-03/04` | `MOD-003`, `004`, `005`, `011`, `012` | `hal_spi_m_*`, `hal_spi_s_*`, `hal_delay_us` |
| `REQ-FUNC-014` | `ARCH-SH-01` | `MOD-001` | `rb_init`, `rb_push`, `rb_pop`, `rb_get_overflow_count` |
| `REQ-FUNC-015`, `016`, `017` | `ARCH-SH-02` | `MOD-002` | `spi_proto_encode`, `spi_proto_decoder_feed`, `FSM-001` |
| `REQ-FUNC-020` | `ARCH-M2-02` | `MOD-010` | `slave_handler_poll` (idempotency `(last_seq_valid, last_seq, last_cmd)`) |
| `REQ-FUNC-021`, `022` | `ARCH-M2-01`, `03`, `04` | `MOD-009`, `MOD-005`, `MOD-012` | `vcu_ctrl_set_signal`, `vcu_ctrl_tick`, `FSM-003` |
| `REQ-FUNC-023`–`028` | `ARCH-M2-01`, `03`, `04` | `MOD-009`, `MOD-005`, `MOD-012` | `vcu_ctrl_set_speed`/`step`/`brake`/`estop`/`reset`, `FSM-004` |
| `REQ-FUNC-029` | `ARCH-M1-02`, `04`, `05` | `MOD-007`, `MOD-004`, `MOD-011` | `hal_console_write_line`, `master_session_step` |
| `REQ-NFR-001`, `002`, `009`, `010` | Toàn bộ `ARCH-SH/M1/M2` | `MOD-001`..`MOD-012` | Cấp phát tĩnh, C99/C11, `extern "C"`, `-Wall -Wextra` |
| `REQ-NFR-003`, `004`, `005` | `ARCH-M1-02/06`, `ARCH-M2-01/04` | `MOD-007`, `009`, `011`, `012` | `FSM-002`, `vcu_ctrl_tick`, `SPI1_IRQHandler <= 3 µs` |
| `REQ-NFR-006`, `007`, `008` | `ARCH-M1-06`, `ARCH-M2-02/04` | `MOD-005`, `010`, `011`, `012` | `hal_safety_*`, `hal_spi_s_consume_hw_faults`, `IWDG`/`TWDT`/`PVD` |

*(Không có module mồ côi — mọi `MOD-001`..`MOD-012` đều ánh xạ trực tiếp từ ít nhất 1 `REQ`.)*

---

## 7. Kết quả Tự kiểm tra Gate 3 (`firmware-review-checklist.md`)

| Mục kiểm tra Gate 3 | Kết quả | Ghi chú |
| :--- | :---: | :--- |
| Mỗi module có 1 trách nhiệm rõ ràng, chỉ API mức `.h` (0 code `.c`) | **PASS** | Đủ 12 module (`MOD-001`..`MOD-012`), tuyệt đối không viết thân hàm `.c`. |
| Kiểu kích thước cố định (`stdint.h`); không dùng `int`/`long` cho giao thức/thanh ghi | **PASS** | `uint8_t`, `int8_t`, `uint16_t`, `uint32_t`, `bool` xuyên suốt. |
| Mọi API nêu rõ tiền/hậu điều kiện, lỗi, blocking, timeout, reentrancy, ISR-safety | **PASS** | Đủ bảng thuộc tính chi tiết cho mọi hàm công khai. |
| Mã lỗi là `enum` tường minh; không magic number; không lỗi im lặng | **PASS** | `rb_status_t`, `spi_proto_status_t`, `spi_nack_err_t`, `ble_parse_status_t`, `master_session_status_t`, `hal_spi_*_status_t`. |
| Mọi FSM có bảng chuyển trạng thái đầy đủ (mọi trạng thái × sự kiện, timeout, fault, không dead state) | **PASS** | Đủ 4 bảng: `FSM-001`, `FSM-002`, `FSM-003`, `FSM-004`. |
| Quyền sở hữu, vòng đời, kích thước, chính sách tràn cho mọi buffer | **PASS** | Đủ 10 bộ đệm/cờ trong Mục 3. |
| Bảo vệ dữ liệu dùng chung (atomic / SPSC / critical section) có chủ sở hữu | **PASS** | Nêu rõ cơ chế cụ thể theo kiến trúc ESP32 và Cortex-M3. |
| Packing, alignment, endianness cho wire format đã đặc tả | **PASS** | Serialize từng byte không dùng `packed` cast; `CRC16` Big-Endian. |
| Xử lý wraparound counter/timer và integer overflow đã chỉ rõ | **PASS** | Phép trừ không dấu `(uint32_t)(now_ms - start_ms) >= period_ms`, modulo 256 `SEQ`, mặt nạ lũy thừa 2 `ring_buffer`. |
| Truy vết: mọi `REQ` ánh xạ tới `ARCH`/`MOD`; không module mồ côi | **PASS** | 39/39 `REQ` và 12/12 `MOD` phủ kín ở Mục 6. |
| Danh sách hợp đồng `.h` đóng băng được công bố rõ ràng | **PASS** | 15 file `.h` đóng băng liệt kê ở Mục 1. |
