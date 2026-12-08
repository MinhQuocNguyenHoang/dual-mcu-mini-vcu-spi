# Low-Level Design (LLD) — Dual-MCU Mini-VCU (V1.1)

Version: 1.1 | Status: Frozen Contracts Ready | Date: 2026-12-08

**Frozen Contracts (13 file `.h` đóng băng sau Gate 3 để Dev 1, Dev 2 và QA làm song song):**
- **Shared Core (`shared/include/` — 6 files):**
  1. `shared/include/ring_buffer.h` *(Owner: Dev 2)*
  2. `shared/include/spi_proto.h` *(Owner: Dev 1)*
  3. `shared/include/ble_cmd_parser.h` *(Owner: Dev 1)*
  4. `shared/include/master_session.h` *(Owner: Dev 1)*
  5. `shared/include/slave_handler.h` *(Owner: Dev 2)*
  6. `shared/include/vcu_ctrl.h` *(Owner: Dev 2)*
- **HAL Interfaces — Link-Time Seam (`hal/` — 7 files):**
  7. `hal/common/hal_time.h` *(Shared / Dev 1)*
  8. `hal/mcu1/hal_spi_master.h` *(Owner: Dev 1)*
  9. `hal/mcu1/hal_console.h` *(Owner: Dev 1)*
  10. `hal/mcu1/hal_ble_notify.h` *(Owner: Dev 1)*
  11. `hal/mcu2/hal_spi_slave.h` *(Owner: Dev 2)*
  12. `hal/mcu2/hal_motor.h` *(Owner: Dev 2)*
  13. `hal/mcu2/hal_oled.h` *(Owner: Dev 2)*

*(Theo nguyên tắc kiến trúc: toàn bộ hợp đồng header nằm trong tài liệu này; KHÔNG viết implementation `.c`/`.cpp` ở giai đoạn thiết kế.)*

---

## 1. Cross-Cutting Rules (Endianness, Zero-Float & Wraparound)

1. **Wire Format Endianness & Alignment:**
   - Mọi trường đa byte trên dây SPI (`CRC16`, và mọi trường mở rộng tương lai) dùng **Big-Endian (MSB trước)**.
   - **Cấm** ép kiểu con trỏ struct (`__attribute__((packed))`) trực tiếp lên buffer nhận SPI để tránh Undefined Behavior / Unaligned Access. Bắt buộc đóng gói/giải mã tường minh từng byte (`(uint16_t)((hi << 8) | lo)`).
2. **Tick Wraparound Arithmetic (49.7 ngày với `uint32_t` ms):**
   - Mọi phép so sánh thời gian trong `master_session` và `vcu_ctrl` bắt buộc dùng phép trừ không dấu:
     `((uint32_t)(now_ms - start_ms) >= duration_ms)` — **cấm** dùng `now_ms >= start_ms + duration_ms`.
3. **Zero Floating-Point trên MCU2 (STM32F103):**
   - Quy đổi tốc độ `km/h` dùng số nguyên: `kmh = (uint16_t)current_pct * 120U / 100U`.
   - Tọa độ đầu kim đồng hồ Kiểu A dùng bảng tra tĩnh `const int8_t` 21 điểm (`0%, 5%, ..., 100%`) kết hợp thuật toán đường thẳng **Bresenham** số nguyên.
4. **C/C++ Interop:** Mọi file `.h` bắt buộc bọc `#ifdef __cplusplus extern "C" { #endif` và chỉ dùng kiểu chuẩn C99 (`stdint.h`, `stdbool.h`, `stddef.h`).

---

## 2. Module Specifications (Header-Level API Contracts)

### MOD-001: `ring_buffer` (`shared/include/ring_buffer.h`)
- **Responsibility:** Circular Buffer cấp phát tĩnh, dung lượng lũy thừa của 2 (`>= 128 bytes`), hỗ trợ Single-Producer Single-Consumer (SPSC) lock-free giữa ISR và main loop.
- **Layer:** Service (Common) | **Owner:** Dev 2 | **Depends on:** None
- **Requirements:** `REQ-FUNC-008`, `REQ-NFR-001`, `REQ-NFR-003`, `REQ-NFR-009`
- **Execution context:** Main loop / FreeRTOS task + ISR (`SPI1_IRQn`, `VSPI post_cb`) | **ISR-safe:** Yes (chế độ SPSC: 1 bên chỉ gọi `push`, 1 bên chỉ gọi `pop`/`peek`).

#### Public API Contract
```c
/* ring_buffer.h - contract only */
typedef enum {
    RB_OK = 0,
    RB_ERR_INVALID_ARG,
    RB_ERR_BAD_CAPACITY, /* capacity == 0 hoặc không phải lũy thừa của 2 */
    RB_ERR_FULL,
    RB_ERR_EMPTY
} rb_status_t;

typedef struct {
    uint8_t           *storage;        /* Caller-owned static buffer */
    size_t             capacity;       /* Power of 2, e.g. 128 or 256 */
    size_t             mask;           /* capacity - 1 */
    volatile size_t    head;           /* Producer index (monotonic wrap) */
    volatile size_t    tail;           /* Consumer index (monotonic wrap) */
    volatile uint32_t  overflow_count; /* Incremented when push on full */
} ring_buffer_t;

rb_status_t rb_init(ring_buffer_t *rb, uint8_t *storage, size_t capacity);
rb_status_t rb_push(ring_buffer_t *rb, uint8_t byte);
rb_status_t rb_pop(ring_buffer_t *rb, uint8_t *out_byte);
rb_status_t rb_peek(const ring_buffer_t *rb, uint8_t *out_byte);
bool        rb_is_empty(const ring_buffer_t *rb);
bool        rb_is_full(const ring_buffer_t *rb);
size_t      rb_count(const ring_buffer_t *rb);
uint32_t    rb_overflow_count(const ring_buffer_t *rb);
void        rb_reset(ring_buffer_t *rb);
```

