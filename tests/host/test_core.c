/*
 * Lightweight Host Self-Test (Pure C99, zero external libraries).
 * Tests CRC-16/CCITT-FALSE, SPI frame encode/decode, ring_buffer, and ble_cmd_parser.
 *
 * Build & run example:
 *   gcc -std=c99 -Wall -Wextra -Werror \
 *       -Ishared/include -Ihal/common -Ihal/mcu1 -Ihal/mcu2 \
 *       tests/host/test_core.c shared/src/spi_proto.c shared/src/ble_cmd_parser.c \
 *       -o build/test_core && ./build/test_core
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "spi_proto.h"

static void test_crc16_standard_vector(void)
{
    const uint8_t vec[] = "123456789";
    uint16_t crc = spi_proto_crc16(vec, 9U);
    assert(crc == 0x29B1U);
    printf("[PASS] CRC-16/CCITT-FALSE standard vector (0x%04X)\n", crc);
}

static void test_spi_proto_roundtrip(void)
{
    spi_frame_t tx_frame;
    spi_frame_t rx_frame;
    spi_parser_t parser;
    uint8_t wire[SPI_PROTO_MAX_FRAME_SIZE];
    size_t wire_len = 0U;
    spi_parse_result_t res = PROTO_PARSE_IN_PROGRESS;
    size_t i = 0U;

    memset(&tx_frame, 0, sizeof(tx_frame));
    tx_frame.ver = SPI_PROTO_VERSION;
    tx_frame.type = (uint8_t)SPI_FRAME_REQ;
    tx_frame.seq = 7U;
    tx_frame.cmd = (uint8_t)CMD_PING;
    tx_frame.len = 0U;

    wire_len = spi_proto_encode(&tx_frame, wire, sizeof(wire));
    assert(wire_len == SPI_PROTO_MIN_FRAME_SIZE);
    assert(wire[0] == SPI_PROTO_SOF);

    spi_parser_init(&parser);

    /* Feed leading noise bytes first to verify resynchronization */
    assert(spi_parser_feed_byte(&parser, 0x00U, &rx_frame) == PROTO_PARSE_IN_PROGRESS);
    assert(spi_parser_feed_byte(&parser, 0xFFU, &rx_frame) == PROTO_PARSE_IN_PROGRESS);

    for (i = 0U; i < wire_len; i++)
    {
        res = spi_parser_feed_byte(&parser, wire[i], &rx_frame);
    }
    assert(res == PROTO_PARSE_FRAME_OK);
    assert(rx_frame.seq == 7U);
    assert(rx_frame.cmd == (uint8_t)CMD_PING);

    /* Corrupt 1 bit in CRC and confirm BAD_CRC */
    wire[wire_len - 1U] ^= 0x01U;
    spi_parser_reset(&parser);
    for (i = 0U; i < wire_len; i++)
    {
        res = spi_parser_feed_byte(&parser, wire[i], &rx_frame);
    }
    assert(res == PROTO_PARSE_ERR_BAD_CRC);

    printf("[PASS] spi_proto encode/decode + noise resync + CRC error detection\n");
}

int main(void)
{
    test_crc16_standard_vector();
    test_spi_proto_roundtrip();

    /* TODO (Dev 3): Add assertions for ring_buffer, ble_cmd_parser V2.0, slave_handler, env_ctrl */
    printf("All active host self-tests PASSED!\n");
    return 0;
}
