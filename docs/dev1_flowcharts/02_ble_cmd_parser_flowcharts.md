# Flowcharts (UML Activity / Rhapsody Style) — `ble_cmd_parser.c`

Module nguồn: `shared/src/ble_cmd_parser.c` | Header: `shared/include/ble_cmd_parser.h`

---

## 1. `is_whitespace_char(ch)` & `to_upper_ascii(ch)`
```mermaid
flowchart TD
    S1(["Start: is_whitespace_char(ch)"])
    D1{"ch la ' ' OR '\t' OR '\r' OR '\n' ?"}
    T1(["Return true"])
    F1(["Return false"])
    S1 --> D1
    D1 -- "Yes" --> T1
    D1 -- "No" --> F1

    S2(["Start: to_upper_ascii(ch)"])
    D2{"'a' <= ch <= 'z' ?"}
    A2["Return ch - ('a' - 'A')"]
    A3["Return ch"]
    S2 --> D2
    D2 -- "Yes" --> A2
    D2 -- "No" --> A3
```

---

## 2. `parse_spd_argument(arg_str, out_cmd)`
```mermaid
flowchart TD
    S(["Start: parse_spd_argument(arg_str, out_cmd)"])
    A1["Bo qua khoang trang thua o dau arg_str"]
    D1{"arg_str[index] == '\0' ?"}
    E_SYN(["Return BLE_PARSE_ERR_SYNTAX"])

    D2{"arg_str la '+' don le ?"}
    A_PLUS["cmd = CMD_STEP_SPEED\npayload_len = 1, payload[0] = +10"]
    E_OK(["Return BLE_PARSE_OK"])

    D3{"arg_str la '-' don le ?"}
    A_MINUS["cmd = CMD_STEP_SPEED\npayload_len = 1, payload[0] = -10"]

    D4{"Bat dau bang '-' ?"}
    A_NEG["Quet cac ky tu so '0'..'9' phia sau '-'"]
    D_NEG{"Co it nhat 1 chu so va ket thuc '\0' ?"}
    E_OOR(["Return BLE_PARSE_ERR_OUT_OF_RANGE"])

    L_DIG{"Con ky tu != '\0' ?"}
    D_ISDIG{"Ky tu trong '0'..'9' ?"}
    A_ACC["has_digits = true\nparsed_value = parsed_value * 10 + (ch - '0')"]
    D_HAS{"has_digits == true ?"}
    D_MAX{"parsed_value > 100 ?"}
    A_SET["cmd = CMD_SET_SPEED\npayload_len = 1, payload[0] = parsed_value"]

    S --> A1 --> D1
    D1 -- "Yes" --> E_SYN
    D1 -- "No" --> D2
    D2 -- "Yes" --> A_PLUS --> E_OK
    D2 -- "No" --> D3
    D3 -- "Yes" --> A_MINUS --> E_OK
    D3 -- "No" --> D4
    D4 -- "Yes (VD: SPD -5)" --> A_NEG --> D_NEG
    D_NEG -- "Yes" --> E_OOR
    D_NEG -- "No" --> E_SYN
    D4 -- "No" --> L_DIG
    L_DIG -- "Yes" --> D_ISDIG
    D_ISDIG -- "No" --> E_SYN
    D_ISDIG -- "Yes" --> A_ACC --> L_DIG
    L_DIG -- "No (het chuoi)" --> D_HAS
    D_HAS -- "No" --> E_SYN
    D_HAS -- "Yes" --> D_MAX
    D_MAX -- "Yes (VD: SPD 150)" --> E_OOR
    D_MAX -- "No" --> A_SET --> E_OK
```

---

## 3. `ble_cmd_parse(data, len, out_cmd)`
```mermaid
flowchart TD
    S(["Start: ble_cmd_parse(data, len, out_cmd)"])
    D1{"out_cmd == NULL ?"}
    E_ARG(["Return BLE_PARSE_ERR_INVALID_ARG"])
    A0["memset(out_cmd, 0)"]
    D2{"data == NULL ?"}
    D3{"len == 0 ?"}
    E_EMP(["Return BLE_PARSE_ERR_EMPTY"])
    D4{"len > 32 (BLE_CMD_MAX_LEN) ?"}
    E_LONG(["Return BLE_PARSE_ERR_TOO_LONG"])

    A1["Chep tung byte data[0..len-1] vao local_buf[33]\n(Chan neu co byte 0x00 xen giua)\nTu gan local_buf[len] = '\0'"]
    D_NUL{"Co byte 0x00 ben trong data ?"}
    E_SYN(["Return BLE_PARSE_ERR_SYNTAX"])

    A2["Cat khoang trang va \r\n o dau (start_idx)"]
    D5{"start_idx >= len (toan khoang trang) ?"}
    A3["Cat khoang trang va \r\n o cuoi (end_idx)\nChuyen toan bo sang chu IN HOA"]

    D_PING{"cmd_str == 'PING' ?"}
    A_PING["cmd = CMD_PING, len = 0"]
    D_STOP{"cmd_str == 'STOP' ?"}
    A_STOP["cmd = CMD_STOP, len = 0"]
    D_STAT{"cmd_str == 'STAT' ?"}
    A_STAT["cmd = CMD_GET_STAT, len = 0"]
    D_SPD{"Bat dau bang 'SPD' + khoang trang ?"}
    C_SPD["Return parse_spd_argument(&cmd_str[4], out_cmd)"]
    E_OK(["Return BLE_PARSE_OK"])

    S --> D1
    D1 -- "Yes" --> E_ARG
    D1 -- "No" --> A0 --> D2
    D2 -- "Yes" --> E_ARG
    D2 -- "No" --> D3
    D3 -- "Yes" --> E_EMP
    D3 -- "No" --> D4
    D4 -- "Yes" --> E_LONG
    D4 -- "No" --> A1 --> D_NUL
    D_NUL -- "Yes" --> E_SYN
    D_NUL -- "No" --> A2 --> D5
    D5 -- "Yes" --> E_EMP
    D5 -- "No" --> A3 --> D_PING
    D_PING -- "Yes" --> A_PING --> E_OK
    D_PING -- "No" --> D_STOP
    D_STOP -- "Yes" --> A_STOP --> E_OK
    D_STOP -- "No" --> D_STAT
    D_STAT -- "Yes" --> A_STAT --> E_OK
    D_STAT -- "No" --> D_SPD
    D_SPD -- "Yes" --> C_SPD
    D_SPD -- "No" --> E_SYN
```

---

## 4. `ble_parse_status_str(status)`
```mermaid
flowchart TD
    S(["Start: ble_parse_status_str(status)"])
    SW{"switch (status)"}
    R["BLE_PARSE_OK -> 'OK'\nERR_EMPTY -> 'ERR_EMPTY'\nERR_TOO_LONG -> 'ERR_TOO_LONG'\nERR_SYNTAX -> 'ERR_SYNTAX'\nERR_OUT_OF_RANGE -> 'ERR_OUT_OF_RANGE'\nERR_INVALID_ARG -> 'ERR_INVALID_ARG'\ndefault -> 'ERR_UNKNOWN'"]
    E(["Return const char *"])
    S --> SW --> R --> E
```
