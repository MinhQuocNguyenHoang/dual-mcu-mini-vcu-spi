#include "master_session.h"

#include <stdio.h>
#include <string.h>

#include "hal_ble_notify.h"
#include "hal_console.h"
#include "hal_spi_master.h"
#include "hal_time.h"

/* Kich thuoc mang chuoi tinh de format dong log Console va BLE Notify */
#define MASTER_LOG_BUF_SIZE    (160U)
#define MASTER_NOTIFY_BUF_SIZE (64U)

/*
 * Ham noi bo: Chuyen trang thai dong co sang chuoi "STOP" / "RUN".
 */
static const char *motor_state_str(uint8_t motor_state)
{
    if (motor_state == (uint8_t)MOTOR_STATE_RUNNING) {
        return "RUN";
    }
    return "STOP";
}

/*
 * Ham noi bo: Bat dau gui 1 khung REQ (dung cho ca lan gui dau tien va cac lan Retry).
 * Keo CS xuong LOW (co tre >= 50 us ben trong HAL), sau do goi start_write khong chan.
 */
static void start_write_transaction(master_session_t *ctx, uint32_t now_ms)
{
    hal_spi_status_t spi_status = HAL_SPI_OK;

    hal_spi_master_cs_low();
    spi_status = hal_spi_master_start_write(ctx->tx_buf, ctx->tx_len);

    if (spi_status == HAL_SPI_OK) {
        ctx->phase_start_ms = now_ms;
        ctx->state          = MASTER_ST_WAIT_TX_DONE;
    } else {
        /* Loi phan cung SPI -> nha CS ngay va cho nhanh retry/fail xu ly */
        hal_spi_master_cs_high();
        ctx->phase_start_ms = now_ms;
        ctx->state          = MASTER_ST_WAIT_TX_DONE;
    }
}

/*
 * Ham noi bo: Xu ly khi xay ra loi trong giao dich (Timeout, sai CRC, lech SEQ, byte dau != 0xA5).
 * Neu chua vuot qua MASTER_MAX_RETRIES (2 lan) thi gui lai GIU NGUYEN active_seq.
 * Nguoc lai in [ERROR] va dua FSM ve MASTER_ST_IDLE.
 */
static void handle_retry_or_fail(master_session_t *ctx, uint32_t now_ms, const char *reason)
{
    char log_line[MASTER_LOG_BUF_SIZE];
    char notify_line[MASTER_NOTIFY_BUF_SIZE];

    if (ctx->retry_count < MASTER_MAX_RETRIES) {
        ctx->retry_count++;

        (void)snprintf(log_line,
                       sizeof(log_line),
                       "[%lums][RETRY]  SEQ=%u CMD=%s ATTEMPT=%u/%u REASON=%s",
                       (unsigned long)now_ms,
                       (unsigned int)ctx->active_seq,
                       spi_cmd_str(ctx->active_cmd.cmd),
                       (unsigned int)(ctx->retry_count + 1U),
                       (unsigned int)(MASTER_MAX_RETRIES + 1U),
                       reason);
        hal_console_log(log_line);

        /* Gui lai dung khung tx_buf cu -> GIU NGUYEN active_seq de Slave nhan dien Idempotency */
        start_write_transaction(ctx, now_ms);
    } else {
        (void)snprintf(log_line,
                       sizeof(log_line),
                       "[%lums][ERROR]  SEQ=%u CMD=%s REASON=%s",
                       (unsigned long)now_ms,
                       (unsigned int)ctx->active_seq,
                       spi_cmd_str(ctx->active_cmd.cmd),
                       reason);
        hal_console_log(log_line);

        (void)snprintf(notify_line,
                       sizeof(notify_line),
                       "ERR %s",
                       reason);
        hal_ble_notify_status(notify_line);

        ctx->state = MASTER_ST_IDLE;
    }
}

/*
 * Ham noi bo: In ket qua khung ACK hoac NACK hop le ra PC Console va gui BLE Notify.
 */
