#include "ble_gatt_svc.h"

#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs_flash.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "ble_cmd_parser.h"
#include "hal_ble_notify.h"
#include "hal_console.h"
#include "hal_time.h"

/*
 * Custom 128-bit UUIDs cho GATT Service (viet theo thu tu Little-Endian cua NimBLE):
 * - Service UUID : 12340001-1234-1234-1234-123456789ABC
 * - Command Char : 12340002-1234-1234-1234-123456789ABC (Write / Write No Response)
 * - Status  Char : 12340003-1234-1234-1234-123456789ABC (Read / Notify)
 */
static const ble_uuid128_t s_svc_uuid = BLE_UUID128_INIT(
    0xBC, 0x9A, 0x78, 0x56, 0x34, 0x12, 0x34, 0x12,
    0x34, 0x12, 0x34, 0x12, 0x01, 0x00, 0x34, 0x12
);

static const ble_uuid128_t s_cmd_chr_uuid = BLE_UUID128_INIT(
    0xBC, 0x9A, 0x78, 0x56, 0x34, 0x12, 0x34, 0x12,
    0x34, 0x12, 0x34, 0x12, 0x02, 0x00, 0x34, 0x12
);

static const ble_uuid128_t s_stat_chr_uuid = BLE_UUID128_INIT(
    0xBC, 0x9A, 0x78, 0x56, 0x34, 0x12, 0x34, 0x12,
    0x34, 0x12, 0x34, 0x12, 0x03, 0x00, 0x34, 0x12
);

/* Bien trang thai ket noi BLE tinh */
static ble_cmd_rx_cb_t s_cmd_rx_cb      = NULL;
static uint8_t         s_own_addr_type  = 0U;
static uint16_t        s_conn_handle    = BLE_HS_CONN_HANDLE_NONE;
static uint16_t        s_stat_val_handle = 0U;
static bool            s_notify_enabled = false;
static char            s_last_status_text[64] = "READY";

/* Khai bao truoc cac ham noi bo */
static void ble_start_advertising(void);
static int  ble_gap_event_cb(struct ble_gap_event *event, void *arg);
static int  ble_gatt_cmd_access_cb(uint16_t conn_handle,
                                   uint16_t attr_handle,
                                   struct ble_gatt_access_ctxt *ctxt,
                                   void *arg);
static int  ble_gatt_stat_access_cb(uint16_t conn_handle,
                                    uint16_t attr_handle,
                                    struct ble_gatt_access_ctxt *ctxt,
                                    void *arg);

/* Bang dinh nghia GATT Service cua Mini-VCU */
static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                /* Command Characteristic: Dien thoai ghi lenh UTF-8 xuong ESP32 */
                .uuid      = &s_cmd_chr_uuid.u,
                .access_cb = ble_gatt_cmd_access_cb,
                .flags     = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                /* Status Characteristic: Tra ket qua ngan gon ve dien thoai */
                .uuid       = &s_stat_chr_uuid.u,
                .access_cb  = ble_gatt_stat_access_cb,
                .val_handle = &s_stat_val_handle,
                .flags      = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
            },
            {
                0 /* Ket thuc danh sach characteristic */
            }
        },
    },
    {
        0 /* Ket thuc danh sach service */
    }
};

/*
 * Callback khi dien thoai ghi chuoi lenh vao Command Characteristic.
 * Copy du lieu tho (khong can '\0') ra mang tinh va chuyen cho app_main dua vao Queue.
 */
