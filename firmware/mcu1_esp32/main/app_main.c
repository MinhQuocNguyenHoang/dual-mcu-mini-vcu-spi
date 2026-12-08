#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_system.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "ble_cmd_parser.h"
#include "ble_gatt_svc.h"
#include "esp32_console.h"
#include "esp32_spi_hal.h"
#include "hal_console.h"
#include "hal_time.h"
#include "master_session.h"

/* Cac bit su kien FreeRTOS Task Notification danh thuc app_master_task */
#define EVT_BIT_BLE_CMD    (1U << 0)
#define EVT_BIT_SPI_DONE   (1U << 1)
#define EVT_BIT_SLAVE_RDY  (1U << 2)

/* Cau hinh Task & Queue cap phat tinh (KHONG dung malloc sau khi khoi tao) */
#define APP_MASTER_TASK_STACK_BYTES (4096U)
#define APP_MASTER_TASK_PRIORITY    (6U)
#define APP_MASTER_WAIT_PERIOD_MS   (20U)
#define APP_BLE_QUEUE_DEPTH         (MASTER_CMD_QUEUE_DEPTH)

/* Goi tin lenh tho truyen giua NimBLE callback va app_master_task */
typedef struct {
    uint8_t data[BLE_CMD_MAX_LEN + 1U];
    size_t  len;
} ble_raw_msg_t;

/* Vung nho tinh cho FreeRTOS Task, Queue va Master Session Context */
static StackType_t      s_master_task_stack[APP_MASTER_TASK_STACK_BYTES];
static StaticTask_t     s_master_task_tcb;
static TaskHandle_t     s_master_task_handle = NULL;

static uint8_t          s_ble_queue_storage[APP_BLE_QUEUE_DEPTH * sizeof(ble_raw_msg_t)];
static StaticQueue_t    s_ble_queue_struct;
static QueueHandle_t    s_ble_queue_handle = NULL;

static master_session_t s_master_ctx;

/*
 * Callback duoc ble_gatt_svc.c goi (trong nimble_host_task) khi dien thoai gui lenh BLE.
 * Chi day ban sao goi tin vao StaticQueue (khong chan) va danh thuc app_master_task.
 */
static void on_ble_cmd_received(const uint8_t *data, size_t len)
{
    ble_raw_msg_t msg;
    BaseType_t send_ok = pdFALSE;
    char log_line[96];

    if ((s_ble_queue_handle == NULL) || (s_master_task_handle == NULL)) {
        return;
    }

    (void)memset(&msg, 0, sizeof(msg));
    if (len > sizeof(msg.data)) {
        len = sizeof(msg.data);
    }

    if ((data != NULL) && (len > 0U)) {
        (void)memcpy(msg.data, data, len);
    }
    msg.len = len;

    /* Day khong chan (timeout = 0) de khong bao gio treo nimble_host_task */
    send_ok = xQueueSend(s_ble_queue_handle, &msg, 0);
    if (send_ok == pdTRUE) {
        (void)xTaskNotify(s_master_task_handle, EVT_BIT_BLE_CMD, eSetBits);
    } else {
        (void)snprintf(log_line,
                       sizeof(log_line),
                       "[%lums][WARN]   BUSY (BLE IPC queue full)",
                       (unsigned long)hal_time_get_ms());
        hal_console_log(log_line);
    }
}

/*
 * Task ung dung duy nhat so huu doc quyen master_session va SPI Master.
 * Nho chi co 1 task truy cap SPI/Session -> khong can mutex, tranh Priority Inversion!
 */
