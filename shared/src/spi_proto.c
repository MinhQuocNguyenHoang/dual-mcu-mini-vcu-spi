#include "spi_proto.h"

#include <string.h>

/* Da thuc va gia tri khoi tao cho chuan CRC-16/CCITT-FALSE */
#define SPI_CRC16_POLY (0x1021U)
#define SPI_CRC16_INIT (0xFFFFU)

/*
 * Ham noi bo: Cap nhat CRC-16 them 1 byte du lieu.
 * Cach tinh tung bit don gian, de hieu va de giai thich khi van dap.
 */
static uint16_t crc16_update_byte(uint16_t current_crc, uint8_t data_byte)
{
    uint16_t crc = (uint16_t)(current_crc ^ ((uint16_t)data_byte << 8));
    uint8_t bit_index = 0U;

    for (bit_index = 0U; bit_index < 8U; bit_index++) {
        if ((crc & 0x8000U) != 0U) {
            crc = (uint16_t)(((uint32_t)crc << 1U) ^ (uint32_t)SPI_CRC16_POLY);
        } else {
            crc = (uint16_t)((uint32_t)crc << 1U);
        }
    }

    return crc;
}

/*
 * Tinh CRC-16/CCITT-FALSE cho mang du lieu buf co do dai len.
 * Vecto kiem chung chuan: "123456789" (9 bytes) -> 0x29B1.
 */
uint16_t spi_proto_crc16(const uint8_t *buf, size_t len)
{
    uint16_t crc = SPI_CRC16_INIT;
    size_t byte_index = 0U;

    if ((buf == NULL) || (len == 0U)) {
        return SPI_CRC16_INIT;
    }

    for (byte_index = 0U; byte_index < len; byte_index++) {
        crc = crc16_update_byte(crc, buf[byte_index]);
    }

    return crc;
}

/*
 * Dong goi 1 cau truc spi_frame_t thanh mang byte nhi phan theo chuan V1.1:
 * [SOF=0xA5] [VER_TYPE] [SEQ] [CMD] [LEN] [PAYLOAD...] [CRC_HI] [CRC_LO]
 * Tra ve tong so byte da ghi (7 + len), hoac 0 neu tham so khong hop le.
 */
size_t spi_proto_encode(const spi_frame_t *frame, uint8_t *out_buf, size_t out_cap)
{
    size_t total_frame_len = 0U;
    size_t header_and_payload_len = 0U;
    uint16_t calculated_crc = 0U;
    uint8_t ver_type_byte = 0U;

    if ((frame == NULL) || (out_buf == NULL)) {
        return 0U;
    }

    if (frame->len > SPI_PROTO_MAX_PAYLOAD) {
        return 0U;
    }

    total_frame_len = (size_t)SPI_PROTO_MIN_FRAME_SIZE + (size_t)frame->len;
    if (out_cap < total_frame_len) {
        return 0U;
    }

    /* 1. Ghi 5 byte Header theo dung thu tu Big-Endian / Wire Format */
    ver_type_byte = (uint8_t)(((frame->ver & 0x0FU) << 4) | (frame->type & 0x0FU));
    out_buf[0] = SPI_PROTO_SOF;
    out_buf[1] = ver_type_byte;
    out_buf[2] = frame->seq;
    out_buf[3] = frame->cmd;
    out_buf[4] = frame->len;

    /* 2. Chep Payload neu co (LEN > 0) */
    if (frame->len > 0U) {
        (void)memcpy(&out_buf[SPI_PROTO_HEADER_SIZE], frame->payload, (size_t)frame->len);
    }

    /* 3. Tinh CRC-16 tu SOF den het PAYLOAD va ghi theo Big-Endian (MSB truoc) */
    header_and_payload_len = (size_t)SPI_PROTO_HEADER_SIZE + (size_t)frame->len;
    calculated_crc = spi_proto_crc16(out_buf, header_and_payload_len);

    out_buf[header_and_payload_len]      = (uint8_t)((calculated_crc >> 8) & 0xFFU);
    out_buf[header_and_payload_len + 1U] = (uint8_t)(calculated_crc & 0xFFU);

    return total_frame_len;
}

/*
 * Khoi tao bo giai ma khung SPI (dua ve trang thai cho SOF).
 */
void spi_parser_init(spi_parser_t *parser)
{
    spi_parser_reset(parser);
}

/*
 * Reset bo giai ma ve trang thai ban dau PARSER_ST_WAIT_SOF.
 * Ham nay cung duoc goi khi co canh len CS hoac khi khung bi loi/cat cut.
 */
void spi_parser_reset(spi_parser_t *parser)
{
    if (parser == NULL) {
        return;
    }

    (void)memset(parser, 0, sizeof(*parser));
    parser->state = PARSER_ST_WAIT_SOF;
    parser->calc_crc = SPI_CRC16_INIT;
}

/*
 * Nap tung byte vao may trang thai giai ma FSM-001 (chay NGOAI ngat ISR).
 * Tra ve:
 *  - PROTO_PARSE_IN_PROGRESS : dang doc do, can nap them byte
 *  - PROTO_PARSE_FRAME_OK    : da nhan du khung hop le va chep ra out_frame
 *  - PROTO_PARSE_ERR_*       : khung loi (tu dong reset ve WAIT_SOF)
 */
