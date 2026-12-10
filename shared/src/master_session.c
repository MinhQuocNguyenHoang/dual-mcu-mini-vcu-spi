#include "master_session.h"

#include <stdio.h>
#include <string.h>

#include "hal_ble_notify.h"
#include "hal_console.h"
#include "hal_spi_master.h"
#include "hal_time.h"

#define MASTER_LOG_BUF_SIZE (160U)
#define MASTER_NOTIFY_BUF_SIZE (64U)
#define MASTER_NOISE_PREFIX_LEN (4U)

static const uint8_t s_noise_prefix[MASTER_NOISE_PREFIX_LEN] = {
    0x00U, 0xFFU, 0x12U, 0x34U};

static uint16_t read_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

/* Format x10 fixed-point value (e.g. 285 -> "28.5", -52 -> "-5.2") without float */
static void fmt_x10(int16_t val, char *buf, size_t cap)
{
    uint16_t mag = (val < 0) ? (uint16_t)(-(int32_t)val) : (uint16_t)val;
    snprintf(buf, cap, "%s%u.%u", (val < 0) ? "-" : "", (unsigned)(mag / 10U), (unsigned)(mag % 10U));
}

/* Assert CS and kick off non-blocking SPI write */
static bool kick_spi_write(master_session_t *ctx, uint32_t now_ms)
{
    hal_spi_master_cs_low();
    if (hal_spi_master_start_write(ctx->tx_buf, ctx->tx_len) == HAL_SPI_OK)
    {
        ctx->phase_start_ms = now_ms;
        ctx->state = MASTER_ST_WAIT_TX_DONE;
        return true;
    }

    hal_spi_master_cs_high();
    return false;
}

/* Encode active_cmd into tx_buf, applying fault injection if a TEST mode is active */
static bool build_tx_frame(master_session_t *ctx)
{
    spi_frame_t req;
    memset(&req, 0, sizeof(req));

    req.ver = (ctx->active_cmd.test_kind == BLE_TEST_VER) ? 0x02U : SPI_PROTO_VERSION;
    req.type = (uint8_t)SPI_FRAME_REQ;
    req.seq = ctx->active_seq;
    req.cmd = (ctx->active_cmd.test_kind == BLE_TEST_CMD) ? 0x7FU : (uint8_t)ctx->active_cmd.cmd;
    req.len = ctx->active_cmd.payload_len;
    if (req.len > 0U)
    {
        memcpy(req.payload, ctx->active_cmd.payload, req.len);
    }

    ctx->crc_corrupted = false;

    if (ctx->active_cmd.test_kind == BLE_TEST_NOISE)
    {
        /* Prepend garbage bytes to test STM32 SOF resynchronization */
        memcpy(ctx->tx_buf, s_noise_prefix, MASTER_NOISE_PREFIX_LEN);
        size_t flen = spi_proto_encode(&req,
                                       &ctx->tx_buf[MASTER_NOISE_PREFIX_LEN],
                                       sizeof(ctx->tx_buf) - MASTER_NOISE_PREFIX_LEN);
        if (flen == 0U)
        {
            return false;
        }
        ctx->tx_len = MASTER_NOISE_PREFIX_LEN + flen;
        return true;
    }

    ctx->tx_len = spi_proto_encode(&req, ctx->tx_buf, sizeof(ctx->tx_buf));
    if (ctx->tx_len == 0U)
    {
        return false;
    }

    /* Corrupt 1 CRC bit on the first attempt; retry restores it with the same SEQ */
    if (ctx->active_cmd.test_kind == BLE_TEST_CRC)
    {
        ctx->tx_buf[ctx->tx_len - 1U] ^= 0x01U;
        ctx->crc_corrupted = true;
    }

    return true;
}

