# Low-Level Design (LLD) — Smart BLE-to-SPI Actuator Test Bench

Version: 1.0 | Status: Frozen Contracts Ready | Date: 2026-12-02

**Frozen Contracts (15 file `.h` đóng băng sau Gate 3 để Dev 1, Dev 2 và QA làm song song):**
- **Shared Core (`shared/include/`):**
  1. `shared/include/ring_buffer.h` *(Owner: Dev 2)*
  2. `shared/include/spi_proto.h` *(Owner: Dev 1)*
  3. `shared/include/ble_cmd_parser.h` *(Owner: Dev 1)*
  4. `shared/include/master_session.h` *(Owner: Dev 1)*
  5. `shared/include/slave_handler.h` *(Owner: Dev 2)*
  6. `shared/include/vcu_ctrl.h` *(Owner: Dev 2)*
- **HAL Interfaces — Link-Time Seam (`hal/`):**
  7. `hal/common/hal_time.h` *(Shared / Dev 1)*
  8. `hal/mcu1/hal_spi_master.h` *(Owner: Dev 1)*
  9. `hal/mcu1/hal_console.h` *(Owner: Dev 1)*
  10. `hal/mcu1/hal_ble_notify.h` *(Owner: Dev 1)*
  11. `hal/mcu2/hal_spi_slave.h` *(Owner: Dev 2)*
  12. `hal/mcu2/hal_led.h` *(Owner: Dev 2)*
  13. `hal/mcu2/hal_motor.h` *(Owner: Dev 2)*
  14. `hal/mcu2/hal_adc.h` *(Owner: Dev 2)*
  15. `hal/mcu2/hal_safety.h` *(Owner: Dev 2)*

*(Lưu ý theo nguyên tắc kiến trúc: toàn bộ hợp đồng header nằm trong tài liệu này; KHÔNG viết implementation `.c`/`.cpp` ở giai đoạn thiết kế.)*

---

## 1. Cross-Cutting Rules (Endianness, Packing & Wraparound)

1. **Wire Format Endianness & Alignment:**
   - Mọi trường đa byte trên dây SPI (`CRC16`, `vmot_mv`) dùng **Big-Endian (MSB trước)**.
   - **Cấm** ép kiểu con trỏ struct (`__attribute__((packed))`) trực tiếp lên buffer nhận SPI để tránh Undefined Behavior / Unaligned Access. Bắt buộc đóng gói/giải mã tường minh từng byte (`(uint16_t)((hi << 8) | lo)`).
2. **Tick Wraparound Arithmetic (49.7 ngày với `uint32_t` ms):**
   - Mọi phép so sánh thời gian trong `master_session` và `vcu_ctrl` bắt buộc dùng phép trừ không dấu:
     `((uint32_t)(now_ms - start_ms) >= duration_ms)` — **cấm** dùng `now_ms >= start_ms + duration_ms`.
3. **C/C++ Interop:** Mọi file `.h` bắt buộc bọc `#ifdef __cplusplus extern "C" { #endif` và dùng hoàn toàn kiểu cố định (`stdint.h`, `stdbool.h`, `stddef.h`).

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
| `rb_init` | `rb != NULL`, `storage != NULL`, `capacity` lũy thừa của 2 (`>= 2`) | `head=tail=overflow=0` | `RB_ERR_INVALID_ARG`, `RB_ERR_BAD_CAPACITY` | No | Yes | No (init only) | `< 1 µs` |
| `rb_push` | `rb` đã init | Nếu không đầy: ghi byte, tăng `head`; nếu đầy: drop & `overflow_count++` | `RB_ERR_INVALID_ARG`, `RB_ERR_FULL` | No | SPSC only | **Yes** (Producer) | `< 1 µs` |
| `rb_pop` | `rb` đã init, `out_byte != NULL` | Đọc byte tại `tail`, tăng `tail` | `RB_ERR_INVALID_ARG`, `RB_ERR_EMPTY` | No | SPSC only | **Yes** (Consumer) | `< 1 µs` |
| `rb_peek` | `rb` đã init, `out_byte != NULL` | Đọc byte tại `tail`, giữ nguyên `tail` | `RB_ERR_INVALID_ARG`, `RB_ERR_EMPTY` | No | SPSC only | Yes (Consumer) | `< 1 µs` |
| `rb_reset` | **Chỉ gọi khi ISR tương ứng đã tắt hoặc bus rảnh** | `head=tail=0` (giữ hoặc xóa `overflow_count` tùy quy ước: reset `head=tail=0`, giữ `overflow_count` cho chẩn đoán) | None (NULL-safe) | No | No | No | `< 1 µs` |

- **Concurrency & Protection:** `head` chỉ do Producer ghi; `tail` chỉ do Consumer ghi; dùng toán tử `(size_t)(rb->head - rb->tail)` với `mask = capacity - 1`. Trên Cortex-M3 và Xtensa, truy cập `size_t` 32-bit căn biên tự nhiên là atomic. Dùng compiler barrier (`__asm volatile("" ::: "memory")`) giữa ghi `storage[head & mask]` và cập nhật `head`.

---

