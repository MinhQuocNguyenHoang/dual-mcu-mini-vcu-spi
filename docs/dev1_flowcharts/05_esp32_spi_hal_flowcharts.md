# Flowcharts (UML Activity / Rhapsody Style) — `esp32_spi_hal.c`

Module nguồn: `firmware/mcu1_esp32/main/esp32_spi_hal.c` | Header: `esp32_spi_hal.h`, `hal_spi_master.h`

---

## 1. `esp32_spi_hal_init(master_task, evt_spi_done_bit, evt_slave_rdy_bit)`
```mermaid
flowchart TD
    S(["Start: esp32_spi_hal_init(...)"])
    D0{"master_task == NULL ?"}
    EF(["Return false"])
    A1["Luu task handle & 2 bit su kien\nReset co trang thai giao dich"]
    A2["Khoi tao s_tx_rb (128 B) & s_rx_rb (128 B)"]
    D1{"rb_init thanh cong ?"}
    A3["Cau hinh GPIO5 (CS) Output\nSet GPIO5 = HIGH (ranh)"]
    D2{"gpio_config(CS) OK ?"}
    A4["Cau hinh GPIO27 (SLAVE_RDY):\nInput Pull-Down + ngat canh len POSEDGE\nCai ISR service (IRAM) + gan slave_rdy_isr_handler"]
    D3{"Cau hinh EXTI GPIO27 OK ?"}
    A5["Khoi tao bus SPI3_HOST (VSPI):\nSCK=18, MOSI=23, MISO=19, DMA_CH_AUTO"]
    D4{"spi_bus_initialize OK ?"}
    A6["Them device STM32 len SPI3_HOST:\nMode 0, 250 kHz, spics_io_num=-1,\nqueue_size=1, post_cb=spi_post_transfer_cb"]
    D5{"spi_bus_add_device OK ?"}
    ET(["Return true"])

    S --> D0
    D0 -- "Yes" --> EF
    D0 -- "No" --> A1 --> A2 --> D1
    D1 -- "No" --> EF
    D1 -- "Yes" --> A3 --> D2
    D2 -- "No" --> EF
    D2 -- "Yes" --> A4 --> D3
    D3 -- "No" --> EF
    D3 -- "Yes" --> A5 --> D4
    D4 -- "No" --> EF
    D4 -- "Yes" --> A6 --> D5
    D5 -- "No" --> EF
    D5 -- "Yes" --> ET
```

---

## 2. `slave_rdy_isr_handler(arg)` & `spi_post_transfer_cb(trans)` [ISR Context — IRAM]
```mermaid
flowchart TD
    subgraph ISR1["ISR: slave_rdy_isr_handler (GPIO27 Rising Edge)"]
        S1(["ISR Start"])
        D1{"s_master_task != NULL ?"}
        A1["xTaskNotifyFromISR(s_master_task,\nEVT_BIT_SLAVE_RDY, eSetBits, &hpw)"]
        D2{"hpw == pdTRUE ?"}
        A2["portYIELD_FROM_ISR()"]
        E1(["ISR End"])
        S1 --> D1
        D1 -- "Yes" --> A1 --> D2
        D2 -- "Yes" --> A2 --> E1
        D2 -- "No" --> E1
        D1 -- "No" --> E1
    end

    subgraph ISR2["ISR: spi_post_transfer_cb (VSPI Transfer Complete)"]
        S2(["ISR Start"])
        A3["s_xfer_isr_done = true"]
        D3{"s_master_task != NULL ?"}
        A4["xTaskNotifyFromISR(s_master_task,\nEVT_BIT_SPI_DONE, eSetBits, &hpw)"]
        D4{"hpw == pdTRUE ?"}
        A5["portYIELD_FROM_ISR()"]
        E2(["ISR End"])
        S2 --> A3 --> D3
        D3 -- "Yes" --> A4 --> D4
        D4 -- "Yes" --> A5 --> E2
        D4 -- "No" --> E2
        D3 -- "No" --> E2
    end
```

---

## 3. `hal_spi_master_cs_low()`, `cs_high()`, `is_slave_rdy()`, `pop_rx_byte()`, `reset_rx_buf()`
```mermaid
flowchart TD
    S1(["Start: hal_spi_master_cs_low()"])
    A1["gpio_set_level(GPIO5, 0)\nesp_rom_delay_us(60) (>= 50 us setup)"]
    E1(["End"])
    S1 --> A1 --> E1

    S2(["Start: hal_spi_master_cs_high()"])
    A2["gpio_set_level(GPIO5, 1)"]
    E2(["End"])
    S2 --> A2 --> E2

    S3(["Start: hal_spi_master_is_slave_rdy()"])
    A3["Return (gpio_get_level(GPIO27) == 1)"]
    S3 --> A3

    S4(["Start: hal_spi_master_pop_rx_byte(out_byte)"])
    D4{"out_byte == NULL ?"}
    E4F(["Return false"])
    E4T(["Return (rb_pop(&s_rx_rb, out_byte) == RB_OK)"])
    S4 --> D4
    D4 -- "Yes" --> E4F
    D4 -- "No" --> E4T

    S5(["Start: hal_spi_master_reset_rx_buf()"])
    A5["rb_reset(&s_rx_rb)"]
    E5(["End"])
    S5 --> A5 --> E5
```

