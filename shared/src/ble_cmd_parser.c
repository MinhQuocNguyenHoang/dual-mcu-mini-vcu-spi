#include "ble_cmd_parser.h"

#include <string.h>

/*
 * Ham noi bo: Kiem tra ky tu co phai khoang trang hoac ky tu xuong dong hay khong.
 */
static bool is_whitespace_char(char ch)
{
    if ((ch == ' ') || (ch == '\t') || (ch == '\r') || (ch == '\n')) {
        return true;
    }
    return false;
}

/*
 * Ham noi bo: Chuyen chu cai thuong ASCII ('a'..'z') thanh chu in hoa ('A'..'Z').
 */
static char to_upper_ascii(char ch)
{
    if ((ch >= 'a') && (ch <= 'z')) {
        return (char)(ch - ('a' - 'A'));
    }
    return ch;
}

/*
 * Ham noi bo: Phan tich tham so phia sau tu khoa "SPD "
 * Ho tro:
 *   - "+"       -> CMD_STEP_SPEED (+10)
 *   - "-"       -> CMD_STEP_SPEED (-10)
 *   - "<0..100>"-> CMD_SET_SPEED (gia tri 0..100)
 *   - So am (VD "-5") hoac > 100 (VD "150") -> BLE_PARSE_ERR_OUT_OF_RANGE
 *   - Ky tu khong hop le (VD "abc")         -> BLE_PARSE_ERR_SYNTAX
 */
static ble_parse_status_t parse_spd_argument(const char *arg_str, ble_parsed_cmd_t *out_cmd)
{
    size_t index = 0U;
    uint32_t parsed_value = 0U;
    bool has_digits = false;

    /* Bo qua cac khoang trang thua giua "SPD" va tham so */
    while ((arg_str[index] != '\0') && is_whitespace_char(arg_str[index])) {
        index++;
    }

    /* Neu sau "SPD" khong co tham so nao -> sai cu phap */
    if (arg_str[index] == '\0') {
        return BLE_PARSE_ERR_SYNTAX;
    }

    /* Truong hop 1: "SPD +" (tang 10%) */
    if ((arg_str[index] == '+') && (arg_str[index + 1U] == '\0')) {
        out_cmd->cmd         = CMD_STEP_SPEED;
        out_cmd->payload_len = 1U;
        out_cmd->payload[0]  = (uint8_t)((int8_t)BLE_CMD_STEP_DELTA);
        return BLE_PARSE_OK;
    }

    /* Truong hop 2: "SPD -" (giam 10%) */
    if ((arg_str[index] == '-') && (arg_str[index + 1U] == '\0')) {
        out_cmd->cmd         = CMD_STEP_SPEED;
        out_cmd->payload_len = 1U;
        out_cmd->payload[0]  = (uint8_t)((int8_t)(-BLE_CMD_STEP_DELTA));
        return BLE_PARSE_OK;
    }

    /* Truong hop 3: So am kieu "SPD -5" -> bao loi ngoai bien (OUT_OF_RANGE) */
    if (arg_str[index] == '-') {
        index++;
        while ((arg_str[index] >= '0') && (arg_str[index] <= '9')) {
            has_digits = true;
            index++;
        }
        if (has_digits && (arg_str[index] == '\0')) {
            return BLE_PARSE_ERR_OUT_OF_RANGE;
        }
        return BLE_PARSE_ERR_SYNTAX;
    }

    /* Truong hop 4: So nguyen khong am "SPD <0..100>" */
    while (arg_str[index] != '\0') {
        char current_ch = arg_str[index];
        if ((current_ch < '0') || (current_ch > '9')) {
            return BLE_PARSE_ERR_SYNTAX;
        }

        has_digits = true;
        if (parsed_value <= 1000U) {
            parsed_value = (parsed_value * 10U) + (uint32_t)(current_ch - '0');
        }
        index++;
    }

    if (!has_digits) {
        return BLE_PARSE_ERR_SYNTAX;
    }

    if (parsed_value > 100U) {
        return BLE_PARSE_ERR_OUT_OF_RANGE;
    }

    out_cmd->cmd         = CMD_SET_SPEED;
    out_cmd->payload_len = 1U;
    out_cmd->payload[0]  = (uint8_t)parsed_value;
    return BLE_PARSE_OK;
}

/*
 * Phan tich mang byte lenh UTF-8 tho nhan tu BLE GATT Write.
 * LUU Y QUAN TRONG: data KHONG dam bao co ky tu '\0' o cuoi,
 * nen tuyet doi khong duoc goi strlen/strcmp truc tiep len data!
 */