static void handle_valid_response(master_session_t *ctx, const spi_frame_t *resp, uint32_t now_ms)
{
    char log_line[MASTER_LOG_BUF_SIZE];
    char notify_line[MASTER_NOTIFY_BUF_SIZE];
    uint32_t rtt_ms = (uint32_t)(now_ms - ctx->tx_start_ms);

    /* Truong hop Slave tra NACK */
    if (resp->type == (uint8_t)SPI_FRAME_NACK) {
        spi_nack_err_t err_code = SPI_NACK_EXEC_FAILED;
        if (resp->len >= 1U) {
            err_code = (spi_nack_err_t)resp->payload[0];
        }

        (void)snprintf(log_line,
                       sizeof(log_line),
                       "[%lums][ERROR]  SEQ=%u CMD=%s STATUS=NACK REASON=%s",
                       (unsigned long)now_ms,
                       (unsigned int)resp->seq,
                       spi_cmd_str((spi_cmd_t)resp->cmd),
                       spi_nack_err_str(err_code));
        hal_console_log(log_line);

        (void)snprintf(notify_line,
                       sizeof(notify_line),
                       "NACK %s",
                       spi_nack_err_str(err_code));
        hal_ble_notify_status(notify_line);
        return;
    }

    /* Truong hop Slave tra ACK: format dung mau tung lenh trong Spec V1.1 */
    switch ((spi_cmd_t)resp->cmd) {
        case CMD_PING: {
            uint8_t magic_val = (resp->len >= 1U) ? resp->payload[0] : 0U;
            (void)snprintf(log_line,
                           sizeof(log_line),
                           "[%lums][RESULT] SEQ=%u CMD=PING STATUS=ACK MAGIC=0x%02X RTT=%lums",
                           (unsigned long)now_ms,
                           (unsigned int)resp->seq,
                           (unsigned int)magic_val,
                           (unsigned long)rtt_ms);
            hal_console_log(log_line);
            hal_ble_notify_status("OK PING");
            break;
        }

        case CMD_SET_SPEED:
        case CMD_STEP_SPEED: {
            uint8_t current_pct = (resp->len >= 1U) ? resp->payload[0] : 0U;
            uint8_t target_pct  = (resp->len >= 2U) ? resp->payload[1] : 0U;
            (void)snprintf(log_line,
                           sizeof(log_line),
                           "[%lums][RESULT] SEQ=%u CMD=%s STATUS=ACK CUR=%u%% TGT=%u%% RTT=%lums",
                           (unsigned long)now_ms,
                           (unsigned int)resp->seq,
                           spi_cmd_str((spi_cmd_t)resp->cmd),
                           (unsigned int)current_pct,
                           (unsigned int)target_pct,
                           (unsigned long)rtt_ms);
            hal_console_log(log_line);

            (void)snprintf(notify_line,
                           sizeof(notify_line),
                           "OK SPD CUR=%u%% TGT=%u%%",
                           (unsigned int)current_pct,
                           (unsigned int)target_pct);
            hal_ble_notify_status(notify_line);
            break;
        }

        case CMD_STOP: {
            uint8_t current_pct = (resp->len >= 1U) ? resp->payload[0] : 0U;
            uint8_t motor_state = (resp->len >= 2U) ? resp->payload[1] : 0U;
            (void)snprintf(log_line,
                           sizeof(log_line),
                           "[%lums][RESULT] SEQ=%u CMD=STOP STATUS=ACK CUR=%u%% STATE=%s RTT=%lums",
                           (unsigned long)now_ms,
                           (unsigned int)resp->seq,
                           (unsigned int)current_pct,
                           motor_state_str(motor_state),
                           (unsigned long)rtt_ms);
            hal_console_log(log_line);
            hal_ble_notify_status("OK STOP");
            break;
        }

        case CMD_GET_STAT: {
            uint8_t current_pct = (resp->len >= 1U) ? resp->payload[0] : 0U;
            uint8_t target_pct  = (resp->len >= 2U) ? resp->payload[1] : 0U;
            uint8_t motor_state = (resp->len >= 3U) ? resp->payload[2] : 0U;
            uint8_t rx_ok_cnt   = (resp->len >= 4U) ? resp->payload[3] : 0U;
            uint8_t rx_err_cnt  = (resp->len >= 5U) ? resp->payload[4] : 0U;
            (void)snprintf(log_line,
                           sizeof(log_line),
                           "[%lums][STAT]   SEQ=%u CUR=%u%% TGT=%u%% STATE=%s RX_OK=%u RX_ERR=%u RTT=%lums",
                           (unsigned long)now_ms,
                           (unsigned int)resp->seq,
                           (unsigned int)current_pct,
                           (unsigned int)target_pct,
                           motor_state_str(motor_state),
                           (unsigned int)rx_ok_cnt,
                           (unsigned int)rx_err_cnt,
                           (unsigned long)rtt_ms);
            hal_console_log(log_line);

            (void)snprintf(notify_line,
                           sizeof(notify_line),
                           "STAT CUR=%u%% TGT=%u%% %s",
                           (unsigned int)current_pct,
                           (unsigned int)target_pct,
                           motor_state_str(motor_state));
            hal_ble_notify_status(notify_line);
            break;
        }

        default:
            (void)snprintf(log_line,
                           sizeof(log_line),
                           "[%lums][RESULT] SEQ=%u CMD=%s STATUS=ACK RTT=%lums",
                           (unsigned long)now_ms,
                           (unsigned int)resp->seq,
                           spi_cmd_str((spi_cmd_t)resp->cmd),
                           (unsigned long)rtt_ms);
            hal_console_log(log_line);
            break;
    }
}