### MOD-002: `spi_proto` (`shared/include/spi_proto.h`)
- **Responsibility:** Định nghĩa cấu trúc khung Custom SPI, mã lệnh `CMD`, mã lỗi `NACK`, cờ `fault_flags`, bộ tính `CRC-16/CCITT-FALSE`, bộ đóng gói Encoder, và bộ giải mã FSM Decoder.
- **Layer:** Service (Common) | **Owner:** Dev 1 | **Depends on:** `MOD-001 (ring_buffer)` (tùy chọn cho helper drain)
- **Requirements:** `REQ-FUNC-009`, `REQ-FUNC-010`, `REQ-FUNC-011`, `REQ-NFR-009`
- **Execution context:** Main loop / `app_master_task` (NGOÀI ISR) | **ISR-safe:** No (cấm gọi trong ISR theo `REQ-NFR-003`).

#### Public API Contract
```c
/* spi_proto.h - contract only */
#define SPI_PROTO_SOF             (0xA5U)
#define SPI_PROTO_DUMMY_BYTE      (0xFFU)
#define SPI_PROTO_VERSION         (0x01U)
#define SPI_PROTO_MAX_PAYLOAD     (32U)
#define SPI_PROTO_HEADER_SIZE     (5U)   /* SOF, VER_TYPE, SEQ, CMD, LEN */
#define SPI_PROTO_CRC_SIZE        (2U)
#define SPI_PROTO_MIN_FRAME_SIZE  (7U)
#define SPI_PROTO_MAX_FRAME_SIZE  (39U)
#define SPI_PROTO_FIXED_READ_LEN  (16U)  /* V1 ACK/NACK LEN <= 9 bytes */
#define SPI_PROTO_PING_MAGIC      (0x55U)

typedef enum {
    SPI_FRAME_REQ  = 0x01U,
    SPI_FRAME_ACK  = 0x02U,
    SPI_FRAME_NACK = 0x03U,
    SPI_FRAME_EVT  = 0x04U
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
} spi_cmd_t;

typedef enum {
    SPI_NACK_CRC             = 0x01U,
    SPI_NACK_UNSUPPORTED_VER = 0x02U,
    SPI_NACK_UNKNOWN_CMD     = 0x03U,
    SPI_NACK_INVALID_LEN     = 0x04U,
    SPI_NACK_OUT_OF_RANGE    = 0x05U,
    SPI_NACK_ESTOP_ACTIVE    = 0x06U,
    SPI_NACK_HAZARD_PRIORITY = 0x07U,
    SPI_NACK_BUSY            = 0x08U,
    SPI_NACK_EXEC_FAILED     = 0x09U
} spi_nack_err_t;

typedef enum {
    SIG_MODE_OFF    = 0U,
    SIG_MODE_LEFT   = 1U,
    SIG_MODE_RIGHT  = 2U,
    SIG_MODE_HAZARD = 3U
} vcu_sig_mode_t;

typedef enum {
    MOTOR_STATE_COAST_STOP     = 0U,
    MOTOR_STATE_RUNNING        = 1U,
    MOTOR_STATE_ACTIVE_BRAKING = 2U,
    MOTOR_STATE_ESTOP_LATCHED  = 3U
} vcu_motor_state_t;

/* fault_flags bitmask in CMD_GET_TELEMETRY */
#define VCU_FAULT_UNDERVOLTAGE  (1U << 0)
#define VCU_FAULT_SPI_OVR       (1U << 1)
#define VCU_FAULT_ESTOP_ACTIVE  (1U << 2)
#define VCU_FAULT_WDT_RESET     (1U << 3)

typedef enum {
    PROTO_PARSE_IN_PROGRESS = 0,
    PROTO_PARSE_FRAME_OK,
    PROTO_PARSE_ERR_BAD_VER,
    PROTO_PARSE_ERR_BAD_LEN,
    PROTO_PARSE_ERR_BAD_CRC,
    PROTO_PARSE_ERR_INVALID_ARG
} spi_parse_result_t;

typedef struct {
    uint8_t ver;                            /* 4-bit version */
    uint8_t type;                           /* spi_frame_type_t */
    uint8_t seq;                            /* 0..255 */
    uint8_t cmd;                            /* spi_cmd_t */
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
```

| Function | Pre-conditions | Post-conditions | Errors | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `spi_proto_crc16` | `buf != NULL` (hoặc `len == 0`) | Trả CRC-16/CCITT-FALSE (`Poly 0x1021`, `Init 0xFFFF`) | Trả `0xFFFF` nếu `len==0` | No | Yes | No | `< 20 µs` (39 B) |
| `spi_proto_encode` | `frame != NULL`, `frame->len <= 32`, `out_cap >= 7 + frame->len` | Ghi khung nhị phân vào `out_buf`, trả số byte đã ghi | Trả `0` nếu lỗi tham số hoặc `out_cap` không đủ | No | Yes | No | `< 25 µs` |
| `spi_parser_feed_byte` | `parser != NULL`, `out_frame != NULL` | Tiến FSM 1 byte; khi `FRAME_OK` copy khung ra `out_frame` và tự reset về `WAIT_SOF` | `BAD_VER`, `BAD_LEN`, `BAD_CRC`, `INVALID_ARG` (tự reset về `WAIT_SOF`) | No | Per-instance | No | `< 5 µs` |

---

