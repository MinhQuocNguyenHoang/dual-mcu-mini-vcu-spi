#include "esp32_spi_hal.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_rom_sys.h"

#include "hal_spi_master.h"
#include "ring_buffer.h"
#include "spi_proto.h"

/* Kich thuoc mang DMA tinh (can bien 4 byte trong DRAM, khong dung malloc) */
#define ESP32_DMA_TX_BUF_SIZE (40U)
#define ESP32_DMA_RX_BUF_SIZE (16U)

/* Handle thiet bi SPI va thong tin notify ve app_master_task */
static spi_device_handle_t s_spi_device       = NULL;
static TaskHandle_t        s_master_task      = NULL;
static uint32_t            s_evt_spi_done_bit = 0U;
static uint32_t            s_evt_slave_rdy_bit = 0U;

/* Circular Buffer tinh dem du lieu giua tang Protocol va SPI Driver */
static uint8_t       s_tx_rb_storage[ESP32_SPI_RB_CAPACITY];
static uint8_t       s_rx_rb_storage[ESP32_SPI_RB_CAPACITY];
static ring_buffer_t s_tx_rb;
static ring_buffer_t s_rx_rb;

/* Mang tuyen tinh DMA_ATTR de truyen vao spi_device_queue_trans() */
static DMA_ATTR uint8_t s_dma_tx_buf[ESP32_DMA_TX_BUF_SIZE];
static DMA_ATTR uint8_t s_dma_rx_buf[ESP32_DMA_RX_BUF_SIZE];

/* Mo ta giao dich SPI tinh (1 giao dich tai 1 thoi diem) */
static spi_transaction_t s_active_trans;
static bool              s_xfer_in_progress = false;
static bool              s_is_read_phase    = false;
static size_t            s_active_read_len  = 0U;
static volatile bool     s_xfer_isr_done    = false;

/*
 * Ngat ngoai EXTI canh len chan GPIO27 (SLAVE_RDY).
 * KY LUAT ISR: Dat trong IRAM, chi goi xTaskNotifyFromISR(), CAM in log / xu ly nang!
 */
static void IRAM_ATTR slave_rdy_isr_handler(void *arg)
{
    BaseType_t higher_priority_task_woken = pdFALSE;
    (void)arg;

    if (s_master_task != NULL) {
        xTaskNotifyFromISR(s_master_task,
                           s_evt_slave_rdy_bit,
                           eSetBits,
                           &higher_priority_task_woken);
        if (higher_priority_task_woken == pdTRUE) {
            portYIELD_FROM_ISR();
        }
    }
}

/*
 * Callback ngat sau khi giao dich SPI DMA/Interrupt hoan tat (post_cb).
 * KY LUAT ISR: Chi dat co volatile va danh thuc app_master_task;
 * viec thu hoi ket qua spi_device_get_trans_result() chay o task context.
 */
static void IRAM_ATTR spi_post_transfer_cb(spi_transaction_t *trans)
{
    BaseType_t higher_priority_task_woken = pdFALSE;
    (void)trans;

    s_xfer_isr_done = true;

    if (s_master_task != NULL) {
        xTaskNotifyFromISR(s_master_task,
                           s_evt_spi_done_bit,
                           eSetBits,
                           &higher_priority_task_woken);
        if (higher_priority_task_woken == pdTRUE) {
            portYIELD_FROM_ISR();
        }
    }
}

/*
 * Khoi tao phan cung VSPI Master, GPIO5 (CS), GPIO27 (SLAVE_RDY EXTI),
 * va 2 Circular Buffer tinh TX/RX.
 */
