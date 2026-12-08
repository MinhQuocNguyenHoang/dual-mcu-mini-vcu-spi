# Flowcharts (UML Activity / Rhapsody Style) — `spi_proto.c`

Module nguồn: `shared/src/spi_proto.c` | Header: `shared/include/spi_proto.h`
Quy ước hình khối (tương đương IBM Rhapsody Activity Diagram):
- `(["Start / End"])`: Điểm bắt đầu / kết thúc hàm
- `["Action"]`: Khối xử lý / gán biến / gọi hàm
- `{"Decision?"}`: Khối rẽ nhánh điều kiện (`Yes` / `No`)

---

## 1. `crc16_update_byte(current_crc, data_byte)`
```mermaid
flowchart TD
    S(["Start: crc16_update_byte(current_crc, data_byte)"])
    A1["crc = current_crc XOR (data_byte << 8)"]
    A2["bit_index = 0"]
    D1{"bit_index < 8 ?"}
    D2{"(crc & 0x8000) != 0 ?"}
    A3["crc = (crc << 1) XOR 0x1021"]
    A4["crc = crc << 1"]
    A5["bit_index++"]
    E(["Return crc"])

    S --> A1 --> A2 --> D1
    D1 -- "Yes" --> D2
    D2 -- "Yes (MSB = 1)" --> A3 --> A5
    D2 -- "No (MSB = 0)" --> A4 --> A5
    A5 --> D1
    D1 -- "No (du 8 bit)" --> E
```

---

## 2. `spi_proto_crc16(buf, len)`
```mermaid
flowchart TD
    S(["Start: spi_proto_crc16(buf, len)"])
    A1["crc = 0xFFFF (SPI_CRC16_INIT)"]
    D1{"buf == NULL OR len == 0 ?"}
    E1(["Return 0xFFFF"])
    A2["byte_index = 0"]
    D2{"byte_index < len ?"}
    A3["crc = crc16_update_byte(crc, buf[byte_index])"]
    A4["byte_index++"]
    E2(["Return crc"])

    S --> A1 --> D1
    D1 -- "Yes" --> E1
    D1 -- "No" --> A2 --> D2
    D2 -- "Yes" --> A3 --> A4 --> D2
    D2 -- "No" --> E2
```

---

## 3. `spi_proto_encode(frame, out_buf, out_cap)`
```mermaid
flowchart TD
    S(["Start: spi_proto_encode(frame, out_buf, out_cap)"])
    D1{"frame == NULL OR out_buf == NULL ?"}
    E0(["Return 0 (Loi tham so)"])
    D2{"frame->len > 32 ?"}
    A1["total_frame_len = 7 + frame->len"]
    D3{"out_cap < total_frame_len ?"}
    A2["Ghi Header 5 byte:\nout_buf[0] = 0xA5 (SOF)\nout_buf[1] = (ver<<4) | type\nout_buf[2] = seq\nout_buf[3] = cmd\nout_buf[4] = len"]
    D4{"frame->len > 0 ?"}
    A3["memcpy(out_buf[5..], frame->payload, len)"]
    A4["Tinh CRC-16 tu out_buf[0 .. 5+len-1]"]
    A5["Ghi CRC Big-Endian:\nout_buf[5+len]   = crc >> 8\nout_buf[5+len+1] = crc & 0xFF"]
    E1(["Return total_frame_len"])

    S --> D1
    D1 -- "Yes" --> E0
    D1 -- "No" --> D2
    D2 -- "Yes" --> E0
    D2 -- "No" --> A1 --> D3
    D3 -- "Yes" --> E0
    D3 -- "No" --> A2 --> D4
    D4 -- "Yes" --> A3 --> A4
    D4 -- "No" --> A4
    A4 --> A5 --> E1
```

---

## 4. `spi_parser_init(parser)` & `spi_parser_reset(parser)`
```mermaid
flowchart TD
    S1(["Start: spi_parser_init(parser)"])
    C1["Goi spi_parser_reset(parser)"]
    E1(["End"])
    S1 --> C1 --> E1

    S2(["Start: spi_parser_reset(parser)"])
    D1{"parser == NULL ?"}
    E2(["Return"])
    A1["memset(parser, 0, sizeof(*parser))"]
    A2["parser->state = PARSER_ST_WAIT_SOF\nparser->calc_crc = 0xFFFF"]
    E3(["End"])

    S2 --> D1
    D1 -- "Yes" --> E2
    D1 -- "No" --> A1 --> A2 --> E3
```

---

