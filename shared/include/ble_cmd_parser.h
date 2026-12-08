#ifndef BLE_CMD_PARSER_H
#define BLE_CMD_PARSER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "spi_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Do dai toi da cua chuoi lenh nhan tu BLE */
#define BLE_CMD_MAX_LEN    (32U)
/* Buoc tang/giam toc do cho lenh SPD + va SPD - */
#define BLE_CMD_STEP_DELTA (10)

/* Ma ket qua phan tich chuoi lenh BLE */
typedef enum {
    BLE_PARSE_OK = 0,
    BLE_PARSE_ERR_EMPTY,
    BLE_PARSE_ERR_TOO_LONG,
    BLE_PARSE_ERR_SYNTAX,
    BLE_PARSE_ERR_OUT_OF_RANGE,
    BLE_PARSE_ERR_INVALID_ARG
} ble_parse_status_t;

/* Cau truc lenh da phan tich xong de dua vao master_session */
typedef struct {
    spi_cmd_t cmd;
    uint8_t   payload_len;
    uint8_t   payload[4]; /* V1.1 toi da 1 byte: target_pct hoac (uint8_t)(int8_t)delta */
} ble_parsed_cmd_t;

ble_parse_status_t ble_cmd_parse(const uint8_t *data, size_t len, ble_parsed_cmd_t *out_cmd);
const char        *ble_parse_status_str(ble_parse_status_t status);

#ifdef __cplusplus
}
#endif

#endif /* BLE_CMD_PARSER_H */