bool esp32_spi_hal_init(TaskHandle_t master_task,
                        uint32_t evt_spi_done_bit,
                        uint32_t evt_slave_rdy_bit)
{
    esp_err_t err = ESP_OK;
    gpio_config_t cs_gpio_cfg;
    gpio_config_t rdy_gpio_cfg;
    spi_bus_config_t bus_cfg;
    spi_device_interface_config_t dev_cfg;

    if (master_task == NULL) {
        return false;
    }

    s_master_task       = master_task;
    s_evt_spi_done_bit  = evt_spi_done_bit;
    s_evt_slave_rdy_bit = evt_slave_rdy_bit;
    s_xfer_in_progress  = false;
    s_is_read_phase     = false;
    s_active_read_len   = 0U;
    s_xfer_isr_done     = false;

    /* 1. Khoi tao 2 Circular Buffer tinh (128 bytes moi buffer) */
    if (rb_init(&s_tx_rb, s_tx_rb_storage, sizeof(s_tx_rb_storage)) != RB_OK) {
        return false;
    }
    if (rb_init(&s_rx_rb, s_rx_rb_storage, sizeof(s_rx_rb_storage)) != RB_OK) {
        return false;
    }

    /* 2. Cau hinh chan CS (GPIO5) la Output thu cong, mac dinh muc HIGH (ranh) */
    (void)memset(&cs_gpio_cfg, 0, sizeof(cs_gpio_cfg));
    cs_gpio_cfg.pin_bit_mask = (1ULL << ESP32_SPI_PIN_CS);
    cs_gpio_cfg.mode         = GPIO_MODE_OUTPUT;
    cs_gpio_cfg.pull_up_en   = GPIO_PULLUP_DISABLE;
    cs_gpio_cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
    cs_gpio_cfg.intr_type    = GPIO_INTR_DISABLE;

    err = gpio_config(&cs_gpio_cfg);
    if (err != ESP_OK) {
        return false;
    }
    (void)gpio_set_level((gpio_num_t)ESP32_SPI_PIN_CS, 1);

    /* 3. Cau hinh chan SLAVE_RDY (GPIO27): Input Pull-Down + ngat canh len */
    (void)memset(&rdy_gpio_cfg, 0, sizeof(rdy_gpio_cfg));
    rdy_gpio_cfg.pin_bit_mask = (1ULL << ESP32_PIN_SLAVE_RDY);
    rdy_gpio_cfg.mode         = GPIO_MODE_INPUT;
    rdy_gpio_cfg.pull_up_en   = GPIO_PULLUP_DISABLE;
    rdy_gpio_cfg.pull_down_en = GPIO_PULLDOWN_ENABLE; /* Rut day luon doc muc LOW */
    rdy_gpio_cfg.intr_type    = GPIO_INTR_POSEDGE;

    err = gpio_config(&rdy_gpio_cfg);
    if (err != ESP_OK) {
        return false;
    }

    err = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
    if ((err != ESP_OK) && (err != ESP_ERR_INVALID_STATE)) {
        return false;
    }

    err = gpio_isr_handler_add((gpio_num_t)ESP32_PIN_SLAVE_RDY, slave_rdy_isr_handler, NULL);
    if (err != ESP_OK) {
        return false;
    }

    /* 4. Khoi tao bus VSPI (SPI3_HOST) */
    (void)memset(&bus_cfg, 0, sizeof(bus_cfg));
    bus_cfg.sclk_io_num     = ESP32_SPI_PIN_SCK;
    bus_cfg.mosi_io_num     = ESP32_SPI_PIN_MOSI;
    bus_cfg.miso_io_num     = ESP32_SPI_PIN_MISO;
    bus_cfg.quadwp_io_num   = -1;
    bus_cfg.quadhd_io_num   = -1;
    bus_cfg.max_transfer_sz = (int)ESP32_DMA_TX_BUF_SIZE;

    err = spi_bus_initialize(SPI3_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        return false;
    }

    /* 5. Them thiet bi STM32 Slave tren bus VSPI: Mode 0, 250 kHz, manual CS (-1) */
    (void)memset(&dev_cfg, 0, sizeof(dev_cfg));
    dev_cfg.mode           = 0; /* SPI Mode 0: CPOL = 0, CPHA = 0 */
    dev_cfg.clock_speed_hz = ESP32_SPI_CLOCK_HZ;
    dev_cfg.spics_io_num   = -1; /* Chu dong dieu khien GPIO5 de giu tre >= 50 us */
    dev_cfg.queue_size     = 1;
    dev_cfg.post_cb        = spi_post_transfer_cb;

    err = spi_bus_add_device(SPI3_HOST, &dev_cfg, &s_spi_device);
    if (err != ESP_OK) {
        return false;
    }

    return true;
}

/*
 * Keo CS (GPIO5) xuong LOW va giu tre chuan bi 60 us (>= 50 us theo SPEC.md)
 * de STM32F103 kip chot bit MSB cua byte dau tien truoc khi co xung SCK.
 */
void hal_spi_master_cs_low(void)
{
    (void)gpio_set_level((gpio_num_t)ESP32_SPI_PIN_CS, 0);
    esp_rom_delay_us(ESP32_SPI_CS_SETUP_US);
}

/*
 * Nha CS (GPIO5) len HIGH de ket thuc pha giao dich SPI (kich EXTI4 tren STM32).
 */
void hal_spi_master_cs_high(void)
{
    (void)gpio_set_level((gpio_num_t)ESP32_SPI_PIN_CS, 1);
}

/*
 * Doc muc logic hien tai cua chan SLAVE_RDY (GPIO27).
 */
bool hal_spi_master_is_slave_rdy(void)
{
    return (gpio_get_level((gpio_num_t)ESP32_PIN_SLAVE_RDY) == 1);
}

/*
 * Pha Write (MCU1 -> MCU2):
 * Day khung REQ qua TX Circular Buffer -> mang tinh DMA_ATTR -> spi_device_queue_trans().
 */