/*
 * Ham noi bo: Lay lenh tiep theo tu hang doi tinh, dong goi khung REQ va gui xuong SPI.
 */
static void start_next_request(master_session_t *ctx, uint32_t now_ms)
{
    spi_frame_t req_frame;
    char log_line[MASTER_LOG_BUF_SIZE];

    /* 1. Lay lenh dau hang doi (FIFO) */
    ctx->active_cmd = ctx->cmd_queue[ctx->q_tail];
    ctx->q_tail     = (uint8_t)((ctx->q_tail + 1U) % MASTER_CMD_QUEUE_DEPTH);
    ctx->q_count--;

    /* 2. Cap so SEQ moi va reset bien dem retry */
    ctx->active_seq  = ctx->next_seq;
    ctx->next_seq++;
    ctx->retry_count = 0U;
    ctx->tx_start_ms = now_ms;

    /* 3. Dong goi khung REQ nhi phan */
    (void)memset(&req_frame, 0, sizeof(req_frame));
    req_frame.ver  = SPI_PROTO_VERSION;
    req_frame.type = (uint8_t)SPI_FRAME_REQ;
    req_frame.seq  = ctx->active_seq;
    req_frame.cmd  = (uint8_t)ctx->active_cmd.cmd;
    req_frame.len  = ctx->active_cmd.payload_len;
    if (req_frame.len > 0U) {
        (void)memcpy(req_frame.payload, ctx->active_cmd.payload, (size_t)req_frame.len);
    }

    ctx->tx_len = spi_proto_encode(&req_frame, ctx->tx_buf, sizeof(ctx->tx_buf));
    if (ctx->tx_len == 0U) {
        (void)snprintf(log_line,
                       sizeof(log_line),
                       "[%lums][ERROR]  SEQ=%u CMD=%s REASON=ENCODE_FAILED",
                       (unsigned long)now_ms,
                       (unsigned int)ctx->active_seq,
                       spi_cmd_str(ctx->active_cmd.cmd));
        hal_console_log(log_line);
        ctx->state = MASTER_ST_IDLE;
        return;
    }

    /* 4. In log TX_REQ va bat dau pha Write */
    (void)snprintf(log_line,
                   sizeof(log_line),
                   "[%lums][TX_REQ] SEQ=%u CMD=%s LEN=%u",
                   (unsigned long)now_ms,
                   (unsigned int)ctx->active_seq,
                   spi_cmd_str(ctx->active_cmd.cmd),
                   (unsigned int)req_frame.len);
    hal_console_log(log_line);

    start_write_transaction(ctx, now_ms);
}