ble_parse_status_t ble_cmd_parse(const uint8_t *data, size_t len, ble_parsed_cmd_t *out_cmd)
{
    char local_buf[BLE_CMD_MAX_LEN + 1U];
    size_t start_idx = 0U;
    size_t end_idx = 0U;
    size_t trimmed_len = 0U;
    size_t i = 0U;
    const char *cmd_str = NULL;

    /* 1. Kiem tra tham so dau vao */
    if (out_cmd == NULL) {
        return BLE_PARSE_ERR_INVALID_ARG;
    }

    (void)memset(out_cmd, 0, sizeof(*out_cmd));

    if (data == NULL) {
        return BLE_PARSE_ERR_INVALID_ARG;
    }

    if (len == 0U) {
        return BLE_PARSE_ERR_EMPTY;
    }

    if (len > BLE_CMD_MAX_LEN) {
        return BLE_PARSE_ERR_TOO_LONG;
    }

    /* 2. Chep an toan vao mang cuc bo va tu them '\0' o cuoi */
    for (i = 0U; i < len; i++) {
        if (data[i] == 0U) {
            /* Khong chap nhan ky tu NUL xen giua chuoi lenh */
            return BLE_PARSE_ERR_SYNTAX;
        }
        local_buf[i] = (char)data[i];
    }
    local_buf[len] = '\0';

    /* 3. Cat khoang trang va \r\n o dau chuoi */
    start_idx = 0U;
    while ((start_idx < len) && is_whitespace_char(local_buf[start_idx])) {
        start_idx++;
    }

    /* Neu toan bo la khoang trang -> bao rong */
    if (start_idx >= len) {
        return BLE_PARSE_ERR_EMPTY;
    }

    /* 4. Cat khoang trang va \r\n o cuoi chuoi */
    end_idx = len;
    while ((end_idx > start_idx) && is_whitespace_char(local_buf[end_idx - 1U])) {
        end_idx--;
    }
    local_buf[end_idx] = '\0';
    trimmed_len = end_idx - start_idx;

    /* 5. Chuyen toan bo sang chu IN HOA de khong phan biet hoa/thuong */
    for (i = start_idx; i < end_idx; i++) {
        local_buf[i] = to_upper_ascii(local_buf[i]);
    }
    cmd_str = &local_buf[start_idx];

    /* 6. So khop 5 nhom lenh cua Spec V1.1 */
    if (strcmp(cmd_str, "PING") == 0) {
        out_cmd->cmd         = CMD_PING;
        out_cmd->payload_len = 0U;
        return BLE_PARSE_OK;
    }

    if (strcmp(cmd_str, "STOP") == 0) {
        out_cmd->cmd         = CMD_STOP;
        out_cmd->payload_len = 0U;
        return BLE_PARSE_OK;
    }

    if (strcmp(cmd_str, "STAT") == 0) {
        out_cmd->cmd         = CMD_GET_STAT;
        out_cmd->payload_len = 0U;
        return BLE_PARSE_OK;
    }

    /* Lenh SPD bat buoc phai co khoang trang phia sau "SPD" (VD: "SPD 60", "SPD +") */
    if ((trimmed_len >= 4U) &&
        (cmd_str[0] == 'S') &&
        (cmd_str[1] == 'P') &&
        (cmd_str[2] == 'D') &&
        is_whitespace_char(cmd_str[3])) {
        return parse_spd_argument(&cmd_str[4], out_cmd);
    }

    return BLE_PARSE_ERR_SYNTAX;
}

/*
 * Chuyen ma loi parse BLE sang chuoi de in ra Console.
 */
const char *ble_parse_status_str(ble_parse_status_t status)
{
    switch (status) {
        case BLE_PARSE_OK:
            return "OK";
        case BLE_PARSE_ERR_EMPTY:
            return "ERR_EMPTY";
        case BLE_PARSE_ERR_TOO_LONG:
            return "ERR_TOO_LONG";
        case BLE_PARSE_ERR_SYNTAX:
            return "ERR_SYNTAX";
        case BLE_PARSE_ERR_OUT_OF_RANGE:
            return "ERR_OUT_OF_RANGE";
        case BLE_PARSE_ERR_INVALID_ARG:
            return "ERR_INVALID_ARG";
        default:
            return "ERR_UNKNOWN";
    }
}
