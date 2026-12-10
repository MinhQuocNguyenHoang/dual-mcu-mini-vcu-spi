#ifndef HAL_SPI_MASTER_H
#define HAL_SPI_MASTER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    typedef enum
    {
        HAL_SPI_OK = 0,
        HAL_SPI_ERR_BUSY,
        HAL_SPI_ERR_HW,
        HAL_SPI_ERR_INVALID_ARG
    } hal_spi_status_t;

    /* Pull CS low and wait >= 50 us before clocking out SCK */
    void hal_spi_master_cs_low(void);
    void hal_spi_master_cs_high(void);
    bool hal_spi_master_is_slave_rdy(void);

    /* Non-blocking SPI transfers (backed by ESP-IDF queue_trans + circular buffer) */
    hal_spi_status_t hal_spi_master_start_write(const uint8_t *tx_buf, size_t len);
    hal_spi_status_t hal_spi_master_start_read(size_t fixed_len);
    bool hal_spi_master_poll_done(void);
    bool hal_spi_master_pop_rx_byte(uint8_t *out_byte);
    void hal_spi_master_reset_rx_buf(void);

#ifdef __cplusplus
}
#endif

#endif /* HAL_SPI_MASTER_H */