/*
 * Khoi tao phien giao dich Master ve trang thai IDLE an toan.
 */
master_status_t master_session_init(master_session_t *ctx)
{
    if (ctx == NULL) {
        return MASTER_ERR_INVALID_ARG;
    }

    (void)memset(ctx, 0, sizeof(*ctx));
    ctx->state = MASTER_ST_IDLE;
    spi_parser_init(&ctx->parser);

    return MASTER_OK;
}

/*
 * Nhan chuoi lenh tho tu BLE, kiem tra cu phap bang ble_cmd_parse(),
 * va dua vao hang doi lenh tinh (dung luong 4 lenh).
 */
master_status_t master_session_enqueue_ble_raw(master_session_t *ctx, const uint8_t *data, size_t len)
{
    ble_parsed_cmd_t parsed_cmd;
    ble_parse_status_t parse_status = BLE_PARSE_OK;
    uint32_t now_ms = 0U;
    char log_line[MASTER_LOG_BUF_SIZE];

    if (ctx == NULL) {
        return MASTER_ERR_INVALID_ARG;
    }

    now_ms = hal_time_get_ms();

    /* 1. Kiem tra cu phap lenh BLE truoc khi day vao hang doi */
    parse_status = ble_cmd_parse(data, len, &parsed_cmd);
    if (parse_status != BLE_PARSE_OK) {
        (void)snprintf(log_line,
                       sizeof(log_line),
                       "[%lums][ERROR]  BLE_PARSE REASON=%s",
                       (unsigned long)now_ms,
                       ble_parse_status_str(parse_status));
        hal_console_log(log_line);
        hal_ble_notify_status(ble_parse_status_str(parse_status));
        return MASTER_ERR_PARSE_FAILED;
    }

    /* 2. Kiem tra hang doi tinh da day chua (toi da 4 lenh) */
    if (ctx->q_count >= MASTER_CMD_QUEUE_DEPTH) {
        (void)snprintf(log_line,
                       sizeof(log_line),
                       "[%lums][WARN]   BUSY (queue full, max=%u)",
                       (unsigned long)now_ms,
                       (unsigned int)MASTER_CMD_QUEUE_DEPTH);
        hal_console_log(log_line);
        hal_ble_notify_status("WARN BUSY");
        return MASTER_ERR_QUEUE_FULL;
    }

    /* 3. Luu lenh vao cuoi hang doi vong tinh */
    ctx->cmd_queue[ctx->q_head] = parsed_cmd;
    ctx->q_head = (uint8_t)((ctx->q_head + 1U) % MASTER_CMD_QUEUE_DEPTH);
    ctx->q_count++;

    return MASTER_OK;
}

/*
 * Ham dieu phoi chinh cua FSM-002 (duoc goi dinh ky / theo su kien trong app_master_task).
 * Luong 4 trang thai: IDLE -> WAIT_TX_DONE -> WAIT_SLAVE_RDY -> WAIT_RX_DONE.
 */