static void app_master_task_entry(void *param)
{
    uint32_t notify_bits = 0U;
    ble_raw_msg_t rx_msg;
    master_state_t prev_state = MASTER_ST_IDLE;
    char log_line[128];

    (void)param;

    /* Dang ky task nay voi Task Watchdog Timer (TWDT = 5s theo sdkconfig.defaults) */
    (void)esp_task_wdt_add(NULL);

    /* In thong tin RAM & Stack luc khoi dong de phuc vu kiem toan (TC-H-007) */
    (void)snprintf(log_line,
                   sizeof(log_line),
                   "[%lums][SYS] Mini-VCU MCU1 started | FreeHeap=%lu B | StackFree=%lu B",
                   (unsigned long)hal_time_get_ms(),
                   (unsigned long)esp_get_free_heap_size(),
                   (unsigned long)uxTaskGetStackHighWaterMark(NULL));
    hal_console_log(log_line);

    while (true) {
        /* 1. Cho su kien (BLE cmd / SPI done / SLAVE_RDY) hoac timeout 20 ms de check FSM timeout */
        (void)xTaskNotifyWait(0U,
                              0xFFFFFFFFU,
                              &notify_bits,
                              pdMS_TO_TICKS(APP_MASTER_WAIT_PERIOD_MS));

        /* 2. Rut tat ca lenh BLE dang cho trong StaticQueue dua vao master_session */
        while (xQueueReceive(s_ble_queue_handle, &rx_msg, 0) == pdTRUE) {
            (void)master_session_enqueue_ble_raw(&s_master_ctx, rx_msg.data, rx_msg.len);
        }

        /* 3. Chay may trang thai giao dich SPI 2-pha (lap toi khi trang thai on dinh) */
        do {
            prev_state = s_master_ctx.state;
            master_session_step(&s_master_ctx);
        } while (s_master_ctx.state != prev_state);

        /* 4. Kick Task Watchdog chung minh app_master_task van hoat dong binh thuong */
        (void)esp_task_wdt_reset();
    }
}

/*
 * Diem vao chinh cua firmware MCU1 (ESP32-WROOM-32, ESP-IDF v5.x).
 */
void app_main(void)
{
    bool ok = false;

    /* 1. Khoi tao Console USB-UART0 (115200 bps) */
    esp32_console_init();
    hal_console_log("[0ms][SYS] Booting Dual-MCU Mini-VCU (MCU1 - ESP32)...");

    /* 2. Khoi tao Master Session FSM */
    if (master_session_init(&s_master_ctx) != MASTER_OK) {
        hal_console_log("[0ms][ERROR] master_session_init failed!");
        return;
    }

    /* 3. Tao hang doi BLE IPC cap phat tinh (4 phan tu) */
    s_ble_queue_handle = xQueueCreateStatic(APP_BLE_QUEUE_DEPTH,
                                            sizeof(ble_raw_msg_t),
                                            s_ble_queue_storage,
                                            &s_ble_queue_struct);
    if (s_ble_queue_handle == NULL) {
        hal_console_log("[0ms][ERROR] xQueueCreateStatic failed!");
        return;
    }

    /* 4. Tao app_master_task cap phat tinh (ESP-IDF: StackType_t = 1 byte -> 4096 bytes) */
    s_master_task_handle = xTaskCreateStatic(app_master_task_entry,
                                             "app_master_task",
                                             APP_MASTER_TASK_STACK_BYTES,
                                             NULL,
                                             APP_MASTER_TASK_PRIORITY,
                                             s_master_task_stack,
                                             &s_master_task_tcb);
    if (s_master_task_handle == NULL) {
        hal_console_log("[0ms][ERROR] xTaskCreateStatic failed!");
        return;
    }

    /* 5. Khoi tao VSPI Master + GPIO5 CS + GPIO27 SLAVE_RDY EXTI */
    ok = esp32_spi_hal_init(s_master_task_handle, EVT_BIT_SPI_DONE, EVT_BIT_SLAVE_RDY);
    if (!ok) {
        hal_console_log("[0ms][ERROR] esp32_spi_hal_init failed!");
        return;
    }

    /* 6. Khoi tao NimBLE Peripheral (MINI_VCU_BLE) va Custom GATT Service */
    ok = ble_gatt_svc_init(on_ble_cmd_received);
    if (!ok) {
        hal_console_log("[0ms][ERROR] ble_gatt_svc_init failed!");
        return;
    }
}
