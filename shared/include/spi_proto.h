#ifndef SPI_PROTO_H
#define SPI_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Cac hang so dinh nghia khung truyen SPI V1.1 */
#define SPI_PROTO_SOF              (0xA5U)
#define SPI_PROTO_DUMMY_BYTE       (0xFFU)
#define SPI_PROTO_VERSION          (0x01U)
#define SPI_PROTO_MAX_PAYLOAD      (32U)
#define SPI_PROTO_MAX_ACK_PAYLOAD  (9U)   /* ACK/NACK V1.1 toi da 7 + 9 = 16 bytes */
#define SPI_PROTO_HEADER_SIZE      (5U)   /* SOF, VER_TYPE, SEQ, CMD, LEN */
#define SPI_PROTO_CRC_SIZE         (2U)
#define SPI_PROTO_MIN_FRAME_SIZE   (7U)   /* LEN = 0 */
#define SPI_PROTO_MAX_FRAME_SIZE   (39U)  /* LEN = 32 */
#define SPI_PROTO_FIXED_READ_LEN   (16U)  /* Do dai co dinh cho pha Read */
#define SPI_PROTO_PING_MAGIC       (0x55U)

/* Loai goi tin nam o 4 bit thap cua truong VER_TYPE */
typedef enum {
    SPI_FRAME_REQ  = 0x01U,
    SPI_FRAME_ACK  = 0x02U,
    SPI_FRAME_NACK = 0x03U
} spi_frame_type_t;

/* 5 ma lenh nghiep vu V1.1 */
typedef enum {
    CMD_PING       = 0x01U,
    CMD_SET_SPEED  = 0x02U,
    CMD_STEP_SPEED = 0x03U,
    CMD_STOP       = 0x04U,
    CMD_GET_STAT   = 0x05U
} spi_cmd_t;

/* 7 ma loi NACK V1.1 (0x00 dung noi bo cho trang thai thanh cong) */
typedef enum {
    SPI_NACK_NONE            = 0x00U,
    SPI_NACK_CRC             = 0x01U,
    SPI_NACK_UNSUPPORTED_VER = 0x02U,
    SPI_NACK_UNKNOWN_CMD     = 0x03U,
    SPI_NACK_INVALID_LEN     = 0x04U,
    SPI_NACK_OUT_OF_RANGE    = 0x05U,
    SPI_NACK_BUSY            = 0x06U,
    SPI_NACK_EXEC_FAILED     = 0x07U
} spi_nack_err_t;

/* Trang thai dong co tra ve trong ACK */
typedef enum {
    MOTOR_STATE_STOP    = 0U,
    MOTOR_STATE_RUNNING = 1U
} vcu_motor_state_t;

/* Ket qua tra ve cua may trang thai giai ma (FSM Decoder) */
typedef enum {
    PROTO_PARSE_IN_PROGRESS = 0,
    PROTO_PARSE_FRAME_OK,
    PROTO_PARSE_ERR_BAD_VER,
    PROTO_PARSE_ERR_BAD_LEN,
    PROTO_PARSE_ERR_BAD_CRC,
    PROTO_PARSE_ERR_INVALID_ARG
} spi_parse_result_t;

/* Cau truc du lieu da giai ma cua 1 khung SPI */
typedef struct {
    uint8_t ver;                            /* 4-bit phien ban (0x01) */
    uint8_t type;                           /* spi_frame_type_t (1..3) */
    uint8_t seq;                            /* So thu tu giao dich (0..255) */
    uint8_t cmd;                            /* spi_cmd_t (0x01..0x05) */
    uint8_t len;                            /* Do dai payload (0..32) */
    uint8_t payload[SPI_PROTO_MAX_PAYLOAD]; /* Du lieu di kem */
} spi_frame_t;

/* Cac trang thai cua FSM giai ma khung */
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

/* Bien ngu canh (context) cua bo giai ma tung byte */
typedef struct {
    spi_parser_state_t state;
    spi_frame_t        frame;
    uint8_t            payload_idx;
    uint16_t           rx_crc;
    uint16_t           calc_crc; /* CRC tinh don (incremental) */
} spi_parser_t;

uint16_t           spi_proto_crc16(const uint8_t *buf, size_t len);
size_t             spi_proto_encode(const spi_frame_t *frame, uint8_t *out_buf, size_t out_cap);
void               spi_parser_init(spi_parser_t *parser);
void               spi_parser_reset(spi_parser_t *parser);
spi_parse_result_t spi_parser_feed_byte(spi_parser_t *parser, uint8_t byte, spi_frame_t *out_frame);
const char        *spi_cmd_str(spi_cmd_t cmd);
const char        *spi_nack_err_str(spi_nack_err_t err);

#ifdef __cplusplus
}
#endif

#endif /* SPI_PROTO_H */