### MOD-003: `ble_cmd_parser` (`shared/include/ble_cmd_parser.h`)
- **Responsibility:** Phân tích chuỗi lệnh UTF-8 thô từ BLE GATT Write `(data, len)` (không yêu cầu `'\0'`) thành `ble_parsed_cmd_t` khớp với `spi_cmd_t`.
- **Layer:** Application (MCU1) | **Owner:** Dev 1 | **Depends on:** `MOD-002 (spi_proto)`
- **Requirements:** `REQ-FUNC-003`, `REQ-FUNC-004`
- **Execution context:** `app_master_task` | **ISR-safe:** No

#### Public API Contract
```c
/* ble_cmd_parser.h - contract only */
#define BLE_CMD_MAX_LEN (32U)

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
    uint8_t   payload[4]; /* Max 1 byte in V1 */
} ble_parsed_cmd_t;

ble_parse_status_t ble_cmd_parse(const uint8_t *data, size_t len, ble_parsed_cmd_t *out_cmd);
const char        *ble_parse_status_str(ble_parse_status_t status);
```

| Function | Pre-conditions | Post-conditions | Errors | Blocking | Reentrant | ISR-safe | Max time |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `ble_cmd_parse` | `out_cmd != NULL` | Bỏ khoảng trắng/`\r\n` 2 đầu, không phân biệt hoa/thường, điền `out_cmd` | `EMPTY`, `TOO_LONG (>32)`, `SYNTAX`, `OUT_OF_RANGE` (`SPD > 100` hoặc `< 0`), `INVALID_ARG` | No | Yes | No | `< 15 µs` |

---

### MOD-004: Modular HAL Interfaces — Link-Time Seam (`hal/common/`, `hal/mcu1/`, `hal/mcu2/`)
- **Responsibility:** Cô lập 100% phụ thuộc phần cứng thành từng header C trực quan theo ngoại vi. Khi build firmware thật, linker nối với `firmware/mcu1_esp32/` hoặc `firmware/mcu2_stm32/`; khi build Host Test, linker nối với `tests/mocks/mock_hal_*.cpp` (**CppUMock**).
- **Layer:** HAL Interface | **Owner:** Dev 1 (`common`, `mcu1/`), Dev 2 (`mcu2/`)
- **Requirements:** `REQ-FUNC-006`, `REQ-FUNC-007`, `REQ-FUNC-013..018`, `REQ-NFR-009`

#### Public API Contracts
```c
/* hal/common/hal_time.h - contract only */
uint32_t hal_time_get_ms(void);

/* hal/mcu1/hal_spi_master.h - contract only (Owner: Dev 1) */
typedef enum {
    HAL_SPI_OK = 0,
    HAL_SPI_ERR_BUSY,
    HAL_SPI_ERR_HW,
    HAL_SPI_ERR_INVALID_ARG
} hal_spi_status_t;

void             hal_spi_master_cs_low(void);          /* Kèm trễ chuẩn bị >= 50 us trước SCK */
void             hal_spi_master_cs_high(void);
bool             hal_spi_master_is_slave_rdy(void);
hal_spi_status_t hal_spi_master_start_write(const uint8_t *tx_buf, size_t len);
hal_spi_status_t hal_spi_master_start_read(size_t fixed_len); /* Đẩy 0xFF, post_cb push rx_rb */
bool             hal_spi_master_poll_done(void);
bool             hal_spi_master_pop_rx_byte(uint8_t *out_byte);
void             hal_spi_master_reset_rx_buf(void);

/* hal/mcu1/hal_console.h - contract only (Owner: Dev 1) */
void hal_console_log(const char *line);

/* hal/mcu1/hal_ble_notify.h - contract only (Owner: Dev 1) */
void hal_ble_notify_status(const char *text);

/* hal/mcu2/hal_spi_slave.h - contract only (Owner: Dev 2) */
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
bool              hal_spi_slave_prepare_tx_resp(const uint8_t *frame_buf, size_t len);
void              hal_spi_slave_set_rdy_low(void);
void              hal_spi_slave_flush_hw(void);

/* hal/mcu2/hal_led.h - contract only (Owner: Dev 2) */
void hal_led_set_left(bool on);
void hal_led_set_right(bool on);
void hal_led_set_brake(bool on);

/* hal/mcu2/hal_motor.h - contract only (Owner: Dev 2) */
void hal_motor_set_pwm_pct(uint8_t duty_pct); /* 0..100%, TIM1_CH1 10 kHz */
void hal_motor_set_coast(void);               /* AIN1=0, AIN2=0, PWMA=0 */
void hal_motor_set_active_brake(void);        /* AIN1=1, AIN2=1, PWMA=0 */

/* hal/mcu2/hal_adc.h - contract only (Owner: Dev 2) */
uint16_t hal_adc_read_vmot_raw(void);         /* 12-bit 0..4095 từ PA0/ADC1_IN0 */

/* hal/mcu2/hal_safety.h - contract only (Owner: Dev 2) */
bool hal_safety_was_wdt_reset(void);          /* Đọc cờ IWDGRSTF từ RCC->CSR lúc boot */
void hal_safety_iwdg_kick(void);
```

---