spi_parse_result_t spi_parser_feed_byte(spi_parser_t *parser, uint8_t byte, spi_frame_t *out_frame)
{
    uint8_t frame_ver = 0U;
    uint8_t frame_type = 0U;
    uint16_t received_crc = 0U;

    if ((parser == NULL) || (out_frame == NULL)) {
        return PROTO_PARSE_ERR_INVALID_ARG;
    }

    switch (parser->state) {
        case PARSER_ST_WAIT_SOF:
            /* Bo qua moi byte rac/ranh (0x00, 0xFF...) cho toi khi gap 0xA5 */
            if (byte == SPI_PROTO_SOF) {
                (void)memset(&parser->frame, 0, sizeof(parser->frame));
                parser->payload_idx = 0U;
                parser->rx_crc = 0U;
                parser->calc_crc = crc16_update_byte(SPI_CRC16_INIT, byte);
                parser->state = PARSER_ST_VER_TYPE;
            }
            return PROTO_PARSE_IN_PROGRESS;

        case PARSER_ST_VER_TYPE:
            frame_ver  = (uint8_t)((byte >> 4) & 0x0FU);
            frame_type = (uint8_t)(byte & 0x0FU);

            /* V1.1 chi chap nhan VER == 0x01 va TYPE thuoc {REQ=1, ACK=2, NACK=3} */
            if ((frame_ver != SPI_PROTO_VERSION) ||
                (frame_type < (uint8_t)SPI_FRAME_REQ) ||
                (frame_type > (uint8_t)SPI_FRAME_NACK)) {
                spi_parser_reset(parser);
                return PROTO_PARSE_ERR_BAD_VER;
            }

            parser->frame.ver  = frame_ver;
            parser->frame.type = frame_type;
            parser->calc_crc   = crc16_update_byte(parser->calc_crc, byte);
            parser->state      = PARSER_ST_SEQ;
            return PROTO_PARSE_IN_PROGRESS;

        case PARSER_ST_SEQ:
            parser->frame.seq = byte;
            parser->calc_crc  = crc16_update_byte(parser->calc_crc, byte);
            parser->state     = PARSER_ST_CMD;
            return PROTO_PARSE_IN_PROGRESS;

        case PARSER_ST_CMD:
            parser->frame.cmd = byte;
            parser->calc_crc  = crc16_update_byte(parser->calc_crc, byte);
            parser->state     = PARSER_ST_LEN;
            return PROTO_PARSE_IN_PROGRESS;

        case PARSER_ST_LEN:
            /* Chan ngay neu do dai payload vuot qua gioi han 32 bytes */
            if (byte > SPI_PROTO_MAX_PAYLOAD) {
                spi_parser_reset(parser);
                return PROTO_PARSE_ERR_BAD_LEN;
            }

            parser->frame.len   = byte;
            parser->payload_idx = 0U;
            parser->calc_crc    = crc16_update_byte(parser->calc_crc, byte);

            if (byte == 0U) {
                /* Khong co payload -> nhay thang sang doc 2 byte CRC */
                parser->state = PARSER_ST_CRC_HI;
            } else {
                parser->state = PARSER_ST_PAYLOAD;
            }
            return PROTO_PARSE_IN_PROGRESS;

        case PARSER_ST_PAYLOAD:
            parser->frame.payload[parser->payload_idx] = byte;
            parser->payload_idx++;
            parser->calc_crc = crc16_update_byte(parser->calc_crc, byte);

            if (parser->payload_idx >= parser->frame.len) {
                parser->state = PARSER_ST_CRC_HI;
            }
            return PROTO_PARSE_IN_PROGRESS;

        case PARSER_ST_CRC_HI:
            /* Byte cao cua CRC-16 (Big-Endian) */
            parser->rx_crc = (uint16_t)((uint16_t)byte << 8);
            parser->state  = PARSER_ST_CRC_LO;
            return PROTO_PARSE_IN_PROGRESS;

        case PARSER_ST_CRC_LO:
            /* Ghep byte thap cua CRC-16 va so sanh voi CRC da tinh */
            received_crc = (uint16_t)(parser->rx_crc | (uint16_t)byte);
            if (received_crc == parser->calc_crc) {
                *out_frame = parser->frame;
                spi_parser_reset(parser);
                return PROTO_PARSE_FRAME_OK;
            } else {
                spi_parser_reset(parser);
                return PROTO_PARSE_ERR_BAD_CRC;
            }

        default:
            /* Phong truong hop bien state bi sai lech -> dua ve trang thai an toan */
            spi_parser_reset(parser);
            return PROTO_PARSE_IN_PROGRESS;
    }
}

/*
 * Chuyen ma lenh CMD sang chuoi ten de in log PC Console.
 */
const char *spi_cmd_str(spi_cmd_t cmd)
{
    switch (cmd) {
        case CMD_PING:
            return "PING";
        case CMD_SET_SPEED:
            return "SET_SPEED";
        case CMD_STEP_SPEED:
            return "STEP_SPEED";
        case CMD_STOP:
            return "STOP";
        case CMD_GET_STAT:
            return "GET_STAT";
        default:
            return "UNKNOWN_CMD";
    }
}

/*
 * Chuyen ma loi NACK sang chuoi ten de in log PC Console.
 */
const char *spi_nack_err_str(spi_nack_err_t err)
{
    switch (err) {
        case SPI_NACK_NONE:
            return "NONE";
        case SPI_NACK_CRC:
            return "ERR_CRC";
        case SPI_NACK_UNSUPPORTED_VER:
            return "ERR_UNSUPPORTED_VER";
        case SPI_NACK_UNKNOWN_CMD:
            return "ERR_UNKNOWN_CMD";
        case SPI_NACK_INVALID_LEN:
            return "ERR_INVALID_LEN";
        case SPI_NACK_OUT_OF_RANGE:
            return "ERR_OUT_OF_RANGE";
        case SPI_NACK_BUSY:
            return "ERR_BUSY";
        case SPI_NACK_EXEC_FAILED:
            return "ERR_EXEC_FAILED";
        default:
            return "ERR_UNKNOWN";
    }
}