void master_session_step(master_session_t *ctx)
{
    uint32_t now_ms = 0U;
    uint32_t elapsed_ms = 0U;

    if (ctx == NULL) {
        return;
    }

    now_ms = hal_time_get_ms();

    switch (ctx->state) {
        case MASTER_ST_IDLE:
            /* Neu co lenh dang cho trong hang doi -> bat dau giao dich moi */
            if (ctx->q_count > 0U) {
                start_next_request(ctx, now_ms);
            }
            break;

        case MASTER_ST_WAIT_TX_DONE:
            /* Cho giao dich SPI Write hoan tat */
            if (hal_spi_master_poll_done()) {
                hal_spi_master_cs_high();
                ctx->phase_start_ms = now_ms;
                ctx->state          = MASTER_ST_WAIT_SLAVE_RDY;
            } else {
                elapsed_ms = (uint32_t)(now_ms - ctx->phase_start_ms);
                if (elapsed_ms >= MASTER_SPI_XFER_TIMEOUT_MS) {
                    hal_spi_master_cs_high();
                    handle_retry_or_fail(ctx, now_ms, "TX_TIMEOUT");
                }
            }
            break;

        case MASTER_ST_WAIT_SLAVE_RDY:
            /* Cho STM32 keo SLAVE_RDY len HIGH (toi da 300 ms) */
            if (hal_spi_master_is_slave_rdy()) {
                hal_spi_status_t read_status = HAL_SPI_OK;

                hal_spi_master_reset_rx_buf();
                hal_spi_master_cs_low();
                read_status = hal_spi_master_start_read(SPI_PROTO_FIXED_READ_LEN);

                if (read_status == HAL_SPI_OK) {
                    ctx->phase_start_ms = now_ms;
                    ctx->state          = MASTER_ST_WAIT_RX_DONE;
                } else {
                    hal_spi_master_cs_high();
                    handle_retry_or_fail(ctx, now_ms, "READ_START_FAIL");
                }
            } else {
                elapsed_ms = (uint32_t)(now_ms - ctx->phase_start_ms);
                if (elapsed_ms >= MASTER_SLAVE_RDY_TIMEOUT_MS) {
                    handle_retry_or_fail(ctx, now_ms, "TIMEOUT");
                }
            }
            break;

        case MASTER_ST_WAIT_RX_DONE:
            /* Cho doc xong 16 byte phan hoi tu STM32 */
            if (hal_spi_master_poll_done()) {
                uint8_t first_byte = 0U;
                uint8_t next_byte = 0U;
                spi_frame_t resp_frame;
                spi_parse_result_t parse_res = PROTO_PARSE_IN_PROGRESS;
                bool frame_valid = false;

                hal_spi_master_cs_high();
                spi_parser_reset(&ctx->parser);

                /* Kiem tra byte dau tien cua pha Read: BAT BUOC phai la SOF (0xA5)
                 * (Neu doc ra 0xFF/0x00 do dut day MISO -> huy ngay va Retry) */
                if (!hal_spi_master_pop_rx_byte(&first_byte) || (first_byte != SPI_PROTO_SOF)) {
                    handle_retry_or_fail(ctx, now_ms, "BAD_SOF");
                    break;
                }

                /* Nap byte dau 0xA5 va cac byte con lai vao FSM Decoder */
                parse_res = spi_parser_feed_byte(&ctx->parser, first_byte, &resp_frame);
                while ((parse_res == PROTO_PARSE_IN_PROGRESS) &&
                       hal_spi_master_pop_rx_byte(&next_byte)) {
                    parse_res = spi_parser_feed_byte(&ctx->parser, next_byte, &resp_frame);
                }

                if (parse_res == PROTO_PARSE_FRAME_OK) {
                    bool is_ack_or_nack = (resp_frame.type == (uint8_t)SPI_FRAME_ACK) ||
                                          (resp_frame.type == (uint8_t)SPI_FRAME_NACK);
                    bool is_seq_match   = (resp_frame.seq == ctx->active_seq);

                    if (is_ack_or_nack && is_seq_match) {
                        frame_valid = true;
                    }
                }

                if (frame_valid) {
                    handle_valid_response(ctx, &resp_frame, now_ms);
                    ctx->state = MASTER_ST_IDLE;
                } else {
                    handle_retry_or_fail(ctx, now_ms, "BAD_FRAME");
                }
            } else {
                elapsed_ms = (uint32_t)(now_ms - ctx->phase_start_ms);
                if (elapsed_ms >= MASTER_SPI_XFER_TIMEOUT_MS) {
                    hal_spi_master_cs_high();
                    handle_retry_or_fail(ctx, now_ms, "RX_TIMEOUT");
                }
            }
            break;

        default:
            ctx->state = MASTER_ST_IDLE;
            break;
    }
}