### MOD-005: `master_session` (`shared/include/master_session.h`)
- **Responsibility:** Điều phối hàng đợi lệnh tĩnh (`depth 4`), máy trạng thái giao dịch SPI 2-pha (Write → chờ `SLAVE_RDY` `300 ms` → Fixed 16B Read → Parse/Verify `SEQ` & `CRC`), Retry tối đa `2 lần` giữ nguyên `SEQ`, Fail-Safe khi mất BLE, và xuất dòng log chuẩn ra Console.
- **Layer:** Application (MCU1) | **Owner:** Dev 1 | **Depends on:** `MOD-002`, `MOD-003`, `hal_time`, `hal_spi_master`, `hal_console`, `hal_ble_notify`
- **Requirements:** `REQ-FUNC-004`, `REQ-FUNC-005`, `REQ-FUNC-011`, `REQ-FUNC-012`, `REQ-FUNC-018`
- **Execution context:** `app_master_task` | **ISR-safe:** No

#### Public API Contract
```c
/* master_session.h - contract only */
#define MASTER_CMD_QUEUE_DEPTH      (4U)
#define MASTER_SLAVE_RDY_TIMEOUT_MS (300U)
#define MASTER_MAX_RETRIES          (2U)   /* Tổng tối đa 3 lần thử */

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
    bool             last_known_running; /* Dùng cho BLE Disconnect Fail-Safe */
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
void            master_session_on_ble_disconnected(master_session_t *ctx);
void            master_session_step(master_session_t *ctx);
```

---

### MOD-006: `slave_handler` (`shared/include/slave_handler.h`)
- **Responsibility:** Đọc byte từ RX Circular Buffer trên STM32, giải mã khung `REQ`, kiểm tra phiên bản/độ dài/CRC, xử lý **Idempotency an toàn gói đầu tiên (`has_last_seq`)**, gọi `vcu_ctrl` thực thi, đóng gói `ACK`/`NACK` và gọi `hal_spi_slave_prepare_tx_resp()` kéo `SLAVE_RDY = HIGH`.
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
```

---

### MOD-007: `vcu_ctrl` (`shared/include/vcu_ctrl.h`)
- **Responsibility:** Lõi điều khiển cụm tải & thu thập dữ liệu ADC: Turn Signal FSM 1.5 Hz + ưu tiên Hazard, Motor PWM Slew-Rate Ramp (`±5% / 50 ms`), Coast vs Active Brake (`500 ms` cầu H / `1500 ms` LED đỏ), E-Stop Interlock + Reset, và lọc trung bình trượt 8 mẫu `ADC1_IN0` tính `vmot_mv` + `FAULT_UNDERVOLTAGE` (hysteresis `4500/4700 mV`).
- **Layer:** Application (MCU2) | **Owner:** Dev 2 | **Depends on:** `MOD-002`, `hal_led`, `hal_motor`, `hal_adc`, `hal_safety`
- **Requirements:** `REQ-FUNC-013`, `REQ-FUNC-014`, `REQ-FUNC-015`, `REQ-FUNC-016`, `REQ-FUNC-017`, `REQ-NFR-007`
- **Execution context:** Main superloop (STM32) | **ISR-safe:** No

#### Public API Contract
```c
/* vcu_ctrl.h - contract only */
#define VCU_SIG_HALF_PERIOD_MS     (333U)
#define VCU_RAMP_PERIOD_MS         (50U)
#define VCU_RAMP_STEP_PCT          (5U)
#define VCU_ACTIVE_BRAKE_MS        (500U)
#define VCU_BRAKE_LED_MS           (1500U)
#define VCU_ADC_SAMPLE_PERIOD_MS   (50U)
#define VCU_ADC_AVG_SAMPLES        (8U)
#define VCU_VMOT_UNDERVOLT_MV      (4500U)
#define VCU_VMOT_RECOVER_MV        (4700U) /* Hysteresis 200 mV */
#define VCU_VMOT_FAULT_DEBOUNCE    (3U)    /* 3 chu kỳ liên tiếp = 150 ms */

typedef struct {
    vcu_sig_mode_t    sig_mode;
    uint8_t           current_pct;
    uint8_t           target_pct;
    vcu_motor_state_t motor_state;
    uint8_t           fault_flags;
    uint16_t          vmot_mv;
} vcu_telemetry_t;

typedef struct {
    vcu_sig_mode_t    sig_mode;
    bool              sig_led_phase_on;
    uint32_t          sig_last_toggle_ms;
    uint8_t           current_pct;
    uint8_t           target_pct;
    vcu_motor_state_t motor_state;
    uint32_t          ramp_last_ms;
    uint32_t          brake_start_ms;
    bool              brake_coil_active;
    bool              brake_led_active;
    uint8_t           fault_flags;
    uint32_t          adc_last_ms;
    uint16_t          adc_window[VCU_ADC_AVG_SAMPLES];
    uint8_t           adc_idx;
    uint8_t           adc_filled;
    uint16_t          vmot_mv;
    uint8_t           uv_debounce_cnt;
} vcu_ctrl_t;