static int ble_gatt_cmd_access_cb(uint16_t conn_handle,
                                  uint16_t attr_handle,
                                  struct ble_gatt_access_ctxt *ctxt,
                                  void *arg)
{
    uint8_t rx_buf[BLE_CMD_MAX_LEN + 2U];
    uint16_t rx_len = 0U;
    uint16_t copy_len = 0U;
    char log_line[96];

    (void)conn_handle;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    rx_len = OS_MBUF_PKTLEN(ctxt->om);

    /* Neu dien thoai gui dai hon 32 byte, giu lai 33 byte de ble_cmd_parse bao TOO_LONG */
    copy_len = rx_len;
    if (copy_len > (uint16_t)(BLE_CMD_MAX_LEN + 1U)) {
        copy_len = (uint16_t)(BLE_CMD_MAX_LEN + 1U);
    }

    if (copy_len > 0U) {
        (void)os_mbuf_copydata(ctxt->om, 0, (int)copy_len, rx_buf);
    }

    (void)snprintf(log_line,
                   sizeof(log_line),
                   "[%lums][BLE] RX_CMD len=%u",
                   (unsigned long)hal_time_get_ms(),
                   (unsigned int)rx_len);
    hal_console_log(log_line);

    if (s_cmd_rx_cb != NULL) {
        s_cmd_rx_cb(rx_buf, (size_t)copy_len);
    }

    return 0;
}

/*
 * Callback khi dien thoai doc Status Characteristic.
 */
static int ble_gatt_stat_access_cb(uint16_t conn_handle,
                                   uint16_t attr_handle,
                                   struct ble_gatt_access_ctxt *ctxt,
                                   void *arg)
{
    int rc = 0;

    (void)conn_handle;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        rc = os_mbuf_append(ctxt->om,
                            s_last_status_text,
                            (uint16_t)strlen(s_last_status_text));
        return (rc == 0) ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }

    return BLE_ATT_ERR_UNLIKELY;
}

/*
 * Bat dau phat quang ba BLE voi ten MINI_VCU_BLE.
 */
static void ble_start_advertising(void)
{
    struct ble_hs_adv_fields fields;
    struct ble_gap_adv_params adv_params;
    const char *device_name = NULL;
    char log_line[96];
    int rc = 0;

    (void)memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;

    device_name = ble_svc_gap_device_name();
    fields.name = (const uint8_t *)device_name;
    fields.name_len = (uint8_t)strlen(device_name);
    fields.name_is_complete = 1;

    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        return;
    }

    (void)memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(s_own_addr_type,
                           NULL,
                           BLE_HS_FOREVER,
                           &adv_params,
                           ble_gap_event_cb,
                           NULL);
    if (rc == 0) {
        (void)snprintf(log_line,
                       sizeof(log_line),
                       "[%lums][BLE] ADV_START name=%s",
                       (unsigned long)hal_time_get_ms(),
                       BLE_DEVICE_NAME);
        hal_console_log(log_line);
    }
}

/*
 * Callback xu ly su kien GAP (Ket noi, Ngat ket noi, Dang ky Notify).
 */
static int ble_gap_event_cb(struct ble_gap_event *event, void *arg)
{
    char log_line[112];
    (void)arg;

    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                s_conn_handle    = event->connect.conn_handle;
                s_notify_enabled = false;
                (void)snprintf(log_line,
                               sizeof(log_line),
                               "[%lums][BLE] CONNECTED conn_handle=%u",
                               (unsigned long)hal_time_get_ms(),
                               (unsigned int)s_conn_handle);
                hal_console_log(log_line);
            } else {
                /* Ket noi that bai -> phat quang ba lai ngay */
                ble_start_advertising();
            }
            return 0;

        case BLE_GAP_EVENT_DISCONNECT:
            s_conn_handle    = BLE_HS_CONN_HANDLE_NONE;
            s_notify_enabled = false;
            (void)snprintf(log_line,
                           sizeof(log_line),
                           "[%lums][BLE] DISCONNECTED reason=%d -> Re-advertising",
                           (unsigned long)hal_time_get_ms(),
                           event->disconnect.reason);
            hal_console_log(log_line);

            /* Tu dong phat quang ba lai ngay lap tuc (<= 1000 ms theo REQ-FUNC-004) */
            ble_start_advertising();
            return 0;

        case BLE_GAP_EVENT_ADV_COMPLETE:
            ble_start_advertising();
            return 0;

        case BLE_GAP_EVENT_SUBSCRIBE:
            if (event->subscribe.attr_handle == s_stat_val_handle) {
                s_notify_enabled = (event->subscribe.cur_notify != 0U);
            }
            return 0;

        default:
            return 0;
    }
}