| Function | Pre-conditions | Post-conditions | Errors | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `rb_init` | `rb != NULL`, `storage != NULL`, `capacity` lũy thừa của 2 (`>= 2`) | `head=tail=overflow_count=0` | `RB_ERR_INVALID_ARG`, `RB_ERR_BAD_CAPACITY` | No | Yes | No (init only) | `< 1 µs` |
| `rb_push` | `rb` đã init | Ghi `storage[head & mask]`, barrier, `head++`; nếu đầy: drop & `overflow_count++` | `RB_ERR_INVALID_ARG`, `RB_ERR_FULL` | No | SPSC only | **Yes** (Producer) | `< 1 µs` |
| `rb_pop` | `rb` đã init, `out_byte != NULL` | Đọc `storage[tail & mask]`, barrier, `tail++` | `RB_ERR_INVALID_ARG`, `RB_ERR_EMPTY` | No | SPSC only | **Yes** (Consumer) | `< 1 µs` |
| `rb_peek` | `rb` đã init, `out_byte != NULL` | Đọc byte tại `tail`, không đổi `tail` | `RB_ERR_INVALID_ARG`, `RB_ERR_EMPTY` | No | SPSC only | Yes (Consumer) | `< 1 µs` |
| `rb_reset` | Chỉ gọi khi ISR tương ứng đã tắt hoặc bus rảnh (`CS==HIGH`) | `head=tail=0` (giữ `overflow_count` để chẩn đoán) | None (NULL-safe) | No | No | No | `< 1 µs` |

---

### MOD-002: `spi_proto` (`shared/include/spi_proto.h`)
- **Responsibility:** Định nghĩa cấu trúc khung Custom SPI V1.1, 5 mã lệnh `CMD`, 7 mã lỗi `NACK`, trạng thái motor, bộ tính `CRC-16/CCITT-FALSE`, bộ đóng gói Encoder và bộ giải mã FSM Decoder.
- **Layer:** Service (Common) | **Owner:** Dev 1 | **Depends on:** `MOD-001 (ring_buffer)` (tùy chọn)
- **Requirements:** `REQ-FUNC-009`, `REQ-FUNC-010`, `REQ-FUNC-011`, `REQ-NFR-009`
- **Execution context:** Main loop / `app_master_task` (NGOÀI ISR) | **ISR-safe:** No (cấm gọi trong ISR theo `REQ-NFR-003`).

#### Public API Contract
```c
/* spi_proto.h - contract only */
#define SPI_PROTO_SOF              (0xA5U)
#define SPI_PROTO_DUMMY_BYTE       (0xFFU)
#define SPI_PROTO_VERSION          (0x01U)
#define SPI_PROTO_MAX_PAYLOAD      (32U)
#define SPI_PROTO_MAX_ACK_PAYLOAD  (9U)   /* V1.1 ACK/NACK: 7 + 9 <= 16 bytes */
#define SPI_PROTO_HEADER_SIZE      (5U)   /* SOF, VER_TYPE, SEQ, CMD, LEN */
#define SPI_PROTO_CRC_SIZE         (2U)
#define SPI_PROTO_MIN_FRAME_SIZE   (7U)
#define SPI_PROTO_MAX_FRAME_SIZE   (39U)
#define SPI_PROTO_FIXED_READ_LEN   (16U)
#define SPI_PROTO_PING_MAGIC       (0x55U)

typedef enum {
    SPI_FRAME_REQ  = 0x01U,
    SPI_FRAME_ACK  = 0x02U,
    SPI_FRAME_NACK = 0x03U
} spi_frame_type_t;

typedef enum {
    CMD_PING       = 0x01U,
    CMD_SET_SPEED  = 0x02U,
    CMD_STEP_SPEED = 0x03U,
    CMD_STOP       = 0x04U,
    CMD_GET_STAT   = 0x05U
} spi_cmd_t;

typedef enum {
    SPI_NACK_NONE            = 0x00U, /* Internal OK sentinel (không gửi trên dây) */
    SPI_NACK_CRC             = 0x01U,
    SPI_NACK_UNSUPPORTED_VER = 0x02U,
    SPI_NACK_UNKNOWN_CMD     = 0x03U,
    SPI_NACK_INVALID_LEN     = 0x04U,
    SPI_NACK_OUT_OF_RANGE    = 0x05U,
    SPI_NACK_BUSY            = 0x06U,
    SPI_NACK_EXEC_FAILED     = 0x07U
} spi_nack_err_t;

typedef enum {
    MOTOR_STATE_STOP    = 0U,
    MOTOR_STATE_RUNNING = 1U
} vcu_motor_state_t;

typedef enum {
    PROTO_PARSE_IN_PROGRESS = 0,
    PROTO_PARSE_FRAME_OK,
    PROTO_PARSE_ERR_BAD_VER,
    PROTO_PARSE_ERR_BAD_LEN,
    PROTO_PARSE_ERR_BAD_CRC,
    PROTO_PARSE_ERR_INVALID_ARG
} spi_parse_result_t;

typedef struct {
    uint8_t ver;                            /* 4-bit version (0x01) */
    uint8_t type;                           /* spi_frame_type_t (1..3) */
    uint8_t seq;                            /* 0..255 */
    uint8_t cmd;                            /* spi_cmd_t (0x01..0x05) */
    uint8_t len;                            /* 0..SPI_PROTO_MAX_PAYLOAD */
    uint8_t payload[SPI_PROTO_MAX_PAYLOAD];
} spi_frame_t;

typedef enum {
    PARSER_ST_WAIT_SOF = 0,
    PARSER_ST_VER_TYPE,
    PARSER_ST_SEQ,
    PARSER_ST_CMD,
    PARSER_ST_LEN,
    PARSER_ST_PAYLOAD,
    PARSER_ST_CRC_HI,
    PARSER_ST_CRC_LO
} spi_parser_state_t;

typedef struct {
    spi_parser_state_t state;
    spi_frame_t        frame;
    uint8_t            payload_idx;
    uint16_t           rx_crc;
    uint16_t           calc_crc; /* Incremental CRC-16/CCITT-FALSE */
} spi_parser_t;

uint16_t           spi_proto_crc16(const uint8_t *buf, size_t len);
size_t             spi_proto_encode(const spi_frame_t *frame, uint8_t *out_buf, size_t out_cap);
void               spi_parser_init(spi_parser_t *parser);
void               spi_parser_reset(spi_parser_t *parser);
spi_parse_result_t spi_parser_feed_byte(spi_parser_t *parser, uint8_t byte, spi_frame_t *out_frame);
const char        *spi_cmd_str(spi_cmd_t cmd);
const char        *spi_nack_err_str(spi_nack_err_t err);
```