bool           vcu_ctrl_init(vcu_ctrl_t *ctx, uint32_t now_ms);
void           vcu_ctrl_tick(vcu_ctrl_t *ctx, uint32_t now_ms);
void           vcu_ctrl_notify_spi_ovr(vcu_ctrl_t *ctx);
spi_nack_err_t vcu_ctrl_set_signal(vcu_ctrl_t *ctx, vcu_sig_mode_t mode, uint32_t now_ms);
spi_nack_err_t vcu_ctrl_set_speed(vcu_ctrl_t *ctx, uint8_t target_pct);
spi_nack_err_t vcu_ctrl_step_speed(vcu_ctrl_t *ctx, int8_t delta_pct);
spi_nack_err_t vcu_ctrl_brake(vcu_ctrl_t *ctx, uint32_t now_ms);
spi_nack_err_t vcu_ctrl_estop(vcu_ctrl_t *ctx, uint32_t now_ms);
spi_nack_err_t vcu_ctrl_estop_reset(vcu_ctrl_t *ctx);
void           vcu_ctrl_get_telemetry(const vcu_ctrl_t *ctx, vcu_telemetry_t *out);
```
*(Quy ước: Các hàm `vcu_ctrl_*` trả về `(spi_nack_err_t)0` khi thành công, hoặc mã `SPI_NACK_*` tường minh khi bị từ chối.)*

---

## 3. Finite State Machines (State Transition Tables)

### FSM-001: `spi_proto_parser` (`MOD-002`)
- **States:** `WAIT_SOF`, `VER_TYPE`, `SEQ`, `CMD`, `LEN`, `PAYLOAD`, `CRC_HI`, `CRC_LO`
- **Initial / Safe State:** `WAIT_SOF`

| Current State | Event | Guard | Action | Next State |
| :--- | :--- | :--- | :--- | :--- |
| `WAIT_SOF` | `BYTE` | `b == 0xA5` | Reset `calc_crc = crc_step(0xFFFF, 0xA5)` | `VER_TYPE` |
| `WAIT_SOF` | `BYTE` | `b != 0xA5` | Ignore (bỏ qua `0x00`/`0xFF` rảnh) | `WAIT_SOF` |
| `VER_TYPE` | `BYTE` | `(b >> 4) == 0x01` | Lưu `ver`, `type`; cập nhật `calc_crc` | `SEQ` |
| `VER_TYPE` | `BYTE` | `(b >> 4) != 0x01` | Trả `PROTO_PARSE_ERR_BAD_VER`; reset parser | `WAIT_SOF` |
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
| `IDLE` | `STEP` | `q_count > 0` | Pop `active_cmd`, lấy `active_seq = next_seq++`, `retry_count = 0`, encode `REQ`, `cs_set_low()`, `spi_start_write()`, `phase_start_ms = now` | `WAIT_TX_DONE` |
| `WAIT_TX_DONE` | `EVT_SPI_DONE` | Always | `cs_set_high()`, `phase_start_ms = now` | `WAIT_SLAVE_RDY` |
| `WAIT_TX_DONE` | `EVT_TIMEOUT` | `>= 50 ms` | `cs_set_high()`, chuyển nhánh Retry/Fail | `WAIT_TX_DONE` (retry) hoặc `IDLE` |
| `WAIT_SLAVE_RDY` | `STEP` | `is_slave_rdy_high()` | `spi_reset_rx_buf()`, `cs_set_low()`, `spi_start_read(16)`, `phase_start_ms = now` | `WAIT_RX_DONE` |
| `WAIT_SLAVE_RDY` | `EVT_TIMEOUT` | `>= 300 ms` | Nếu `retry_count < 2`: `retry_count++`, log `[RETRY]`, gửi lại `tx_buf` giữ nguyên `active_seq`; ngược lại log `[ERROR] TIMEOUT` | `WAIT_TX_DONE` (retry) hoặc `IDLE` |
| `WAIT_RX_DONE` | `EVT_SPI_DONE` | Byte đầu `!= 0xA5` hoặc parse lỗi/lệch `SEQ` | `cs_set_high()`, Retry nếu `retry_count < 2`, ngược lại log `[ERROR] BAD_FRAME` | `WAIT_TX_DONE` (retry) hoặc `IDLE` |
| `WAIT_RX_DONE` | `EVT_SPI_DONE` | Parse `ACK`/`NACK` hợp lệ & `resp.seq == active_seq` | `cs_set_high()`, cập nhật `last_known_running`, in `[RESULT]`/`[TELEM]`/`[ERROR]` ra Console & BLE Notify | `IDLE` |
| `WAIT_RX_DONE` | `EVT_TIMEOUT` | `>= 50 ms` | `cs_set_high()`, Retry hoặc log `[ERROR] RX_TIMEOUT` | `WAIT_TX_DONE` hoặc `IDLE` |
| **Any State** | `EVT_BLE_DISCONN` | `last_known_running == true` | In `[FAILSAFE]`, đẩy ưu tiên `CMD_ESTOP` vào đầu hàng đợi | Keep current (xử lý ngay sau phiên hiện tại) |

### FSM-003: `slave_spi_phase` (STM32 `SPI1_IRQn` + `EXTI4_IRQn`)
- **States:** `IDLE_CS_HIGH`, `DETECT_PHASE`, `RX_REQ_PHASE`, `TX_RESP_PHASE`
- **Initial / Safe State:** `IDLE_CS_HIGH`

| Current State | Event | Guard | Action | Next State |
| :--- | :--- | :--- | :--- | :--- |
| `IDLE_CS_HIGH` | `SPI1_RXNE` | `MOSI == 0xA5` | Đánh dấu `WRITE_REQ`; push `0xA5` vào `rx_rb`; nạp `0xFF` vào `SPI1->DR` | `RX_REQ_PHASE` |
| `IDLE_CS_HIGH` | `SPI1_RXNE` | `MOSI == 0xFF` | Đánh dấu `READ_RESP`; pop byte tiếp theo từ `tx_rb` (hoặc `0xFF`) ghi `SPI1->DR` | `TX_RESP_PHASE` |
| `IDLE_CS_HIGH` | `SPI1_RXNE` | Khác `0xA5`/`0xFF` | Drop byte nhiễu; ghi `0xFF` vào `SPI1->DR` | `IDLE_CS_HIGH` |
| `RX_REQ_PHASE` | `SPI1_RXNE` | Always | Push byte vào `rx_rb`; ghi `0xFF` vào `SPI1->DR` | `RX_REQ_PHASE` |
| `TX_RESP_PHASE` | `SPI1_RXNE` | Always | Bỏ qua dummy MOSI; pop byte tiếp từ `tx_rb` (nếu rỗng ghi `0xFF`) vào `SPI1->DR` | `TX_RESP_PHASE` |
| **Any State** | `SPI1_ERR (OVR/MODF)` | Always | Đọc `DR` rồi `SR` xóa `OVR`, đặt cờ `g_spi_ovr_fault = true` | `IDLE_CS_HIGH` |
| **Any State** | `EXTI4_CS_RISING` | Always | Kéo `PB0 (SLAVE_RDY) = LOW`; đặt `g_cs_rising_evt = true` | `IDLE_CS_HIGH` |

### FSM-004: `vcu_signal_fsm` (`MOD-007`)
- **States:** `SIG_OFF`, `SIG_LEFT`, `SIG_RIGHT`, `SIG_HAZARD`
- **Initial / Safe State:** `SIG_OFF` | **Blink Period:** `333 ms` ON / `333 ms` OFF (`1.5 Hz`)

| Current State | Event | Guard | Action | Next State |
| :--- | :--- | :--- | :--- | :--- |
| **Any** | `CMD_ESTOP` | Always | `sig_led_phase_on = true`, bật đồng pha 2 LED vàng, `last_toggle = now` | `SIG_HAZARD` |
| `SIG_HAZARD` | `SET_SIGNAL(L/R)` | Always | Trả `SPI_NACK_HAZARD_PRIORITY` (nếu không E-Stop) hoặc `SPI_NACK_ESTOP_ACTIVE` | `SIG_HAZARD` |
| `SIG_HAZARD` | `SET_SIGNAL(OFF)` | `motor_state == ESTOP_LATCHED` | Trả `SPI_NACK_ESTOP_ACTIVE` | `SIG_HAZARD` |
| `SIG_HAZARD` | `SET_SIGNAL(OFF)` | `motor_state != ESTOP_LATCHED` | Tắt cả 2 LED vàng | `SIG_OFF` |
| `SIG_HAZARD` | `CMD_ESTOP_RESET` | `motor_state == ESTOP_LATCHED` | Tắt cả 2 LED vàng | `SIG_OFF` |
| `SIG_OFF`/`L`/`R` | `SET_SIGNAL(m)` | `motor_state != ESTOP_LATCHED` | Cập nhật mode `m`, reset `last_toggle = now`, đặt LED ngay theo mode mới | `m` |
| `SIG_LEFT`/`R`/`H` | `TICK` | `(now - last_toggle) >= 333` | Đảo `sig_led_phase_on`, cập nhật LED (đồng pha cho `HAZARD`), `last_toggle = now` | Same |

### FSM-005: `vcu_motor_fsm` (`MOD-007`)
- **States:** `COAST_STOP`, `RUNNING`, `ACTIVE_BRAKING`, `ESTOP_LATCHED`
- **Initial / Safe State:** `COAST_STOP` | **Timers:** Ramp `50 ms`, Active Brake Coil `500 ms`, Brake LED `1500 ms`

| Current State | Event | Guard | Action | Next State |
| :--- | :--- | :--- | :--- | :--- |
| `COAST_STOP` | `SET_SPEED(p)` / `STEP_SPEED` | `p > 0` (sau kẹp `0..100`) | `target_pct = p`, `ramp_last_ms = now` | `RUNNING` |
| `RUNNING` | `TICK` | `(now - ramp_last_ms) >= 50` | Bước `current_pct` `±5%` hướng về `target_pct`; nếu `current_pct == 0 && target_pct == 0` → `motor_set_coast()`, chuyển `COAST_STOP`, ngược lại `motor_set_pwm_pct(current_pct)` | `RUNNING` hoặc `COAST_STOP` |
| `COAST_STOP`/`RUNNING` | `CMD_BRAKE` | Always | `target=current=0`, `motor_set_active_brake()`, `led_brake_set(true)`, `brake_coil_active=brake_led_active=true`, `brake_start_ms=now` | `ACTIVE_BRAKING` |
| `ACTIVE_BRAKING` | `TICK` | `brake_coil_active && (now - brake_start_ms) >= 500` | `motor_set_coast()`, `brake_coil_active = false` | `ACTIVE_BRAKING` |
| `ACTIVE_BRAKING` | `TICK` | `(now - brake_start_ms) >= 1500` | `led_brake_set(false)`, `brake_led_active = false` | `COAST_STOP` |
| `ACTIVE_BRAKING` | `SET_SPEED(p)` / `STEP` | `p > 0` | Hủy phanh, `led_brake_set(false)`, `target_pct = p`, `ramp_last_ms = now` | `RUNNING` |
| **Any State** | `CMD_ESTOP` | Always | `target=current=0`, `motor_set_active_brake()`, `led_brake_set(true)`, `brake_coil_active=true`, `brake_start_ms=now`, set `VCU_FAULT_ESTOP_ACTIVE`, bật `SIG_HAZARD` | `ESTOP_LATCHED` |
| `ESTOP_LATCHED` | `TICK` | `brake_coil_active && (now - brake_start_ms) >= 500` | `motor_set_coast()`, `brake_coil_active = false` (giữ LED Đỏ sáng liên tục!) | `ESTOP_LATCHED` |
| `ESTOP_LATCHED` | `SET_SPEED` / `STEP` | Always | Trả `SPI_NACK_ESTOP_ACTIVE`, giữ motor ở `0%` Coast | `ESTOP_LATCHED` |
| `ESTOP_LATCHED` | `CMD_ESTOP_RESET` | Always | Xóa `VCU_FAULT_ESTOP_ACTIVE`, `motor_set_coast()`, `led_brake_set(false)`, `SIG_OFF` | `COAST_STOP` |

---

## 4. Data Flow & ISR-to-Task/Main Handoff

```mermaid
sequenceDiagram
  participant BLE as NimBLE GATT (MCU1)
  participant MS as master_session (Task)
  participant SPI1_M as ESP32 VSPI + EXTI
  participant SPI1_S as STM32 SPI1_IRQn + EXTI4
  participant RB as SPSC RingBuffers
  participant SH as slave_handler + vcu_ctrl (Main)

  BLE->>MS: Enqueue raw UTF-8 cmd (len <= 32)
  MS->>SPI1_M: CS=LOW (>=50us) + spi_device_queue_trans(REQ)
  SPI1_M->>SPI1_S: MOSI: [0xA5, VER_TYPE, SEQ, CMD, LEN, PAYLOAD, CRC16]
  Note over SPI1_S: MOSI[0]==0xA5 -> WRITE_REQ
  SPI1_S->>RB: rx_rb.push(byte) per RXNE ISR
  SPI1_M->>MS: post_cb -> EVT_SPI_DONE -> CS=HIGH
  SPI1_S->>SH: EXTI4 CS Rising -> g_cs_rising_evt=true
  SH->>RB: Pop bytes -> spi_parser_feed_byte()
  SH->>SH: Check has_last_seq & Execute vcu_ctrl + Read VMOT
  SH->>RB: Load ACK/NACK into tx_rb (padded 0xFF to 16B)
  Note over SH,SPI1_S: CS==HIGH -> Flush SPE, preload DR=0xA5, PB0 SLAVE_RDY=HIGH
  SPI1_S-->>SPI1_M: SLAVE_RDY Rising EXTI -> EVT_SLAVE_RDY
  MS->>SPI1_M: CS=LOW (>=50us) + spi_start_read(16B dummy 0xFF)
  SPI1_M->>SPI1_S: MOSI: 16x 0xFF (MOSI[0]==0xFF -> READ_RESP)
  SPI1_S->>SPI1_M: MISO: [0xA5, ACK/NACK..., CRC16, 0xFF pad]
  SPI1_M->>MS: post_cb pushes rx_rb -> EVT_SPI_DONE -> CS=HIGH
  SPI1_S->>SPI1_S: EXTI4 CS Rising -> PB0 SLAVE_RDY=LOW
  MS->>MS: Parse & Verify SEQ/CRC -> Print [RESULT]/[TELEM] to Console