/*
 * Callback khi NimBLE Host va Controller dong bo xong -> bat dau quang ba.
 */
static void ble_on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        return;
    }

    rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc != 0) {
        return;
    }

    ble_start_advertising();
}

/*
 * Callback khi NimBLE stack bi reset noi bo.
 */
static void ble_on_reset(int reason)
{
    char log_line[96];
    (void)snprintf(log_line,
                   sizeof(log_line),
                   "[%lums][BLE] STACK_RESET reason=%d",
                   (unsigned long)hal_time_get_ms(),
                   reason);
    hal_console_log(log_line);
}

/*
 * Task nen cua NimBLE Host (do nimble_port_freertos_init tao ra).
 */
static void ble_host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

/*
 * Khoi tao toan bo BLE Peripheral (MINI_VCU_BLE) tren ESP-IDF v5.x.
 */
bool ble_gatt_svc_init(ble_cmd_rx_cb_t on_cmd_rx_cb)
{
    esp_err_t err = ESP_OK;
    int rc = 0;

    s_cmd_rx_cb      = on_cmd_rx_cb;
    s_conn_handle    = BLE_HS_CONN_HANDLE_NONE;
    s_notify_enabled = false;

    /* 1. Khoi tao NVS (bat buoc cho BLE PHY calibration tren ESP32) */
    err = nvs_flash_init();
    if ((err == ESP_ERR_NVS_NO_FREE_PAGES) || (err == ESP_ERR_NVS_NEW_VERSION_FOUND)) {
        err = nvs_flash_erase();
        if (err != ESP_OK) {
            return false;
        }
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        return false;
    }

    /* 2. Khoi tao NimBLE port */
    err = nimble_port_init();
    if (err != ESP_OK) {
        return false;
    }

    /* 3. Gan callback dong bo va reset cho NimBLE Host */
    ble_hs_cfg.sync_cb  = ble_on_sync;
    ble_hs_cfg.reset_cb = ble_on_reset;

    /* 4. Khoi tao GAP/GATT mac dinh va dang ky Custom GATT Service */
    ble_svc_gap_init();
    ble_svc_gatt_init();

    rc = ble_gatts_count_cfg(s_gatt_svcs);
    if (rc != 0) {
        return false;
    }

    rc = ble_gatts_add_svcs(s_gatt_svcs);
    if (rc != 0) {
        return false;
    }

    rc = ble_svc_gap_device_name_set(BLE_DEVICE_NAME);
    if (rc != 0) {
        return false;
    }

    /* 5. Khoi chay task nen cua NimBLE */
    nimble_port_freertos_init(ble_host_task);
    return true;
}

/*
 * Cai dat ham HAL gui trang thai ve dien thoai (hal/mcu1/hal_ble_notify.h).
 */
void hal_ble_notify_status(const char *text)
{
    struct os_mbuf *om = NULL;
    size_t text_len = 0U;

    if (text == NULL) {
        return;
    }

    /* Luu lai chuoi trang thai moi nhat de dien thoai co the Read bat cu luc nao */
    (void)snprintf(s_last_status_text, sizeof(s_last_status_text), "%s", text);

    /* Chi gui Notify khi dang co ket noi BLE va app da bat Notify */
    if ((s_conn_handle == BLE_HS_CONN_HANDLE_NONE) || (!s_notify_enabled)) {
        return;
    }

    text_len = strlen(s_last_status_text);
    om = ble_hs_mbuf_from_flat(s_last_status_text, (uint16_t)text_len);
    if (om != NULL) {
        (void)ble_gatts_notify_custom(s_conn_handle, s_stat_val_handle, om);
    }
}