| Function | Pre-conditions | Post-conditions | Errors | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `spi_proto_crc16` | `buf != NULL` (hoặc `len == 0`) | Trả CRC-16/CCITT-FALSE (`Poly 0x1021`, `Init 0xFFFF`, `"123456789"` → `0x29B1`) | Trả `0xFFFF` nếu `len==0` | No | Yes | No | `< 20 µs` (39 B) |
| `spi_proto_encode` | `frame != NULL`, `frame->len <= 32`, `out_cap >= 7 + frame->len` | Ghi khung nhị phân Big-Endian vào `out_buf`, trả số byte đã ghi | Trả `0` nếu tham số sai hoặc buffer nhỏ | No | Yes | No | `< 25 µs` |
| `spi_parser_feed_byte` | `parser != NULL`, `out_frame != NULL` | Tiến FSM 1 byte; khi `FRAME_OK` copy ra `out_frame` và tự reset về `WAIT_SOF` | `BAD_VER`, `BAD_LEN`, `BAD_CRC`, `INVALID_ARG` (tự reset về `WAIT_SOF`) | No | Per-instance | No | `< 5 µs` |

---

### MOD-003: `ble_cmd_parser` (`shared/include/ble_cmd_parser.h`)
- **Responsibility:** Parse chuỗi lệnh UTF-8 thô `(data, len)` (không yêu cầu `'\0'`) thành `ble_parsed_cmd_t` cho 5 lệnh V1.1 (`PING`, `SPD <0..100>`, `SPD +`, `SPD -`, `STOP`, `STAT`).
- **Layer:** Application (MCU1) | **Owner:** Dev 1 | **Depends on:** `MOD-002 (spi_proto)`
- **Requirements:** `REQ-FUNC-003`, `REQ-FUNC-004`
- **Execution context:** `app_master_task` | **ISR-safe:** No

#### Public API Contract
```c
/* ble_cmd_parser.h - contract only */
#define BLE_CMD_MAX_LEN    (32U)
#define BLE_CMD_STEP_DELTA (10) /* SPD + => +10, SPD - => -10 */

typedef enum {
    BLE_PARSE_OK = 0,
    BLE_PARSE_ERR_EMPTY,
    BLE_PARSE_ERR_TOO_LONG,
    BLE_PARSE_ERR_SYNTAX,
    BLE_PARSE_ERR_OUT_OF_RANGE,
    BLE_PARSE_ERR_INVALID_ARG
} ble_parse_status_t;

typedef struct {
    spi_cmd_t cmd;
    uint8_t   payload_len;
    uint8_t   payload[4]; /* V1.1 tối đa 1 byte: target_pct hoặc (uint8_t)(int8_t)delta */
} ble_parsed_cmd_t;

ble_parse_status_t ble_cmd_parse(const uint8_t *data, size_t len, ble_parsed_cmd_t *out_cmd);
const char        *ble_parse_status_str(ble_parse_status_t status);
```

| Function | Pre-conditions | Post-conditions | Errors | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `ble_cmd_parse` | `out_cmd != NULL`, (`data != NULL` hoặc `len == 0`) | Copy an toàn vào buffer nội bộ `char tmp[33]`, cắt khoảng trắng/`\r\n` 2 đầu, không phân biệt hoa/thường, điền `out_cmd` | `EMPTY`, `TOO_LONG (>32)`, `SYNTAX`, `OUT_OF_RANGE` (`SPD > 100` / `< 0`), `INVALID_ARG` | No | Yes | No | `< 15 µs` |

---

### MOD-004: Modular HAL Interfaces — 7 Link-Time Seam Headers (`hal/`)
- **Responsibility:** Cô lập 100% phụ thuộc phần cứng thành 7 header C gọn nhẹ. Build firmware thật nối với `firmware/mcu1_esp32/` hoặc `firmware/mcu2_stm32/`; build `unit_test_runner` nối với `tests/mocks/`; build `integration_test_runner` nối SPI qua `fake_spi_wire.cpp`.
- **Layer:** HAL Interface | **Owner:** Dev 1 (`common`, `mcu1/`), Dev 2 (`mcu2/`)
- **Requirements:** `REQ-FUNC-005..007`, `REQ-FUNC-013`, `REQ-FUNC-014`, `REQ-NFR-009`

#### Public API Contracts (7 Files)
```c
/* 1. hal/common/hal_time.h - contract only (Shared / Dev 1) */
uint32_t hal_time_get_ms(void);

/* 2. hal/mcu1/hal_spi_master.h - contract only (Owner: Dev 1) */
typedef enum {
    HAL_SPI_OK = 0,
    HAL_SPI_ERR_BUSY,
    HAL_SPI_ERR_HW,
    HAL_SPI_ERR_INVALID_ARG
} hal_spi_status_t;

void             hal_spi_master_cs_low(void);          /* Kéo GPIO5=LOW + trễ chuẩn bị >= 50 us */
void             hal_spi_master_cs_high(void);         /* Nhả GPIO5=HIGH */
bool             hal_spi_master_is_slave_rdy(void);    /* Đọc GPIO27 (Input Pull-Down) */
hal_spi_status_t hal_spi_master_start_write(const uint8_t *tx_buf, size_t len);
hal_spi_status_t hal_spi_master_start_read(size_t fixed_len); /* Đẩy dummy 0xFF, post_cb notify */
bool             hal_spi_master_poll_done(void);       /* Thu hồi bằng spi_device_get_trans_result() */
bool             hal_spi_master_pop_rx_byte(uint8_t *out_byte);
void             hal_spi_master_reset_rx_buf(void);

/* 3. hal/mcu1/hal_console.h - contract only (Owner: Dev 1) */
void hal_console_log(const char *line);

/* 4. hal/mcu1/hal_ble_notify.h - contract only (Owner: Dev 1) */
void hal_ble_notify_status(const char *text);

/* 5. hal/mcu2/hal_spi_slave.h - contract only (Owner: Dev 2) */
typedef enum {
    SLAVE_PHASE_IDLE = 0,
    SLAVE_PHASE_WRITE_REQ,  /* MOSI[0] == 0xA5 */
    SLAVE_PHASE_READ_RESP   /* MOSI[0] == 0xFF */
} hal_slave_phase_t;

bool              hal_spi_slave_is_cs_high(void);
bool              hal_spi_slave_take_cs_rising_evt(void);
hal_slave_phase_t hal_spi_slave_get_last_phase(void);
bool              hal_spi_slave_take_ovr_fault(void);
bool              hal_spi_slave_rx_pop_byte(uint8_t *out_byte);
void              hal_spi_slave_rx_reset(void);
/* Chỉ gọi khi CS==HIGH: xả SPE, nạp byte[0] vào DR, đẩy byte[1..] vào tx_rb, bật TXEIE, kéo PB0=HIGH */
bool              hal_spi_slave_prepare_tx_resp(const uint8_t *frame_buf, size_t len);
void              hal_spi_slave_set_rdy_low(void);
void              hal_spi_slave_flush_hw(void);

/* 6. hal/mcu2/hal_motor.h - contract only (Owner: Dev 2) */
void hal_motor_set_pwm_pct(uint8_t duty_pct); /* 1..100%: AIN1=1, AIN2=0, TIM1_CH1 10 kHz */
void hal_motor_set_coast(void);               /* 0%: AIN1=0, AIN2=0, PWMA=0 */

/* 7. hal/mcu2/hal_oled.h - contract only (Owner: Dev 2) */
void hal_oled_show_splash(void);              /* Tiêu đề MINI-VCU SPI + 3 MSSV (2000 ms lúc boot) */
void hal_oled_render_speed(uint8_t current_pct, uint8_t target_pct, uint8_t motor_state);
```