---

## 4. `hal_spi_master_start_write(tx_buf, len)` (Write Phase)
```mermaid
flowchart TD
    S(["Start: hal_spi_master_start_write(tx_buf, len)"])
    D1{"tx_buf == NULL OR len == 0 OR len > 40 ?"}
    E_ARG(["Return HAL_SPI_ERR_INVALID_ARG"])
    D2{"s_spi_device == NULL ?"}
    E_HW(["Return HAL_SPI_ERR_HW"])
    D3{"s_xfer_in_progress == true ?"}
    E_BUSY(["Return HAL_SPI_ERR_BUSY"])
    A1["rb_reset(&s_tx_rb)\nPush tx_buf[0..len-1] vao s_tx_rb"]
    A2["Pop len byte tu s_tx_rb sang s_dma_tx_buf[0..len-1]"]
    A3["Dien s_active_trans:\nlength = len * 8 bits\ntx_buffer = s_dma_tx_buf, rx_buffer = NULL\ns_is_read_phase = false, s_xfer_isr_done = false\ns_xfer_in_progress = true"]
    A4["err = spi_device_queue_trans(s_spi_device, &s_active_trans, 0)"]
    D4{"err != ESP_OK ?"}
    A_CLR["s_xfer_in_progress = false"]
    E_OK(["Return HAL_SPI_OK"])

    S --> D1
    D1 -- "Yes" --> E_ARG
    D1 -- "No" --> D2
    D2 -- "Yes" --> E_HW
    D2 -- "No" --> D3
    D3 -- "Yes" --> E_BUSY
    D3 -- "No" --> A1 --> A2 --> A3 --> A4 --> D4
    D4 -- "Yes" --> A_CLR --> E_HW
    D4 -- "No" --> E_OK
```

---

## 5. `hal_spi_master_start_read(fixed_len)` (Read Phase — Fixed 16B)
```mermaid
flowchart TD
    S(["Start: hal_spi_master_start_read(fixed_len)"])
    D1{"fixed_len == 0 OR fixed_len > 16 ?"}
    E_ARG(["Return HAL_SPI_ERR_INVALID_ARG"])
    D2{"s_spi_device == NULL ?"}
    E_HW(["Return HAL_SPI_ERR_HW"])
    D3{"s_xfer_in_progress == true ?"}
    E_BUSY(["Return HAL_SPI_ERR_BUSY"])
    A1["memset(s_dma_tx_buf, 0xFF, fixed_len)\nmemset(s_dma_rx_buf, 0x00, fixed_len)"]
    A2["Dien s_active_trans:\nlength = rxlength = fixed_len * 8 bits\ntx_buffer = s_dma_tx_buf, rx_buffer = s_dma_rx_buf\ns_is_read_phase = true, s_active_read_len = fixed_len\ns_xfer_isr_done = false, s_xfer_in_progress = true"]
    A3["err = spi_device_queue_trans(s_spi_device, &s_active_trans, 0)"]
    D4{"err != ESP_OK ?"}
    A_CLR["s_xfer_in_progress = false"]
    E_OK(["Return HAL_SPI_OK"])

    S --> D1
    D1 -- "Yes" --> E_ARG
    D1 -- "No" --> D2
    D2 -- "Yes" --> E_HW
    D2 -- "No" --> D3
    D3 -- "Yes" --> E_BUSY
    D3 -- "No" --> A1 --> A2 --> A3 --> D4
    D4 -- "Yes" --> A_CLR --> E_HW
    D4 -- "No" --> E_OK
```

---

## 6. `hal_spi_master_poll_done()`
```mermaid
flowchart TD
    S(["Start: hal_spi_master_poll_done()"])
    D1{"s_xfer_in_progress == true AND\ns_xfer_isr_done == true ?"}
    EF(["Return false"])
    A1["err = spi_device_get_trans_result(s_spi_device, &completed_trans, 0)\n(BAT BUOC thu hoi slot queue ESP-IDF!)"]
    D2{"err == ESP_OK ?"}
    D3{"s_is_read_phase == true ?"}
    A2["Push s_dma_rx_buf[0 .. s_active_read_len-1]\nvao RX Circular Buffer (s_rx_rb)"]
    A3["s_xfer_in_progress = false\ns_xfer_isr_done = false\ns_is_read_phase = false\ns_active_read_len = 0"]
    ET(["Return true"])

    S --> D1
    D1 -- "No" --> EF
    D1 -- "Yes" --> A1 --> D2
    D2 -- "No" --> EF
    D2 -- "Yes" --> D3
    D3 -- "Yes" --> A2 --> A3 --> ET
    D3 -- "No" --> A3 --> ET
```