/* Track stats for TEST BURST and launch next packet until the burst finishes */
static void finish_burst_packet(master_session_t *ctx, uint32_t now_ms, bool ok)
{
    char log_line[MASTER_LOG_BUF_SIZE];
    char notify_line[MASTER_NOTIFY_BUF_SIZE];

    ctx->burst_done++;
    if (ok)
    {
        uint32_t rtt = (uint32_t)(now_ms - ctx->tx_start_ms);
        ctx->burst_ok++;
        ctx->burst_rtt_sum += rtt;
        if (rtt < ctx->burst_rtt_min)
        {
            ctx->burst_rtt_min = rtt;
        }
        if (rtt > ctx->burst_rtt_max)
        {
            ctx->burst_rtt_max = rtt;
        }
    }
    else
    {
        ctx->burst_fail++;
    }

    if (ctx->burst_done < ctx->burst_total)
    {
        ctx->active_seq = ctx->next_seq++;
        ctx->retry_count = 0U;
        ctx->tx_start_ms = now_ms;

        if (build_tx_frame(ctx) && kick_spi_write(ctx, now_ms))
        {
            return;
        }
        ctx->burst_fail++;
        ctx->burst_done++;
    }

    uint32_t avg = (ctx->burst_ok > 0U) ? (ctx->burst_rtt_sum / ctx->burst_ok) : 0U;
    uint32_t min = (ctx->burst_ok > 0U) ? ctx->burst_rtt_min : 0U;

    snprintf(log_line, sizeof(log_line),
             "[%lums][TEST_BURST] %u/%u OK FAIL=%u | RTT min=%lums avg=%lums max=%lums",
             (unsigned long)now_ms,
             (unsigned)ctx->burst_ok,
             (unsigned)ctx->burst_total,
             (unsigned)ctx->burst_fail,
             (unsigned long)min,
             (unsigned long)avg,
             (unsigned long)ctx->burst_rtt_max);
    hal_console_log(log_line);

    snprintf(notify_line, sizeof(notify_line),
             "BURST %u/%u AVG=%lums",
             (unsigned)ctx->burst_ok,
             (unsigned)ctx->burst_total,
             (unsigned long)avg);
    hal_ble_notify_status(notify_line);

    ctx->state = MASTER_ST_IDLE;
}

/* Retry with the same SEQ up to MASTER_MAX_RETRIES times, otherwise report failure */
static void handle_retry_or_fail(master_session_t *ctx, uint32_t now_ms, const char *reason)
{
    char log_line[MASTER_LOG_BUF_SIZE];
    char notify_line[MASTER_NOTIFY_BUF_SIZE];

    while (ctx->retry_count < MASTER_MAX_RETRIES)
    {
        ctx->retry_count++;

        if (ctx->crc_corrupted)
        {
            ctx->tx_buf[ctx->tx_len - 1U] ^= 0x01U;
            ctx->crc_corrupted = false;
        }

        if (ctx->active_cmd.test_kind != BLE_TEST_BURST)
        {
            snprintf(log_line, sizeof(log_line),
                     "[%lums][RETRY]  SEQ=%u CMD=%s ATTEMPT=%u/%u REASON=%s",
                     (unsigned long)now_ms,
                     (unsigned)ctx->active_seq,
                     spi_cmd_str(ctx->active_cmd.cmd),
                     (unsigned)(ctx->retry_count + 1U),
                     (unsigned)(MASTER_MAX_RETRIES + 1U),
                     reason);
            hal_console_log(log_line);
        }

        if (kick_spi_write(ctx, now_ms))
        {
            return;
        }
        reason = "SPI_START_FAIL";
    }

    if (ctx->active_cmd.test_kind == BLE_TEST_BURST)
    {
        finish_burst_packet(ctx, now_ms, false);
        return;
    }

    snprintf(log_line, sizeof(log_line),
             "[%lums][ERROR]  SEQ=%u CMD=%s REASON=%s",
             (unsigned long)now_ms,
             (unsigned)ctx->active_seq,
             spi_cmd_str(ctx->active_cmd.cmd),
             reason);
    hal_console_log(log_line);

    snprintf(notify_line, sizeof(notify_line), "ERR %s", reason);
    hal_ble_notify_status(notify_line);

    ctx->state = MASTER_ST_IDLE;
}