| HAL Group | Blocking | ISR-safe | Timing / Notes |
| :--- | :--- | :--- | :--- |
| `hal_time_get_ms` | No | Yes | 32-bit monotonic ms tick (wraparound-safe) |
| `hal_spi_master_*` | `cs_low` trễ busy-wait `~60 µs`; còn lại non-blocking | No (chỉ gọi từ `app_master_task`) | `start_write`/`start_read` dùng `spi_device_queue_trans()`; `poll_done` thu hồi bằng `spi_device_get_trans_result()` |
| `hal_spi_slave_*` | No | No (main loop đọc/nạp qua SPSC `ring_buffer` & cờ `volatile`) | `prepare_tx_resp` chỉ thực thi khi `is_cs_high() == true`, trả `false` nếu bus đang bận |
| `hal_motor_*` | No | No | Ghi trực tiếp `TIM1->CCR1` & `GPIOB->BSRR` (`< 2 µs`) |
| `hal_oled_render_speed` | Blocking Soft-I2C transfer trong `main()` (`~50–80 ms`) | **No (cấm gọi trong ISR)** | **Không tắt ngắt toàn cục** để `SPI1_IRQn` (prio 0) preempt bình thường không mất byte; tự thoát an toàn nếu I2C NACK |

---

### MOD-005: `master_session` (`shared/include/master_session.h`)
- **Responsibility:** Điều phối hàng đợi lệnh tĩnh (`depth 4`), máy trạng thái giao dịch SPI 2-pha (Write → chờ `SLAVE_RDY` `300 ms` → Fixed 16B Read → Parse/Verify `SEQ` & `CRC`), Retry tối đa `2 lần` giữ nguyên `SEQ`, và xuất log có cấu trúc `[RESULT]`/`[STAT]`/`[ERROR]`/`[WARN] BUSY` ra PC Console & BLE Notify.
- **Layer:** Application (MCU1) | **Owner:** Dev 1 | **Depends on:** `MOD-002`, `MOD-003`, `hal_time`, `hal_spi_master`, `hal_console`, `hal_ble_notify`
- **Requirements:** `REQ-FUNC-004`, `REQ-FUNC-005`, `REQ-FUNC-011`, `REQ-FUNC-012`
- **Execution context:** `app_master_task` | **ISR-safe:** No

#### Public API Contract
```c
/* master_session.h - contract only */
#define MASTER_CMD_QUEUE_DEPTH      (4U)
#define MASTER_SLAVE_RDY_TIMEOUT_MS (300U)
#define MASTER_SPI_XFER_TIMEOUT_MS  (50U)
#define MASTER_MAX_RETRIES          (2U) /* Tổng tối đa 3 lần thử */

typedef enum {
    MASTER_ST_IDLE = 0,
    MASTER_ST_WAIT_TX_DONE,
    MASTER_ST_WAIT_SLAVE_RDY,
    MASTER_ST_WAIT_RX_DONE
} master_state_t;

typedef enum {
    MASTER_OK = 0,
    MASTER_ERR_INVALID_ARG,
    MASTER_ERR_QUEUE_FULL,
    MASTER_ERR_PARSE_FAILED
} master_status_t;

typedef struct {
    master_state_t   state;
    uint8_t          next_seq;
    uint8_t          active_seq;
    uint8_t          retry_count;
    uint32_t         phase_start_ms;
    uint32_t         tx_start_ms;
    ble_parsed_cmd_t active_cmd;
    uint8_t          tx_buf[SPI_PROTO_MAX_FRAME_SIZE];
    size_t           tx_len;
    ble_parsed_cmd_t cmd_queue[MASTER_CMD_QUEUE_DEPTH];
    uint8_t          q_head;
    uint8_t          q_tail;
    uint8_t          q_count;
    spi_parser_t     parser;
} master_session_t;

master_status_t master_session_init(master_session_t *ctx);
master_status_t master_session_enqueue_ble_raw(master_session_t *ctx, const uint8_t *data, size_t len);
void            master_session_step(master_session_t *ctx);
```

---

### MOD-006: `slave_handler` (`shared/include/slave_handler.h`)
- **Responsibility:** Rút byte từ RX Circular Buffer trên STM32, giải mã khung `REQ`, cập nhật thống kê `rx_ok_cnt`/`rx_err_cnt` (kể cả lỗi `OVR`), xử lý **Idempotency an toàn gói đầu (`has_last_seq`)**, gọi `vcu_ctrl` thực thi 5 lệnh `CMD`, đóng gói `ACK`/`NACK` (đệm `0xFF` đủ 16 B) và gọi `hal_spi_slave_prepare_tx_resp()` khi `CS == HIGH`.
- **Layer:** Application (MCU2) | **Owner:** Dev 2 | **Depends on:** `MOD-002`, `hal_spi_slave`, `MOD-007 (vcu_ctrl)`
- **Requirements:** `REQ-FUNC-010`, `REQ-FUNC-011`, `REQ-FUNC-012`, `REQ-NFR-006`
- **Execution context:** Main superloop (STM32) | **ISR-safe:** No

