#ifndef HAL_SPI_MASTER_H
#define HAL_SPI_MASTER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Ma trang thai cua driver SPI Master */
typedef enum {
    HAL_SPI_OK = 0,
    HAL_SPI_ERR_BUSY,
    HAL_SPI_ERR_HW,
    HAL_SPI_ERR_INVALID_ARG
} hal_spi_status_t;

/* Keo CS xuong LOW va giu tre chuan bi >= 50 us truoc khi phat SCK */
void             hal_spi_master_cs_low(void);
/* Nha CS len HIGH */
void             hal_spi_master_cs_high(void);
/* Kiem tra chan SLAVE_RDY co dang o muc HIGH hay khong */
bool             hal_spi_master_is_slave_rdy(void);
/* Bat dau giao dich ghi khung REQ khong chan (interrupt/queue mode) */
hal_spi_status_t hal_spi_master_start_write(const uint8_t *tx_buf, size_t len);
/* Bat dau giao dich doc co dinh fixed_len byte (gui dummy 0xFF) */
hal_spi_status_t hal_spi_master_start_read(size_t fixed_len);
/* Kiem tra giao dich SPI da xong chua va thu hoi ket qua */
bool             hal_spi_master_poll_done(void);
/* Lay 1 byte phan hoi tu RX Circular Buffer */
bool             hal_spi_master_pop_rx_byte(uint8_t *out_byte);
/* Xoa sach RX Circular Buffer truoc pha Read moi */
void             hal_spi_master_reset_rx_buf(void);

#ifdef __cplusplus
}
#endif

#endif /* HAL_SPI_MASTER_H */
