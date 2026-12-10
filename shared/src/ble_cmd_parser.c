#include "ble_cmd_parser.h"

#include <string.h>

static bool is_ws(char c)
{
    return (c == ' ') || (c == '\t') || (c == '\r') || (c == '\n');
}

static char to_upper(char c)
{
    if ((c >= 'a') && (c <= 'z'))
    {
        return (char)(c - ('a' - 'A'));
    }
    return c;
}

static const char *skip_ws(const char *s)
{
    while ((*s != '\0') && is_ws(*s))
    {
        s++;
    }
    return s;
}

/* Parse unsigned integer within [min_val, max_val]; negative numbers return OUT_OF_RANGE */
static ble_parse_status_t parse_uint_in_range(const char *s,
                                              uint32_t min_val,
                                              uint32_t max_val,
                                              uint32_t *out_val)
{
    s = skip_ws(s);
    if (*s == '\0')
    {
        return BLE_PARSE_ERR_SYNTAX;
    }

    if (*s == '-')
    {
        s++;
        bool digits = false;
        while ((*s >= '0') && (*s <= '9'))
        {
            digits = true;
            s++;
        }
        return (digits && (*s == '\0')) ? BLE_PARSE_ERR_OUT_OF_RANGE : BLE_PARSE_ERR_SYNTAX;
    }

    uint32_t val = 0U;
    bool digits = false;
    while (*s != '\0')
    {
        if ((*s < '0') || (*s > '9'))
        {
            return BLE_PARSE_ERR_SYNTAX;
        }
        digits = true;
        if (val <= 100000U)
        {
            val = (val * 10U) + (uint32_t)(*s - '0');
        }
        s++;
    }

    if (!digits)
    {
        return BLE_PARSE_ERR_SYNTAX;
    }
    if ((val < min_val) || (val > max_val))
    {
        return BLE_PARSE_ERR_OUT_OF_RANGE;
    }

    *out_val = val;
    return BLE_PARSE_OK;
}

/* Handle "TH <10..80>", "TH +", and "TH -" */
static ble_parse_status_t parse_th_arg(const char *arg, ble_parsed_cmd_t *out_cmd)
{
    arg = skip_ws(arg);
    if (*arg == '\0')
    {
        return BLE_PARSE_ERR_SYNTAX;
    }

    if ((arg[0] == '+') && (arg[1] == '\0'))
    {
        out_cmd->cmd = CMD_STEP_THRESH;
        out_cmd->payload_len = 1U;
        out_cmd->payload[0] = (uint8_t)((int8_t)BLE_THRESH_STEP_DELTA);
        return BLE_PARSE_OK;
    }

    if ((arg[0] == '-') && (arg[1] == '\0'))
    {
        out_cmd->cmd = CMD_STEP_THRESH;
        out_cmd->payload_len = 1U;
        out_cmd->payload[0] = (uint8_t)((int8_t)(-BLE_THRESH_STEP_DELTA));
        return BLE_PARSE_OK;
    }

    uint32_t thresh = 0U;
    ble_parse_status_t st = parse_uint_in_range(arg, BLE_THRESH_MIN_C, BLE_THRESH_MAX_C, &thresh);
    if (st != BLE_PARSE_OK)
    {
        return st;
    }

    out_cmd->cmd = CMD_SET_THRESH;
    out_cmd->payload_len = 1U;
    out_cmd->payload[0] = (uint8_t)thresh;
    return BLE_PARSE_OK;
}

/* Handle "RATE <500..10000>" (ms), packed big-endian for SPI payload */
static ble_parse_status_t parse_rate_arg(const char *arg, ble_parsed_cmd_t *out_cmd)
{
    uint32_t rate_ms = 0U;
    ble_parse_status_t st = parse_uint_in_range(arg, BLE_RATE_MIN_MS, BLE_RATE_MAX_MS, &rate_ms);
    if (st != BLE_PARSE_OK)
    {
        return st;
    }

    /* Snap to 100ms steps so CMD_GET_STAT can encode sample rate in a single byte */
    rate_ms = ((rate_ms + 50U) / 100U) * 100U;
    if (rate_ms < BLE_RATE_MIN_MS)
    {
        rate_ms = BLE_RATE_MIN_MS;
    }
    else if (rate_ms > BLE_RATE_MAX_MS)
    {
        rate_ms = BLE_RATE_MAX_MS;
    }

    out_cmd->cmd = CMD_SET_RATE;
    out_cmd->payload_len = 2U;
    out_cmd->payload[0] = (uint8_t)((rate_ms >> 8) & 0xFFU);
    out_cmd->payload[1] = (uint8_t)(rate_ms & 0xFFU);
    return BLE_PARSE_OK;
}

static ble_parse_status_t parse_led_arg(const char *arg, ble_parsed_cmd_t *out_cmd)
{
    arg = skip_ws(arg);

    if (strcmp(arg, "OFF") == 0)
    {
        out_cmd->payload[0] = (uint8_t)SPI_LED_MODE_OFF;
    }
    else if (strcmp(arg, "ON") == 0)
    {
        out_cmd->payload[0] = (uint8_t)SPI_LED_MODE_ON;
    }
    else if (strcmp(arg, "AUTO") == 0)
    {
        out_cmd->payload[0] = (uint8_t)SPI_LED_MODE_AUTO;
    }
    else
    {
        return BLE_PARSE_ERR_SYNTAX;
    }

    out_cmd->cmd = CMD_SET_LED;
    out_cmd->payload_len = 1U;
    return BLE_PARSE_OK;
}