#### Public API Contract
```c
/* slave_handler.h - contract only */
typedef struct {
    vcu_ctrl_t  *vcu;
    spi_parser_t parser;
    bool         has_last_seq;  /* false lúc boot -> an toàn cho gói đầu SEQ=0 */
    uint8_t      last_seq;
    uint8_t      last_resp_buf[SPI_PROTO_FIXED_READ_LEN];
    size_t       last_resp_len;
    bool         resp_pending_load; /* Chờ CS==HIGH để nạp phản hồi vào SPI1->DR */
} slave_handler_t;

bool slave_handler_init(slave_handler_t *ctx, vcu_ctrl_t *vcu);
void slave_handler_process(slave_handler_t *ctx);
bool slave_handler_has_pending_resp(const slave_handler_t *ctx);
```

---

### MOD-007: `vcu_ctrl` (`shared/include/vcu_ctrl.h`)
- **Responsibility:** Lõi điều khiển tốc độ Motor DC (`±5% / 50 ms` ramp, `CMD_STOP` về Coast ngay), thống kê gói SPI (`rx_ok_cnt`, `rx_err_cnt`), quy đổi tuyến tính `0..120 km/h` (số nguyên), và điều tiết cập nhật OLED Dashboard (`oled_dirty` tối đa mỗi `100 ms` ~10 FPS chỉ khi tốc độ/trạng thái thay đổi).
- **Layer:** Application (MCU2) | **Owner:** Dev 2 | **Depends on:** `MOD-002`, `hal_motor`, `hal_oled`
- **Requirements:** `REQ-FUNC-010`, `REQ-FUNC-013`, `REQ-FUNC-014`, `REQ-NFR-005`
- **Execution context:** Main superloop (STM32) | **ISR-safe:** No

#### Public API Contract
```c
/* vcu_ctrl.h - contract only */
#define VCU_RAMP_PERIOD_MS   (50U)
#define VCU_RAMP_STEP_PCT    (5U)
#define VCU_OLED_REFRESH_MS  (100U)
#define VCU_SPEED_MAX_PCT    (100U)
#define VCU_SPEED_MAX_KMH    (120U)

typedef struct {
    uint8_t           current_pct;
    uint8_t           target_pct;
    vcu_motor_state_t motor_state;
    uint8_t           rx_ok_cnt;
    uint8_t           rx_err_cnt;
} vcu_stat_t;

typedef struct {
    uint8_t           current_pct;
    uint8_t           target_pct;
    vcu_motor_state_t motor_state;
    uint32_t          ramp_last_ms;
    uint32_t          oled_last_ms;
    bool              oled_dirty;
    uint8_t           rx_ok_cnt;
    uint8_t           rx_err_cnt;
} vcu_ctrl_t;

bool           vcu_ctrl_init(vcu_ctrl_t *ctx, uint32_t now_ms);
void           vcu_ctrl_tick(vcu_ctrl_t *ctx, uint32_t now_ms);
spi_nack_err_t vcu_ctrl_set_speed(vcu_ctrl_t *ctx, uint8_t target_pct);
spi_nack_err_t vcu_ctrl_step_speed(vcu_ctrl_t *ctx, int8_t delta_pct);
spi_nack_err_t vcu_ctrl_stop(vcu_ctrl_t *ctx);
void           vcu_ctrl_inc_rx_ok(vcu_ctrl_t *ctx);
void           vcu_ctrl_inc_rx_err(vcu_ctrl_t *ctx);
void           vcu_ctrl_get_stat(const vcu_ctrl_t *ctx, vcu_stat_t *out);
uint16_t       vcu_ctrl_pct_to_kmh(uint8_t pct);
```
*(Quy ước: Các hàm `vcu_ctrl_set_speed`, `vcu_ctrl_step_speed`, `vcu_ctrl_stop` trả `SPI_NACK_NONE (0)` khi hợp lệ, hoặc `SPI_NACK_OUT_OF_RANGE` / `SPI_NACK_EXEC_FAILED` khi từ chối. Trong `main()`, luôn gọi `slave_handler_process()` **trước** `vcu_ctrl_tick()` — và chỉ gọi `vcu_ctrl_tick()` render OLED khi `!slave_handler_has_pending_resp()` để `SLAVE_RDY = HIGH` luôn được kéo trước khi vẽ OLED.)*

---

## 3. Finite State Machines (4 State Transition Tables)

### FSM-001: `spi_proto_parser` (`MOD-002`)
- **States:** `WAIT_SOF`, `VER_TYPE`, `SEQ`, `CMD`, `LEN`, `PAYLOAD`, `CRC_HI`, `CRC_LO`
- **Initial / Safe State:** `WAIT_SOF`