/* Decode a valid ACK/NACK frame, print console result, and push BLE notify */
static void handle_valid_response(master_session_t *ctx, const spi_frame_t *resp, uint32_t now_ms)
{
    char log_line[MASTER_LOG_BUF_SIZE];
    char notify_line[MASTER_NOTIFY_BUF_SIZE];
    char t_str[12];
    char h_str[12];
    uint32_t rtt_ms = (uint32_t)(now_ms - ctx->tx_start_ms);

    if (resp->type == (uint8_t)SPI_FRAME_NACK)
    {
        spi_nack_err_t err = (resp->len >= 1U)
                                 ? (spi_nack_err_t)resp->payload[0]
                                 : SPI_NACK_EXEC_FAILED;

        /* Retry transient link errors (CRC/BUSY), but fail right away on logic errors */
        if ((err == SPI_NACK_CRC) || (err == SPI_NACK_BUSY))
        {
            handle_retry_or_fail(ctx, now_ms, spi_nack_err_str(err));
            return;
        }

        snprintf(log_line, sizeof(log_line),
                 "[%lums][ERROR]  SEQ=%u CMD=0x%02X STATUS=NACK REASON=%s",
                 (unsigned long)now_ms,
                 (unsigned)resp->seq,
                 (unsigned)resp->cmd,
                 spi_nack_err_str(err));
        hal_console_log(log_line);

        snprintf(notify_line, sizeof(notify_line), "NACK %s", spi_nack_err_str(err));
        hal_ble_notify_status(notify_line);
        ctx->state = MASTER_ST_IDLE;
        return;
    }

    if (ctx->active_cmd.test_kind == BLE_TEST_BURST)
    {
        finish_burst_packet(ctx, now_ms, true);
        return;
    }

    switch ((spi_cmd_t)resp->cmd)
    {
    case CMD_PING:
    {
        uint8_t magic = (resp->len >= 1U) ? resp->payload[0] : 0U;
        snprintf(log_line, sizeof(log_line),
                 "[%lums][RESULT] SEQ=%u CMD=PING STATUS=ACK MAGIC=0x%02X RTT=%lums",
                 (unsigned long)now_ms,
                 (unsigned)resp->seq,
                 (unsigned)magic,
                 (unsigned long)rtt_ms);
        hal_console_log(log_line);
        hal_ble_notify_status("OK PING");
        break;
    }

    case CMD_READ_SENSOR:
    {
        int16_t temp_x10 = (resp->len >= 2U) ? (int16_t)read_be16(&resp->payload[0]) : 0;
        uint16_t humi_x10 = (resp->len >= 4U) ? read_be16(&resp->payload[2]) : 0U;
        uint8_t alert = (resp->len >= 5U) ? resp->payload[4] : 0U;

        fmt_x10(temp_x10, t_str, sizeof(t_str));
        fmt_x10((int16_t)humi_x10, h_str, sizeof(h_str));

        snprintf(log_line, sizeof(log_line),
                 "[%lums][RESULT] SEQ=%u CMD=READ STATUS=ACK T=%sC H=%s%% ALERT=%u RTT=%lums",
                 (unsigned long)now_ms,
                 (unsigned)resp->seq,
                 t_str,
                 h_str,
                 (unsigned)alert,
                 (unsigned long)rtt_ms);
        hal_console_log(log_line);

        snprintf(notify_line, sizeof(notify_line), "T=%sC H=%s%% %s",
                 t_str, h_str, (alert != 0U) ? "ALERT" : "OK");
        hal_ble_notify_status(notify_line);
        break;
    }

    case CMD_SET_THRESH:
    case CMD_STEP_THRESH:
    {
        uint8_t thresh_c = (resp->len >= 1U) ? resp->payload[0] : 0U;
        uint8_t alert = (resp->len >= 2U) ? resp->payload[1] : 0U;

        /* For TEST IDEMP, send the exact same frame a second time to verify slave cache */
        if (ctx->active_cmd.test_kind == BLE_TEST_IDEMP)
        {
            if (!ctx->idemp_second_pass)
            {
                snprintf(log_line, sizeof(log_line),
                         "[%lums][TEST_IDEMP] pass 1/2 SEQ=%u TH=%uC -> resending duplicate SEQ",
                         (unsigned long)now_ms,
                         (unsigned)resp->seq,
                         (unsigned)thresh_c);
                hal_console_log(log_line);

                ctx->idemp_second_pass = true;
                ctx->retry_count = 0U;
                ctx->tx_start_ms = now_ms;
                if (!kick_spi_write(ctx, now_ms))
                {
                    handle_retry_or_fail(ctx, now_ms, "SPI_START_FAIL");
                }
                return;
            }

            snprintf(log_line, sizeof(log_line),
                     "[%lums][TEST_IDEMP] pass 2/2 SEQ=%u TH=%uC (cached ACK verified) RTT=%lums",
                     (unsigned long)now_ms,
                     (unsigned)resp->seq,
                     (unsigned)thresh_c,
                     (unsigned long)rtt_ms);
            hal_console_log(log_line);

            snprintf(notify_line, sizeof(notify_line), "IDEMP OK TH=%uC", (unsigned)thresh_c);
            hal_ble_notify_status(notify_line);
            break;
        }

        snprintf(log_line, sizeof(log_line),
                 "[%lums][RESULT] SEQ=%u CMD=%s STATUS=ACK TH=%uC ALERT=%u RTT=%lums",
                 (unsigned long)now_ms,
                 (unsigned)resp->seq,
                 spi_cmd_str((spi_cmd_t)resp->cmd),
                 (unsigned)thresh_c,
                 (unsigned)alert,
                 (unsigned long)rtt_ms);
        hal_console_log(log_line);

        snprintf(notify_line, sizeof(notify_line), "OK TH=%uC", (unsigned)thresh_c);
        hal_ble_notify_status(notify_line);
        break;
    }

    case CMD_SET_LED:
    {
        uint8_t mode = (resp->len >= 1U) ? resp->payload[0] : 0U;
        uint8_t led = (resp->len >= 2U) ? resp->payload[1] : 0U;

        snprintf(log_line, sizeof(log_line),
                 "[%lums][RESULT] SEQ=%u CMD=SET_LED STATUS=ACK MODE=%s LED=%s RTT=%lums",
                 (unsigned long)now_ms,
                 (unsigned)resp->seq,
                 spi_led_mode_str(mode),
                 (led != 0U) ? "ON" : "OFF",
                 (unsigned long)rtt_ms);
        hal_console_log(log_line);

        snprintf(notify_line, sizeof(notify_line), "LED %s (%s)",
                 spi_led_mode_str(mode), (led != 0U) ? "ON" : "OFF");
        hal_ble_notify_status(notify_line);
        break;
    }

    case CMD_SET_RATE:
    {
        uint16_t rate_ms = (resp->len >= 2U) ? read_be16(&resp->payload[0]) : 0U;

        snprintf(log_line, sizeof(log_line),
                 "[%lums][RESULT] SEQ=%u CMD=SET_RATE STATUS=ACK RATE=%ums RTT=%lums",
                 (unsigned long)now_ms,
                 (unsigned)resp->seq,
                 (unsigned)rate_ms,
                 (unsigned long)rtt_ms);
        hal_console_log(log_line);

        snprintf(notify_line, sizeof(notify_line), "OK RATE=%ums", (unsigned)rate_ms);
        hal_ble_notify_status(notify_line);
        break;
    }

    case CMD_GET_STAT:
    {
        int16_t temp_x10 = (resp->len >= 2U) ? (int16_t)read_be16(&resp->payload[0]) : 0;
        uint16_t humi_x10 = (resp->len >= 4U) ? read_be16(&resp->payload[2]) : 0U;
        uint8_t thresh_c = (resp->len >= 5U) ? resp->payload[4] : 0U;
        uint16_t rate_ms = (resp->len >= 6U) ? (uint16_t)((uint16_t)resp->payload[5] * 100U) : 0U;
        uint8_t flags = (resp->len >= 7U) ? resp->payload[6] : 0U;
        uint8_t rx_ok = (resp->len >= 8U) ? resp->payload[7] : 0U;
        uint8_t rx_err = (resp->len >= 9U) ? resp->payload[8] : 0U;

        uint8_t alert = ((flags & SPI_STAT_FLAG_ALERT) != 0U) ? 1U : 0U;
        uint8_t led = ((flags & SPI_STAT_FLAG_LED_ON) != 0U) ? 1U : 0U;
        uint8_t mode = (uint8_t)((flags >> SPI_STAT_FLAG_MODE_SHIFT) & SPI_STAT_FLAG_MODE_MASK);
        uint8_t sensor_ok = ((flags & SPI_STAT_FLAG_SENSOR_OK) != 0U) ? 1U : 0U;

        fmt_x10(temp_x10, t_str, sizeof(t_str));
        fmt_x10((int16_t)humi_x10, h_str, sizeof(h_str));

        snprintf(log_line, sizeof(log_line),
                 "[%lums][STAT]   SEQ=%u AHT=%s T=%sC H=%s%% TH=%uC RATE=%ums MODE=%s LED=%s ALERT=%u OK=%u ERR=%u RTT=%lums",
                 (unsigned long)now_ms,
                 (unsigned)resp->seq,
                 (sensor_ok != 0U) ? "OK" : "ERR",
                 t_str,
                 h_str,
                 (unsigned)thresh_c,
                 (unsigned)rate_ms,
                 spi_led_mode_str(mode),
                 (led != 0U) ? "ON" : "OFF",
                 (unsigned)alert,
                 (unsigned)rx_ok,
                 (unsigned)rx_err,
                 (unsigned long)rtt_ms);
        hal_console_log(log_line);

        snprintf(notify_line, sizeof(notify_line), "T=%sC H=%s%% TH=%uC %s",
                 t_str, h_str, (unsigned)thresh_c, spi_led_mode_str(mode));
        hal_ble_notify_status(notify_line);
        break;
    }

    default:
        snprintf(log_line, sizeof(log_line),
                 "[%lums][RESULT] SEQ=%u CMD=0x%02X STATUS=ACK RTT=%lums",
                 (unsigned long)now_ms,
                 (unsigned)resp->seq,
                 (unsigned)resp->cmd,
                 (unsigned long)rtt_ms);
        hal_console_log(log_line);
        break;
    }

    ctx->state = MASTER_ST_IDLE;
}

