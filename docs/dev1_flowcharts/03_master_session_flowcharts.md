# Flowcharts (UML Activity / Rhapsody Style) — `master_session.c`

Module nguồn: `shared/src/master_session.c` | Header: `shared/include/master_session.h`

---

## 1. `master_session_init(ctx)`
```mermaid
flowchart TD
    S(["Start: master_session_init(ctx)"])
    D1{"ctx == NULL ?"}
    E_ERR(["Return MASTER_ERR_INVALID_ARG"])
    A1["memset(ctx, 0, sizeof(*ctx))"]
    A2["ctx->state = MASTER_ST_IDLE\nspi_parser_init(&ctx->parser)"]
    E_OK(["Return MASTER_OK"])

    S --> D1
    D1 -- "Yes" --> E_ERR
    D1 -- "No" --> A1 --> A2 --> E_OK
```

---

## 2. `master_session_enqueue_ble_raw(ctx, data, len)`
```mermaid
flowchart TD
    S(["Start: master_session_enqueue_ble_raw(ctx, data, len)"])
    D1{"ctx == NULL ?"}
    E_ARG(["Return MASTER_ERR_INVALID_ARG"])
    A1["now_ms = hal_time_get_ms()\nparse_status = ble_cmd_parse(data, len, &parsed_cmd)"]
    D2{"parse_status != BLE_PARSE_OK ?"}
    A_PERR["In Console: [now][ERROR] BLE_PARSE REASON=...\nGui BLE Notify ma loi"]
    E_PARSE(["Return MASTER_ERR_PARSE_FAILED"])
    D3{"ctx->q_count >= 4 (Queue day) ?"}
    A_FULL["In Console: [now][WARN] BUSY (queue full)\nGui BLE Notify: WARN BUSY"]
    E_FULL(["Return MASTER_ERR_QUEUE_FULL"])
    A_ENQ["cmd_queue[q_head] = parsed_cmd\nq_head = (q_head + 1) % 4\nq_count++"]
    E_OK(["Return MASTER_OK"])

    S --> D1
    D1 -- "Yes" --> E_ARG
    D1 -- "No" --> A1 --> D2
    D2 -- "Yes" --> A_PERR --> E_PARSE
    D2 -- "No" --> D3
    D3 -- "Yes" --> A_FULL --> E_FULL
    D3 -- "No" --> A_ENQ --> E_OK
```

---

## 3. `start_write_transaction(ctx, now_ms)` & `start_next_request(ctx, now_ms)`
```mermaid
flowchart TD
    S(["Start: start_next_request(ctx, now_ms)"])
    A1["Pop active_cmd tu cmd_queue[q_tail]\nq_tail = (q_tail + 1) % 4; q_count--"]
    A2["active_seq = next_seq++\nretry_count = 0; tx_start_ms = now_ms"]
    A3["Tao spi_frame_t (VER=1, TYPE=REQ, SEQ, CMD, LEN, PAYLOAD)\ntx_len = spi_proto_encode(&req_frame, tx_buf)"]
    D1{"tx_len == 0 ?"}
    A_EENC["In [ERROR] ENCODE_FAILED\nstate = MASTER_ST_IDLE"]
    E_END(["End"])
    A4["In Console: [now][TX_REQ] SEQ=... CMD=... LEN=..."]
    A5["start_write_transaction:\nhal_spi_master_cs_low() (>= 50 us)\nspi_status = hal_spi_master_start_write(tx_buf, tx_len)"]
    D2{"spi_status == HAL_SPI_OK ?"}
    A_OK["phase_start_ms = now_ms\nstate = MASTER_ST_WAIT_TX_DONE"]
    A_FAIL["hal_spi_master_cs_high()\nphase_start_ms = now_ms\nstate = MASTER_ST_WAIT_TX_DONE"]

    S --> A1 --> A2 --> A3 --> D1
    D1 -- "Yes" --> A_EENC --> E_END
    D1 -- "No" --> A4 --> A5 --> D2
    D2 -- "Yes" --> A_OK --> E_END
    D2 -- "No" --> A_FAIL --> E_END
```

---

## 4. `handle_retry_or_fail(ctx, now_ms, reason)`
```mermaid
flowchart TD
    S(["Start: handle_retry_or_fail(ctx, now_ms, reason)"])
    D1{"ctx->retry_count < 2 (MASTER_MAX_RETRIES) ?"}
    A1["ctx->retry_count++\nIn Console: [now][RETRY] SEQ=active_seq ATTEMPT=x/3 REASON=..."]
    A2["Goi start_write_transaction(ctx, now_ms)\n(Gui lai tx_buf cu -> GIU NGUYEN active_seq!)"]
    A3["In Console: [now][ERROR] SEQ=active_seq CMD=... REASON=...\nGui BLE Notify: ERR <reason>"]
    A4["ctx->state = MASTER_ST_IDLE"]
    E(["End"])

    S --> D1
    D1 -- "Yes (con luot Retry)" --> A1 --> A2 --> E
    D1 -- "No (het 3 lan thu)" --> A3 --> A4 --> E
```

---