hal_spi_status_t hal_spi_master_start_write(const uint8_t *tx_buf, size_t len)
{
    size_t i = 0U;
    uint8_t popped_byte = 0U;
    esp_err_t err = ESP_OK;

    if ((tx_buf == NULL) || (len == 0U) || (len > ESP32_DMA_TX_BUF_SIZE)) {
        return HAL_SPI_ERR_INVALID_ARG;
    }

    if (s_spi_device == NULL) {
        return HAL_SPI_ERR_HW;
    }

    if (s_xfer_in_progress) {
        return HAL_SPI_ERR_BUSY;
    }

    /* 1. Day du lieu vao TX Circular Buffer */
    rb_reset(&s_tx_rb);
    for (i = 0U; i < len; i++) {
        if (rb_push(&s_tx_rb, tx_buf[i]) != RB_OK) {
            return HAL_SPI_ERR_HW;
        }
    }

    /* 2. Rut tu TX Circular Buffer sang mang DMA tuyen tinh */
    for (i = 0U; i < len; i++) {
        if (rb_pop(&s_tx_rb, &popped_byte) != RB_OK) {
            return HAL_SPI_ERR_HW;
        }
        s_dma_tx_buf[i] = popped_byte;
    }

    /* 3. Cau hinh transaction va gui KHONG CHAN bang spi_device_queue_trans() */
    (void)memset(&s_active_trans, 0, sizeof(s_active_trans));
    s_active_trans.length    = len * 8U; /* Don vi bit */
    s_active_trans.tx_buffer = s_dma_tx_buf;
    s_active_trans.rx_buffer = NULL;

    s_is_read_phase    = false;
    s_active_read_len  = 0U;
    s_xfer_isr_done    = false;
    s_xfer_in_progress = true;

    err = spi_device_queue_trans(s_spi_device, &s_active_trans, 0);
    if (err != ESP_OK) {
        s_xfer_in_progress = false;
        return HAL_SPI_ERR_HW;
    }

    return HAL_SPI_OK;
}

/*
 * Pha Read (MCU2 -> MCU1):
 * Gui fixed_len (16) byte dummy 0xFF de tao xung SCK doc khung ACK/NACK tu STM32.
 */
hal_spi_status_t hal_spi_master_start_read(size_t fixed_len)
{
    esp_err_t err = ESP_OK;

    if ((fixed_len == 0U) || (fixed_len > ESP32_DMA_RX_BUF_SIZE)) {
        return HAL_SPI_ERR_INVALID_ARG;
    }

    if (s_spi_device == NULL) {
        return HAL_SPI_ERR_HW;
    }

    if (s_xfer_in_progress) {
        return HAL_SPI_ERR_BUSY;
    }

    /* Nap toan bo 0xFF lam dummy byte (de STM32 nhan dien MOSI[0]==0xFF la Read Phase) */
    (void)memset(s_dma_tx_buf, SPI_PROTO_DUMMY_BYTE, fixed_len);
    (void)memset(s_dma_rx_buf, 0, fixed_len);

    (void)memset(&s_active_trans, 0, sizeof(s_active_trans));
    s_active_trans.length    = fixed_len * 8U;
    s_active_trans.rxlength  = fixed_len * 8U;
    s_active_trans.tx_buffer = s_dma_tx_buf;
    s_active_trans.rx_buffer = s_dma_rx_buf;

    s_is_read_phase    = true;
    s_active_read_len  = fixed_len;
    s_xfer_isr_done    = false;
    s_xfer_in_progress = true;

    err = spi_device_queue_trans(s_spi_device, &s_active_trans, 0);
    if (err != ESP_OK) {
        s_xfer_in_progress = false;
        return HAL_SPI_ERR_HW;
    }

    return HAL_SPI_OK;
}

/*
 * Kiem tra giao dich SPI da xong chua.
 * Khi xong, BAT BUOC goi spi_device_get_trans_result() de thu hoi slot queue cua ESP-IDF,
 * va neu la pha Read thi day cac byte da nhan vao RX Circular Buffer.
 */
bool hal_spi_master_poll_done(void)
{
    spi_transaction_t *completed_trans = NULL;
    esp_err_t err = ESP_OK;
    size_t i = 0U;

    if (!s_xfer_in_progress) {
        return false;
    }

    if (!s_xfer_isr_done) {
        return false;
    }

    /* Thu hoi ket qua giao dich (non-blocking timeout = 0 vi post_cb da bao xong) */
    err = spi_device_get_trans_result(s_spi_device, &completed_trans, 0);
    if (err != ESP_OK) {
        return false;
    }

    /* Neu la pha Read -> chuyen du lieu tu mang DMA vao RX Circular Buffer */
    if (s_is_read_phase) {
        for (i = 0U; i < s_active_read_len; i++) {
            (void)rb_push(&s_rx_rb, s_dma_rx_buf[i]);
        }
    }

    s_xfer_in_progress = false;
    s_xfer_isr_done    = false;
    s_is_read_phase    = false;
    s_active_read_len  = 0U;

    return true;
}

/*
 * Lay tung byte tu RX Circular Buffer de master_session dua vao FSM Decoder.
 */
bool hal_spi_master_pop_rx_byte(uint8_t *out_byte)
{
    if (out_byte == NULL) {
        return false;
    }

    return (rb_pop(&s_rx_rb, out_byte) == RB_OK);
}

/*
 * Xoa sach RX Circular Buffer truoc khi bat dau pha Read moi.
 */
void hal_spi_master_reset_rx_buf(void)
{
    rb_reset(&s_rx_rb);
}