/* Dequeue next pending command and start the Write phase */
static void start_next_request(master_session_t *ctx, uint32_t now_ms)
{
    char log_line[MASTER_LOG_BUF_SIZE];

    ctx->active_cmd = ctx->cmd_queue[ctx->q_tail];
    ctx->q_tail = (uint8_t)((ctx->q_tail + 1U) % MASTER_CMD_QUEUE_DEPTH);
    ctx->q_count--;

    ctx->active_seq = ctx->next_seq++;
    ctx->retry_count = 0U;
    ctx->tx_start_ms = now_ms;
    ctx->idemp_second_pass = false;

    if (ctx->active_cmd.test_kind == BLE_TEST_BURST)
    {
        ctx->burst_total = ctx->active_cmd.test_param;
        ctx->burst_done = 0U;
        ctx->burst_ok = 0U;
        ctx->burst_fail = 0U;
        ctx->burst_rtt_min = 0xFFFFFFFFU;
        ctx->burst_rtt_max = 0U;
        ctx->burst_rtt_sum = 0U;

        snprintf(log_line, sizeof(log_line),
                 "[%lums][TEST_BURST] starting %u frames...",
                 (unsigned long)now_ms,
                 (unsigned)ctx->burst_total);
        hal_console_log(log_line);
    }

    if (!build_tx_frame(ctx))
    {
        snprintf(log_line, sizeof(log_line),
                 "[%lums][ERROR]  SEQ=%u CMD=%s REASON=ENCODE_FAILED",
                 (unsigned long)now_ms,
                 (unsigned)ctx->active_seq,
                 spi_cmd_str(ctx->active_cmd.cmd));
        hal_console_log(log_line);
        ctx->state = MASTER_ST_IDLE;
        return;
    }

    if (ctx->active_cmd.test_kind != BLE_TEST_BURST)
    {
        snprintf(log_line, sizeof(log_line),
                 "[%lums][TX_REQ] SEQ=%u CMD=%s LEN=%u%s",
                 (unsigned long)now_ms,
                 (unsigned)ctx->active_seq,
                 spi_cmd_str(ctx->active_cmd.cmd),
                 (unsigned)ctx->active_cmd.payload_len,
                 (ctx->active_cmd.test_kind != BLE_TEST_NONE) ? " [TEST]" : "");
        hal_console_log(log_line);
    }

    if (!kick_spi_write(ctx, now_ms))
    {
        handle_retry_or_fail(ctx, now_ms, "SPI_START_FAIL");
    }
}