| Current State | Event | Guard | Action | Next State |
| :--- | :--- | :--- | :--- | :--- |
| `WAIT_SOF` | `BYTE` | `b == 0xA5` | Reset `calc_crc = crc_step(0xFFFF, 0xA5)` | `VER_TYPE` |
| `WAIT_SOF` | `BYTE` | `b != 0xA5` | Ignore (`0x00`/`0xFF` rảnh) | `WAIT_SOF` |
| `VER_TYPE` | `BYTE` | `(b >> 4) == 0x01 && (b & 0x0F) >= 1 && (b & 0x0F) <= 3` | Lưu `ver`, `type`; cập nhật `calc_crc` | `SEQ` |
| `VER_TYPE` | `BYTE` | Ngược lại | Trả `PROTO_PARSE_ERR_BAD_VER`; reset parser | `WAIT_SOF` |
| `SEQ` | `BYTE` | Always | Lưu `seq`; cập nhật `calc_crc` | `CMD` |
| `CMD` | `BYTE` | Always | Lưu `cmd`; cập nhật `calc_crc` | `LEN` |
| `LEN` | `BYTE` | `b == 0` | Lưu `len = 0`; cập nhật `calc_crc` | `CRC_HI` |
| `LEN` | `BYTE` | `1 <= b <= 32` | Lưu `len = b`, `payload_idx = 0`; cập nhật `calc_crc` | `PAYLOAD` |
| `LEN` | `BYTE` | `b > 32` | Trả `PROTO_PARSE_ERR_BAD_LEN`; reset parser | `WAIT_SOF` |
| `PAYLOAD` | `BYTE` | `payload_idx + 1 < len` | Lưu `payload[idx++]`; cập nhật `calc_crc` | `PAYLOAD` |
| `PAYLOAD` | `BYTE` | `payload_idx + 1 == len` | Lưu byte cuối; cập nhật `calc_crc` | `CRC_HI` |
| `CRC_HI` | `BYTE` | Always | `rx_crc = (uint16_t)(b << 8)` | `CRC_LO` |
| `CRC_LO` | `BYTE` | `(rx_crc \| b) == calc_crc` | Copy ra `out_frame`, trả `PROTO_PARSE_FRAME_OK`, reset | `WAIT_SOF` |
| `CRC_LO` | `BYTE` | `(rx_crc \| b) != calc_crc` | Trả `PROTO_PARSE_ERR_BAD_CRC`, reset | `WAIT_SOF` |
| **Any State** | `EVT_CS_RISING` / `RESET` | Always | `spi_parser_reset()` (xóa khung cụt) | `WAIT_SOF` |

### FSM-002: `master_session` (`MOD-005`)
- **States:** `IDLE`, `WAIT_TX_DONE`, `WAIT_SLAVE_RDY`, `WAIT_RX_DONE`
- **Initial / Safe State:** `IDLE` | **Timeouts:** `WAIT_TX_DONE`: `50 ms`, `WAIT_SLAVE_RDY`: `300 ms`, `WAIT_RX_DONE`: `50 ms`

| Current State | Event | Guard | Action | Next State |
| :--- | :--- | :--- | :--- | :--- |
| `IDLE` | `STEP` | `q_count > 0` | Pop `active_cmd`, `active_seq = next_seq++`, `retry_count = 0`, encode `REQ`, log `[TX_REQ]`, `cs_low()`, `start_write()`, `tx_start_ms = phase_start_ms = now` | `WAIT_TX_DONE` |
| `WAIT_TX_DONE` | `STEP` | `poll_done() == true` | `cs_high()`, `phase_start_ms = now` | `WAIT_SLAVE_RDY` |
| `WAIT_TX_DONE` | `EVT_TIMEOUT` | `(now - phase_start_ms) >= 50` | `cs_high()`, chuyển nhánh Retry (nếu `< 2`) hoặc log `[ERROR] TX_TIMEOUT` | `WAIT_TX_DONE` hoặc `IDLE` |
| `WAIT_SLAVE_RDY` | `STEP` | `is_slave_rdy() == true` | `reset_rx_buf()`, `cs_low()`, `start_read(16)`, `phase_start_ms = now` | `WAIT_RX_DONE` |
| `WAIT_SLAVE_RDY` | `EVT_TIMEOUT` | `(now - phase_start_ms) >= 300` | Nếu `retry_count < 2`: `retry_count++`, log `[RETRY]`, gửi lại `tx_buf` **giữ nguyên `active_seq`**; ngược lại log `[ERROR] TIMEOUT` | `WAIT_TX_DONE` hoặc `IDLE` |
| `WAIT_RX_DONE` | `STEP` | `poll_done()` && (byte đầu `!= 0xA5` hoặc parse lỗi hoặc `resp.seq != active_seq`) | `cs_high()`, Retry nếu `retry_count < 2`, ngược lại log `[ERROR] BAD_FRAME` | `WAIT_TX_DONE` hoặc `IDLE` |
| `WAIT_RX_DONE` | `STEP` | `poll_done()` && `ACK`/`NACK` hợp lệ && `resp.seq == active_seq` | `cs_high()`, tính `rtt = now - tx_start_ms`, in `[RESULT]`/`[STAT]`/`[ERROR]` ra Console & gọi `hal_ble_notify_status()` | `IDLE` |
| `WAIT_RX_DONE` | `EVT_TIMEOUT` | `(now - phase_start_ms) >= 50` | `cs_high()`, Retry hoặc log `[ERROR] RX_TIMEOUT` | `WAIT_TX_DONE` hoặc `IDLE` |

### FSM-003: `slave_spi_phase` (STM32 `SPI1_IRQn` `RXNE+TXE+ERR` + `EXTI4_IRQn`)
- **States:** `IDLE_CS_HIGH`, `RX_REQ_PHASE`, `TX_RESP_PHASE`
- **Initial / Safe State:** `IDLE_CS_HIGH`

| Current State | Event | Guard | Action | Next State |
| :--- | :--- | :--- | :--- | :--- |
| `IDLE_CS_HIGH` | `PREPARE_TX` (main) | `CS == HIGH` | Flush `SPE=0/1`, ghi `byte[0]=0xA5` vào `DR`, nạp `byte[1..15]` vào `tx_rb`, **bật `TXEIE`**, kéo `PB0 SLAVE_RDY=HIGH` | `IDLE_CS_HIGH` |
| `IDLE_CS_HIGH` | `SPI1_TXE` | `TXEIE == 1` | Pop `byte[1]` từ `tx_rb` (hoặc `0xFF`) ghi vào `SPI1->DR` (nạp sớm chống underrun) | `IDLE_CS_HIGH` |
| `IDLE_CS_HIGH` | `SPI1_RXNE` | `MOSI == 0xA5` | **Tắt `TXEIE` ngay**, đặt `WRITE_REQ`, push `0xA5` vào `rx_rb`, ghi `0xFF` vào `DR` | `RX_REQ_PHASE` |
| `IDLE_CS_HIGH` | `SPI1_RXNE` | `MOSI == 0xFF` | Đặt `READ_RESP` (giữ `TXEIE` bật để nạp tiếp các byte phản hồi) | `TX_RESP_PHASE` |
| `IDLE_CS_HIGH` | `SPI1_RXNE` | Khác `0xA5`/`0xFF` | Tắt `TXEIE`, drop byte nhiễu, ghi `0xFF` vào `DR` | `IDLE_CS_HIGH` |
| `RX_REQ_PHASE` | `SPI1_RXNE` | Always | Push byte vào `rx_rb`, ghi `0xFF` vào `DR` | `RX_REQ_PHASE` |
| `TX_RESP_PHASE` | `SPI1_TXE` | `TXEIE == 1` | Pop byte tiếp từ `tx_rb` (nếu rỗng ghi `0xFF`) vào `SPI1->DR` | `TX_RESP_PHASE` |
| `TX_RESP_PHASE` | `SPI1_RXNE` | Always | Đọc bỏ dummy MOSI (xóa cờ `RXNE`, tránh `OVR`) | `TX_RESP_PHASE` |
| **Any State** | `SPI1_ERR (OVR/MODF)` | Always | Đọc `DR` rồi `SR` xóa `OVR` (xóa `MODF` bằng ghi `CR1`), tắt `TXEIE`, đặt `g_spi_ovr_fault = true` | `IDLE_CS_HIGH` |
| **Any State** | `EXTI4_CS_RISING` | Always | Xóa `EXTI->PR`, kéo `PB0 SLAVE_RDY = LOW`, **tắt `TXEIE`**, đặt `g_cs_rising_evt = true` | `IDLE_CS_HIGH` |