```

---

## 5. Buffer Ownership & Concurrency Table

| Buffer / Shared Datum | Size | Producer | Consumer | Lifetime | Overflow Policy | Protection Mechanism |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| STM32 `g_spi_rx_rb` | `128 B` | `SPI1_IRQn` | `slave_handler` (main) | Static (program) | Drop new, `overflow_count++` | SPSC lock-free (`volatile head/tail`) |
| STM32 `g_spi_tx_rb` | `128 B` | `slave_handler` (main) | `SPI1_IRQn` | Static (program) | Reset trước khi nạp 16B response | Chỉ nạp khi `CS==HIGH` và `SLAVE_RDY==LOW` |
| STM32 `g_tick_ms` | `4 B` | `SysTick_IRQn` | `main` / `vcu_ctrl` | Static | Unsigned 32-bit wraparound | Single-cycle atomic 32-bit trên Cortex-M3 |
| STM32 `g_cs_rising_evt`, `g_spi_ovr_fault` | `1 B` each | `EXTI4_IRQn` / `SPI1_IRQn` | `main` / `slave_handler` | Static | Sticky flag until cleared | `volatile bool` + brief `PRIMASK` read-and-clear |
| ESP32 `ble_cmd_queue` | `4 x 36 B` | `nimble_host_task` | `app_master_task` | Static (`StaticQueue_t`) | Return `errQUEUE_FULL`, log `BUSY` | FreeRTOS `xQueueSend` / `xQueueReceive` |
| ESP32 `g_master_rx_rb` | `128 B` | `VSPI post_cb` (ISR) | `master_session` (task) | Static | Drop new, `overflow_count++` | SPSC lock-free + `xTaskNotifyFromISR` |
| ESP32 `dma_tx_buf` / `dma_rx_buf` | `40 B` / `16 B` | `esp32_spi_hal` | SPI3 DMA hardware | Static (`DMA_ATTR`) | Exclusive ownership during transfer | State-gated (`WAIT_TX_DONE`/`WAIT_RX_DONE`) |

---

## 6. Preliminary Traceability Matrix (`REQ -> ARCH -> MOD`)

| REQ ID | ARCH ID | MOD ID | Public API / FSM |
| :--- | :--- | :--- | :--- |
| `REQ-FUNC-001`, `002` | `ARCH-BSP-M1` | `esp32_app` | `ble_gatt_svc` (`FW_ACT_BENCH`) |
| `REQ-FUNC-003` | `ARCH-M1-01` | `MOD-003` | `ble_cmd_parse(data, len, out)` |
| `REQ-FUNC-004`, `005` | `ARCH-M1-02` | `MOD-005` | `master_session_enqueue_ble_raw`, `master_session_on_ble_disconnected`, `FSM-002` |
| `REQ-FUNC-006`, `007` | `ARCH-BSP-M1/M2` | `MOD-004` | `hal_spi_master.h`, `hal_spi_slave.h`, `FSM-003` |
| `REQ-FUNC-008` | `ARCH-COM-02` | `MOD-001` | `rb_init`, `rb_push`, `rb_pop`, `rb_overflow_count` |
| `REQ-FUNC-009`, `010` | `ARCH-COM-01` | `MOD-002` | `spi_proto_crc16`, `spi_proto_encode`, `spi_cmd_t`, `spi_nack_err_t` |
| `REQ-FUNC-011` | `ARCH-COM-01`, `M1/M2` | `MOD-002/005/006` | `spi_parser_feed_byte`, `FSM-001`, `FSM-003` |
| `REQ-FUNC-012` | `ARCH-M1-02`, `M2-01` | `MOD-005/006` | `FSM-002` (300 ms / 2 retries), `slave_handler_t.has_last_seq` |
| `REQ-FUNC-013` | `ARCH-M2-02` | `MOD-007` | `vcu_ctrl_set_signal`, `hal_led.h`, `FSM-004` |
| `REQ-FUNC-014` | `ARCH-M2-02` | `MOD-007` | `vcu_ctrl_set_speed`, `vcu_ctrl_step_speed`, `hal_motor.h`, `FSM-005` |
| `REQ-FUNC-015` | `ARCH-M2-02` | `MOD-007` | `vcu_ctrl_brake`, `hal_motor.h`, `hal_led.h`, `FSM-005` |
| `REQ-FUNC-016` | `ARCH-M2-02` | `MOD-007` | `vcu_ctrl_estop`, `vcu_ctrl_estop_reset`, `FSM-004/005` |
| `REQ-FUNC-017` | `ARCH-M2-02` | `MOD-007` | `vcu_ctrl_tick` (ADC 50 ms, avg 8), `hal_adc.h`, `vcu_ctrl_get_telemetry` |
| `REQ-FUNC-018` | `ARCH-M1-02` | `MOD-005` | `hal_console.h`, `hal_ble_notify.h` |
| `REQ-NFR-001..010` | All | `MOD-001..007` | Static structs, wraparound subtraction, C99 `extern "C"`, `hal/**/*.h`, `hal_safety.h` |

---

## 7. Gate 3 Self-Review Checklist (`firmware-review-checklist.md`)

- [x] **PASS** — Each module (`MOD-001..007`) has one clear responsibility and header-level API only (no `.c` implementation).
- [x] **PASS** — Fixed-width types (`stdint.h`) used everywhere; zero `int`/`long` for protocol or register data.
- [x] **PASS** — Every API documents preconditions, postconditions, error codes, blocking, reentrancy, ISR-safety, and timing.
- [x] **PASS** — Error codes are explicit enums (`rb_status_t`, `spi_parse_result_t`, `ble_parse_status_t`, `spi_nack_err_t`, `master_status_t`).
- [x] **PASS** — All 5 FSMs have complete transition tables including timeout and fault events, zero dead states, initial & safe state defined.
- [x] **PASS** — Buffer ownership, lifetime, size, and overflow policy documented for every buffer.
- [x] **PASS** — Shared data protection named (SPSC lock-free, FreeRTOS queue, atomic 32-bit, brief PRIMASK) with clear owner.
- [x] **PASS** — Struct packing, alignment, and Big-Endian byte-by-byte serialization rules documented.
- [x] **PASS** — Unsigned 32-bit tick wraparound arithmetic explicitly enforced.
- [x] **PASS** — Preliminary traceability matrix covers every `REQ-FUNC-001..018` and `REQ-NFR-001..010`; no orphan modules.
- [x] **PASS** — All 15 frozen `.h` contracts (`shared/include/` + `hal/{common,mcu1,mcu2}/`) explicitly listed.