master_status_t master_session_init(master_session_t *ctx)
{
    if (ctx == NULL)
    {
        return MASTER_ERR_INVALID_ARG;
    }

    memset(ctx, 0, sizeof(*ctx));
    ctx->state = MASTER_ST_IDLE;
    spi_parser_init(&ctx->parser);
    return MASTER_OK;
}

/* Parse incoming BLE command and push it into the static FIFO queue */
master_status_t master_session_enqueue_ble_raw(master_session_t *ctx, const uint8_t *data, size_t len)
{
    ble_parsed_cmd_t parsed;
    char log_line[MASTER_LOG_BUF_SIZE];

    if (ctx == NULL)
    {
        return MASTER_ERR_INVALID_ARG;
    }

    uint32_t now_ms = hal_time_get_ms();
    ble_parse_status_t pst = ble_cmd_parse(data, len, &parsed);
    if (pst != BLE_PARSE_OK)
    {
        snprintf(log_line, sizeof(log_line),
                 "[%lums][ERROR]  BLE_PARSE REASON=%s",
                 (unsigned long)now_ms,
                 ble_parse_status_str(pst));
        hal_console_log(log_line);
        hal_ble_notify_status(ble_parse_status_str(pst));
        return MASTER_ERR_PARSE_FAILED;
    }

    if (ctx->q_count >= MASTER_CMD_QUEUE_DEPTH)
    {
        snprintf(log_line, sizeof(log_line),
                 "[%lums][WARN]   BUSY (queue full, max=%u)",
                 (unsigned long)now_ms,
                 (unsigned)MASTER_CMD_QUEUE_DEPTH);
        hal_console_log(log_line);
        hal_ble_notify_status("WARN BUSY");
        return MASTER_ERR_QUEUE_FULL;
    }

    ctx->cmd_queue[ctx->q_head] = parsed;
    ctx->q_head = (uint8_t)((ctx->q_head + 1U) % MASTER_CMD_QUEUE_DEPTH);
    ctx->q_count++;
    return MASTER_OK;
}