/* Handle "TEST CRC|IDEMP|NOISE|VER|CMD|BURST [N]" */
static ble_parse_status_t parse_test_arg(const char *arg, ble_parsed_cmd_t *out_cmd)
{
    arg = skip_ws(arg);

    if (strcmp(arg, "CRC") == 0)
    {
        out_cmd->cmd = CMD_PING;
        out_cmd->test_kind = BLE_TEST_CRC;
        return BLE_PARSE_OK;
    }
    if (strcmp(arg, "IDEMP") == 0)
    {
        out_cmd->cmd = CMD_STEP_THRESH;
        out_cmd->payload_len = 1U;
        out_cmd->payload[0] = (uint8_t)((int8_t)BLE_THRESH_STEP_DELTA);
        out_cmd->test_kind = BLE_TEST_IDEMP;
        return BLE_PARSE_OK;
    }
    if (strcmp(arg, "NOISE") == 0)
    {
        out_cmd->cmd = CMD_PING;
        out_cmd->test_kind = BLE_TEST_NOISE;
        return BLE_PARSE_OK;
    }
    if (strcmp(arg, "VER") == 0)
    {
        out_cmd->cmd = CMD_PING;
        out_cmd->test_kind = BLE_TEST_VER;
        return BLE_PARSE_OK;
    }
    if (strcmp(arg, "CMD") == 0)
    {
        out_cmd->cmd = CMD_PING;
        out_cmd->test_kind = BLE_TEST_CMD;
        return BLE_PARSE_OK;
    }
    if (strcmp(arg, "BURST") == 0)
    {
        out_cmd->cmd = CMD_PING;
        out_cmd->test_kind = BLE_TEST_BURST;
        out_cmd->test_param = BLE_BURST_DEFAULT_CNT;
        return BLE_PARSE_OK;
    }
    if ((strncmp(arg, "BURST", 5U) == 0) && is_ws(arg[5]))
    {
        uint32_t cnt = 0U;
        ble_parse_status_t st = parse_uint_in_range(&arg[6], BLE_BURST_MIN_CNT, BLE_BURST_MAX_CNT, &cnt);
        if (st != BLE_PARSE_OK)
        {
            return st;
        }
        out_cmd->cmd = CMD_PING;
        out_cmd->test_kind = BLE_TEST_BURST;
        out_cmd->test_param = (uint8_t)cnt;
        return BLE_PARSE_OK;
    }

    return BLE_PARSE_ERR_SYNTAX;
}

/*
 * Parse raw UTF-8 command bytes from BLE GATT write.
 * Input buffer is not guaranteed to be NUL-terminated, so copy to a local
 * buffer and trim whitespace before matching.
 */
ble_parse_status_t ble_cmd_parse(const uint8_t *data, size_t len, ble_parsed_cmd_t *out_cmd)
{
    char buf[BLE_CMD_MAX_LEN + 1U];

    if (out_cmd == NULL)
    {
        return BLE_PARSE_ERR_INVALID_ARG;
    }
    memset(out_cmd, 0, sizeof(*out_cmd));

    if (data == NULL)
    {
        return BLE_PARSE_ERR_INVALID_ARG;
    }
    if (len == 0U)
    {
        return BLE_PARSE_ERR_EMPTY;
    }
    if (len > BLE_CMD_MAX_LEN)
    {
        return BLE_PARSE_ERR_TOO_LONG;
    }

    for (size_t i = 0U; i < len; i++)
    {
        if (data[i] == 0U)
        {
            return BLE_PARSE_ERR_SYNTAX;
        }
        buf[i] = (char)data[i];
    }
    buf[len] = '\0';

    /* Trim leading and trailing whitespace / CR / LF */
    size_t start = 0U;
    while ((start < len) && is_ws(buf[start]))
    {
        start++;
    }
    if (start >= len)
    {
        return BLE_PARSE_ERR_EMPTY;
    }

    size_t end = len;
    while ((end > start) && is_ws(buf[end - 1U]))
    {
        end--;
    }
    buf[end] = '\0';

    for (size_t i = start; i < end; i++)
    {
        buf[i] = to_upper(buf[i]);
    }

    const char *s = &buf[start];
    size_t slen = end - start;

    if (strcmp(s, "PING") == 0)
    {
        out_cmd->cmd = CMD_PING;
        return BLE_PARSE_OK;
    }
    if (strcmp(s, "READ") == 0)
    {
        out_cmd->cmd = CMD_READ_SENSOR;
        return BLE_PARSE_OK;
    }
    if (strcmp(s, "STAT") == 0)
    {
        out_cmd->cmd = CMD_GET_STAT;
        return BLE_PARSE_OK;
    }
    if ((slen >= 3U) && (s[0] == 'T') && (s[1] == 'H') && is_ws(s[2]))
    {
        return parse_th_arg(&s[3], out_cmd);
    }
    if ((slen >= 4U) && (strncmp(s, "LED", 3U) == 0) && is_ws(s[3]))
    {
        return parse_led_arg(&s[4], out_cmd);
    }
    if ((slen >= 5U) && (strncmp(s, "RATE", 4U) == 0) && is_ws(s[4]))
    {
        return parse_rate_arg(&s[5], out_cmd);
    }
    if ((slen >= 5U) && (strncmp(s, "TEST", 4U) == 0) && is_ws(s[4]))
    {
        return parse_test_arg(&s[5], out_cmd);
    }

    return BLE_PARSE_ERR_SYNTAX;
}

const char *ble_parse_status_str(ble_parse_status_t status)
{
    switch (status)
    {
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