## 5. `handle_valid_response(ctx, resp, now_ms)`
```mermaid
flowchart TD
    S(["Start: handle_valid_response(ctx, resp, now_ms)"])
    A1["rtt_ms = (uint32_t)(now_ms - ctx->tx_start_ms)"]
    D1{"resp->type == SPI_FRAME_NACK ?"}
    A_NACK["Lay err_code = resp->payload[0]\nIn Console: [now][ERROR] ... STATUS=NACK REASON=...\nGui BLE Notify: NACK <err>"]
    SW{"switch (resp->cmd) [ACK]"}
    A_PING["In [RESULT] CMD=PING STATUS=ACK MAGIC=0x55 RTT=...\nBLE Notify: OK PING"]
    A_SPD["In [RESULT] CMD=SET/STEP_SPEED CUR=..% TGT=..% RTT=...\nBLE Notify: OK SPD CUR=..% TGT=..%"]
    A_STOP["In [RESULT] CMD=STOP CUR=0% STATE=STOP RTT=...\nBLE Notify: OK STOP"]
    A_STAT["In [STAT] CUR=..% TGT=..% STATE=.. RX_OK=.. RX_ERR=.. RTT=...\nBLE Notify: STAT CUR=..% TGT=..% STATE"]
    E(["End"])

    S --> A1 --> D1
    D1 -- "Yes" --> A_NACK --> E
    D1 -- "No (ACK)" --> SW
    SW -- "CMD_PING" --> A_PING --> E
    SW -- "CMD_SET_SPEED / STEP_SPEED" --> A_SPD --> E
    SW -- "CMD_STOP" --> A_STOP --> E
    SW -- "CMD_GET_STAT" --> A_STAT --> E
```

---

## 6. `master_session_step(ctx)` (FSM-002 — Hàm cốt lõi điều phối SPI 2-pha)
```mermaid
flowchart TD
    S(["Start: master_session_step(ctx)"])
    D0{"ctx == NULL ?"}
    E(["End"])
    A0["now_ms = hal_time_get_ms()"]
    SW{"switch (ctx->state)"}

    %% IDLE
    D_IDLE{"ctx->q_count > 0 ?"}
    A_IDLE["start_next_request(ctx, now_ms)"]

    %% WAIT_TX_DONE
    D_TX_DONE{"hal_spi_master_poll_done() ?"}
    A_TX_OK["hal_spi_master_cs_high()\nphase_start_ms = now_ms\nstate = MASTER_ST_WAIT_SLAVE_RDY"]
    D_TX_TO{"(now_ms - phase_start_ms) >= 50 ms ?"}
    A_TX_TO["hal_spi_master_cs_high()\nhandle_retry_or_fail(ctx, now_ms, 'TX_TIMEOUT')"]

    %% WAIT_SLAVE_RDY
    D_RDY{"hal_spi_master_is_slave_rdy() == true ?"}
    A_RDY["reset_rx_buf(); cs_low() (>=50us)\nstatus = start_read(16)"]
    D_RDY_OK{"status == HAL_SPI_OK ?"}
    A_RDY_NEXT["phase_start_ms = now_ms\nstate = MASTER_ST_WAIT_RX_DONE"]
    A_RDY_FAIL["cs_high()\nhandle_retry_or_fail('READ_START_FAIL')"]
    D_RDY_TO{"(now_ms - phase_start_ms) >= 300 ms ?"}
    A_RDY_TO["handle_retry_or_fail(ctx, now_ms, 'TIMEOUT')"]

    %% WAIT_RX_DONE
    D_RX_DONE{"hal_spi_master_poll_done() ?"}
    A_RX_CS["hal_spi_master_cs_high()\nspi_parser_reset(&ctx->parser)"]
    D_SOF{"Pop byte[0] thanh cong AND byte[0] == 0xA5 ?"}
    A_BAD_SOF["handle_retry_or_fail(ctx, now_ms, 'BAD_SOF')"]
    A_FEED["Nap byte[0] va cac byte con lai trong RX RB\nvao spi_parser_feed_byte()"]
    D_VALID{"FRAME_OK AND (ACK hoac NACK)\nAND resp.seq == active_seq ?"}
    A_VOK["handle_valid_response(ctx, &resp_frame, now_ms)\nstate = MASTER_ST_IDLE"]
    A_VBAD["handle_retry_or_fail(ctx, now_ms, 'BAD_FRAME')"]
    D_RX_TO{"(now_ms - phase_start_ms) >= 50 ms ?"}
    A_RX_TO["hal_spi_master_cs_high()\nhandle_retry_or_fail(ctx, now_ms, 'RX_TIMEOUT')"]

    S --> D0
    D0 -- "Yes" --> E
    D0 -- "No" --> A0 --> SW

    SW -- "IDLE" --> D_IDLE
    D_IDLE -- "Yes" --> A_IDLE --> E
    D_IDLE -- "No" --> E

    SW -- "WAIT_TX_DONE" --> D_TX_DONE
    D_TX_DONE -- "Yes" --> A_TX_OK --> E
    D_TX_DONE -- "No" --> D_TX_TO
    D_TX_TO -- "Yes" --> A_TX_TO --> E
    D_TX_TO -- "No" --> E

    SW -- "WAIT_SLAVE_RDY" --> D_RDY
    D_RDY -- "Yes" --> A_RDY --> D_RDY_OK
    D_RDY_OK -- "Yes" --> A_RDY_NEXT --> E
    D_RDY_OK -- "No" --> A_RDY_FAIL --> E
    D_RDY -- "No" --> D_RDY_TO
    D_RDY_TO -- "Yes" --> A_RDY_TO --> E
    D_RDY_TO -- "No" --> E

    SW -- "WAIT_RX_DONE" --> D_RX_DONE
    D_RX_DONE -- "Yes" --> A_RX_CS --> D_SOF
    D_SOF -- "No (dut MISO)" --> A_BAD_SOF --> E
    D_SOF -- "Yes" --> A_FEED --> D_VALID
    D_VALID -- "Yes" --> A_VOK --> E
    D_VALID -- "No" --> A_VBAD --> E
    D_RX_DONE -- "No" --> D_RX_TO
    D_RX_TO -- "Yes" --> A_RX_TO --> E
    D_RX_TO -- "No" --> E
```