/* Run one step of the 2-phase SPI Master FSM (IDLE -> TX -> SLAVE_RDY -> RX) */
void master_session_step(master_session_t *ctx)
{
    if (ctx == NULL)
    {
        return;
    }

    uint32_t now_ms = hal_time_get_ms();

    switch (ctx->state)
    {
    case MASTER_ST_IDLE:
        if (ctx->q_count > 0U)
        {
            start_next_request(ctx, now_ms);
        }
        break;

    case MASTER_ST_WAIT_TX_DONE:
        if (hal_spi_master_poll_done())
        {
            hal_spi_master_cs_high();
            ctx->phase_start_ms = now_ms;
            ctx->state = MASTER_ST_WAIT_SLAVE_RDY;
        }
        else if ((uint32_t)(now_ms - ctx->phase_start_ms) >= MASTER_SPI_XFER_TIMEOUT_MS)
        {
            hal_spi_master_cs_high();
            handle_retry_or_fail(ctx, now_ms, "TX_TIMEOUT");
        }
        break;

    case MASTER_ST_WAIT_SLAVE_RDY:
        if (hal_spi_master_is_slave_rdy())
        {
            hal_spi_master_reset_rx_buf();
            hal_spi_master_cs_low();
            if (hal_spi_master_start_read(SPI_PROTO_FIXED_READ_LEN) == HAL_SPI_OK)
            {
                ctx->phase_start_ms = now_ms;
                ctx->state = MASTER_ST_WAIT_RX_DONE;
            }
            else
            {
                hal_spi_master_cs_high();
                handle_retry_or_fail(ctx, now_ms, "READ_START_FAIL");
            }
        }
        else if ((uint32_t)(now_ms - ctx->phase_start_ms) >= MASTER_SLAVE_RDY_TIMEOUT_MS)
        {
            handle_retry_or_fail(ctx, now_ms, "TIMEOUT");
        }
        break;

    case MASTER_ST_WAIT_RX_DONE:
        if (hal_spi_master_poll_done())
        {
            uint8_t b = 0U;
            spi_frame_t resp;
            spi_parse_result_t res = PROTO_PARSE_IN_PROGRESS;

            hal_spi_master_cs_high();
            spi_parser_reset(&ctx->parser);

            /* First byte in Read phase must be SOF (0xA5); 0xFF/0x00 usually means disconnected MISO */
            if (!hal_spi_master_pop_rx_byte(&b) || (b != SPI_PROTO_SOF))
            {
                handle_retry_or_fail(ctx, now_ms, "BAD_SOF");
                break;
            }

            res = spi_parser_feed_byte(&ctx->parser, b, &resp);
            while ((res == PROTO_PARSE_IN_PROGRESS) && hal_spi_master_pop_rx_byte(&b))
            {
                res = spi_parser_feed_byte(&ctx->parser, b, &resp);
            }

            if ((res == PROTO_PARSE_FRAME_OK) &&
                ((resp.type == (uint8_t)SPI_FRAME_ACK) || (resp.type == (uint8_t)SPI_FRAME_NACK)) &&
                (resp.seq == ctx->active_seq))
            {
                handle_valid_response(ctx, &resp, now_ms);
            }
            else
            {
                handle_retry_or_fail(ctx, now_ms, "BAD_FRAME");
            }
        }
        else if ((uint32_t)(now_ms - ctx->phase_start_ms) >= MASTER_SPI_XFER_TIMEOUT_MS)
        {
            hal_spi_master_cs_high();
            handle_retry_or_fail(ctx, now_ms, "RX_TIMEOUT");
        }
        break;

    default:
        ctx->state = MASTER_ST_IDLE;
        break;
    }
}