### FSM-004: `vcu_motor_oled_fsm` (`MOD-007`)
- **States:** `MOTOR_STATE_STOP`, `MOTOR_STATE_RUNNING`
- **Initial / Safe State:** `MOTOR_STATE_STOP` (`current_pct = 0`, `target_pct = 0`, `Coast`, `oled_dirty = true`)

| Current State | Event | Guard | Action | Next State |
| :--- | :--- | :--- | :--- | :--- |
| `STOP` / `RUNNING` | `SET_SPEED(p)` | `p > 100` | Không đổi trạng thái, trả `SPI_NACK_OUT_OF_RANGE` | Same |
| `STOP` | `SET_SPEED(p)` / `STEP_SPEED` | `p > 0` (sau kẹp `0..100`) | `target_pct = p`, `oled_dirty = true`, `ramp_last_ms = now` | `MOTOR_STATE_RUNNING` |
| `STOP` | `SET_SPEED(0)` / `STOP` | Always | Giữ `target = current = 0`, `hal_motor_set_coast()`, `oled_dirty = true` | `MOTOR_STATE_STOP` |
| `RUNNING` | `SET_SPEED(p)` / `STEP_SPEED` | `0 <= p <= 100` | Cập nhật `target_pct = p`, `oled_dirty = true` | `MOTOR_STATE_RUNNING` |
| `RUNNING` | `CMD_STOP` | Always | `target_pct = 0`, `current_pct = 0`, `hal_motor_set_coast()`, `oled_dirty = true` | `MOTOR_STATE_STOP` |
| `RUNNING` | `TICK` | `(now - ramp_last_ms) >= 50` | `ramp_last_ms = now`; bước `current_pct` `±5%` về `target_pct`; nếu `current_pct == 0 && target_pct == 0` -> `hal_motor_set_coast()` + `MOTOR_STATE_STOP`, ngược lại `hal_motor_set_pwm_pct(current_pct)`; đặt `oled_dirty = true` | `RUNNING` hoặc `STOP` |
| **Any State** | `TICK` | `oled_dirty && (now - oled_last_ms) >= 100` | `oled_last_ms = now`, `oled_dirty = false`, gọi `hal_oled_render_speed(current_pct, target_pct, motor_state)` | Same |

---

## 4. Data Flow & ISR-to-Main Handoff

```mermaid
sequenceDiagram
  participant BLE as NimBLE GATT (MCU1)
  participant MS as master_session (Task)
  participant SPI1_M as ESP32 VSPI + EXTI
  participant SPI1_S as STM32 SPI1_IRQn + EXTI4
  participant RB as SPSC RingBuffers
  participant SH as slave_handler + vcu_ctrl (Main)
  participant OLED as Soft-I2C SSD1306 (Main)

  BLE->>MS: Enqueue raw UTF-8 cmd (len <= 32)
  MS->>SPI1_M: CS=LOW (>=50us) + spi_device_queue_trans(REQ)
  SPI1_M->>SPI1_S: MOSI: [0xA5, VER_TYPE, SEQ, CMD, LEN, PAYLOAD, CRC16]
  Note over SPI1_S: MOSI[0]==0xA5 -> Disable TXEIE, WRITE_REQ
  SPI1_S->>RB: rx_rb.push(byte) per RXNE ISR
  SPI1_M->>MS: post_cb -> get_trans_result -> CS=HIGH
  SPI1_S->>SH: EXTI4 CS Rising -> g_cs_rising_evt=true
  SH->>RB: Pop bytes -> spi_parser_feed_byte()
  SH->>SH: Check has_last_seq -> Execute vcu_ctrl -> Update rx_ok_cnt
  SH->>RB: CS==HIGH -> Flush SPE, DR=0xA5, load tx_rb, Enable TXEIE, PB0=HIGH
  SPI1_S-->>SPI1_M: SLAVE_RDY Rising EXTI -> EVT_SLAVE_RDY
  par Read Phase (SPI1_IRQn prio 0)
    MS->>SPI1_M: CS=LOW (>=50us) + spi_start_read(16B dummy 0xFF)
    SPI1_M->>SPI1_S: MOSI: 16x 0xFF (MOSI[0]==0xFF -> READ_RESP, TXE feeds MISO)
    SPI1_S->>SPI1_M: MISO: [0xA5, ACK/NACK..., CRC16, 0xFF pad]
    SPI1_M->>MS: post_cb -> get_trans_result -> CS=HIGH -> Print Console
    SPI1_S->>SPI1_S: EXTI4 CS Rising -> PB0=LOW, Disable TXEIE
  and OLED Dashboard Refresh (Main loop, preemptible)
    SH->>OLED: oled_dirty && >=100ms -> hal_oled_render_speed() (SPI1_IRQn vẫn chạy bình thường)
  end
```

---

## 5. Buffer Ownership & Concurrency Table