## 5. `spi_parser_feed_byte(parser, byte, out_frame)` (FSM-001)
```mermaid
flowchart TD
    S(["Start: spi_parser_feed_byte(parser, byte, out_frame)"])
    D0{"parser == NULL OR out_frame == NULL ?"}
    E_ARG(["Return PROTO_PARSE_ERR_INVALID_ARG"])
    SW{"switch (parser->state)"}

    ST_SOF{"WAIT_SOF:\nbyte == 0xA5 ?"}
    A_SOF["Xoa frame tam, payload_idx = 0\ncalc_crc = crc_update(0xFFFF, 0xA5)\nstate = VER_TYPE"]

    ST_VT{"VER_TYPE:\nver == 1 AND type in 1..3 ?"}
    A_VT_OK["Luu ver, type; cap nhat calc_crc\nstate = SEQ"]
    A_VT_ERR["spi_parser_reset(parser)"]
    E_VER(["Return PROTO_PARSE_ERR_BAD_VER"])

    A_SEQ["SEQ: Luu seq, cap nhat calc_crc\nstate = CMD"]
    A_CMD["CMD: Luu cmd, cap nhat calc_crc\nstate = LEN"]

    ST_LEN{"LEN:\nbyte > 32 ?"}
    A_LEN_ERR["spi_parser_reset(parser)"]
    E_LEN(["Return PROTO_PARSE_ERR_BAD_LEN"])
    D_LEN0{"byte == 0 ?"}
    A_LEN0["Luu len=0, cap nhat calc_crc\nstate = CRC_HI"]
    A_LENN["Luu len=byte, payload_idx=0\ncap nhat calc_crc; state = PAYLOAD"]

    A_PAY["PAYLOAD: payload[idx++] = byte\ncap nhat calc_crc"]
    D_PAY{"payload_idx >= len ?"}
    A_PAY_NEXT["state = CRC_HI"]

    A_CHI["CRC_HI: rx_crc = byte << 8\nstate = CRC_LO"]

    A_CLO["CRC_LO: received_crc = rx_crc | byte"]
    D_CRC{"received_crc == calc_crc ?"}
    A_OK["*out_frame = parser->frame\nspi_parser_reset(parser)"]
    E_OK(["Return PROTO_PARSE_FRAME_OK"])
    A_BAD["spi_parser_reset(parser)"]
    E_CRC(["Return PROTO_PARSE_ERR_BAD_CRC"])

    E_PROG(["Return PROTO_PARSE_IN_PROGRESS"])

    S --> D0
    D0 -- "Yes" --> E_ARG
    D0 -- "No" --> SW

    SW -- "WAIT_SOF" --> ST_SOF
    ST_SOF -- "Yes" --> A_SOF --> E_PROG
    ST_SOF -- "No (bo qua rac)" --> E_PROG

    SW -- "VER_TYPE" --> ST_VT
    ST_VT -- "Yes" --> A_VT_OK --> E_PROG
    ST_VT -- "No" --> A_VT_ERR --> E_VER

    SW -- "SEQ" --> A_SEQ --> E_PROG
    SW -- "CMD" --> A_CMD --> E_PROG

    SW -- "LEN" --> ST_LEN
    ST_LEN -- "Yes" --> A_LEN_ERR --> E_LEN
    ST_LEN -- "No" --> D_LEN0
    D_LEN0 -- "Yes" --> A_LEN0 --> E_PROG
    D_LEN0 -- "No" --> A_LENN --> E_PROG

    SW -- "PAYLOAD" --> A_PAY --> D_PAY
    D_PAY -- "Yes" --> A_PAY_NEXT --> E_PROG
    D_PAY -- "No" --> E_PROG

    SW -- "CRC_HI" --> A_CHI --> E_PROG

    SW -- "CRC_LO" --> A_CLO --> D_CRC
    D_CRC -- "Yes" --> A_OK --> E_OK
    D_CRC -- "No" --> A_BAD --> E_CRC
```

---

## 6. `spi_cmd_str(cmd)` & `spi_nack_err_str(err)`
```mermaid
flowchart TD
    S1(["Start: spi_cmd_str(cmd)"])
    SW1{"switch (cmd)"}
    R1["0x01 -> 'PING'\n0x02 -> 'SET_SPEED'\n0x03 -> 'STEP_SPEED'\n0x04 -> 'STOP'\n0x05 -> 'GET_STAT'\ndefault -> 'UNKNOWN_CMD'"]
    E1(["Return const char *"])
    S1 --> SW1 --> R1 --> E1

    S2(["Start: spi_nack_err_str(err)"])
    SW2{"switch (err)"}
    R2["0x00 -> 'NONE'\n0x01 -> 'ERR_CRC'\n0x02 -> 'ERR_UNSUPPORTED_VER'\n0x03 -> 'ERR_UNKNOWN_CMD'\n0x04 -> 'ERR_INVALID_LEN'\n0x05 -> 'ERR_OUT_OF_RANGE'\n0x06 -> 'ERR_BUSY'\n0x07 -> 'ERR_EXEC_FAILED'\ndefault -> 'ERR_UNKNOWN'"]
    E2(["Return const char *"])
    S2 --> SW2 --> R2 --> E2
```