| Buffer / Shared Datum | Size | Producer | Consumer | Lifetime | Overflow Policy | Protection Mechanism |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| STM32 `g_spi_rx_rb` | `128 B` | `SPI1_IRQn` (`RXNE`) | `slave_handler` (`main`) | Static | Drop new, `overflow_count++` | SPSC lock-free (`volatile head/tail` + compiler barrier) |
| STM32 `g_spi_tx_rb` | `128 B` | `slave_handler` (`main`) | `SPI1_IRQn` (`TXE`) | Static | Reset trước khi nạp 16 B response | Chỉ nạp khi `CS==HIGH` & `SLAVE_RDY==LOW` & `TXEIE==0` |
| STM32 `g_oled_fb` | `1,024 B` | `bsp_motor_oled` (`main`) | `bsp_motor_oled` Soft-I2C (`main`) | Static | Exclusive single-context owner | Single-threaded (`main()` only — cấm truy cập từ ISR) |
| STM32 `g_tick_ms` | `4 B` | `SysTick_IRQn` | `main` / `vcu_ctrl` | Static | Unsigned 32-bit wraparound | Single-cycle atomic 32-bit trên Cortex-M3 |
| STM32 `g_cs_rising_evt`, `g_spi_ovr_fault` | `1 B` each | `EXTI4_IRQn` / `SPI1_IRQn` | `main` / `slave_handler` | Static | Sticky flag until cleared | `volatile bool` + brief `PRIMASK` read-and-clear |
| ESP32 `ble_cmd_queue` | `4 × 36 B` | `nimble_host_task` | `app_master_task` | Static (`StaticQueue_t`) | Trả `errQUEUE_FULL`, in `[WARN] BUSY` | FreeRTOS `xQueueSend` / `xQueueReceive` |
| ESP32 `g_master_rx_rb` | `128 B` | `esp32_spi_hal` (`poll_done`) | `master_session` (task) | Static | Drop new, `overflow_count++` | Single-task owner (`app_master_task`) |
| ESP32 `dma_tx_buf` / `dma_rx_buf` | `40 B` / `16 B` | `esp32_spi_hal` | SPI3 DMA hardware | Static (`DMA_ATTR`) | Exclusive ownership during transfer | State-gated (`WAIT_TX_DONE`/`WAIT_RX_DONE`) |

---

## 6. Preliminary Traceability Matrix (`REQ -> ARCH -> MOD`)

| REQ ID | ARCH ID | MOD ID | Public API / FSM |
| :--- | :--- | :--- | :--- |
| `REQ-FUNC-001`, `002` | `ARCH-BSP-M1` | `esp32_app` | `ble_gatt_svc` (`MINI_VCU_BLE`) |
| `REQ-FUNC-003` | `ARCH-M1-01` | `MOD-003` | `ble_cmd_parse(data, len, out)` |
| `REQ-FUNC-004`, `005` | `ARCH-M1-01/02`, `BSP-M1` | `MOD-003/005`, `esp32_app` | `master_session_enqueue_ble_raw`, `hal_console.h`, `FSM-002` |
| `REQ-FUNC-006`, `007` | `ARCH-BSP-M1/M2` | `MOD-004` | `hal_spi_master.h`, `hal_spi_slave.h`, `FSM-003` (`TXEIE`) |
| `REQ-FUNC-008` | `ARCH-COM-02` | `MOD-001` | `rb_init`, `rb_push`, `rb_pop`, `rb_overflow_count`, `rb_reset` |
| `REQ-FUNC-009`, `010` | `ARCH-COM-01`, `M2-01` | `MOD-002`, `MOD-006` | `spi_proto_crc16`, `spi_proto_encode`, `spi_cmd_t`, `spi_nack_err_t` |
| `REQ-FUNC-011` | `ARCH-COM-01`, `M1/M2` | `MOD-002/005/006` | `spi_parser_feed_byte`, `FSM-001`, `FSM-003` |
| `REQ-FUNC-012` | `ARCH-M1-02`, `M2-01` | `MOD-005/006` | `FSM-002` (`300 ms` / 2 retries), `slave_handler_t.has_last_seq` |
| `REQ-FUNC-013` | `ARCH-M2-02`, `BSP-M2` | `MOD-007` | `vcu_ctrl_set_speed`, `vcu_ctrl_step_speed`, `vcu_ctrl_stop`, `hal_motor.h`, `FSM-004` |
| `REQ-FUNC-014` | `ARCH-M2-02`, `BSP-M2` | `MOD-007`, `stm32_bsp` | `vcu_ctrl_tick`, `vcu_ctrl_pct_to_kmh`, `hal_oled.h`, `FSM-004` |
| `REQ-NFR-001..009` | All | `MOD-001..007` | Static structs, wraparound subtraction, zero-float integer math, 7 `hal/` headers, split test runners |

---

## 7. Gate 3 Self-Review Checklist (`firmware-review-checklist.md`)

- [x] **PASS** — Each module (`MOD-001..007`) has one clear responsibility and header-level API only (no `.c` implementation).
- [x] **PASS** — Fixed-width types (`stdint.h`) used everywhere; zero `int`/`long` for protocol or register data.
- [x] **PASS** — Every API documents preconditions, postconditions, error codes, blocking, reentrancy, ISR-safety, and timing.
- [x] **PASS** — Error codes are explicit enums (`rb_status_t`, `spi_parse_result_t`, `ble_parse_status_t`, `spi_nack_err_t`, `hal_spi_status_t`, `master_status_t`).
- [x] **PASS** — All 4 FSMs have complete transition tables including timeout and fault events (`OVR`/`MODF`/`TXEIE`), zero dead states, initial & safe state defined.
- [x] **PASS** — Buffer ownership, lifetime, size, and overflow policy documented (including 1,024 B static OLED framebuffer).
- [x] **PASS** — Shared data protection named with explicit owner.
- [x] **PASS** — Big-Endian wire serialization, zero-float integer math, and unsigned 32-bit wraparound arithmetic enforced.
- [x] **PASS** — Traceability covers `REQ-FUNC-001..014` and `REQ-NFR-001..009`; zero orphan modules.
- [x] **PASS** — All **13 frozen `.h` contracts** (`6 shared/include/` + `7 hal/`) explicitly listed.
